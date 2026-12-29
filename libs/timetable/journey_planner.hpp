#pragma once

#include "timetable/journey.hpp"
#include "timetable/journey_search.hpp"
#include "timetable/local_time.hpp"
#include "timetable/stop_board.hpp"
#include "timetable/stop_links.hpp"
#include "timetable/stop_locator.hpp"

#include "geometry/latlon.hpp"

#include "base/cancellable.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace timetable
{
// All that the planner knows about streets.
class WalkRouter
{
public:
  enum class Direction : uint8_t
  {
    FromPoint,
    ToPoint
  };

  struct Path
  {
    uint32_t m_sec;
    double m_distanceM;
    std::vector<ms::LatLon> m_points;
  };

  struct RouteAnswer
  {
    enum class Status : uint8_t
    {
      Found,
      // No loaded map covers the way: nobody knows how long it takes.
      NoMap,
      // Not in the time given.
      NoWay
    };
    Status m_status = Status::NoMap;
    // Only when it is found.
    Path m_path = {};
  };

  virtual ~WalkRouter() = default;
  // Between |point| and each of |stops|, in the same order; nullopt for more than |maxSec| or without way.
  virtual std::vector<std::optional<uint32_t>> WalkTimes(ms::LatLon const & point,
                                                         std::vector<ms::LatLon> const & stops, uint32_t maxSec,
                                                         Direction direction,
                                                         base::Cancellable const & cancellable) = 0;
  // Must not look much further than |maxSec| leads. Without meaning when cancelled.
  virtual RouteAnswer Route(ms::LatLon const & from, ms::LatLon const & to, uint32_t maxSec,
                            base::Cancellable const & cancellable) = 0;
};

struct PlanNetwork
{
  JourneySource m_source;
  StopLocator const * m_locator;
  std::string m_name;
};

struct PlanRequest
{
  // At least two: the start, the intermediate points, the destination.
  std::vector<ms::LatLon> m_points;
  JourneyTime m_time;
  // For the journeys that come after those of another answer: the next ones in order, whatever lines they take.
  bool m_inOrder = false;
};

struct PlanResult
{
  enum class Status : uint8_t
  {
    Ok,           // at least a journey or m_walkOnly
    NoTimetable,  // no stop to walk to from the start, or from which to walk to the destination
    NoJourney,    // nothing within 24 hours
    Cancelled     // the rest is empty
  };
  Status m_status = Status::NoTimetable;
  // As the crow flies, whatever the streets say: when they are not on the device, the map is what is missing.
  bool m_hasStopsNearEnds = false;
  // Three at most, or six with PlanRequest::m_inOrder, sorted by departure. Every walk is routed, or estimated outside
  // the maps.
  std::vector<Journey> m_journeys;
  // Set when journeys were left out, for want of room, after the first of m_journeys, up to the time of the last one:
  // when the first of them leaves, or for ArriveBy when the last of them arrives. The next journeys are to be looked
  // for from there. Long waits, and other stops of the same trips, do not count.
  std::optional<int64_t> m_leftOutUtc;
  // The whole way on foot, when it is short or faster than the journeys, and takes two hours at most.
  std::optional<WalkRouter::Path> m_walkOnly;
  // Networks with stops near the points that end before the day of the request. Their last trips are still used, by
  // JourneyTime::Kind::ArriveBy up to two hours after the last one.
  std::vector<ExpiredNetwork> m_expired;
};

std::string DebugPrint(PlanResult::Status status);

// What can be told without the streets: only m_hasStopsNearEnds and m_expired are set.
PlanResult CheckStopsNearEnds(PlanRequest const & request, std::vector<PlanNetwork> const & networks,
                              StopLinks const & links, UtcOffsetFn const & offset);

// |links| is built on the timetables of all |networks|, in the same order.
PlanResult PlanJourneys(PlanRequest const & request, std::vector<PlanNetwork> const & networks, StopLinks const & links,
                        WalkRouter & walk, UtcOffsetFn const & offset, base::Cancellable const & cancellable);
}  // namespace timetable
