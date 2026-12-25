#pragma once

#include "timetable/date.hpp"
#include "timetable/string_pool.hpp"
#include "timetable/transit_mode.hpp"

#include "geometry/latlon.hpp"

#include <cstdint>
#include <limits>
#include <map>
#include <span>
#include <string>
#include <string_view>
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

// Input of TimetableBuilder::AddStop; Timetable stores the fields apart.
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
  bool m_noDropOff = false;
  // The passenger must book by phone.
  bool m_phonePickup = false;
  bool m_phoneDropOff = false;
  auto operator<=>(PatternStop const &) const = default;
};

// Gaps in seconds, per position: arrival since the previous departure, then dwell time.
struct ProfileStep
{
  uint32_t m_travelSec, m_dwellSec;
  // The operator did not publish the times of this stop.
  bool m_approximate = false;
  auto operator<=>(ProfileStep const &) const = default;
};

// Tens of thousands per network, so it holds no string: see Timetable::TripId and Timetable::Headsign.
struct Trip
{
  PatternIdx m_pattern;
  ProfileIdx m_profile;
  // Arrival at the first stop.
  uint32_t m_startSec;
  ServiceIdx m_service;
  RouteIdx m_route;
  uint32_t m_headsign;
};

struct StopVisit
{
  PatternIdx m_pattern;
  uint32_t m_pos;
};

// Minimum time of a transfer that the operator forbids.
inline constexpr uint32_t kForbiddenTransfer = std::numeric_limits<uint32_t>::max();

struct PublishedTransfer
{
  StopIdx m_from, m_to;
  uint32_t m_minSec;
  auto operator<=>(PublishedTransfer const &) const = default;
};

class Timetable
{
public:
  std::string const & AgencyName() const { return m_agencyName; }
  std::string const & Timezone() const { return m_timezone; }
  Date ValidFrom() const { return m_validFrom; }
  // Inclusive.
  Date ValidTo() const { return m_validTo; }
  size_t StopCount() const { return m_stopPos.size(); }
  std::string_view StopId(StopIdx stop) const { return m_stopIds[stop]; }
  std::string_view StopName(StopIdx stop) const { return m_stopNames[stop]; }
  ms::LatLon const & StopPos(StopIdx stop) const { return m_stopPos[stop]; }
  // kInvalidIdx for a stop without parent station.
  StopIdx StopParent(StopIdx stop) const { return m_stopParent[stop]; }
  std::vector<Route> const & Routes() const { return m_routes; }
  std::span<PatternStop const> Pattern(PatternIdx idx) const;
  std::span<ProfileStep const> Profile(ProfileIdx idx) const;
  size_t PatternCount() const { return m_patternBegin.size() - 1; }
  size_t ProfileCount() const { return m_profileBegin.size() - 1; }
  // Trips of a pattern, sorted by m_startSec.
  std::span<Trip const> TripsOf(PatternIdx pattern) const;
  // |trip| is one of TripsOf().
  std::string_view TripId(Trip const & trip) const;
  std::string const & Headsign(Trip const & trip) const { return m_headsigns[trip.m_headsign]; }
  std::span<StopVisit const> VisitsOf(StopIdx stop) const;
  // Modes of the routes whose trips call at |stop|.
  Modes StopModes(StopIdx stop) const { return m_stopModes[stop]; }
  bool IsActive(ServiceIdx service, Date date) const;
  // Departure time of |trip| at position |pos| of its pattern, in seconds of the service day.
  uint32_t DepartureSec(Trip const & trip, uint32_t pos) const;
  // Sorted by (from, to), at most one per pair.
  std::span<PublishedTransfer const> Transfers() const { return m_transfers; }
  // The path of |pattern| from its stop at |fromPos| to the one at |toPos|, |fromPos| <= |toPos|. Empty: no shape.
  std::vector<ms::LatLon> ShapeBetween(PatternIdx pattern, uint32_t fromPos, uint32_t toPos) const;

private:
  friend class TimetableBuilder;
  friend void Serialize(Timetable const & tt, Writer & writer);
  friend LoadStatus Deserialize(Reader const & reader, Timetable & out);

  void AddStop(Stop const & stop);

  static constexpr double kShapeUnitsPerDegree = 1e6;
  struct ShapePoint
  {
    int32_t m_lat, m_lon;
    auto operator<=>(ShapePoint const &) const = default;
  };
  // In shape units.
  static bool IsInWorld(int64_t lat, int64_t lon);

  using CalendarIndex = std::map<std::vector<uint64_t>, uint32_t>;

  // Days of every service calendar: from m_validFrom to m_validTo, or none when no trip has a service day.
  uint32_t CalendarDays() const;
  uint32_t CalendarWords() const { return (CalendarDays() + 63) / 64; }
  // |words| holds the CalendarDays() bits of one service, low bit first.
  void AddServiceCalendar(std::vector<uint64_t> words, CalendarIndex & index);
  // Releases spare capacity, and fills m_tripBegin, m_visits, m_visitBegin and m_stopModes from m_trips (already
  // sorted), the patterns and m_routes.
  void Finish();

  std::string m_agencyName, m_timezone;
  Date m_validFrom, m_validTo;
  StringPool m_stopIds, m_stopNames;
  std::vector<ms::LatLon> m_stopPos;
  std::vector<StopIdx> m_stopParent;
  std::vector<Route> m_routes;
  // Pattern p is m_patternStops[m_patternBegin[p] .. m_patternBegin[p + 1]).
  std::vector<PatternStop> m_patternStops;
  std::vector<uint32_t> m_patternBegin{0};
  // Profile p is m_profileSteps[m_profileBegin[p] .. m_profileBegin[p + 1]).
  std::vector<ProfileStep> m_profileSteps;
  std::vector<uint32_t> m_profileBegin{0};
  // Sorted by pattern, then by m_startSec. Trips of pattern p are m_trips[m_tripBegin[p] .. m_tripBegin[p + 1]).
  std::vector<Trip> m_trips;
  // Parallel to m_trips.
  StringPool m_tripIds;
  std::vector<std::string> m_headsigns;
  std::vector<uint32_t> m_tripBegin;
  // Visits of stop s are m_visits[m_visitBegin[s] .. m_visitBegin[s + 1]).
  std::vector<StopVisit> m_visits;
  std::vector<uint32_t> m_visitBegin;
  std::vector<Modes> m_stopModes;
  // Feeds often give each trip a service of its own, with a few distinct calendars between them. Calendar c is
  // m_calendarBits[c * CalendarWords() ..], one bit per day since m_validFrom.
  std::vector<uint32_t> m_serviceCalendar;
  std::vector<uint64_t> m_calendarBits;
  std::vector<PublishedTransfer> m_transfers;
  // Shape s is m_shapePoints[m_shapeBegin[s] .. m_shapeBegin[s + 1]). Patterns may share it.
  std::vector<ShapePoint> m_shapePoints;
  std::vector<uint32_t> m_shapeBegin{0};
  // One per pattern, kInvalidIdx without shape.
  std::vector<uint32_t> m_patternShape;
  // Parallel to m_patternStops: index of the stop in the shape of its pattern, 0 without shape.
  std::vector<uint32_t> m_stopShapePoint;
};
}  // namespace timetable
