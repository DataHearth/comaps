#pragma once

#include "timetable/journey_planner.hpp"

#include "geometry/distance_on_sphere.hpp"
#include "geometry/latlon.hpp"

#include "base/cancellable.hpp"

#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace timetable
{
namespace tests_support
{
// Walks at 5 km/h as the crow flies, but for the ways that are given another time.
class FakeWalkRouter : public WalkRouter
{
public:
  // From, to.
  using Way = std::pair<ms::LatLon, ms::LatLon>;
  using Times = std::map<Way, std::optional<uint32_t>>;

  static uint32_t CrowSec(ms::LatLon const & from, ms::LatLon const & to)
  {
    return static_cast<uint32_t>(std::ceil(ms::DistanceOnEarth(from, to) / kWalkMetersPerSec));
  }

  std::vector<std::optional<uint32_t>> WalkTimes(ms::LatLon const & point, std::vector<ms::LatLon> const & stops,
                                                 uint32_t maxSec, Direction direction,
                                                 base::Cancellable const & cancellable) override
  {
    m_walkTimesCalls.push_back(maxSec);
    OnCall();
    std::vector<std::optional<uint32_t>> times(stops.size());
    for (size_t i = 0; i < stops.size() && !cancellable.IsCancelled(); ++i)
    {
      auto const sec =
          Find(m_walkTimes, direction == Direction::FromPoint ? Way(point, stops[i]) : Way(stops[i], point));
      if (sec && *sec <= maxSec)
        times[i] = sec;
    }
    return times;
  }

  RouteAnswer Route(ms::LatLon const & from, ms::LatLon const & to, uint32_t maxSec,
                    base::Cancellable const & cancellable) override
  {
    using enum RouteAnswer::Status;
    m_routeCalls.emplace_back(from, to);
    m_routeLimits.push_back(maxSec);
    OnCall();
    auto const sec = Find(m_routes, {from, to});
    if (!sec || cancellable.IsCancelled())
      return {NoMap};
    if (*sec > maxSec)
      return {NoWay};
    return {Found, {*sec, ms::DistanceOnEarth(from, to), {from, to}}};
  }

  // Over any limit.
  static uint32_t constexpr kNoWay = std::numeric_limits<uint32_t>::max();

  // Answers of WalkTimes. nullopt: no way.
  Times m_walkTimes;
  // Answers of Route. nullopt: outside the maps.
  Times m_routes;
  // With the number of calls so far, this one included.
  std::function<void(size_t)> m_onCall;
  // The limit of each call.
  std::vector<uint32_t> m_walkTimesCalls;
  std::vector<Way> m_routeCalls;
  // The limit of each of them.
  std::vector<uint32_t> m_routeLimits;

private:
  void OnCall() const
  {
    if (m_onCall)
      m_onCall(m_walkTimesCalls.size() + m_routeCalls.size());
  }

  static std::optional<uint32_t> Find(Times const & times, Way const & way)
  {
    auto const it = times.find(way);
    return it == times.end() ? CrowSec(way.first, way.second) : it->second;
  }
};
}  // namespace tests_support
}  // namespace timetable
