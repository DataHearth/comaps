#pragma once

#include "routing/speed_camera_ser_des.hpp"

#include "routing_common/vehicle_model.hpp"

#include "indexer/mwm_set.hpp"

#include "geometry/point2d.hpp"
#include "geometry/rect2d.hpp"

#include <cstddef>
#include <vector>

class DataSource;

namespace routing
{
/// A camera is not announced on a road that is farther away.
double constexpr kMaxCameraToRoadM = 30.0;

/// A camera between two carriageways is not announced on the farther one if this one has another camera at less than
/// this distance, the shortest one that the voice says: there is often a camera for each carriageway.
double constexpr kMinCameraGapM = 50.0;

/// A camera is on the biggest of the roads that are farther than the closest one by less than this distance: maps are
/// not precise enough to tell a motorway from the lane that runs along it. Compared with the roads that the French
/// government gives for its cameras, a shorter distance leaves more of them on a wrong road, and 8 m moves one away
/// from the right one.
double constexpr kSameDistanceToCameraM = 5.0;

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

/// @return Indices of |roads| where the camera should be announced: the closest road, but see kSameDistanceToCameraM,
/// and the opposite carriageway if the camera is between the two. Empty if all the roads are too far.
std::vector<size_t> ChooseCameraRoads(m2::PointD const & camera, std::vector<RoadNearCamera> const & roads);

/// @return Cameras of the map |handle|. The ones that the map shows inside |rect| are on the roads that
/// ChooseCameraRoads() gives, but see kMinCameraGapM. The others, or the ones that are a point of a road, are where the
/// map puts them.
SpeedCamerasMapT LoadSpeedCameras(DataSource const & dataSource, MwmSet::MwmHandle const & handle,
                                  m2::RectD const & rect);

/// Reads the cameras of one map around a road that is followed, because reading a whole map is slow.
class SpeedCamerasNearRoad
{
public:
  /// @return Cameras along |segment|, in the direction of the route. |start| and |end| are its ends.
  std::vector<RouteSegment::SpeedCamera> Get(DataSource const & dataSource, MwmSet::MwmHandle const & handle,
                                             SegmentCoord const & segment, m2::PointD const & start,
                                             m2::PointD const & end, bool isForward);

private:
  m2::RectD m_rect;
  SpeedCamerasMapT m_cameras;
};
}  // namespace routing
