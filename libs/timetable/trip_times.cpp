#include "timetable/trip_times.hpp"

namespace timetable
{
std::optional<uint32_t> AddTripTimes(Timetable const & tt, RealtimeLookup const * realtime, Date serviceDate,
                                     Trip const & trip, uint32_t tripInPattern, TripTimes & times)
{
  auto & [arrivals, departures, skippedStops] = times;
  auto const begin = static_cast<uint32_t>(arrivals.size());
  uint32_t skippedCount = 0;
  int64_t scheduled = trip.m_startSec;
  // Delays may shrink along the trip, and a feed may contradict itself, but the trip does not reach a stop before
  // leaving the last one, nor leave it before reaching it. Between two estimates, the scheduled times give way to
  // both: a trip that runs early is not held back by a stop that is closed, or that the feed says nothing about.
  int32_t estimated = -kTimeLimit;
  uint32_t afterEstimate = begin;
  auto const profile = tt.Profile(trip.m_profile);
  for (uint32_t pos = 0; pos < profile.size(); ++pos)
  {
    RtPassage passage;
    if (realtime)
      passage = realtime->Find(serviceDate, trip.m_pattern, tripInPattern, pos);
    if (passage.m_deleted)
      return {};
    bool const skipped = passage.m_known && passage.m_cancelled;
    bool const isEstimated = passage.m_known && !skipped;

    scheduled += profile[pos].m_travelSec;
    int32_t const arrival = std::max(estimated, ToTime(scheduled + (isEstimated ? passage.m_arrivalDelaySec : 0)));
    scheduled += profile[pos].m_dwellSec;
    int32_t const departure = std::max(arrival, ToTime(scheduled + (isEstimated ? passage.m_delaySec : 0)));
    if (isEstimated)
    {
      for (uint32_t i = afterEstimate; i < begin + pos; ++i)
      {
        arrivals[i] = std::min(arrivals[i], arrival);
        departures[i] = std::min(departures[i], arrival);
      }
      estimated = departure;
      afterEstimate = begin + pos + 1;
    }
    arrivals.push_back(arrival);
    departures.push_back(departure);
    skippedStops.push_back(skipped);
    skippedCount += skipped;
  }
  return skippedCount;
}

void MarkEstimates(JourneyRide & ride, RealtimeLookup const * realtime)
{
  // A time that no feed gives is an estimate too when one before or after it moves it.
  auto const isEstimate = [&](int64_t utc, int64_t scheduledUtc, uint32_t pos)
  {
    return realtime && (utc != scheduledUtc ||
                        realtime->Find(ride.m_serviceDate, ride.m_pattern, ride.m_tripInPattern, pos).m_known);
  };
  ride.m_realtimeDeparture = isEstimate(ride.m_departureUtc, ride.m_scheduledDepartureUtc, ride.m_boardPos);
  ride.m_realtimeArrival = isEstimate(ride.m_arrivalUtc, ride.m_scheduledArrivalUtc, ride.m_alightPos);
}
}  // namespace timetable
