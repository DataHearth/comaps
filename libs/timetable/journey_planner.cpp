#include "timetable/journey_planner.hpp"

#include "timetable/departures.hpp"
#include "timetable/journey_check.hpp"
#include "timetable/journey_choice.hpp"

#include "geometry/distance_on_sphere.hpp"

#include "base/assert.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <map>
#include <ranges>
#include <tuple>
#include <utility>

namespace timetable
{
namespace
{
// To the first stop and from the last one. The second limit is for a point without any stop within the first.
uint32_t constexpr kNearWalkSec = 20 * 60;
uint32_t constexpr kFarWalkSec = 40 * 60;
// Longer, the whole way on foot is no answer, even at night when the first journey leaves in the morning.
uint32_t constexpr kMaxWalkOnlySec = 2 * 3600;
// The whole way on foot is always worth showing when it is shorter.
uint32_t constexpr kShortWalkOnlySec = 30 * 60;

size_t constexpr kOfferedCount = 3;
// With three, a user in a dense centre goes forward by a few minutes only.
size_t constexpr kNextCount = 6;
uint32_t constexpr kMaxRepeats = 3;
int64_t constexpr kReachSec = 24 * 3600;
// One after the other, kReachSec in all.
std::array<int64_t, 3> constexpr kWindowsSec = {2 * 3600, 6 * 3600, 16 * 3600};
// A journey that waits longer at a stop is a last resort, unless it beats all the others on time. Otherwise, late in
// the evening, three journeys that wait all night would do, and nobody would see the first departure of the morning.
int64_t constexpr kLongWaitSec = 2 * 3600;
// How long after its last trip a network that has ended still answers to ArriveBy.
int64_t constexpr kEndedNetworkSec = 2 * 3600;

// Without the detours of streets.
uint32_t CrowFliesSec(ms::LatLon const & from, ms::LatLon const & to)
{
  return static_cast<uint32_t>(std::ceil(ms::DistanceOnEarth(from, to) / kWalkMetersPerSec));
}

// To be added to, or where there is nothing to walk.
JourneyWalk NoWalk()
{
  JourneyWalk walk;
  walk.m_estimated = false;
  return walk;
}

void Append(JourneyWalk & walk, JourneyWalk const & next)
{
  walk.m_sec += next.m_sec;
  walk.m_distanceM += next.m_distanceM;
  walk.m_estimated = walk.m_estimated || next.m_estimated;
  walk.m_path.insert(walk.m_path.end(), next.m_path.begin(), next.m_path.end());
  walk.m_vias.insert(walk.m_vias.end(), next.m_vias.begin(), next.m_vias.end());
}

Journey Join(Journey first, Journey const & second)
{
  Append(first.m_walks.back(), second.m_walks.front());
  first.m_walks.insert(first.m_walks.end(), second.m_walks.begin() + 1, second.m_walks.end());
  first.m_rides.insert(first.m_rides.end(), second.m_rides.begin(), second.m_rides.end());
  UpdateEnds(first);
  return first;
}

class JourneyPlanner
{
public:
  // |walk| is only null for CheckStopsNearEnds.
  JourneyPlanner(PlanRequest const & request, std::vector<PlanNetwork> const & networks, StopLinks const & links,
                 WalkRouter * walk, UtcOffsetFn const & offset, base::Cancellable const & cancellable)
    : m_points(request.m_points)
    , m_time(request.m_time)
    , m_inOrder(request.m_inOrder)
    , m_networks(networks)
    , m_links(links)
    , m_walk(walk)
    , m_cancellable(cancellable)
    , m_isExpired(ExpiredFlags(networks, request.m_time.m_utc, offset))
    , m_sources(Sources(networks))
    , m_search(m_sources, links, offset, cancellable)
  {
    int64_t const earliestUtc = IsArriveBy() ? m_time.m_utc - kEndedNetworkSec : m_time.m_utc;
    for (uint32_t i = 0; i < networks.size(); ++i)
      m_isUsable.push_back(!m_isExpired[i] || m_search.RunsAfter(i, earliestUtc));
    for (size_t leg = 0; leg < LegCount(); ++leg)
    {
      m_access.push_back({m_points[leg], WalkRouter::Direction::FromPoint});
      m_egress.push_back({m_points[leg + 1], WalkRouter::Direction::ToPoint});
      m_crowFliesSec += CrowFliesSec(m_points[leg], m_points[leg + 1]);
    }
  }

  PlanResult CheckStopsNearEnds() const
  {
    PlanResult result;
    result.m_expired = ExpiredNearPoints();
    result.m_hasStopsNearEnds = HasStopsNear(m_points.front()) && HasStopsNear(m_points.back());
    return result;
  }

  // Without meaning when cancelled.
  PlanResult Plan()
  {
    auto result = CheckStopsNearEnds();
    if (!result.m_hasStopsNearEnds)
      return result;

    for (uint32_t repeat = 0;; ++repeat)
    {
      if (!FindStops())
      {
        // What holds without a stop near one of the ends starts or ends with a walk to an intermediate point.
        if (result.m_journeys.empty())
          result.m_walkOnly.reset();
        else
          result.m_status = PlanResult::Status::Ok;
        return result;
      }
      std::optional<WalkRouter::Path> walkOnly;
      if (m_crowFliesSec < kShortWalkOnlySec)
        walkOnly = RouteAllTheWay();
      auto candidates = FindCandidates(walkOnly);
      auto offered = OfferTheBest(candidates, walkOnly);
      if (!walkOnly && m_crowFliesSec <= kMaxWalkOnlySec && WalkBeatsAll(m_crowFliesSec, offered))
      {
        walkOnly = RouteAllTheWay();
        offered = OfferTheBest(candidates, walkOnly);
      }

      m_mustRepeat = m_hasNewTimes = false;
      std::vector<Journey> verified;
      for (Journey & journey : offered)
        if (Verify(journey))
          verified.push_back(std::move(journey));
      size_t const verifiedCount = verified.size();
      result.m_journeys = Offer(std::move(verified), walkOnly);
      result.m_walkOnly = walkOnly;
      if (walkOnly && walkOnly->m_sec >= kShortWalkOnlySec && !WalkBeatsAll(walkOnly->m_sec, result.m_journeys))
        result.m_walkOnly.reset();
      if (m_cancellable.IsCancelled())
        return result;
      // With its real walks, a journey may turn out to be worse than another one.
      bool const canReplace = m_hasNewTimes && result.m_journeys.size() < verifiedCount;
      if (repeat < kMaxRepeats && (m_mustRepeat || canReplace))
        continue;

      result.m_leftOutUtc = LeftOutUtc(candidates.m_journeys, result.m_journeys, walkOnly);
      result.m_status =
          result.m_journeys.empty() && !result.m_walkOnly ? PlanResult::Status::NoJourney : PlanResult::Status::Ok;
      return result;
    }
  }

private:
  using RouteStatus = WalkRouter::RouteAnswer::Status;

  // Stops to walk to from a point, or from which to walk to it.
  struct NearStops
  {
    ms::LatLon m_point;
    WalkRouter::Direction m_direction;
    uint32_t m_maxSec = 0;
    std::vector<StopWalk> m_walks = {};
  };

  struct KnownRoute
  {
    WalkRouter::RouteAnswer m_answer;
    // The limit that it was asked with.
    uint32_t m_maxSec = 0;
  };

  struct Candidates
  {
    std::vector<Journey> m_journeys;
    // Those that leave before the first time, or for ArriveBy from it on, are all known, and so are those that arrive
    // by the second one, or for ArriveBy from it on.
    int64_t m_searchedUtc, m_completeUtc;
  };

  static std::vector<bool> ExpiredFlags(std::vector<PlanNetwork> const & networks, int64_t utc,
                                        UtcOffsetFn const & offset)
  {
    std::vector<bool> flags;
    for (PlanNetwork const & network : networks)
    {
      Timetable const & tt = *network.m_source.m_timetable;
      flags.push_back(tt.ValidTo() < ToLocal(utc, tt.Timezone(), offset).m_date);
    }
    return flags;
  }

  static std::vector<JourneySource> Sources(std::vector<PlanNetwork> const & networks)
  {
    std::vector<JourneySource> sources;
    for (PlanNetwork const & network : networks)
      sources.push_back(network.m_source);
    return sources;
  }

  size_t LegCount() const { return m_points.size() - 1; }
  bool IsArriveBy() const { return m_time.m_kind == JourneyTime::Kind::ArriveBy; }

  // Those that nobody can walk to in less than |maxSec| are left out.
  std::vector<StopIdx> StopsNear(PlanNetwork const & network, ms::LatLon const & point, uint32_t maxSec) const
  {
    Timetable const & tt = *network.m_source.m_timetable;
    auto stops = network.m_locator->FindNear(point, maxSec * kWalkMetersPerSec);
    std::erase_if(stops, [&](StopIdx stop)
    { return tt.VisitsOf(stop).empty() || CrowFliesSec(point, tt.StopPos(stop)) > maxSec; });
    return stops;
  }

  bool HasStopsNear(ms::LatLon const & point) const
  {
    for (size_t i = 0; i < m_networks.size(); ++i)
      if (m_isUsable[i] && !StopsNear(m_networks[i], point, kFarWalkSec).empty())
        return true;
    return false;
  }

  std::vector<ExpiredNetwork> ExpiredNearPoints() const
  {
    std::vector<ExpiredNetwork> expired;
    for (size_t i = 0; i < m_networks.size(); ++i)
    {
      PlanNetwork const & network = m_networks[i];
      if (m_isExpired[i] && std::ranges::any_of(m_points, [&](ms::LatLon const & point)
      { return !StopsNear(network, point, kFarWalkSec).empty(); }))
      {
        expired.push_back({network.m_source.m_networkId, network.m_name, network.m_source.m_timetable->ValidTo()});
      }
    }
    return expired;
  }

  // False when the start or the destination has none.
  bool FindStops()
  {
    FindStops(m_access.front());
    if (m_access.front().m_walks.empty())
      return false;
    FindStops(m_egress.back());
    if (m_egress.back().m_walks.empty())
      return false;
    for (size_t leg = 1; leg < LegCount(); ++leg)
    {
      FindStops(m_egress[leg - 1]);
      FindStops(m_access[leg]);
    }
    if (m_legsOnFoot.empty())
      FindLegsOnFoot();
    return true;
  }

  // The last trips of a network that has expired do not hide a stop further away of one that goes on. For their own
  // stops the first limit is enough.
  bool HasLastingStop(NearStops const & near) const
  {
    return std::ranges::any_of(near.m_walks, [this](StopWalk const & w) { return !m_isExpired[w.m_stop.m_network]; });
  }

  void FindStops(NearStops & near)
  {
    while (!HasLastingStop(near) && near.m_maxSec < kFarWalkSec && !m_cancellable.IsCancelled())
    {
      bool const hasExpired = !near.m_walks.empty();
      near.m_maxSec = near.m_maxSec == 0 ? kNearWalkSec : kFarWalkSec;
      std::vector<StopRef> stops;
      std::vector<ms::LatLon> positions;
      for (uint32_t i = 0; i < m_networks.size(); ++i)
      {
        if (!m_isUsable[i] || (m_isExpired[i] && hasExpired))
          continue;
        for (StopIdx const stop : StopsNear(m_networks[i], near.m_point, near.m_maxSec))
        {
          auto const & pos = PositionOf({i, stop});
          if (IsRuledOut(near, pos))
            continue;
          stops.push_back({i, stop});
          positions.push_back(pos);
        }
      }
      if (stops.empty())
        continue;
      auto const times = m_walk->WalkTimes(near.m_point, positions, near.m_maxSec, near.m_direction, m_cancellable);
      for (size_t i = 0; i < stops.size(); ++i)
        if (times[i])
          near.m_walks.push_back({stops[i], *times[i]});
    }
  }

  // Between two intermediate points, or one and an end, walking may be the only way, or the best one.
  void FindLegsOnFoot()
  {
    m_legsOnFoot.resize(LegCount());
    if (LegCount() == 1)
      return;
    for (size_t leg = 0; leg < LegCount(); ++leg)
    {
      ms::LatLon const & from = m_points[leg];
      ms::LatLon const & to = m_points[leg + 1];
      if (CrowFliesSec(from, to) > kFarWalkSec)
        continue;
      auto walk = RealWalk(from, to, EstimateWalkSec(ms::DistanceOnEarth(from, to)));
      if (walk && walk->m_sec <= kFarWalkSec)
        m_legsOnFoot[leg] = std::move(walk);
    }
  }

  // Looks further and further from the time of the request, until there are enough journeys.
  Candidates FindCandidates(std::optional<WalkRouter::Path> const & walkOnly)
  {
    Candidates candidates{{}, m_time.m_utc, m_time.m_utc};
    int64_t reachSec = 0;
    for (int64_t const windowSec : kWindowsSec)
    {
      int64_t const fromUtc = IsArriveBy() ? m_time.m_utc - reachSec - windowSec : m_time.m_utc + reachSec;
      std::ranges::move(FindInWindow(fromUtc, fromUtc + windowSec), std::back_inserter(candidates.m_journeys));
      candidates.m_searchedUtc = IsArriveBy() ? fromUtc : fromUtc + windowSec;
      reachSec += windowSec;

      // For ArriveBy, a journey with intermediate points may leave before the window: until the search gets there, one
      // that leaves later may be missing.
      auto const chooseGood = [&]
      {
        auto good = WorthTaking(candidates.m_journeys, walkOnly);
        std::erase_if(good, [&](Journey const & journey)
        { return HasLongWait(journey) || (IsArriveBy() && journey.m_departureUtc < fromUtc); });
        return Choose(std::move(good));
      };
      auto good = chooseGood();
      while (good.size() >= kOfferedCount && AddBetterLater(candidates, good))
        good = chooseGood();
      if (m_cancellable.IsCancelled())
        return {};
      if (good.size() >= kOfferedCount)
        break;
    }
    return candidates;
  }

  // A journey that leaves after the last window may still arrive before one of |chosen|. Looks for those, and returns
  // false when there was no need to.
  bool AddBetterLater(Candidates & candidates, std::vector<Journey> const & chosen)
  {
    if (IsArriveBy() || chosen.empty())
      return false;
    int64_t const lastUtc = std::ranges::max_element(chosen, {}, &Journey::m_arrivalUtc)->m_arrivalUtc;
    if (lastUtc <= std::max(candidates.m_searchedUtc, candidates.m_completeUtc))
      return false;
    std::ranges::move(FindInWindow(candidates.m_searchedUtc, std::min(lastUtc, m_time.m_utc + kReachSec), lastUtc),
                      std::back_inserter(candidates.m_journeys));
    candidates.m_completeUtc = lastUtc;
    return true;
  }

  // The same for ArriveBy: a journey that leaves before the last window may still arrive after one of |chosen|. It is
  // then longer than the one that arrives first, and worth offering only up to the cost of that one.
  bool AddLongerEarlier(Candidates & candidates, std::vector<Journey> const & chosen)
  {
    if (!IsArriveBy() || chosen.empty())
      return false;
    Journey const & first = *std::ranges::min_element(chosen, {}, &Journey::m_arrivalUtc);
    if (first.m_arrivalUtc >= candidates.m_completeUtc)
      return false;
    int64_t const fromUtc = std::max(first.m_arrivalUtc - CostOf(first), m_time.m_utc - kReachSec);
    if (fromUtc < candidates.m_searchedUtc)
      std::ranges::move(FindInWindow(fromUtc, candidates.m_searchedUtc), std::back_inserter(candidates.m_journeys));
    candidates.m_completeUtc = first.m_arrivalUtc;
    return fromUtc < candidates.m_searchedUtc;
  }

  std::vector<Journey> OfferTheBest(Candidates & candidates, std::optional<WalkRouter::Path> const & walkOnly)
  {
    auto offered = Offer(candidates.m_journeys, walkOnly);
    while (AddBetterLater(candidates, offered) || AddLongerEarlier(candidates, offered))
      offered = Offer(candidates.m_journeys, walkOnly);
    return offered;
  }

  // The journeys whose first leg by transit, or the last one for ArriveBy, leaves in the window. The legs are added
  // one by one from there. A journey under construction may have no ride yet, but a single walk. |arriveByUtc| is only
  // for DepartAt, and those that arrive later may be missing.
  std::vector<Journey> FindInWindow(int64_t fromUtc, int64_t toUtc, std::optional<int64_t> arriveByUtc = {})
  {
    std::vector<Journey> journeys(1);
    journeys.front().m_walks.push_back(NoWalk());
    for (size_t i = 0; i < LegCount(); ++i)
    {
      size_t const leg = IsArriveBy() ? LegCount() - 1 - i : i;
      if (i > 0)
      {
        for (Journey & journey : journeys)
        {
          auto & vias = IsArriveBy() ? journey.m_walks.front().m_vias : journey.m_walks.back().m_vias;
          vias.insert(IsArriveBy() ? vias.begin() : vias.end(), IsArriveBy() ? leg : leg - 1);
        }
      }
      journeys = AddLeg(std::move(journeys), leg, fromUtc, toUtc, arriveByUtc);
      if (m_cancellable.IsCancelled())
        return {};
    }
    std::erase_if(journeys, [](Journey const & journey) { return journey.m_rides.empty(); });
    return journeys;
  }

  std::vector<Journey> AddLeg(std::vector<Journey> journeys, size_t leg, int64_t fromUtc, int64_t toUtc,
                              std::optional<int64_t> arriveByUtc)
  {
    std::vector<Journey> longer;
    auto const withRides = std::ranges::partition(journeys, [](Journey const & j) { return j.m_rides.empty(); });
    for (Journey const & walk : std::ranges::subrange(journeys.begin(), withRides.begin()))
    {
      uint32_t const walkSec = walk.m_walks.front().m_sec;
      auto const found = IsArriveBy() ? Search(leg, fromUtc, toUtc, m_time.m_utc - walkSec)
                                      : Search(leg, fromUtc + walkSec, toUtc + walkSec, arriveByUtc);
      for (Journey const & journey : found)
        longer.push_back(Connect(walk, journey));
    }
    if (!withRides.empty())
      AddRides(withRides, leg, arriveByUtc, longer);
    if (m_legsOnFoot[leg])
    {
      Journey onFoot;
      onFoot.m_walks.push_back(*m_legsOnFoot[leg]);
      for (Journey const & journey : journeys)
        longer.push_back(Connect(journey, onFoot));
    }
    if (LegCount() == 1)
      return longer;

    std::vector<Journey> kept;
    auto const longerWithRides = std::ranges::partition(longer, [](Journey const & j) { return j.m_rides.empty(); });
    std::move(longerWithRides.begin(), longerWithRides.end(), std::back_inserter(kept));
    kept = LeaveOutDominated(std::move(kept));
    std::move(longer.begin(), longerWithRides.begin(), std::back_inserter(kept));
    return kept;
  }

  // Adds to |longer| each of |journeys| with the best rides to go on, or to come from for ArriveBy.
  void AddRides(std::ranges::subrange<std::vector<Journey>::iterator> journeys, size_t leg,
                std::optional<int64_t> arriveByUtc, std::vector<Journey> & longer)
  {
    auto const joinUtc = [this](Journey const & j) { return IsArriveBy() ? j.m_departureUtc : j.m_arrivalUtc; };
    auto const [first, last] = std::ranges::minmax_element(journeys, {}, joinUtc);
    int64_t const firstUtc = joinUtc(*first), lastUtc = joinUtc(*last);

    std::vector<Journey> found;
    int64_t reachSec = 0;
    for (int64_t const windowSec : kWindowsSec)
    {
      std::ranges::move(
          IsArriveBy()
              ? Search(leg, firstUtc - reachSec - windowSec, reachSec == 0 ? lastUtc : firstUtc - reachSec, lastUtc)
              : Search(leg, reachSec == 0 ? firstUtc : lastUtc + reachSec, lastUtc + reachSec + windowSec, arriveByUtc),
          std::back_inserter(found));
      reachSec += windowSec;
      bool const isEnoughForAll = std::ranges::any_of(found, [&](Journey const & j)
      { return IsArriveBy() ? j.m_arrivalUtc <= firstUtc : j.m_departureUtc >= lastUtc; });
      if (isEnoughForAll || m_cancellable.IsCancelled())
        break;
    }

    if (!IsArriveBy())
    {
      // What leaves after the last window may still arrive before the rides that would be used.
      int64_t lastArrivalUtc = 0;
      SortBestFirst(found);
      for (Journey const & journey : journeys)
        for (Journey const * next : BestToGoOn(journey, found))
          lastArrivalUtc = std::max(lastArrivalUtc, next->m_arrivalUtc);
      std::ranges::move(Search(leg, lastUtc + reachSec, lastArrivalUtc, lastArrivalUtc), std::back_inserter(found));
    }

    SortBestFirst(found);
    for (Journey const & journey : journeys)
      for (Journey const * next : BestToGoOn(journey, found))
        longer.push_back(Connect(journey, *next));
  }

  // The lowest is the best.
  int64_t TimeKey(Journey const & journey) const
  {
    return IsArriveBy() ? -journey.m_departureUtc : journey.m_arrivalUtc;
  }

  // So that a journey can only be worse than one before it.
  void SortBestFirst(std::vector<Journey> & journeys) const
  {
    std::ranges::sort(journeys, {},
                      [this](Journey const & j) { return std::tuple(TimeKey(j), j.m_rides.size(), j.WalkMinutes()); });
  }

  // Those of |found|, the best first, that can follow |journey|, or precede it for ArriveBy.
  std::vector<Journey const *> BestToGoOn(Journey const & journey, std::vector<Journey> const & found) const
  {
    std::vector<Journey const *> best;
    for (Journey const & next : found)
    {
      bool const isInTime =
          IsArriveBy() ? next.m_arrivalUtc <= journey.m_departureUtc : next.m_departureUtc >= journey.m_arrivalUtc;
      if (isInTime && std::ranges::none_of(best, [&next](Journey const * other)
      { return other->m_rides.size() <= next.m_rides.size() && other->WalkMinutes() <= next.WalkMinutes(); }))
      {
        best.push_back(&next);
      }
    }
    return best;
  }

  std::vector<Journey> Search(size_t leg, int64_t fromUtc, int64_t toUtc, std::optional<int64_t> arriveByUtc = {})
  {
    if (m_access[leg].m_walks.empty() || m_egress[leg].m_walks.empty())
      return {};
    return m_search.Run(m_access[leg].m_walks, m_egress[leg].m_walks, fromUtc, toUtc, arriveByUtc, m_overrides);
  }

  Journey Connect(Journey const & journey, Journey const & leg) const
  {
    return IsArriveBy() ? Join(leg, journey) : Join(journey, leg);
  }

  std::vector<Journey> Choose(std::vector<Journey> journeys) const
  {
    auto const isLastResort = [this](Journey const & journey) { return HasLongWait(journey); };
    return m_inOrder ? ChooseNextJourneys(std::move(journeys), m_time.m_kind, kOfferedCount, kNextCount, isLastResort)
                     : ChooseJourneys(std::move(journeys), m_time.m_kind, m_sources, kOfferedCount, isLastResort);
  }

  // Those that nothing beats, not even the whole way on foot.
  std::vector<Journey> WorthTaking(std::vector<Journey> journeys,
                                   std::optional<WalkRouter::Path> const & walkOnly) const
  {
    if (walkOnly)
      std::erase_if(journeys, [&](Journey const & journey) { return IsWorseThanWalking(journey, walkOnly->m_sec); });
    size_t const count = journeys.size();
    return ChooseJourneys(std::move(journeys), m_time.m_kind, m_sources, count);
  }

  std::vector<Journey> Offer(std::vector<Journey> journeys, std::optional<WalkRouter::Path> const & walkOnly) const
  {
    return Choose(WorthTaking(std::move(journeys), walkOnly));
  }

  // See PlanResult::m_leftOutUtc.
  std::optional<int64_t> LeftOutUtc(std::vector<Journey> const & candidates, std::vector<Journey> const & offered,
                                    std::optional<WalkRouter::Path> const & walkOnly) const
  {
    if (offered.empty())
      return {};
    // The lowest is the first that the user goes through.
    auto const orderOf = [this](Journey const & j) { return IsArriveBy() ? -j.m_arrivalUtc : j.m_departureUtc; };
    auto const [first, last] = std::ranges::minmax(offered | std::views::transform(orderOf));

    std::optional<int64_t> next;
    for (Journey const & journey : WorthTaking(candidates, walkOnly))
    {
      auto const order = orderOf(journey);
      // Strictly after the first one, so that the next journeys are never the same again.
      if (order <= first || order > last || (next && order >= *next) || HasLongWait(journey))
        continue;
      if (std::ranges::none_of(offered, [&](Journey const & other) { return TakeSameTrips(journey, other); }))
        next = order;
    }
    return next && IsArriveBy() ? -*next : next;
  }

  // Whether leaving at the time of the request and walking gets there before all of |journeys|, or for ArriveBy lets
  // one leave after them.
  bool WalkBeatsAll(uint32_t walkSec, std::vector<Journey> const & journeys) const
  {
    return std::ranges::all_of(journeys, [&](Journey const & journey)
    {
      return IsArriveBy() ? m_time.m_utc - walkSec > journey.m_departureUtc
                          : m_time.m_utc + walkSec < journey.m_arrivalUtc;
    });
  }

  // With as much to walk it takes longer too, as the rides come on top.
  static bool IsWorseThanWalking(Journey const & journey, uint32_t walkSec)
  {
    return journey.WalkMinutes() >= (walkSec + 59) / 60;
  }

  std::optional<WalkRouter::Path> RouteAllTheWay()
  {
    WalkRouter::Path whole{};
    for (size_t leg = 0; leg < LegCount(); ++leg)
    {
      auto const & route = Route(m_points[leg], m_points[leg + 1], kMaxWalkOnlySec - whole.m_sec);
      if (route.m_status != RouteStatus::Found || whole.m_sec + route.m_path.m_sec > kMaxWalkOnlySec)
        return {};
      auto const & path = route.m_path;
      whole.m_sec += path.m_sec;
      whole.m_distanceM += path.m_distanceM;
      whole.m_points.insert(whole.m_points.end(), path.m_points.begin(), path.m_points.end());
    }
    return whole;
  }

  ms::LatLon const & PositionOf(StopRef stop) const
  {
    return m_networks[stop.m_network].m_source.m_timetable->StopPos(stop.m_stop);
  }

  bool HasLongWait(Journey const & journey) const
  {
    for (size_t i = 1; i < journey.m_rides.size(); ++i)
      if (SpareSec(journey, i, m_sources, m_links).value_or(0) > kLongWaitSec)
        return true;
    return false;
  }

  bool IsPossible(Journey const & journey) const
  {
    for (size_t i = 1; i < journey.m_rides.size(); ++i)
      if (SpareSec(journey, i, m_sources, m_links).value_or(-1) < 0)
        return false;
    return IsArriveBy() ? journey.m_arrivalUtc <= m_time.m_utc : journey.m_departureUtc >= m_time.m_utc;
  }

  // Replaces the walks of |journey| with the real ones, which the next searches will use too. False when it does not
  // hold with them.
  bool Verify(Journey & journey)
  {
    bool isWithinLimits = true;
    for (size_t i = 0; i < journey.m_walks.size(); ++i)
      journey.m_walks[i] = VerifiedWalk(journey, i, isWithinLimits);
    UpdateEnds(journey);
    bool const holds = isWithinLimits && IsPossible(journey);
    m_mustRepeat = m_mustRepeat || !holds;
    return holds;
  }

  JourneyWalk VerifiedWalk(Journey const & journey, size_t i, bool & isWithinLimits)
  {
    auto const & vias = journey.m_walks[i].m_vias;
    bool const isFirst = i == 0, isLast = i == journey.m_rides.size();
    if (!isFirst && !isLast && vias.empty())
      return VerifiedTransfer(AlightStop(journey.m_rides[i - 1], m_sources), BoardStop(journey.m_rides[i], m_sources),
                              isWithinLimits);

    // In m_points. Intermediate point 0 is the second one.
    size_t const lastPoint = m_points.size() - 1;
    size_t const from = isFirst ? 0 : (vias.empty() ? lastPoint : vias.front() + 1);
    size_t const to = isLast ? lastPoint : (vias.empty() ? 0 : vias.back() + 1);
    auto walk = NoWalk();
    if (!isFirst)
      Append(walk, VerifiedEnd(m_egress[from - 1], AlightStop(journey.m_rides[i - 1], m_sources), isWithinLimits));
    for (size_t leg = from; leg < to; ++leg)
      Append(walk, *m_legsOnFoot[leg]);
    if (!isLast)
      Append(walk, VerifiedEnd(m_access[to], BoardStop(journey.m_rides[i], m_sources), isWithinLimits));
    walk.m_vias = vias;
    return walk;
  }

  JourneyWalk VerifiedTransfer(StopRef from, StopRef to, bool & isWithinLimits)
  {
    if (from == to)
      return NoWalk();
    // The search has found the transfer among the links.
    StopLink const & link = *m_links.Between(from, to);
    auto walk = RealWalk(PositionOf(from), PositionOf(to), link.m_walkSec);
    if (link.m_isPublished)
    {
      // The operator knows corridors that are not on the map.
      if (!walk)
        walk = StraightWalk(PositionOf(from), PositionOf(to), link.m_connectionSec);
      walk->m_sec = std::min(walk->m_sec, link.m_connectionSec);
    }
    bool const isShort = walk && (link.m_isPublished || walk->m_sec <= kMaxLinkWalkSec);
    isWithinLimits = isWithinLimits && isShort;
    if ((!walk || walk->m_sec != link.m_walkSec) &&
        m_overrides.try_emplace({from, to}, isShort ? std::optional(walk->m_sec) : std::nullopt).second)
    {
      m_hasNewTimes = true;
      // Even if the journey still holds, it may not beat all that it did.
      m_mustRepeat = m_mustRepeat || !isShort || walk->m_sec > link.m_walkSec;
    }
    return walk.value_or(NoWalk());
  }

  JourneyWalk VerifiedEnd(NearStops & near, StopRef stop, bool & isWithinLimits)
  {
    // Missing when another journey has just shown that it is too far: then its route is known.
    auto const known = std::ranges::find(near.m_walks, stop, &StopWalk::m_stop);
    uint32_t const knownSec = known == near.m_walks.end() ? 0 : known->m_walkSec;
    bool const isFromPoint = near.m_direction == WalkRouter::Direction::FromPoint;
    auto walk = isFromPoint ? RealWalk(near.m_point, PositionOf(stop), knownSec)
                            : RealWalk(PositionOf(stop), near.m_point, knownSec);
    bool const isNear = walk && walk->m_sec <= near.m_maxSec;
    isWithinLimits = isWithinLimits && isNear;
    if (!walk || walk->m_sec != knownSec)
    {
      m_hasNewTimes = true;
      // Even if the journey still holds, one from another stop may be better now.
      m_mustRepeat = m_mustRepeat || !isNear || walk->m_sec > knownSec;
      std::erase_if(near.m_walks, [stop](StopWalk const & w) { return w.m_stop == stop; });
      if (isNear)
        near.m_walks.push_back({stop, walk->m_sec});
    }
    return walk.value_or(NoWalk());
  }

  // Whether the route between the point and |pos| was looked for in vain. WalkTimes may still find one.
  bool IsRuledOut(NearStops const & near, ms::LatLon const & pos) const
  {
    bool const isFromPoint = near.m_direction == WalkRouter::Direction::FromPoint;
    auto const it = m_routes.find(isFromPoint ? std::pair(near.m_point, pos) : std::pair(pos, near.m_point));
    return it != m_routes.end() && it->second.m_answer.m_status == RouteStatus::NoWay &&
           it->second.m_maxSec >= kFarWalkSec;
  }

  static JourneyWalk StraightWalk(ms::LatLon const & from, ms::LatLon const & to, uint32_t sec)
  {
    return {sec, ms::DistanceOnEarth(from, to), true /* m_estimated */, {from, to}, {}};
  }

  // Takes |estimatedSec| outside the maps. nullopt when there is no way.
  std::optional<JourneyWalk> RealWalk(ms::LatLon const & from, ms::LatLon const & to, uint32_t estimatedSec)
  {
    auto const & [status, path] = Route(from, to, kFarWalkSec);
    switch (status)
    {
    case RouteStatus::Found:
      return JourneyWalk{path.m_sec, path.m_distanceM, false /* m_estimated */, path.m_points, {}};
    case RouteStatus::NoMap: return StraightWalk(from, to, estimatedSec);
    case RouteStatus::NoWay: return {};
    }
    UNREACHABLE();
  }

  // Routes are what takes the most time: one is only asked again when it may take longer than before. The answer may
  // be longer than |maxSec|, when it was allowed to be before.
  WalkRouter::RouteAnswer const & Route(ms::LatLon const & from, ms::LatLon const & to, uint32_t maxSec)
  {
    auto const [it, isNew] = m_routes.try_emplace({from, to});
    auto & [answer, knownSec] = it->second;
    if (from == to)
    {
      answer = {RouteStatus::Found, {0 /* m_sec */, 0.0 /* m_distanceM */, {from}}};
    }
    else if ((isNew || (answer.m_status == RouteStatus::NoWay && knownSec < maxSec)) && !m_cancellable.IsCancelled())
    {
      answer = m_walk->Route(from, to, maxSec, m_cancellable);
      knownSec = maxSec;
    }
    return answer;
  }

  std::vector<ms::LatLon> const & m_points;
  JourneyTime const m_time;
  bool const m_inOrder;
  std::vector<PlanNetwork> const & m_networks;
  StopLinks const & m_links;
  WalkRouter * const m_walk;
  base::Cancellable const & m_cancellable;

  // By network: over on the day of the request, and still with trips to use.
  std::vector<bool> const m_isExpired;
  std::vector<bool> m_isUsable;
  std::vector<JourneySource> const m_sources;
  JourneySearch m_search;

  // All the way through the points.
  uint32_t m_crowFliesSec = 0;
  // By leg: from its first point, and to its last one.
  std::vector<NearStops> m_access, m_egress;
  // By leg, nullopt when it is too long.
  std::vector<std::optional<JourneyWalk>> m_legsOnFoot;
  WalkOverrides m_overrides;
  std::map<std::pair<ms::LatLon, ms::LatLon>, KnownRoute> m_routes;

  // Set by Verify.
  bool m_mustRepeat = false;
  // Some walks do not take the time that the search used.
  bool m_hasNewTimes = false;
};
}  // namespace

std::string DebugPrint(PlanResult::Status status)
{
  switch (status)
  {
  case PlanResult::Status::Ok: return "Ok";
  case PlanResult::Status::NoTimetable: return "NoTimetable";
  case PlanResult::Status::NoJourney: return "NoJourney";
  case PlanResult::Status::Cancelled: return "Cancelled";
  }
  UNREACHABLE();
}

PlanResult CheckStopsNearEnds(PlanRequest const & request, std::vector<PlanNetwork> const & networks,
                              StopLinks const & links, UtcOffsetFn const & offset)
{
  ASSERT_GREATER_OR_EQUAL(request.m_points.size(), 2, ());
  base::Cancellable const cancellable;
  return JourneyPlanner(request, networks, links, nullptr /* walk */, offset, cancellable).CheckStopsNearEnds();
}

PlanResult PlanJourneys(PlanRequest const & request, std::vector<PlanNetwork> const & networks, StopLinks const & links,
                        WalkRouter & walk, UtcOffsetFn const & offset, base::Cancellable const & cancellable)
{
  ASSERT_GREATER_OR_EQUAL(request.m_points.size(), 2, ());
  auto result = JourneyPlanner(request, networks, links, &walk, offset, cancellable).Plan();
  if (!cancellable.IsCancelled())
    return result;
  PlanResult cancelled;
  cancelled.m_status = PlanResult::Status::Cancelled;
  return cancelled;
}
}  // namespace timetable
