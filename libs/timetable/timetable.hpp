#pragma once

#include "timetable/date.hpp"
#include "timetable/transit_mode.hpp"

#include "geometry/latlon.hpp"

#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <vector>

class Reader;
class Writer;

namespace timetable
{
enum class LoadStatus;

using StopIdx = uint32_t;
using RouteIdx = uint32_t;
using PatternIdx = uint32_t;
using ProfileIdx = uint32_t;
using ServiceIdx = uint32_t;
using TripIdx = uint32_t;
inline constexpr uint32_t kInvalidIdx = std::numeric_limits<uint32_t>::max();

struct Stop
{
  std::string m_id, m_name;
  ms::LatLon m_pos;
  StopIdx m_parent = kInvalidIdx;
};

struct Route
{
  std::string m_id, m_shortName, m_longName;
  uint32_t m_color = 0xFFFFFF, m_textColor = 0x000000;
  uint16_t m_type = 3;
};

struct PatternStop
{
  StopIdx m_stop;
  bool m_noPickup;
  auto operator<=>(PatternStop const &) const = default;
};

// Gaps in seconds, per position: arrival since the previous departure, then dwell time.
struct ProfileStep
{
  uint32_t m_travelSec, m_dwellSec;
  auto operator<=>(ProfileStep const &) const = default;
};

struct Trip
{
  std::string m_id, m_headsign;
  PatternIdx m_pattern;
  ProfileIdx m_profile;
  // Arrival at the first stop.
  uint32_t m_startSec;
  ServiceIdx m_service;
  RouteIdx m_route;
};

struct StopVisit
{
  PatternIdx m_pattern;
  uint32_t m_pos;
};

class Timetable
{
public:
  std::string const & AgencyName() const { return m_agencyName; }
  std::string const & Timezone() const { return m_timezone; }
  Date ValidFrom() const { return m_validFrom; }
  // Inclusive.
  Date ValidTo() const { return m_validTo; }
  std::vector<Stop> const & Stops() const { return m_stops; }
  std::vector<Route> const & Routes() const { return m_routes; }
  std::vector<PatternStop> const & Pattern(PatternIdx idx) const { return m_patterns[idx]; }
  std::vector<ProfileStep> const & Profile(ProfileIdx idx) const { return m_profiles[idx]; }
  size_t PatternCount() const { return m_patterns.size(); }
  // Trips of a pattern, sorted by m_startSec.
  std::span<Trip const> TripsOf(PatternIdx pattern) const;
  std::span<StopVisit const> VisitsOf(StopIdx stop) const;
  // Modes of the routes whose trips call at |stop|.
  Modes StopModes(StopIdx stop) const { return m_stopModes[stop]; }
  bool IsActive(ServiceIdx service, Date date) const;
  // Departure time of |trip| at position |pos| of its pattern, in seconds of the service day.
  uint32_t DepartureSec(Trip const & trip, uint32_t pos) const;

private:
  friend class TimetableBuilder;
  friend void Serialize(Timetable const & tt, Writer & writer);
  friend LoadStatus Deserialize(Reader const & reader, Timetable & out);

  // Fills m_tripBegin, m_visits, m_visitBegin and m_stopModes from m_trips (already sorted), m_patterns and m_routes.
  void BuildIndexes();

  std::string m_agencyName, m_timezone;
  Date m_validFrom, m_validTo;
  std::vector<Stop> m_stops;
  std::vector<Route> m_routes;
  std::vector<std::vector<PatternStop>> m_patterns;
  std::vector<std::vector<ProfileStep>> m_profiles;
  // Sorted by pattern, then by m_startSec. Trips of pattern p are m_trips[m_tripBegin[p] .. m_tripBegin[p + 1]).
  std::vector<Trip> m_trips;
  std::vector<uint32_t> m_tripBegin;
  // Visits of stop s are m_visits[m_visitBegin[s] .. m_visitBegin[s + 1]).
  std::vector<StopVisit> m_visits;
  std::vector<uint32_t> m_visitBegin;
  std::vector<Modes> m_stopModes;
  // One bit per day since m_validFrom, per service.
  std::vector<std::vector<bool>> m_calendars;
};
}  // namespace timetable
