#pragma once

#include "timetable/date.hpp"
#include "timetable/departures.hpp"
#include "timetable/journey.hpp"
#include "timetable/journey_search.hpp"
#include "timetable/local_time.hpp"
#include "timetable/stop_links.hpp"
#include "timetable/timetable.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace timetable
{
namespace tests_support
{
// What journeys are compared on.
struct JourneyCriteria
{
  int64_t m_departureUtc, m_arrivalUtc;
  size_t m_rides;
  uint32_t m_walkMinutes;
  auto operator<=>(JourneyCriteria const &) const = default;
};

inline std::string DebugPrint(JourneyCriteria const & c)
{
  std::ostringstream out;
  out << "[departure " << c.m_departureUtc << ", arrival " << c.m_arrivalUtc << ", rides " << c.m_rides << ", walk "
      << c.m_walkMinutes << " min]";
  return out.str();
}

inline JourneyCriteria CriteriaOf(Journey const & journey)
{
  return {journey.m_departureUtc, journey.m_arrivalUtc, journey.m_rides.size(), journey.WalkMinutes()};
}

// Sorted.
inline std::vector<JourneyCriteria> CriteriaOf(std::vector<Journey> const & journeys)
{
  std::vector<JourneyCriteria> criteria;
  for (auto const & journey : journeys)
    criteria.push_back(CriteriaOf(journey));
  std::ranges::sort(criteria);
  return criteria;
}

// The slow reference for JourneySearch, to be read next to the rules of JourneySearch::Run: for each departure it
// reads every trip in every round. It shares nothing with the search but StopLinks and ServiceTimeToUtc, so that a
// mistake in one does not hide in the other.
class NaiveJourneySearch
{
public:
  NaiveJourneySearch(std::vector<JourneySource> const & sources, StopLinks const & links, UtcOffsetFn const & offset,
                     int64_t fromUtc, int64_t toUtc, WalkOverrides const & overrides)
    : m_links(links)
    , m_fromUtc(fromUtc)
    , m_toUtc(toUtc)
    , m_overrides(overrides)
  {
    for (uint32_t network = 0; network < sources.size(); ++network)
    {
      m_firstStop.push_back(static_cast<uint32_t>(m_stops.size()));
      Timetable const & tt = *sources[network].m_timetable;
      for (StopIdx stop = 0; stop < tt.StopCount(); ++stop)
        m_stops.push_back({network, stop});

      auto const localDay = static_cast<int32_t>((fromUtc + offset(tt.Timezone(), fromUtc)) / (24 * 3600));
      for (int32_t day = localDay - 1;; ++day)
      {
        Date const date = Date::FromDays(day);
        int64_t const startUtc = ServiceTimeToUtc(date, 0, tt.Timezone(), offset);
        if (startUtc > toUtc + 12 * 3600)
          break;
        AddTrips(sources[network], network, date, startUtc);
      }
    }
  }

  std::vector<Journey> Run(std::vector<StopWalk> const & access, std::vector<StopWalk> const & egress,
                           int64_t arriveByUtc) const
  {
    std::vector<Journey> journeys;
    for (int64_t const departureUtc : DepartureTimes(access))
      SearchFrom(departureUtc, access, egress, arriveByUtc, journeys);
    KeepBest(journeys, [](Journey const & journey) { return CriteriaOf(journey); });
    std::ranges::reverse(journeys);
    return journeys;
  }

private:
  struct Call
  {
    // In m_stops.
    uint32_t m_stop;
    int64_t m_arrivalUtc, m_departureUtc;
    bool m_canBoard, m_canAlight;
  };

  struct TripRun
  {
    uint32_t m_network;
    Date m_date;
    PatternIdx m_pattern;
    uint32_t m_tripInPattern;
    std::vector<Call> m_calls;
  };

  struct Ride
  {
    TripRun const * m_run;
    uint32_t m_boardPos, m_alightPos;
    // All the walks before this ride.
    uint32_t m_walkSec;
    // In the rides of the current departure; kInvalidIdx for the first one.
    uint32_t m_previous;
  };

  // Being at a stop, just off |m_ride| or able to board.
  struct Label
  {
    int64_t m_utc;
    uint32_t m_walkSec;
    uint32_t m_ride;
  };
  // By stop, none as good as another one of the same stop.
  using Labels = std::vector<std::vector<Label>>;

  struct Candidate
  {
    JourneyCriteria m_criteria;
    uint32_t m_ride;
    uint32_t m_egressSec;
  };

  static bool IsAsGood(JourneyCriteria const & a, JourneyCriteria const & b)
  {
    return a.m_departureUtc >= b.m_departureUtc && a.m_arrivalUtc <= b.m_arrivalUtc && a.m_rides <= b.m_rides &&
           a.m_walkMinutes <= b.m_walkMinutes;
  }

  // Leaves the last departure first. Whatever is as good as an item comes before it once sorted.
  template <typename T, typename CriteriaFn>
  static void KeepBest(std::vector<T> & items, CriteriaFn && criteriaOf)
  {
    std::ranges::stable_sort(items, {}, [&](T const & item)
    {
      JourneyCriteria const c = criteriaOf(item);
      return std::tuple(-c.m_departureUtc, c.m_arrivalUtc, c.m_rides, c.m_walkMinutes);
    });
    std::vector<T> best;
    for (T & item : items)
      if (std::ranges::none_of(best, [&](T const & b) { return IsAsGood(criteriaOf(b), criteriaOf(item)); }))
        best.push_back(std::move(item));
    items = std::move(best);
  }

  static bool Insert(std::vector<Label> & labels, Label const & label)
  {
    for (Label const & other : labels)
      if (other.m_utc <= label.m_utc && other.m_walkSec <= label.m_walkSec)
        return false;
    std::erase_if(
        labels, [&](Label const & other) { return label.m_utc <= other.m_utc && label.m_walkSec <= other.m_walkSec; });
    labels.push_back(label);
    return true;
  }

  uint32_t IndexOf(StopRef stop) const { return m_firstStop[stop.m_network] + stop.m_stop; }

  void AddTrips(JourneySource const & source, uint32_t network, Date date, int64_t startUtc)
  {
    Timetable const & tt = *source.m_timetable;
    for (PatternIdx pattern = 0; pattern < tt.PatternCount(); ++pattern)
    {
      auto const stops = tt.Pattern(pattern);
      auto const trips = tt.TripsOf(pattern);
      for (uint32_t i = 0; i < trips.size(); ++i)
      {
        if (!tt.IsActive(trips[i].m_service, date))
          continue;
        TripRun run{network, date, pattern, i, {}};
        bool deleted = false;
        std::vector<bool> isEstimated;
        for (uint32_t pos = 0; pos < stops.size(); ++pos)
        {
          auto const passage = source.m_realtime ? source.m_realtime->Find(date, pattern, i, pos) : RtPassage{};
          deleted = deleted || passage.m_deleted;
          bool const skipped = passage.m_known && passage.m_cancelled;
          isEstimated.push_back(passage.m_known && !passage.m_cancelled);
          int64_t const scheduledUtc = startUtc + tt.DepartureSec(trips[i], pos);
          int64_t const dwellSec = tt.Profile(trips[i].m_profile)[pos].m_dwellSec;
          int64_t const arrivalUtc = scheduledUtc - dwellSec + (isEstimated[pos] ? passage.m_arrivalDelaySec : 0);
          int64_t const departureUtc = scheduledUtc + (isEstimated[pos] ? passage.m_delaySec : 0);
          bool const canBoard = !skipped && !stops[pos].m_noPickup && !stops[pos].m_phonePickup;
          bool const canAlight = !skipped && !stops[pos].m_noDropOff && !stops[pos].m_phoneDropOff;
          run.m_calls.push_back({IndexOf({network, stops[pos].m_stop}), arrivalUtc, departureUtc, canBoard, canAlight});
        }
        if (deleted)
          continue;
        MakeConsistent(run.m_calls, isEstimated);
        m_runs.push_back(std::move(run));
      }
    }
  }

  // A vehicle is not at a stop before it has left the previous one, and has to be there to leave it. The estimates
  // tell where it is, and the scheduled times of the other calls fit in between.
  static void MakeConsistent(std::vector<Call> & calls, std::vector<bool> const & isEstimated)
  {
    int64_t earliestUtc = std::numeric_limits<int64_t>::min();
    for (size_t i = 0; i < calls.size(); ++i)
    {
      if (!isEstimated[i])
        continue;
      calls[i].m_arrivalUtc = std::max(calls[i].m_arrivalUtc, earliestUtc);
      calls[i].m_departureUtc = std::max(calls[i].m_departureUtc, calls[i].m_arrivalUtc);
      earliestUtc = calls[i].m_departureUtc;
    }
    for (size_t i = 0; i < calls.size(); ++i)
    {
      if (isEstimated[i])
        continue;
      int64_t notBeforeUtc = std::numeric_limits<int64_t>::min(), notAfterUtc = std::numeric_limits<int64_t>::max();
      for (size_t other = 0; other < i; ++other)
        if (isEstimated[other])
          notBeforeUtc = calls[other].m_departureUtc;
      for (size_t other = calls.size() - 1; other > i; --other)
        if (isEstimated[other])
          notAfterUtc = calls[other].m_arrivalUtc;
      calls[i].m_arrivalUtc = std::clamp(calls[i].m_arrivalUtc, notBeforeUtc, notAfterUtc);
      calls[i].m_departureUtc = std::clamp(calls[i].m_departureUtc, notBeforeUtc, notAfterUtc);
    }
  }

  // When to leave the origin to catch a trip just in time.
  std::set<int64_t, std::greater<>> DepartureTimes(std::vector<StopWalk> const & access) const
  {
    std::set<int64_t, std::greater<>> times;
    for (StopWalk const & walk : access)
    {
      for (TripRun const & run : m_runs)
      {
        for (Call const & call : run.m_calls)
        {
          int64_t const utc = call.m_departureUtc - walk.m_walkSec - kBoardingMarginSec;
          if (call.m_stop == IndexOf(walk.m_stop) && call.m_canBoard && utc >= m_fromUtc && utc < m_toUtc)
            times.insert(utc);
        }
      }
    }
    return times;
  }

  void SearchFrom(int64_t departureUtc, std::vector<StopWalk> const & access, std::vector<StopWalk> const & egress,
                  int64_t arriveByUtc, std::vector<Journey> & journeys) const
  {
    std::vector<Ride> rides;
    std::vector<Candidate> candidates;
    Labels ready(m_stops.size());
    for (StopWalk const & walk : access)
    {
      ready[IndexOf(walk.m_stop)].push_back(
          {departureUtc + walk.m_walkSec + kBoardingMarginSec, walk.m_walkSec, kInvalidIdx});
    }

    for (uint32_t round = 1; round <= kMaxRides; ++round)
    {
      Labels const arrived = RideAll(ready, round == 1, rides);
      for (StopWalk const & walk : egress)
      {
        for (Label const & label : arrived[IndexOf(walk.m_stop)])
        {
          int64_t const arrivalUtc = label.m_utc + walk.m_walkSec;
          if (arrivalUtc <= arriveByUtc)
          {
            uint32_t const walkMinutes = (label.m_walkSec + walk.m_walkSec + 59) / 60;
            candidates.push_back({{departureUtc, arrivalUtc, round, walkMinutes}, label.m_ride, walk.m_walkSec});
          }
        }
      }
      ready = WalkAll(arrived);
    }

    KeepBest(candidates, [](Candidate const & candidate) { return candidate.m_criteria; });
    for (Candidate const & candidate : candidates)
      journeys.push_back(MakeJourney(candidate, rides));
  }

  // Rides every trip that can be boarded, to each of its stops.
  Labels RideAll(Labels const & ready, bool isFirstRide, std::vector<Ride> & rides) const
  {
    Labels arrived(m_stops.size());
    for (TripRun const & run : m_runs)
    {
      // The label with the least walk among those that could board so far: on the same trip nothing else matters.
      Label const * boarded = nullptr;
      uint32_t boardPos = 0;
      for (uint32_t pos = 0; pos < run.m_calls.size(); ++pos)
      {
        Call const & call = run.m_calls[pos];
        if (boarded && call.m_canAlight)
        {
          auto const ride = static_cast<uint32_t>(rides.size());
          if (Insert(arrived[call.m_stop], {call.m_arrivalUtc, boarded->m_walkSec, ride}))
            rides.push_back({&run, boardPos, pos, boarded->m_walkSec, boarded->m_ride});
        }
        if (!call.m_canBoard)
          continue;
        for (Label const & label : ready[call.m_stop])
        {
          // To wait for the first ride is to leave too early: a later departure is for that.
          bool const inTime = isFirstRide ? label.m_utc == call.m_departureUtc : label.m_utc <= call.m_departureUtc;
          if (inTime && (!boarded || label.m_walkSec < boarded->m_walkSec))
          {
            boarded = &label;
            boardPos = pos;
          }
        }
      }
    }
    return arrived;
  }

  // From getting off to being able to board, at the same stop or at another one.
  Labels WalkAll(Labels const & arrived) const
  {
    Labels ready(m_stops.size());
    for (uint32_t i = 0; i < m_stops.size(); ++i)
    {
      for (Label const & label : arrived[i])
      {
        if (auto const sameStopSec = m_links.SameStopSec(m_stops[i]))
          Insert(ready[i], {label.m_utc + *sameStopSec, label.m_walkSec, label.m_ride});
        for (StopLink const & link : m_links.From(m_stops[i]))
        {
          uint32_t walkSec = link.m_walkSec, connectionSec = link.m_connectionSec;
          if (auto const it = m_overrides.find({m_stops[i], link.m_to}); it != m_overrides.end())
          {
            if (!it->second && !link.m_isPublished)
              continue;
            walkSec = it->second.value_or(walkSec);
            if (!link.m_isPublished)
              connectionSec = walkSec + kBoardingMarginSec;
          }
          Insert(ready[IndexOf(link.m_to)], {label.m_utc + connectionSec, label.m_walkSec + walkSec, label.m_ride});
        }
      }
    }
    return ready;
  }

  Journey MakeJourney(Candidate const & candidate, std::vector<Ride> const & rides) const
  {
    Journey journey;
    journey.m_departureUtc = candidate.m_criteria.m_departureUtc;
    journey.m_arrivalUtc = candidate.m_criteria.m_arrivalUtc;
    journey.m_walks.emplace_back().m_sec = candidate.m_egressSec;
    for (uint32_t i = candidate.m_ride; i != kInvalidIdx; i = rides[i].m_previous)
    {
      Ride const & ride = rides[i];
      uint32_t const before = ride.m_previous == kInvalidIdx ? 0 : rides[ride.m_previous].m_walkSec;
      journey.m_walks.emplace_back().m_sec = ride.m_walkSec - before;

      TripRun const & run = *ride.m_run;
      JourneyRide & out = journey.m_rides.emplace_back();
      out.m_network = run.m_network;
      out.m_serviceDate = run.m_date;
      out.m_pattern = run.m_pattern;
      out.m_tripInPattern = run.m_tripInPattern;
      out.m_boardPos = ride.m_boardPos;
      out.m_alightPos = ride.m_alightPos;
      out.m_departureUtc = run.m_calls[ride.m_boardPos].m_departureUtc;
      out.m_arrivalUtc = run.m_calls[ride.m_alightPos].m_arrivalUtc;
    }
    std::ranges::reverse(journey.m_walks);
    std::ranges::reverse(journey.m_rides);
    return journey;
  }

  StopLinks const & m_links;
  int64_t const m_fromUtc, m_toUtc;
  WalkOverrides const & m_overrides;
  // Of all networks in a row.
  std::vector<StopRef> m_stops;
  std::vector<uint32_t> m_firstStop;
  std::vector<TripRun> m_runs;
};

// The journeys that JourneySearch::Run must find. Rides hold their trip and estimated times only.
inline std::vector<Journey> NaiveJourneys(std::vector<JourneySource> const & sources, StopLinks const & links,
                                          UtcOffsetFn const & offset, std::vector<StopWalk> const & access,
                                          std::vector<StopWalk> const & egress, int64_t fromUtc, int64_t toUtc,
                                          std::optional<int64_t> arriveByUtc = {}, WalkOverrides const & overrides = {})
{
  return NaiveJourneySearch(sources, links, offset, fromUtc, toUtc, overrides)
      .Run(access, egress, arriveByUtc.value_or(std::numeric_limits<int64_t>::max()));
}
}  // namespace tests_support
}  // namespace timetable
