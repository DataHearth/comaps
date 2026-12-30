#include "map/pedestrian_walk_router.hpp"

#include "routing/index_router.hpp"

#include "geometry/mercator.hpp"
#include "geometry/point2d.hpp"

#include "base/assert.hpp"

#include <utility>

PedestrianWalkRouter::PedestrianWalkRouter(std::unique_ptr<routing::IndexRouter> router) : m_router(std::move(router))
{
  ASSERT(m_router->GetVehicleType() == routing::VehicleType::Pedestrian, ());
}

PedestrianWalkRouter::~PedestrianWalkRouter() = default;

std::vector<std::optional<uint32_t>> PedestrianWalkRouter::WalkTimes(ms::LatLon const & point,
                                                                     std::vector<ms::LatLon> const & stops,
                                                                     uint32_t maxSec, Direction direction,
                                                                     base::Cancellable const & cancellable)
{
  using routing::IndexRouter;
  std::vector<m2::PointD> points;
  points.reserve(stops.size());
  for (auto const & stop : stops)
    points.push_back(mercator::FromLatLon(stop));
  return m_router->CalculateWalkTimes(
      mercator::FromLatLon(point), points, maxSec,
      direction == Direction::FromPoint ? IndexRouter::WalkDirection::FromPoint : IndexRouter::WalkDirection::ToPoint,
      cancellable);
}

PedestrianWalkRouter::RouteAnswer PedestrianWalkRouter::Route(ms::LatLon const & from, ms::LatLon const & to,
                                                              uint32_t maxSec, base::Cancellable const & cancellable)
{
  auto route = m_router->CalculateWalkRoute(mercator::FromLatLon(from), mercator::FromLatLon(to), maxSec, cancellable);
  switch (route.m_status)
  {
    using enum routing::IndexRouter::WalkRoute::Status;
  case Found: return {RouteAnswer::Status::Found, {route.m_sec, route.m_distanceM, std::move(route.m_points)}};
  case NoMap: return {RouteAnswer::Status::NoMap};
  case NoWay: return {RouteAnswer::Status::NoWay};
  }
  UNREACHABLE();
}
