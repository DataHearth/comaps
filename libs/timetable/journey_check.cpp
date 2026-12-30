#include "timetable/journey_check.hpp"

#include "timetable/realtime_policy.hpp"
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

// Gives |ride| back the estimates of |last| that are over by now, where it has none any more.
void KeepPassedEstimates(JourneyRide & ride, JourneyRide const & last, RecheckTime time)
{
  // The feed forgets a stop as soon as the vehicle leaves it, which may be a little before the last estimate.
  int64_t constexpr kEarlySec = 60;
  // An estimate made long before says little of when the trip did pass.
  auto const isOver = [&time](int64_t utc)
  { return utc <= time.m_nowUtc + kEarlySec && utc - time.m_lastUtc <= kFeedMaxAgeSec; };

  if (!ride.m_realtimeDeparture && last.m_realtimeDeparture && isOver(last.m_departureUtc))
  {
    ride.m_departureUtc = last.m_departureUtc;
    ride.m_realtimeDeparture = true;
  }
  if (!ride.m_realtimeArrival && last.m_realtimeArrival && isOver(last.m_arrivalUtc))
  {
    ride.m_arrivalUtc = last.m_arrivalUtc;
    ride.m_realtimeArrival = true;
  }
  ride.m_arrivalUtc = std::max(ride.m_arrivalUtc, ride.m_departureUtc);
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

JourneyBreak RecheckJourney(Journey & journey, std::vector<JourneySource> const & sources, StopLinks const & links,
                            RecheckTime time)
{
  for (JourneyRide & ride : journey.m_rides)
    ride.m_break = IsIn(sources, ride) ? JourneyBreak::None : JourneyBreak::Cancelled;
  if (std::ranges::any_of(journey.m_rides, [](JourneyRide const & r) { return r.m_break != JourneyBreak::None; }))
    return JourneyBreak::Cancelled;

  std::vector<JourneyRide> const last = journey.m_rides;
  std::vector<bool> canTake;
  for (JourneyRide & ride : journey.m_rides)
    canTake.push_back(Refresh(ride, sources[ride.m_network]));

  for (size_t i = 0; i < last.size(); ++i)
  {
    JourneyRide & ride = journey.m_rides[i];
    if (canTake[i])
      KeepPassedEstimates(ride, last[i], time);
    else
      ride.m_break = JourneyBreak::Cancelled;

    if (ride.m_realtimeDeparture)
      ride.m_lostDelaySec = 0;
    else if (last[i].m_realtimeDeparture)
      ride.m_lostDelaySec = std::max<int64_t>(0, last[i].m_departureUtc - last[i].m_scheduledDepartureUtc);
  }

  for (size_t i = 1; i < last.size(); ++i)
  {
    JourneyRide & ride = journey.m_rides[i];
    if (!canTake[i - 1] || !canTake[i])
      continue;
    // A ride that was late when the feed fell silent may still be.
    auto const spareSec = SpareSec(journey, i, sources, links);
    if (!spareSec || *spareSec + ride.m_lostDelaySec < 0)
      ride.m_break = JourneyBreak::MissedConnection;
  }
  UpdateEnds(journey);

  auto worst = JourneyBreak::None;
  for (JourneyRide const & ride : journey.m_rides)
    worst = std::max(worst, ride.m_break);
  return worst;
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
