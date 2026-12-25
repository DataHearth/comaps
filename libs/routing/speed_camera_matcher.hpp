#pragma once

#include "routing/speed_camera_ser_des.hpp"

#include "routing_common/vehicle_model.hpp"

#include "geometry/point2d.hpp"

#include <cstddef>
#include <vector>

namespace routing
{
struct RoadNearCamera
{
  SegmentCoord m_segment;
  double m_coef = 0.0;       // From the beginning of the segment.
  double m_distanceM = 0.0;  // From the camera to the road.
  m2::PointD m_projection;   // Of the camera on the road.
  m2::PointD m_direction;    // Unit vector along the segment.
  bool m_isOneWay = false;
  bool m_isMinor = false;  // A track or a service road.
  int m_layer = 0;
  HighwayType m_type{};
};

/// @return Indices of |roads| where the camera should be announced: the closest road, and the opposite carriageway
/// if the camera is between the two. Empty if all the roads are too far.
std::vector<size_t> ChooseCameraRoads(m2::PointD const & camera, std::vector<RoadNearCamera> const & roads);
}  // namespace routing
