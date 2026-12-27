#include "timetable/journey_check.hpp"

#include "timetable/trip_times.hpp"

#include "base/assert.hpp"

#include <algorithm>

namespace timetable
{
namespace
{
bool IsIn(std::vector<JourneySource> const & sources, JourneyRide const & ride)
{
  if (ride.m_network >= sources.size())
    return false;
  Timetable const & tt = *sources[ride.m_network].m_timetable;
  return ride.m_pattern < tt.PatternCount() && ride.m_tripInPattern < tt.TripsOf(ride.m_pattern).size() &&
         ride.m_boardPos < ride.m_alightPos && ride.m_alightPos < tt.Pattern(ride.m_pattern).size();
}

// False when |ride| cannot be taken any more.
bool Refresh(JourneyRide & ride, JourneySource const & source)
{
  Timetable const & tt = *source.m_timetable;
  Trip const & trip = tt.TripsOf(ride.m_pattern)[ride.m_tripInPattern];
  TripTimes times;
  bool const isRunning =
      AddTripTimes(tt, source.m_realtime, ride.m_serviceDate, trip, ride.m_tripInPattern, times).has_value();
  bool const canBoard = isRunning && !times.m_skipped[ride.m_boardPos];
  bool const canAlight = isRunning && !times.m_skipped[ride.m_alightPos];

  int64_t const dayStartUtc = ride.m_scheduledDepartureUtc - tt.DepartureSec(trip, ride.m_boardPos);
  ride.m_departureUtc = canBoard ? dayStartUtc + times.m_departures[ride.m_boardPos] : ride.m_scheduledDepartureUtc;
  ride.m_arrivalUtc = canAlight ? dayStartUtc + times.m_arrivals[ride.m_alightPos] : ride.m_scheduledArrivalUtc;
  MarkEstimates(ride, source.m_realtime);
  ride.m_realtimeDeparture = ride.m_realtimeDeparture && canBoard;
  ride.m_realtimeArrival = ride.m_realtimeArrival && canAlight;
  return canBoard && canAlight;
}

StopRef StopAt(JourneyRide const & ride, uint32_t pos, std::vector<JourneySource> const & sources)
{
  return {ride.m_network, sources[ride.m_network].m_timetable->Pattern(ride.m_pattern)[pos].m_stop};
}

// From getting off ride |i| - 1 to being able to board ride |i|. nullopt: the operator forbids it.
std::optional<uint32_t> ConnectionSec(Journey const & journey, size_t i, std::vector<JourneySource> const & sources,
                                      StopLinks const & links)
{
  JourneyWalk const & walk = journey.m_walks[i];
  if (walk.m_vias.empty())
  {
    StopRef const from = AlightStop(journey.m_rides[i - 1], sources), to = BoardStop(journey.m_rides[i], sources);
    if (from == to)
      return links.SameStopSec(from);
    StopLink const * link = links.Between(from, to);
    if (!link)
      return {};
    if (link->m_isPublished)
      return link->m_connectionSec;
  }
  return walk.m_sec + kBoardingMarginSec;
}
}  // namespace

std::string DebugPrint(JourneyBreak journeyBreak)
{
  switch (journeyBreak)
  {
  case JourneyBreak::None: return "None";
  case JourneyBreak::MissedConnection: return "MissedConnection";
  case JourneyBreak::Cancelled: return "Cancelled";
  }
  UNREACHABLE();
}

JourneyBreak RecheckJourney(Journey & journey, std::vector<JourneySource> const & sources, StopLinks const & links)
{
  if (!std::ranges::all_of(journey.m_rides, [&](JourneyRide const & ride) { return IsIn(sources, ride); }))
    return JourneyBreak::Cancelled;

  bool isCancelled = false;
  for (JourneyRide & ride : journey.m_rides)
    if (!Refresh(ride, sources[ride.m_network]))
      isCancelled = true;
  UpdateEnds(journey);
  if (isCancelled)
    return JourneyBreak::Cancelled;

  for (size_t i = 1; i < journey.m_rides.size(); ++i)
    if (SpareSec(journey, i, sources, links).value_or(-1) < 0)
      return JourneyBreak::MissedConnection;
  return JourneyBreak::None;
}

StopRef BoardStop(JourneyRide const & ride, std::vector<JourneySource> const & sources)
{
  return StopAt(ride, ride.m_boardPos, sources);
}

StopRef AlightStop(JourneyRide const & ride, std::vector<JourneySource> const & sources)
{
  return StopAt(ride, ride.m_alightPos, sources);
}

std::optional<int64_t> SpareSec(Journey const & journey, size_t i, std::vector<JourneySource> const & sources,
                                StopLinks const & links)
{
  auto const connectionSec = ConnectionSec(journey, i, sources, links);
  if (!connectionSec)
    return {};
  return journey.m_rides[i].m_departureUtc - journey.m_rides[i - 1].m_arrivalUtc - *connectionSec;
}

void UpdateEnds(Journey & journey)
{
  if (journey.m_rides.empty())
    return;
  journey.m_departureUtc = journey.m_rides.front().m_departureUtc - kBoardingMarginSec - journey.m_walks.front().m_sec;
  journey.m_arrivalUtc = journey.m_rides.back().m_arrivalUtc + journey.m_walks.back().m_sec;
}
}  // namespace timetable
