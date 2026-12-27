#pragma once

#include "timetable/date.hpp"
#include "timetable/departures.hpp"
#include "timetable/journey.hpp"
#include "timetable/timetable.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

namespace timetable
{
// Instants are in seconds since the start of a window or of a service day. Times read from a file or a feed are brought
// within this limit, so that adding a few of them, or walks, does not overflow.
inline constexpr int32_t kTimeLimit = 1 << 26;

inline int32_t ToTime(int64_t sec)
{
  return static_cast<int32_t>(std::clamp<int64_t>(sec, -kTimeLimit, kTimeLimit));
}

// Trips one after another, each with one value per position of its pattern. Times are since the start of the service
// day, estimated where a feed says something.
struct TripTimes
{
  std::vector<int32_t> m_arrivals, m_departures;
  std::vector<uint8_t> m_skipped;
};

// Adds a trip to |times|, and returns how many stops it skips. nullopt when the trip is deleted: what has been added is
// then without meaning. |realtime| may be nullptr.
std::optional<uint32_t> AddTripTimes(Timetable const & tt, RealtimeLookup const * realtime, Date serviceDate,
                                     Trip const & trip, uint32_t tripInPattern, TripTimes & times);

// Sets m_realtimeDeparture and m_realtimeArrival of |ride|, which runs, from its times.
void MarkEstimates(JourneyRide & ride, RealtimeLookup const * realtime);
}  // namespace timetable
