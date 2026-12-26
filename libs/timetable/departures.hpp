#pragma once

#include "timetable/timetable.hpp"
#include "timetable/transit_mode.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace timetable
{
struct RtPassage
{
  bool m_known = false;
  // Of the departure.
  int32_t m_delaySec = 0;
  bool m_cancelled = false;
  // The trip must not be shown at all, not even as cancelled.
  bool m_deleted = false;
  int32_t m_arrivalDelaySec = 0;
};

class RealtimeLookup
{
public:
  virtual ~RealtimeLookup() = default;
  // |pos| is the position of the stop in the pattern of the trip.
  virtual RtPassage Find(Date serviceDate, PatternIdx pattern, uint32_t tripInPattern, uint32_t pos) const = 0;
};

// How long after its scheduled time a trip is still looked up, in case it runs late.
uint32_t constexpr kRealtimeLookBackSec = 2 * 60 * 60;

struct Departure
{
  // Service day of the trip.
  Date m_serviceDate;
  // Seconds since the start of m_serviceDate.
  uint32_t m_scheduledSec;
  // Wait since the query instant until the estimated time, or until the scheduled time of a cancelled departure.
  uint32_t m_waitSec;
  PatternIdx m_pattern;
  // Index in Timetable::TripsOf(m_pattern).
  uint32_t m_tripInPattern;
  // Position of the stop in the pattern.
  uint32_t m_pos;
  // Estimated minus scheduled time; zero unless m_realtime and not m_cancelled.
  int32_t m_delaySec = 0;
  bool m_realtime = false;
  bool m_cancelled = false;
};

struct DepartureRow
{
  RouteIdx m_route;
  std::string m_headsign;
  // Sorted by m_waitSec.
  std::vector<Departure> m_departures;
};

struct Departures
{
  enum class Status
  {
    Ok,
    NoMoreToday,
    NoService,
    Expired
  };

  Status m_status = Status::Ok;
  // Sorted by first departure that is not cancelled.
  std::vector<DepartureRow> m_rows;
};

std::string DebugPrint(Departures::Status status);

// |date| and |secOfDay| are the current instant in the network's timezone.
// One row per (route, headsign) across all |stops|. A trip appears in a row only at the first of |stops| it still
// passes, though at every visit of that stop if its pattern loops through it.
// When nothing departs any more today, the rows hold the next service day's departures, with status NoMoreToday.
// That includes the eve of ValidFrom: Expired only means that neither today nor tomorrow is covered.
// Only trips of a route of |modes| count.
// With |realtime|, a trip is placed at its estimated time, so a late one can still be ahead even if its scheduled
// time is up to kRealtimeLookBackSec in the past; a cancelled one keeps its scheduled time and its slot.
Departures GetDepartures(Timetable const & tt, std::vector<StopIdx> const & stops, Date date, uint32_t secOfDay,
                         size_t maxPerRow = 3, Modes modes = kAllModes, RealtimeLookup const * realtime = nullptr);
}  // namespace timetable
