#pragma once

#include "timetable/journey_planner.hpp"

#include "geometry/latlon.hpp"

#include "base/cancellable.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace routing
{
class IndexRouter;
}

// The streets of the maps on the device. Made for one search: until it goes away it holds the maps it has read, even if
// they are updated or deleted meanwhile, and avoids the roads that the settings told it to avoid at first.
class PedestrianWalkRouter : public timetable::WalkRouter
{
public:
  // |router| is a pedestrian one.
  explicit PedestrianWalkRouter(std::unique_ptr<routing::IndexRouter> router);
  ~PedestrianWalkRouter() override;

  std::vector<std::optional<uint32_t>> WalkTimes(ms::LatLon const & point, std::vector<ms::LatLon> const & stops,
                                                 uint32_t maxSec, Direction direction,
                                                 base::Cancellable const & cancellable) override;
  RouteAnswer Route(ms::LatLon const & from, ms::LatLon const & to, uint32_t maxSec,
                    base::Cancellable const & cancellable) override;

private:
  std::unique_ptr<routing::IndexRouter> m_router;
};
