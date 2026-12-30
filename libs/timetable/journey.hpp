#pragma once

#include "timetable/date.hpp"
#include "timetable/timetable.hpp"

#include "geometry/latlon.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace timetable
{
// A stop among several networks: |m_network| is an index in the list of networks that the caller works with.
struct StopRef
{
  uint32_t m_network;
  StopIdx m_stop;
  auto operator<=>(StopRef const &) const = default;
};

struct StopWalk
{
  StopRef m_stop;
  uint32_t m_walkSec;
};

struct JourneyTime
{
  enum class Kind : uint8_t
  {
    DepartAt,
    ArriveBy
  };
  Kind m_kind;
  int64_t m_utc;
};

// From the lightest to the worst.
enum class JourneyBreak : uint8_t
{
  None,
  MissedConnection,
  Cancelled
};

struct JourneyRide
{
  uint32_t m_network;
  Date m_serviceDate;
  PatternIdx m_pattern;
  // Index in Timetable::TripsOf(m_pattern).
  uint32_t m_tripInPattern;
  // Positions in the pattern.
  uint32_t m_boardPos, m_alightPos;
  // Estimated when the matching m_realtime* holds, else scheduled.
  int64_t m_departureUtc, m_arrivalUtc;
  int64_t m_scheduledDepartureUtc, m_scheduledArrivalUtc;
  bool m_realtimeDeparture = false, m_realtimeArrival = false;
  // The operator did not publish the time.
  bool m_approximateDeparture = false, m_approximateArrival = false;
  // The last known delay of the departure, once the feed says nothing about it any more.
  int64_t m_lostDelaySec = 0;
  // Cancelled for this ride itself, MissedConnection for one that the previous ride arrives too late for.
  JourneyBreak m_break = JourneyBreak::None;
};

struct JourneyWalk
{
  uint32_t m_sec = 0;
  double m_distanceM = 0;
  bool m_estimated = true;
  std::vector<ms::LatLon> m_path;
  // Intermediate points crossed on foot.
  std::vector<size_t> m_vias;
};

struct Journey
{
  // Before the first ride, between rides, after the last: one more than m_rides.
  std::vector<JourneyWalk> m_walks;
  std::vector<JourneyRide> m_rides;
  // When to start walking to catch the first ride, and when the last walk ends.
  int64_t m_departureUtc = 0, m_arrivalUtc = 0;

  // Of all the walks together, rounded up.
  uint32_t WalkMinutes() const
  {
    uint32_t sec = 0;
    for (auto const & walk : m_walks)
      sec += walk.m_sec;
    return (sec + 59) / 60;
  }
};
}  // namespace timetable
