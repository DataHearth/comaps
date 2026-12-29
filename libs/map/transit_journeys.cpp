#include "map/transit_journeys.hpp"

#include "timetable/journey_search.hpp"
#include "timetable/stop_links.hpp"

#include "platform/platform.hpp"
#include "platform/preferred_languages.hpp"

#include "base/assert.hpp"
#include "base/logging.hpp"
#include "base/stl_helpers.hpp"
#include "base/timer.hpp"

#include <algorithm>
#include <string_view>
#include <tuple>
#include <utility>

namespace
{
using timetable::Journey;
using timetable::JourneyRide;
using timetable::JourneyTime;
using JourneyNetwork = TransitNetworksManager::JourneyNetwork;
using JourneyNetworks = std::vector<JourneyNetwork>;

uint32_t constexpr kRefreshSec = 60;
// From the first feed that has come.
uint32_t constexpr kMaxFeedsWaitSec = 3;
// Between the last journey shown and the next ones. In a minute more, some would be skipped.
int64_t constexpr kNextSec = 1;

// Whether a search would find the same in both.
bool HaveSameData(JourneyNetworks const & a, JourneyNetworks const & b)
{
  return std::ranges::equal(a, b, [](JourneyNetwork const & l, JourneyNetwork const & r)
  { return l.m_timetable == r.m_timetable && l.m_feeds == r.m_feeds && l.m_id == r.m_id && l.m_name == r.m_name; });
}

// The index in |networks| of this very timetable: the rides of a journey mean nothing in another version.
std::optional<uint32_t> FindNetwork(JourneyNetworks const & networks, JourneyNetwork const & network)
{
  auto const it = std::ranges::find(networks, network.m_timetable, &JourneyNetwork::m_timetable);
  if (it == networks.end())
    return {};
  return static_cast<uint32_t>(it - networks.begin());
}

uint32_t AddNetwork(JourneyNetworks & networks, JourneyNetwork const & network)
{
  if (auto const index = FindNetwork(networks, network))
    return *index;
  networks.push_back(network);
  return static_cast<uint32_t>(networks.size() - 1);
}

// Both refer to |networks|.
bool HaveSameRides(Journey const & a, Journey const & b, JourneyNetworks const & networks)
{
  return std::ranges::equal(a.m_rides, b.m_rides, [&networks](JourneyRide const & l, JourneyRide const & r)
  {
    if (l.m_network == r.m_network)
    {
      auto const rideOf = [](JourneyRide const & ride)
      {
        return std::tuple(ride.m_serviceDate, ride.m_pattern, ride.m_tripInPattern, ride.m_boardPos, ride.m_alightPos);
      };
      return rideOf(l) == rideOf(r);
    }
    // Two versions of a network number their trips each in its own way.
    auto const passageOf = [&networks](JourneyRide const & ride)
    {
      JourneyNetwork const & network = networks[ride.m_network];
      timetable::Timetable const & tt = network.m_timetable->m_timetable;
      auto const pattern = tt.Pattern(ride.m_pattern);
      return std::tuple(std::string_view(network.m_id), tt.StopId(pattern[ride.m_boardPos].m_stop),
                        tt.StopId(pattern[ride.m_alightPos].m_stop), ride.m_scheduledDepartureUtc,
                        ride.m_scheduledArrivalUtc);
    };
    return passageOf(l) == passageOf(r);
  });
}

std::vector<timetable::BoardAlert> AlertsOf(Journey const & journey,
                                            std::vector<timetable::JourneySource> const & sources,
                                            std::vector<std::unique_ptr<timetable::NetworkRealtime>> const & realtime,
                                            std::string const & lang)
{
  std::vector<timetable::BoardAlert> alerts;
  for (uint32_t n = 0; n < sources.size(); ++n)
  {
    if (!realtime[n])
      continue;
    std::vector<timetable::StopIdx> stops;
    std::vector<timetable::RouteIdx> routes;
    std::vector<timetable::BoardTrip> trips;
    for (auto const & ride : journey.m_rides)
    {
      if (ride.m_network != n)
        continue;
      stops.push_back(BoardStop(ride, sources).m_stop);
      stops.push_back(AlightStop(ride, sources).m_stop);
      routes.push_back(sources[n].m_timetable->TripsOf(ride.m_pattern)[ride.m_tripInPattern].m_route);
      trips.push_back({ride.m_serviceDate, ride.m_pattern, ride.m_tripInPattern});
    }
    if (trips.empty())
      continue;
    for (auto & alert : realtime[n]->AlertsFor(stops, routes, trips, lang))
    {
      alert.m_networkId = sources[n].m_networkId;
      alerts.push_back(std::move(alert));
    }
  }
  timetable::ArrangeAlerts(alerts);
  return alerts;
}
}  // namespace

TransitJourneys::Result TransitJourneys::Searcher::Search(Request const & request,
                                                          base::Cancellable const & cancellable)
{
  Result result;
  if (request.m_networks.empty())
    return result;

  base::Timer const timer;
  auto const & links = LinksOf(request.m_networks);
  auto const linksMs = timer.ElapsedMilliseconds();

  // The sources point to them.
  std::vector<std::unique_ptr<timetable::NetworkRealtime>> realtime;
  std::vector<timetable::JourneySource> sources;
  std::vector<timetable::PlanNetwork> networks;
  for (auto const & network : request.m_networks)
  {
    auto const & loaded = *network.m_timetable;
    realtime.push_back(network.m_feeds.empty()
                           ? nullptr
                           : std::make_unique<timetable::NetworkRealtime>(loaded.m_timetable, loaded.m_ids,
                                                                          network.m_feeds, request.m_nowUtc, m_offset));
    sources.push_back({network.m_id, &loaded.m_timetable, realtime.back().get()});
    networks.push_back({sources.back(), &loaded.m_locator, network.m_name});
  }

  timetable::PlanResult plan;
  if (!request.m_missingMaps.empty())
  {
    plan = timetable::CheckStopsNearEnds(request.m_plan, networks, links, m_offset);
    result.m_status = plan.m_hasStopsNearEnds ? Status::MissingMaps : Status::NoTimetable;
  }
  else
  {
    {
      // Freed with all the streets it has read as soon as the walks are known.
      auto const walk = m_makeWalkRouter();
      plan = timetable::PlanJourneys(request.m_plan, networks, links, *walk, m_offset, cancellable);
    }
    if (cancellable.IsCancelled())
      return result;
    switch (plan.m_status)
    {
    case timetable::PlanResult::Status::Ok: result.m_status = Status::Ready; break;
    case timetable::PlanResult::Status::NoTimetable: result.m_status = Status::NoTimetable; break;
    case timetable::PlanResult::Status::NoJourney: result.m_status = Status::NoJourney; break;
    case timetable::PlanResult::Status::Cancelled: UNREACHABLE();
    }
    for (auto & journey : plan.m_journeys)
    {
      auto alerts = AlertsOf(journey, sources, realtime, request.m_lang);
      result.m_journeys.push_back(
          {std::move(journey), timetable::JourneyBreak::None, std::move(alerts), request.m_nowUtc});
    }
    result.m_leftOutUtc = plan.m_leftOutUtc;
    result.m_walkOnly = std::move(plan.m_walkOnly);
  }
  result.m_expired = std::move(plan.m_expired);

  if (request.m_frozen)
  {
    result.m_frozen = request.m_frozen;
    result.m_frozen->m_break = timetable::RecheckJourney(result.m_frozen->m_journey, sources, links,
                                                         {result.m_frozen->m_checkedUtc, request.m_nowUtc});
    result.m_frozen->m_checkedUtc = request.m_nowUtc;
    result.m_frozen->m_alerts = AlertsOf(result.m_frozen->m_journey, sources, realtime, request.m_lang);
  }

  // Neither the places nor the networks: the log must not tell where the user goes.
  LOG(LINFO, ("Journeys:", result.m_journeys.size(), "in", timer.ElapsedMilliseconds(), "ms, of which links:", linksMs,
              "ms; networks:", networks.size()));
  return result;
}

timetable::StopLinks const & TransitJourneys::Searcher::LinksOf(JourneyNetworks const & networks)
{
  auto const isSame = [](auto const & linked, JourneyNetwork const & network)
  { return !linked.owner_before(network.m_timetable) && !network.m_timetable.owner_before(linked); };
  if (!m_links || !std::ranges::equal(m_linked, networks, isSame))
  {
    std::vector<timetable::Timetable const *> timetables;
    m_linked.clear();
    for (auto const & network : networks)
    {
      timetables.push_back(&network.m_timetable->m_timetable);
      m_linked.push_back(network.m_timetable);
    }
    m_links.emplace(timetables);
    ++m_linksBuilt;
  }
  return *m_links;
}

TransitJourneys::TransitJourneys(TransitNetworksManager & networks, Env env)
  : m_networks(networks)
  , m_env(std::move(env))
  , m_searcher(m_env)
{
  m_networks.SetJourneysListener([this] { OnNetworksChanged(); });
}

TransitJourneys::~TransitJourneys()
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  if (m_cancellable)
    m_cancellable->Cancel();
  *m_alive = false;
  m_networks.SetJourneysListener({});
  m_networks.WatchNetworks({});
}

void TransitJourneys::Start(std::vector<ms::LatLon> points)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  ASSERT_GREATER_OR_EQUAL(points.size(), 2, ());
  if (points != m_points)
  {
    m_points = std::move(points);
    m_isNext = false;
    m_answered.reset();
    m_result = {};
    m_frozen.reset();
  }
  m_untoldResult = Status::Idle;
  Ask();
}

void TransitJourneys::Stop()
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  m_chosenTime.reset();
  m_isNext = false;
  if (!IsStarted())
    return;
  CancelSearch();
  ++m_timerGeneration;
  m_points.clear();
  m_answered.reset();
  m_result = {};
  m_untoldResult = Status::Idle;
  m_frozen.reset();
  m_current.clear();
  m_isAsked = m_isWaitingForTimetables = m_isRefreshDue = m_isWaitingForFeeds = false;
  Publish();
}

void TransitJourneys::SetTime(std::optional<JourneyTime> time)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  m_frozen.reset();
  AskAt(time, false /* isNext */);
}

void TransitJourneys::RestoreTime(JourneyTime const & time)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  if (time.m_utc >= m_env.m_nowUtc())
    m_chosenTime = time;
}

void TransitJourneys::ShowNext()
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  if (!m_view.m_hasNext)
    return;
  auto const arrivalOf = [](Shown const & shown) { return shown.m_journey.m_arrivalUtc; };
  auto const departureOf = [](Shown const & shown) { return shown.m_journey.m_departureUtc; };
  // Not the frozen journey, which may leave long before or after the others.
  JourneyTime time{m_answered->m_plan.m_time.m_kind, 0};
  if (m_result.m_leftOutUtc)
    time.m_utc = *m_result.m_leftOutUtc;
  else if (time.m_kind == JourneyTime::Kind::ArriveBy)
    time.m_utc = std::ranges::min(m_result.m_journeys, {}, arrivalOf).m_journey.m_arrivalUtc - kNextSec;
  else
    time.m_utc = std::ranges::max(m_result.m_journeys, {}, departureOf).m_journey.m_departureUtc + kNextSec;
  // Asked again before the answer: starting over would only delay it.
  if (m_isAsked && m_isNext && m_chosenTime->m_kind == time.m_kind && m_chosenTime->m_utc == time.m_utc)
    return;
  AskAt(time, true /* isNext */);
}

void TransitJourneys::Select(size_t index)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  if (index >= m_view.m_journeys.size() || (m_frozen && index == m_view.m_selected))
    return;
  m_frozen = Freeze(m_view.m_journeys[index], m_view.m_networks, m_env.m_nowUtc());
  // The search in progress does not know the journey, and would bring it back without its delays.
  if (m_cancellable)
    Search();
  Publish();
}

void TransitJourneys::SetPanelOpen(bool open)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  if (open == m_isPanelOpen)
    return;
  m_isPanelOpen = open;
  Follow();
  if (!open || !IsStarted())
    return;
  if (m_cancellable || !m_answered)
  {
    ArmTimer(kRefreshSec);
    return;
  }
  auto const ageSec = m_env.m_nowUtc() - m_answered->m_nowUtc;
  if (m_isRefreshDue || ageSec < 0 || ageSec >= kRefreshSec)
    Refresh();
  else
    ArmTimer(static_cast<uint32_t>(kRefreshSec - ageSec));
}

void TransitJourneys::SetUntoldResult(Status result)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  m_untoldResult = result;
  Publish();
}

TransitJourneys::View const & TransitJourneys::Get() const
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  return m_view;
}

void TransitJourneys::SetListener(std::function<void()> listener)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  m_listener = std::move(listener);
}

void TransitJourneys::SetRoutingListener(std::function<void()> listener)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  m_routingListener = std::move(listener);
}

void TransitJourneys::AskAt(std::optional<JourneyTime> time, bool isNext)
{
  m_chosenTime = time;
  m_isNext = isNext;
  if (IsStarted())
    Ask();
}

void TransitJourneys::Ask()
{
  m_isAsked = true;
  Search();
  Publish();
}

void TransitJourneys::Search()
{
  CancelSearch();
  m_isRefreshDue = m_isWaitingForFeeds = false;
  ArmTimer(kRefreshSec);
  m_isWaitingForTimetables = m_networks.IsLoading();
  if (m_isWaitingForTimetables)
    return;

  auto const nowUtc = m_env.m_nowUtc();
  ForgetFrozenOnceArrived(nowUtc);
  m_current = m_networks.GetJourneyNetworks(nowUtc);

  auto request = std::make_shared<Request>();
  request->m_plan = {m_points, m_chosenTime.value_or(JourneyTime{JourneyTime::Kind::DepartAt, nowUtc}), m_isNext};
  request->m_networks = m_current;
  request->m_nowUtc = nowUtc;
  request->m_lang = languages::GetCurrentNorm();
  for (auto const & point : m_points)
  {
    auto map = m_env.m_mapAt(point);
    if (!map.empty() && !m_env.m_hasMap(map) && !base::IsExist(request->m_missingMaps, map))
      request->m_missingMaps.push_back(std::move(map));
  }
  request->m_frozen = FrozenIn(m_current);

  auto const cancellable = std::make_shared<base::Cancellable>();
  m_cancellable = cancellable;
  m_thread.Push([this, alive = m_alive, request = std::shared_ptr<Request const>(std::move(request)), cancellable]
  {
    if (cancellable->IsCancelled())
      return;
    auto result = std::make_shared<Result>(m_searcher.Search(*request, *cancellable));
    // The destructor waits for this thread, but the gui task may run after it.
    GetPlatform().RunTask(Platform::Thread::Gui, [this, alive, request, cancellable, result]
    {
      if (*alive && cancellable == m_cancellable)
        OnFound(*request, std::move(*result));
    });
  });
}

void TransitJourneys::Refresh()
{
  m_isRefreshDue = true;
  if (IsStarted() && m_isPanelOpen && !m_cancellable && !m_isWaitingForFeeds)
    Search();
}

bool TransitJourneys::IsFeedExpected() const
{
  auto const tooLateUtc = m_env.m_nowUtc() + kMaxFeedsWaitSec;
  return std::ranges::any_of(m_current, [&](JourneyNetwork const & network)
  {
    return network.m_nextLightReadUtc && *network.m_nextLightReadUtc < tooLateUtc &&
           base::IsExist(m_followed, network.m_id);
  });
}

void TransitJourneys::WaitForFeeds()
{
  m_isWaitingForFeeds = true;
  m_env.m_runLater(kMaxFeedsWaitSec, [this, alive = m_alive, generation = ++m_feedsWaitGeneration]
  {
    if (!*alive || generation != m_feedsWaitGeneration || !m_isWaitingForFeeds)
      return;
    m_isWaitingForFeeds = false;
    Refresh();
  });
}

void TransitJourneys::CancelSearch()
{
  if (m_cancellable)
    m_cancellable->Cancel();
  m_cancellable.reset();
}

void TransitJourneys::OnFound(Request const & request, Result result)
{
  m_cancellable.reset();
  m_isAsked = false;
  if (m_frozen && result.m_frozen)
    m_frozen = Freeze(std::move(*result.m_frozen), request.m_networks, m_frozen->m_sinceUtc);
  m_answered = request;
  m_result = std::move(result);
  if (m_result.m_status != Status::NoTimetable)
    m_untoldResult = Status::Idle;
  Publish();
  if (m_isRefreshDue)
    Refresh();
}

void TransitJourneys::ArmTimer(uint32_t delaySec)
{
  auto const generation = ++m_timerGeneration;
  if (!m_isPanelOpen)
    return;
  m_env.m_runLater(delaySec, [this, alive = m_alive, generation]
  {
    if (*alive && generation == m_timerGeneration)
      OnMinute();
  });
}

void TransitJourneys::OnMinute()
{
  if (!m_chosenTime)
  {
    Refresh();
    return;
  }
  ArmTimer(kRefreshSec);
  if (ForgetFrozenOnceArrived(m_env.m_nowUtc()))
    Publish();
  // A feed that nobody reads again becomes too old, and nothing tells it.
  OnNetworksChanged();
}

void TransitJourneys::OnNetworksChanged()
{
  if (!IsStarted())
    return;
  if (m_isWaitingForTimetables)
  {
    if (m_networks.IsLoading())
      return;
    m_isWaitingForTimetables = false;
    if (m_isAsked)
      Search();
    else
      Refresh();
    return;
  }

  auto networks = m_networks.GetJourneyNetworks(m_env.m_nowUtc());
  bool const mustSearch = !HaveSameData(networks, m_current);
  m_current = std::move(networks);
  bool const isFeedExpected = IsFeedExpected();
  bool const isWaitOver = m_isWaitingForFeeds && !isFeedExpected;
  if (isWaitOver)
    m_isWaitingForFeeds = false;
  else if (mustSearch && isFeedExpected && !m_isWaitingForFeeds)
    WaitForFeeds();

  if (mustSearch || isWaitOver)
    Refresh();
  else if (UpdateNetworksInfo())
    Notify();
}

// static
TransitJourneys::Frozen TransitJourneys::Freeze(Shown shown, JourneyNetworks const & networks, int64_t sinceUtc)
{
  Frozen frozen{std::move(shown), {}, sinceUtc};
  for (auto & ride : frozen.m_shown.m_journey.m_rides)
    ride.m_network = AddNetwork(frozen.m_networks, networks[ride.m_network]);
  return frozen;
}

std::optional<TransitJourneys::Shown> TransitJourneys::FrozenIn(JourneyNetworks const & networks) const
{
  if (!m_frozen)
    return {};
  auto shown = m_frozen->m_shown;
  for (auto & ride : shown.m_journey.m_rides)
  {
    auto const index = FindNetwork(networks, m_frozen->m_networks[ride.m_network]);
    if (!index)
      return {};
    ride.m_network = *index;
  }
  return shown;
}

bool TransitJourneys::ForgetFrozenOnceArrived(int64_t nowUtc)
{
  if (!m_frozen)
    return false;
  // One may look at journeys of the past, and select one.
  auto const arrivalUtc = m_frozen->m_shown.m_journey.m_arrivalUtc;
  if (arrivalUtc > nowUtc || arrivalUtc <= m_frozen->m_sinceUtc)
    return false;
  m_frozen.reset();
  return true;
}

void TransitJourneys::Publish()
{
  View view;
  view.m_now = !m_chosenTime;
  if (m_chosenTime)
    view.m_time = *m_chosenTime;
  else if (m_answered && !m_isAsked)
    view.m_time = m_answered->m_plan.m_time;
  else
    view.m_time.m_utc = m_env.m_nowUtc();

  if (IsStarted())
    view.m_status = m_isAsked ? Status::Searching : m_frozen ? Status::Ready : m_result.m_status;
  view.m_untoldResult = m_untoldResult;
  view.m_isSelectedByUser = m_frozen.has_value();
  if (m_answered)
  {
    view.m_found = m_result.m_status;
    view.m_journeys = m_result.m_journeys;
    view.m_walkOnly = m_result.m_walkOnly;
    view.m_hasNext = !m_result.m_journeys.empty();
    view.m_expired = m_result.m_expired;
    view.m_networks = m_answered->m_networks;
    if (view.m_found == Status::MissingMaps)
      view.m_missingMaps = m_answered->m_missingMaps;
  }
  if (m_frozen)
  {
    auto shown = m_frozen->m_shown;
    for (auto & ride : shown.m_journey.m_rides)
      ride.m_network = AddNetwork(view.m_networks, m_frozen->m_networks[ride.m_network]);
    std::erase_if(view.m_journeys,
                  [&](Shown const & s) { return HaveSameRides(s.m_journey, shown.m_journey, view.m_networks); });
    auto const it = std::ranges::upper_bound(view.m_journeys, shown.m_journey.m_departureUtc, {},
                                             [](Shown const & s) { return s.m_journey.m_departureUtc; });
    view.m_selected = static_cast<size_t>(it - view.m_journeys.begin());
    view.m_journeys.insert(it, std::move(shown));
  }
  for (auto const & network : m_current)
    if (auto const day = network.m_timetable->m_timetable.ValidTo(); day != timetable::Date{})
      view.m_lastDay = std::max(view.m_lastDay.value_or(day), day);

  m_view = std::move(view);
  UpdateNetworksInfo();
  Follow();
  Notify();
}

bool TransitJourneys::UpdateNetworksInfo()
{
  std::vector<std::string> suggestions;
  if (IsStarted())
    for (auto const & point : {m_points.front(), m_points.back()})
      if (auto map = m_env.m_mapAt(point);
          !map.empty() && !base::IsExist(suggestions, map) && m_networks.HasSuggestionsFor(map))
        suggestions.push_back(std::move(map));

  bool manualRefresh = false;
  int64_t realtimeAtUtc = 0;
  for (auto const & network : m_current)
  {
    if (!IsUsed(network))
      continue;
    manualRefresh = manualRefresh || network.m_manualRefresh;
    if (network.m_realtimeAtUtc != 0 && (realtimeAtUtc == 0 || network.m_realtimeAtUtc < realtimeAtUtc))
      realtimeAtUtc = network.m_realtimeAtUtc;
  }

  bool const isChanged = std::tie(suggestions, manualRefresh, realtimeAtUtc) !=
                         std::tie(m_view.m_mapsWithSuggestions, m_view.m_manualRefresh, m_view.m_realtimeAtUtc);
  m_view.m_mapsWithSuggestions = std::move(suggestions);
  m_view.m_manualRefresh = manualRefresh;
  m_view.m_realtimeAtUtc = realtimeAtUtc;
  return isChanged;
}

bool TransitJourneys::IsUsed(JourneyNetwork const & network) const
{
  return std::ranges::any_of(m_view.m_journeys, [&](Shown const & shown)
  {
    return std::ranges::any_of(shown.m_journey.m_rides, [&](JourneyRide const & ride)
    { return m_view.m_networks[ride.m_network].m_timetable == network.m_timetable; });
  });
}

void TransitJourneys::Follow()
{
  std::vector<std::string> ids;
  if (m_isPanelOpen)
    for (auto const & network : m_current)
      if (IsUsed(network))
        ids.push_back(network.m_id);
  if (ids == m_followed)
    return;
  m_followed = ids;
  m_networks.WatchNetworks(std::move(ids));
}

void TransitJourneys::Notify() const
{
  // Copies, since a listener may replace itself.
  if (auto const listener = m_routingListener)
    listener();
  if (auto const listener = m_listener)
    listener();
}

std::optional<routing::RouterResultCode> ResultOf(TransitJourneys::Status status)
{
  using Status = TransitJourneys::Status;
  switch (status)
  {
  case Status::Idle:
  case Status::Searching:
  case Status::NoTimetable: return {};
  case Status::Ready:
  case Status::NoJourney: return routing::RouterResultCode::NoError;
  case Status::MissingMaps: return routing::RouterResultCode::NeedMoreMaps;
  }
  UNREACHABLE();
}

std::string DebugPrint(TransitJourneys::Status status)
{
  using Status = TransitJourneys::Status;
  switch (status)
  {
  case Status::Idle: return "Idle";
  case Status::Searching: return "Searching";
  case Status::Ready: return "Ready";
  case Status::NoTimetable: return "NoTimetable";
  case Status::NoJourney: return "NoJourney";
  case Status::MissingMaps: return "MissingMaps";
  }
  UNREACHABLE();
}
