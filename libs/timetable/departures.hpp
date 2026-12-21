#pragma once

#include "timetable/timetable.hpp"
#include "timetable/transit_mode.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace timetable
{
struct Departure
{
  // Service day of the trip.
  Date m_serviceDate;
  // Seconds since the start of m_serviceDate.
  uint32_t m_scheduledSec;
  // Wait since the query instant.
  uint32_t m_waitSec;
  PatternIdx m_pattern;
  // Index in Timetable::TripsOf(m_pattern).
  uint32_t m_tripInPattern;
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
  // Sorted by first departure.
  std::vector<DepartureRow> m_rows;
};

std::string DebugPrint(Departures::Status status);

// |date| and |secOfDay| are the current instant in the network's timezone.
// One row per (route, headsign) across all |stops|. A trip appears in a row only at the first of |stops| it still
// passes, though at every visit of that stop if its pattern loops through it.
// When nothing departs any more today, the rows hold the next service day's departures, with status NoMoreToday.
// That includes the eve of ValidFrom: Expired only means that neither today nor tomorrow is covered.
// Only trips of a route of |modes| count.
Departures GetDepartures(Timetable const & tt, std::vector<StopIdx> const & stops, Date date, uint32_t secOfDay,
                         size_t maxPerRow = 3, Modes modes = kAllModes);
}  // namespace timetable
