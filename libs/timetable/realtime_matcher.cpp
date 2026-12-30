#include "timetable/realtime_matcher.hpp"

#include "base/assert.hpp"
#include "base/string_utils.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <utility>

namespace timetable
{
namespace
{
int64_t constexpr kMinuteSec = 60;
int64_t constexpr kMaxDelaySec = 24 * 60 * 60;

// The objects of a timetable with the same technical id. One id may be given several times.
struct Namesakes
{
  void Add(std::string_view id)
  {
    m_isShared = m_isShared || (m_firstId && *m_firstId != id);
    if (!m_firstId)
      m_firstId = id;
  }

  std::optional<std::string_view> m_firstId;
  bool m_isShared = false;
};

// The stops of |update| in the order of the trip. A feed may give them in any order, but then it numbers them all.
std::vector<RtStopUpdate const *> StopsInOrder(RtTripUpdate const & update)
{
  std::vector<RtStopUpdate const *> stops;
  stops.reserve(update.m_stops.size());
  for (RtStopUpdate const & stop : update.m_stops)
    stops.push_back(&stop);
  if (std::ranges::all_of(stops, [](RtStopUpdate const * stop) { return stop->m_stopSequence.has_value(); }))
    std::ranges::stable_sort(stops, {}, [](RtStopUpdate const * stop) { return *stop->m_stopSequence; });
  return stops;
}

struct AttachedStop
{
  RtStopUpdate const * m_update;
  // In the pattern, kInvalidIdx for a stop that is not on it.
  uint32_t m_pos;
};

// All the stops of |update|, in the order of the trip.
std::vector<AttachedStop> AttachStops(TimetableIds const & ids, std::span<PatternStop const> pattern,
                                      RtTripUpdate const & update)
{
  auto const size = static_cast<uint32_t>(pattern.size());

  // stop_sequence is any increasing number in GTFS: it is a position only when every one of the update fits positions
  // counted from 0 or from 1, and one of the two only.
  bool hasSequence = false;
  bool fits[2] = {true, true};
  for (RtStopUpdate const & stop : update.m_stops)
  {
    if (!stop.m_stopSequence)
      continue;
    hasSequence = true;
    for (uint32_t const base : {0u, 1u})
    {
      uint32_t const sequence = *stop.m_stopSequence;
      if (sequence < base || sequence - base >= size)
        fits[base] = false;
      else if (!stop.m_stopId.empty() && !ids.NamesStop(stop.m_stopId, pattern[sequence - base].m_stop))
        fits[base] = false;
    }
  }
  std::optional<uint32_t> sequenceBase;
  if (hasSequence && fits[0] != fits[1])
    sequenceBase = fits[0] ? 0 : 1;

  std::vector<AttachedStop> attached;
  attached.reserve(update.m_stops.size());
  // A pattern may call twice at a stop: without a number, each update takes the first position that the previous ones
  // left ahead.
  uint32_t next = 0;
  for (RtStopUpdate const * stop : StopsInOrder(update))
  {
    uint32_t pos = kInvalidIdx;
    // The number first: a feed that leaves out the stops already passed may start with the second call at a stop.
    if (stop->m_stopSequence && sequenceBase && *stop->m_stopSequence - *sequenceBase >= next)
    {
      pos = *stop->m_stopSequence - *sequenceBase;
    }
    else if (!stop->m_stopId.empty())
    {
      for (uint32_t q = next; q < size && pos == kInvalidIdx; ++q)
        if (ids.NamesStop(stop->m_stopId, pattern[q].m_stop))
          pos = q;
    }
    attached.push_back({stop, pos});
    if (pos != kInvalidIdx)
      next = pos + 1;
  }
  return attached;
}

// Real minus scheduled time, nullopt over a day either way: the feed is then wrong, 1 for no time say. It may give any
// number, for the scheduled time too, so the difference must not overflow.
std::optional<int32_t> PlausibleDelay(int64_t realUtc, int64_t scheduledUtc)
{
  bool const isLate = realUtc >= scheduledUtc;
  auto const real = static_cast<uint64_t>(realUtc), scheduled = static_cast<uint64_t>(scheduledUtc);
  uint64_t const gapSec = isLate ? real - scheduled : scheduled - real;
  if (gapSec > kMaxDelaySec)
    return {};
  return isLate ? static_cast<int32_t>(gapSec) : -static_cast<int32_t>(gapSec);
}

bool IsPlausible(std::optional<int32_t> delaySec)
{
  return delaySec && PlausibleDelay(*delaySec, 0);
}

// From what the feed gives for an event: its time, else its delay. 0 for a time that is not given.
std::optional<int32_t> EventDelay(int64_t expectedUtc, int64_t aimedUtc, std::optional<int32_t> delaySec,
                                  int64_t scheduledUtc)
{
  if (expectedUtc != 0)
    if (auto const delay = PlausibleDelay(expectedUtc, aimedUtc != 0 ? aimedUtc : scheduledUtc))
      return delay;
  return IsPlausible(delaySec) ? delaySec : std::nullopt;
}

struct StopDelays
{
  int32_t m_arrivalSec, m_departureSec;
};

// nullopt when the feed gives no estimate, or none that can be true.
std::optional<StopDelays> DelaysAt(RtStopUpdate const & stop, int64_t scheduledArrivalUtc,
                                   int64_t scheduledDepartureUtc)
{
  // SIRI may estimate the arrival and give the scheduled departure only: when the vehicle leaves is not known.
  if (stop.m_expectedUtc == 0 && !stop.m_delaySec)
    return {};

  auto const arrival =
      EventDelay(stop.m_arrivalExpectedUtc, stop.m_arrivalAimedUtc, stop.m_arrivalDelaySec, scheduledArrivalUtc);
  // Against the scheduled departure, an arrival on time would be early wherever the vehicle waits.
  auto departure = stop.m_isArrivalOnly
                     ? arrival
                     : EventDelay(stop.m_expectedUtc, stop.m_aimedUtc, stop.m_delaySec, scheduledDepartureUtc);
  if (!departure)
    departure = arrival;
  if (!departure)
    return {};
  return StopDelays{arrival.value_or(*departure), *departure};
}

struct ScheduledStop
{
  int64_t m_arrivalMinute, m_departureMinute;
};

// A feed holds a part of the journeys only: the one call found at a stop in the minute of a trip may belong to another
// line that leaves at the same time, while the trip itself is not in the feed. The journey is the trip when most of
// its calls are stops of the trip at their scheduled minute, or most stops of the trip when the journey goes on
// further than the installed trip does.
bool RunsLike(TimetableIds const & ids, std::span<PatternStop const> pattern,
              std::vector<ScheduledStop> const & schedule, RtTripUpdate const & journey)
{
  size_t timed = 0, agreeing = 0;
  for (auto const & [stop, pos] : AttachStops(ids, pattern, journey))
  {
    if (stop->m_aimedUtc == 0)
      continue;
    ++timed;
    if (pos == kInvalidIdx)
      continue;
    int64_t const minute = stop->m_aimedUtc / kMinuteSec;
    if (minute == schedule[pos].m_arrivalMinute || minute == schedule[pos].m_departureMinute)
      ++agreeing;
  }
  return agreeing * 2 > std::min(timed, pattern.size());
}

bool SameText(std::string const & a, std::string const & b)
{
  return !a.empty() && strings::MakeLowerCase(a) == strings::MakeLowerCase(b);
}

// The one journey of |calls| that can be |trip|, nullptr when none or several can.
RtTripUpdate const * PickJourney(Timetable const & tt, TimetableIds const & ids, Trip const & trip,
                                 std::vector<RealtimeIndex::Call> const & calls)
{
  std::vector<RtTripUpdate const *> journeys;
  for (auto const & call : calls)
    if (std::ranges::find(journeys, call.m_trip) == journeys.end())
      journeys.push_back(call.m_trip);

  Route const & route = tt.Routes()[trip.m_route];
  auto const isNamedOtherwise = [&](RtTripUpdate const * journey)
  {
    std::string const & id = journey->m_routeId;
    bool const isOfAnotherLine = !id.empty() && id != route.m_id && ids.IsRouteId(id);
    return isOfAnotherLine || ids.NamesAnotherTripThan(tt.TripId(trip), journey->m_tripId);
  };
  if (journeys.size() == 1)
    return isNamedOtherwise(journeys.front()) ? nullptr : journeys.front();

  std::erase_if(journeys, isNamedOtherwise);
  std::vector<RtTripUpdate const *> ofLine;
  std::ranges::copy_if(journeys, std::back_inserter(ofLine), [&](RtTripUpdate const * journey)
  { return SameText(journey->m_lineName, route.m_shortName) || ids.NamesRoute(journey->m_routeId, trip.m_route); });
  if (ofLine.size() == 1)
    return ofLine.front();
  // A feed that names no line, or names it in its own way, still has the destination to tell journeys apart.
  if (!ofLine.empty())
    journeys = std::move(ofLine);

  std::string const & headsign = tt.Headsign(trip);
  RtTripUpdate const * found = nullptr;
  for (RtTripUpdate const * journey : journeys)
  {
    if (!SameText(journey->m_destination, headsign))
      continue;
    if (found)
      return nullptr;
    found = journey;
  }
  return found;
}

bool InForce(RtAlert const & alert, int64_t nowUtc)
{
  if (alert.m_periods.empty())
    return true;
  return std::ranges::any_of(alert.m_periods, [nowUtc](auto const & period)
  {
    auto const [start, end] = period;
    return (start == 0 || start <= nowUtc) && (end == 0 || nowUtc < end);
  });
}

bool SameLanguage(std::string_view a, std::string_view b)
{
  if (a.size() < 2 || b.size() < 2)
    return false;
  return strings::MakeLowerCase(std::string(a.substr(0, 2))) == strings::MakeLowerCase(std::string(b.substr(0, 2)));
}

std::string Translation(std::vector<RtText> const & texts, std::string_view lang)
{
  RtText const * first = nullptr;
  for (RtText const & text : texts)
  {
    if (text.m_text.empty())
      continue;
    if (SameLanguage(text.m_lang, lang))
      return text.m_text;
    if (!first)
      first = &text;
  }
  return first ? first->m_text : std::string{};
}

BoardAlert::Scope ScopeOf(RtSelector const & selector)
{
  if (!selector.m_stopId.empty())
    return BoardAlert::Scope::Stop;
  if (!selector.m_routeId.empty() || selector.m_routeType >= 0 || !selector.m_tripRefs.empty())
    return BoardAlert::Scope::Line;
  return BoardAlert::Scope::Network;
}

// Routes of |modes| with a trip that calls at one of |stops|.
std::vector<RouteIdx> RoutesAt(Timetable const & tt, std::vector<StopIdx> const & stops, Modes modes)
{
  std::vector<bool> seen(tt.Routes().size(), false);
  std::vector<RouteIdx> routes;
  for (StopIdx const stop : stops)
  {
    for (StopVisit const & visit : tt.VisitsOf(stop))
    {
      for (Trip const & trip : tt.TripsOf(visit.m_pattern))
      {
        if (seen[trip.m_route])
          continue;
        seen[trip.m_route] = true;
        if (Has(modes, ModeOfRouteType(tt.Routes()[trip.m_route].m_type)))
          routes.push_back(trip.m_route);
      }
    }
  }
  return routes;
}
}  // namespace

std::string DebugPrint(BoardAlert::Scope scope)
{
  switch (scope)
  {
  case BoardAlert::Scope::Stop: return "Stop";
  case BoardAlert::Scope::Line: return "Line";
  case BoardAlert::Scope::Network: return "Network";
  }
  UNREACHABLE();
}

void ArrangeAlerts(std::vector<BoardAlert> & alerts)
{
  std::ranges::stable_sort(alerts, {}, &BoardAlert::m_scope);
  std::vector<BoardAlert> unique;
  for (BoardAlert & alert : alerts)
    if (std::ranges::none_of(unique, [&](BoardAlert const & kept)
    { return kept.m_title == alert.m_title && kept.m_text == alert.m_text; }))
      unique.push_back(std::move(alert));
  alerts = std::move(unique);
}

RealtimeIndex::RealtimeIndex(RtFeed feed, int64_t fetchedAtUtc)
  : m_feed(std::move(feed))
  , m_timestampUtc(m_feed.m_timestampUtc != 0 ? std::min(m_feed.m_timestampUtc, fetchedAtUtc) : fetchedAtUtc)
{
  for (RtTripUpdate const & trip : m_feed.m_trips)
  {
    if (!trip.m_tripId.empty())
    {
      m_byId[trip.m_tripId].push_back(&trip);
      if (auto const technical = TechnicalId(trip.m_tripId); !technical.empty())
        m_byTechnicalId[technical].push_back(&trip);
    }
    for (RtStopUpdate const & stop : trip.m_stops)
    {
      auto const technical = TechnicalId(stop.m_stopId);
      if (stop.m_aimedUtc != 0 && !technical.empty())
        m_calls.push_back({technical, stop.m_aimedUtc / kMinuteSec, {&trip, &stop}});
    }
  }
  std::ranges::stable_sort(m_calls, [](IndexedCall const & a, IndexedCall const & b)
  { return std::tie(a.m_stop, a.m_minute) < std::tie(b.m_stop, b.m_minute); });
}

std::vector<RtTripUpdate const *> RealtimeIndex::TripsById(std::string_view tripId) const
{
  if (auto const it = m_byId.find(tripId); it != m_byId.end())
    return it->second;
  auto const it = m_byTechnicalId.find(TechnicalId(tripId));
  if (it != m_byTechnicalId.end() && it->second.size() == 1)
    return it->second;
  return {};
}

std::vector<RealtimeIndex::Call> RealtimeIndex::CallsAt(std::string_view stopId, int64_t aimedUtc) const
{
  std::pair const key(TechnicalId(stopId), aimedUtc / kMinuteSec);
  auto const range = std::ranges::equal_range(
      m_calls, key, {}, [](IndexedCall const & call) { return std::pair(call.m_stop, call.m_minute); });
  std::vector<Call> calls;
  for (IndexedCall const & call : range)
    calls.push_back(call.m_call);
  return calls;
}

TimetableIds::TimetableIds(Timetable const & tt) : m_tt(tt)
{
  ReadStops();
  ReadRoutes();
  ReadTrips();
}

void TimetableIds::ReadStops()
{
  auto const count = static_cast<StopIdx>(m_tt.StopCount());
  std::vector<bool> isStation(count, false);
  for (StopIdx stop = 0; stop < count; ++stop)
    if (auto const parent = m_tt.StopParent(stop); parent != kInvalidIdx)
      isStation[parent] = true;

  // The stops and the stations with each technical id.
  std::unordered_map<std::string_view, std::array<Namesakes, 2>> namesakes;
  namesakes.reserve(count);
  for (StopIdx stop = 0; stop < count; ++stop)
  {
    auto const id = m_tt.StopId(stop);
    namesakes[TechnicalId(id)][isStation[stop]].Add(id);
  }

  m_isStopShared.reserve(count);
  for (StopIdx stop = 0; stop < count; ++stop)
  {
    auto const id = m_tt.StopId(stop);
    auto const & kinds = namesakes.at(TechnicalId(id));
    m_isStopShared.push_back(kinds[isStation[stop]].m_isShared);
    if (kinds[!isStation[stop]].m_firstId)
      m_stopAndStationIds.insert(id);
  }
}

void TimetableIds::ReadRoutes()
{
  std::unordered_map<std::string_view, Namesakes> namesakes;
  for (Route const & route : m_tt.Routes())
  {
    m_routeIds.insert(route.m_id);
    namesakes[TechnicalId(route.m_id)].Add(route.m_id);
  }
  for (Route const & route : m_tt.Routes())
    m_isRouteShared.push_back(namesakes.at(TechnicalId(route.m_id)).m_isShared);
}

void TimetableIds::ReadTrips()
{
  std::vector<std::pair<std::string_view, std::string_view>> ids;
  for (PatternIdx pattern = 0; pattern < m_tt.PatternCount(); ++pattern)
    for (Trip const & trip : m_tt.TripsOf(pattern))
      ids.emplace_back(TechnicalId(m_tt.TripId(trip)), m_tt.TripId(trip));
  std::ranges::sort(ids);
  m_tripTechnicalIds.reserve(ids.size());
  for (size_t i = 0; i < ids.size(); ++i)
  {
    auto const & [technical, id] = ids[i];
    if (i > 0 && id == ids[i - 1].second)
      m_sharedTripIds.insert(id);
    else if (i > 0 && technical == ids[i - 1].first)
      m_sharedTripTechnicalIds.insert(technical);
    else
      m_tripTechnicalIds.push_back(technical);
  }
}

bool TimetableIds::NamesStop(std::string_view ref, StopIdx stop) const
{
  auto const id = m_tt.StopId(stop);
  return ref == id || (!m_isStopShared[stop] && SameRef(ref, id) && !m_stopAndStationIds.contains(ref));
}

bool TimetableIds::NamesRoute(std::string_view ref, RouteIdx route) const
{
  auto const & id = m_tt.Routes()[route].m_id;
  return ref == id || (!m_isRouteShared[route] && SameRef(ref, id));
}

bool TimetableIds::NamesTrip(std::string_view ref, std::string_view id) const
{
  return ref == id || (SameRef(ref, id) && !m_sharedTripTechnicalIds.contains(TechnicalId(ref)));
}

bool TimetableIds::NamesAnotherTripThan(std::string_view id, std::string_view ref) const
{
  auto const technical = TechnicalId(ref);
  return !technical.empty() && !NamesTrip(ref, id) && std::ranges::binary_search(m_tripTechnicalIds, technical);
}

NetworkRealtime::NetworkRealtime(Timetable const & tt, TimetableIds const & ids,
                                 std::vector<std::shared_ptr<RealtimeIndex const>> feeds, int64_t nowUtc,
                                 UtcOffsetFn offset)
  : m_tt(tt)
  , m_ids(ids)
  , m_feeds(std::move(feeds))
  , m_nowUtc(nowUtc)
  , m_offset(std::move(offset))
  , m_today(ToLocal(nowUtc, tt.Timezone(), m_offset).m_date)
{
  std::ranges::stable_sort(m_feeds, std::ranges::greater{}, &RealtimeIndex::TimestampUtc);
}

RtPassage NetworkRealtime::Find(Date serviceDate, PatternIdx pattern, uint32_t tripInPattern, uint32_t pos) const
{
  Match const & match = MatchOf(serviceDate, pattern, tripInPattern);
  return pos < match.m_passages.size() ? match.m_passages[pos] : RtPassage{};
}

RtTripUpdate const * NetworkRealtime::MatchedTrip(Date serviceDate, PatternIdx pattern, uint32_t tripInPattern) const
{
  return MatchOf(serviceDate, pattern, tripInPattern).m_trip;
}

NetworkRealtime::Match const & NetworkRealtime::MatchOf(Date serviceDate, PatternIdx pattern,
                                                        uint32_t tripInPattern) const
{
  auto const [it, isNew] = m_matches.try_emplace({serviceDate.ToDays(), pattern, tripInPattern});
  Match & match = it->second;
  if (!isNew || m_feeds.empty())
    return match;

  ++m_searches;
  Trip const & trip = m_tt.TripsOf(pattern)[tripInPattern];
  auto const stops = m_tt.Pattern(pattern);
  match.m_trip = MatchById(serviceDate, trip, stops);
  if (!match.m_trip)
    match.m_trip = MatchByCalls(serviceDate, trip, stops);
  if (match.m_trip)
    match.m_passages = Passages(serviceDate, trip, stops, *match.m_trip);
  return match;
}

std::vector<BoardAlert> NetworkRealtime::Alerts(std::vector<StopIdx> const & stops, Modes modes,
                                                std::vector<BoardTrip> const & shown, std::string_view lang) const
{
  return AlertsFor(stops, RoutesAt(m_tt, stops, modes), shown, lang);
}

std::vector<BoardAlert> NetworkRealtime::AlertsFor(std::vector<StopIdx> const & stops,
                                                   std::vector<RouteIdx> const & routes,
                                                   std::vector<BoardTrip> const & shown, std::string_view lang) const
{
  std::vector<BoardAlert> alerts;
  for (auto const & feed : m_feeds)
  {
    for (RtAlert const & alert : feed->Feed().m_alerts)
    {
      if (!InForce(alert, m_nowUtc))
        continue;

      std::optional<BoardAlert::Scope> scope;
      if (alert.m_selectors.empty())
        scope = BoardAlert::Scope::Network;
      for (RtSelector const & selector : alert.m_selectors)
        if (Holds(selector, stops, routes, shown))
          scope = std::min(scope.value_or(BoardAlert::Scope::Network), ScopeOf(selector));
      if (!scope)
        continue;

      BoardAlert out{{}, *scope, Translation(alert.m_title, lang), Translation(alert.m_text, lang)};
      if (out.m_title.empty())
        std::swap(out.m_title, out.m_text);
      if (!out.m_title.empty())
        alerts.push_back(std::move(out));
    }
  }
  return alerts;
}

bool NetworkRealtime::NamesJourney(std::string_view ref, RtTripUpdate const & journey) const
{
  // Two journeys of the feed may share an ending too.
  if (m_ids.NamesTrip(ref, journey.m_tripId) && std::ranges::any_of(m_feeds, [&](auto const & feed)
  { return std::ranges::contains(feed->TripsById(ref), &journey); }))
  {
    return true;
  }
  return std::ranges::any_of(journey.m_refs, [&](std::string const & other) { return m_ids.NamesTrip(ref, other); });
}

bool NetworkRealtime::Holds(RtSelector const & selector, std::vector<StopIdx> const & stops,
                            std::vector<RouteIdx> const & routes, std::vector<BoardTrip> const & shown) const
{
  if (!selector.m_stopId.empty())
  {
    bool const atStop = std::ranges::any_of(stops, [&](StopIdx stop)
    {
      StopIdx const parent = m_tt.StopParent(stop);
      return m_ids.NamesStop(selector.m_stopId, stop) ||
             (parent != kInvalidIdx && m_ids.NamesStop(selector.m_stopId, parent));
    });
    if (!atStop)
      return false;
  }
  if (!selector.m_routeId.empty() &&
      !std::ranges::any_of(routes, [&](RouteIdx r) { return m_ids.NamesRoute(selector.m_routeId, r); }))
  {
    return false;
  }
  if (selector.m_routeType >= 0 &&
      !std::ranges::any_of(routes, [&](RouteIdx r) { return m_tt.Routes()[r].m_type == selector.m_routeType; }))
  {
    return false;
  }
  if (!selector.m_tripRefs.empty())
  {
    bool const isShown = std::ranges::any_of(shown, [&](BoardTrip const & trip)
    {
      auto const id = m_tt.TripId(m_tt.TripsOf(trip.m_pattern)[trip.m_tripInPattern]);
      RtTripUpdate const * matched = MatchedTrip(trip.m_serviceDate, trip.m_pattern, trip.m_tripInPattern);
      return std::ranges::any_of(selector.m_tripRefs, [&](std::string const & ref)
      { return !ref.empty() && (m_ids.NamesTrip(ref, id) || (matched && NamesJourney(ref, *matched))); });
    });
    if (!isShown)
      return false;
  }
  return true;
}

int64_t NetworkRealtime::DayStartUtc(Date serviceDate) const
{
  // The offset may be asked to the system at each call, and a board looks at thousands of trips of the same days.
  auto const [it, isNew] = m_dayStartUtc.try_emplace(serviceDate.ToDays());
  if (isNew)
    it->second = ServiceTimeToUtc(serviceDate, 0, m_tt.Timezone(), m_offset);
  return it->second;
}

bool NetworkRealtime::IsNearestServiceDay(Date serviceDate, Trip const & trip, std::span<PatternStop const> pattern,
                                          RtTripUpdate const & update) const
{
  // The update dates itself by the first time it gives for a stop of the trip that can be true on the days looked at.
  // Without one, it is taken for the trip running now, or the nearest to it. The other times only choose the day of an
  // update with nothing else in it. It then shows a delay only if it gives an aimed and an expected time close
  // together.
  auto const [updateUtc, updatePos] = [&]
  {
    std::pair<int64_t, uint32_t> first(0, 0);
    bool showsWithoutTimes = update.m_cancelled || update.m_deleted || IsPlausible(update.m_delaySec);
    for (auto const & [stop, pos] : AttachStops(m_ids, pattern, update))
    {
      if (pos == kInvalidIdx)
        continue;
      if (stop->m_skipped || IsPlausible(stop->m_delaySec) || IsPlausible(stop->m_arrivalDelaySec))
        showsWithoutTimes = true;
      int64_t const todayUtc = DayStartUtc(m_today) + m_tt.DepartureSec(trip, pos);
      for (int64_t const utc : {stop->m_aimedUtc, stop->m_expectedUtc, stop->m_arrivalExpectedUtc})
      {
        if (utc == 0)
          continue;
        if (utc >= todayUtc - 2 * kMaxDelaySec && utc <= todayUtc + 2 * kMaxDelaySec)
          return std::pair(utc, pos);
        if (first.first == 0)
          first = {utc, pos};
      }
    }
    return showsWithoutTimes ? std::pair<int64_t, uint32_t>(0, 0) : first;
  }();

  int64_t const firstSec = trip.m_startSec;
  int64_t const lastSec = m_tt.DepartureSec(trip, static_cast<uint32_t>(pattern.size() - 1));
  int64_t const scheduledSec = updateUtc != 0 ? m_tt.DepartureSec(trip, updatePos) : 0;

  std::optional<Date> nearest;
  int64_t nearestGap = 0;
  for (int32_t day = m_today.ToDays() - 1; day <= m_today.ToDays() + 1; ++day)
  {
    Date const date = Date::FromDays(day);
    if (!m_tt.IsActive(trip.m_service, date))
      continue;
    int64_t const start = DayStartUtc(date);
    int64_t gap;
    if (updateUtc != 0)
      gap = std::abs(start + scheduledSec - std::max<int64_t>(updateUtc, 0));
    else
      gap = std::max<int64_t>({start + firstSec - m_nowUtc, m_nowUtc - (start + lastSec), 0});
    // On a tie the earlier day wins: a trip is more often late than early.
    if (!nearest || gap < nearestGap)
    {
      nearest = date;
      nearestGap = gap;
    }
  }
  return nearest == serviceDate;
}

RtTripUpdate const * NetworkRealtime::MatchById(Date serviceDate, Trip const & trip,
                                                std::span<PatternStop const> pattern) const
{
  auto const id = m_tt.TripId(trip);
  bool const isShared = m_ids.IsSharedTripId(id);
  for (auto const & feed : m_feeds)
  {
    for (RtTripUpdate const * update : feed->TripsById(id))
    {
      if (!m_ids.NamesTrip(update->m_tripId, id))
        continue;
      if (update->m_startDate && *update->m_startDate != serviceDate)
        continue;
      if (isShared && update->m_startSec != trip.m_startSec)
        continue;
      if (!update->m_startDate && !IsNearestServiceDay(serviceDate, trip, pattern, *update))
        continue;
      return update;
    }
  }
  return nullptr;
}

std::vector<RealtimeIndex::Call> NetworkRealtime::CallsAt(RealtimeIndex const & feed, StopIdx stop,
                                                          int64_t aimedUtc) const
{
  auto calls = feed.CallsAt(m_tt.StopId(stop), aimedUtc);
  std::erase_if(calls, [&](RealtimeIndex::Call const & call) { return !m_ids.NamesStop(call.m_stop->m_stopId, stop); });
  return calls;
}

RtTripUpdate const * NetworkRealtime::MatchByCalls(Date serviceDate, Trip const & trip,
                                                   std::span<PatternStop const> pattern) const
{
  std::vector<ScheduledStop> schedule;
  for (auto const & feed : m_feeds)
  {
    if (!feed->HasCalls())
      continue;
    if (schedule.empty())
    {
      auto const profile = m_tt.Profile(trip.m_profile);
      int64_t sec = DayStartUtc(serviceDate) + trip.m_startSec;
      for (uint32_t pos = 0; pos < pattern.size(); ++pos)
      {
        int64_t const arrival = sec + profile[pos].m_travelSec;
        sec = arrival + profile[pos].m_dwellSec;
        schedule.push_back({arrival / kMinuteSec, sec / kMinuteSec});
      }
    }

    for (uint32_t pos = 0; pos < pattern.size(); ++pos)
    {
      StopIdx const stop = pattern[pos].m_stop;
      // A feed gives the arrival where the journey ends, and may give nothing else anywhere.
      auto calls = CallsAt(*feed, stop, schedule[pos].m_departureMinute * kMinuteSec);
      if (calls.empty() && schedule[pos].m_arrivalMinute != schedule[pos].m_departureMinute)
        calls = CallsAt(*feed, stop, schedule[pos].m_arrivalMinute * kMinuteSec);
      if (calls.empty())
        continue;
      auto const * journey = PickJourney(m_tt, m_ids, trip, calls);
      if (journey && RunsLike(m_ids, pattern, schedule, *journey))
        return journey;
    }
  }
  return nullptr;
}

std::vector<RtPassage> NetworkRealtime::Passages(Date serviceDate, Trip const & trip,
                                                 std::span<PatternStop const> pattern,
                                                 RtTripUpdate const & update) const
{
  if (update.m_deleted)
    return std::vector<RtPassage>(pattern.size(), RtPassage{true, 0, false, true});
  if (update.m_cancelled)
    return std::vector<RtPassage>(pattern.size(), RtPassage{true, 0, true});

  std::vector<RtStopUpdate const *> stopAt(pattern.size(), nullptr);
  for (auto const & [stop, pos] : AttachStops(m_ids, pattern, update))
    if (pos != kInvalidIdx)
      stopAt[pos] = stop;

  std::vector<RtPassage> passages(pattern.size());
  auto const profile = m_tt.Profile(trip.m_profile);
  int64_t scheduledUtc = DayStartUtc(serviceDate) + trip.m_startSec;
  // What the last stop with an answer said, which holds until the next one.
  RtPassage current;
  if (IsPlausible(update.m_delaySec))
    current = {true, *update.m_delaySec, false, false, *update.m_delaySec};
  for (uint32_t pos = 0; pos < pattern.size(); ++pos)
  {
    int64_t const scheduledArrivalUtc = scheduledUtc + profile[pos].m_travelSec;
    scheduledUtc = scheduledArrivalUtc + profile[pos].m_dwellSec;
    RtStopUpdate const * stop = stopAt[pos];
    if (!stop)
    {
      passages[pos] = current;
    }
    else if (stop->m_skipped)
    {
      passages[pos] = {true, 0, true};
    }
    else if (stop->m_noData)
    {
      current = {};
    }
    else if (auto const delays = DelaysAt(*stop, scheduledArrivalUtc, scheduledUtc))
    {
      auto const [arrivalSec, departureSec] = *delays;
      current = {true, departureSec, false, false, departureSec};
      passages[pos] = {true, departureSec, false, false, arrivalSec};
    }
  }
  return passages;
}
}  // namespace timetable
