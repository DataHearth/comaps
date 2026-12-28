#pragma once

#include "routing/road_ahead.hpp"
#include "routing/road_graph.hpp"
#include "routing/route.hpp"
#include "routing/speed_camera.hpp"

#include "geometry/point2d.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace location
{
class GpsInfo;
}  // namespace location

namespace routing
{
struct CameraAhead
{
  double m_distanceM = 0.0;
  uint8_t m_maxSpeedKmH = SpeedCameraOnRoute::kNoSpeedInfo;
  m2::PointD m_position;
};

/// Finds the next speed camera on the road that the car follows, without a route.
class SpeedCameraTracker
{
public:
  using CamerasFn = std::function<std::vector<RouteSegment::SpeedCamera>(Edge const &)>;

  SpeedCameraTracker(IRoadGraph const & graph, RoadTraitsFn traits, CamerasFn cameras);

  /// @return The next camera, if it is at most 600 meters ahead.
  std::optional<CameraAhead> Update(location::GpsInfo const & info);

  void Reset();

private:
  struct Place
  {
    size_t m_edgeIdx = 0;
    double m_edgeStartM = 0.0;  // From the beginning of |m_path|.
    double m_distanceM = 0.0;   // From the beginning of |m_path|.
    double m_offsetM = 0.0;     // From the car to |m_path|.
  };

  std::optional<Place> FindOnPath(m2::PointD const & point, double bearingDeg) const;
  /// Follows the road after |start|, the edges that are already known.
  void SetPath(std::vector<Edge> && start);
  void ForgetPath();
  bool IsPassed(m2::PointD const & camera) const;

  IRoadGraph const & m_graph;
  RoadTraitsFn const m_traits;
  CamerasFn const m_getCameras;

  // The road ahead of the car. The car is on the first edge.
  std::vector<Edge> m_path;
  // Cameras on |m_path|, with distances from its beginning.
  std::vector<CameraAhead> m_pathCameras;
  // Passed cameras that are still near the car.
  std::vector<m2::PointD> m_passedCameras;

  std::optional<CameraAhead> m_camera;

  double m_timestampS = 0.0;
  // Time since the car left |m_path|.
  double m_lostTimeS = 0.0;
  // Time with another road closer to the car than |m_path|, minus the time without it.
  double m_closerRoadTimeS = 0.0;
  // The last position is not on |m_path|, but on another road.
  bool m_isOnOtherRoad = false;
};
}  // namespace routing
