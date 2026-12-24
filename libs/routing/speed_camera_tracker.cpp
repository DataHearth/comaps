#include "routing/speed_camera_tracker.hpp"

#include "platform/location.hpp"

#include "geometry/mercator.hpp"
#include "geometry/parametrized_segment.hpp"

#include "base/math.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace routing
{
namespace
{
double constexpr kLookAheadM = 600.0;
double constexpr kMaxAngleToPathDeg = 45.0;
// GPS bearing is not reliable at a lower speed.
double constexpr kMinSpeedMpS = 0.7;
double constexpr kMaxLostTimeS = 3.0;
// Parallel roads may be closer to each other than kMatchRadiusM. The car leaves its path for another road that is
// closer by this distance for this time: a short GPS error is not enough.
double constexpr kCloserRoadM = 5.0;
double constexpr kMaxCloserRoadTimeS = 10.0;
double constexpr kForgetPassedCameraM = 100.0;
// Cameras closer to each other than this distance are one camera.
double constexpr kSameCameraDistanceM = 1.0;
}  // namespace

SpeedCameraTracker::SpeedCameraTracker(IRoadGraph const & graph, RoadTraitsFn traits, CamerasFn cameras)
  : m_graph(graph)
  , m_traits(std::move(traits))
  , m_getCameras(std::move(cameras))
{}

std::optional<CameraAhead> SpeedCameraTracker::Update(location::GpsInfo const & info)
{
  // Timestamps of platforms are not always monotonic.
  double const elapsedS = std::max(info.m_timestamp - m_timestampS, 0.0);
  m_timestampS = info.m_timestamp;

  bool const isStopped = info.HasSpeed() && info.m_speed < kMinSpeedMpS;
  if (isStopped || (!info.HasBearing() && !info.HasSpeed()))
    return m_camera;

  auto const point = mercator::FromLatLon(info.m_latitude, info.m_longitude);
  auto place = info.HasBearing() ? FindOnPath(point, info.m_bearing) : std::nullopt;

  std::optional<IRoadGraph::EdgeProjectionT> closerRoad;
  if (place && place->m_offsetM > kCloserRoadM)
  {
    closerRoad = MatchRoad(m_graph, point, info.m_bearing);
    if (closerRoad &&
        place->m_offsetM - mercator::DistanceOnEarth(point, closerRoad->second.GetPoint()) <= kCloserRoadM)
      closerRoad.reset();
  }
  // Because of GPS errors, some positions on the other road are near the path.
  m_closerRoadTimeS = std::max(m_closerRoadTimeS + (closerRoad ? elapsedS : -elapsedS), 0.0);
  if (m_closerRoadTimeS >= kMaxCloserRoadTimeS)
  {
    m_closerRoadTimeS = 0.0;
    SetPath({closerRoad->first});
    place = FindOnPath(point, info.m_bearing);
  }

  if (!place && info.HasBearing())
  {
    auto const road = MatchRoad(m_graph, point, info.m_bearing);
    // One position is not enough to leave the path, because it may be a GPS error.
    if (road && (m_path.empty() || m_isOnOtherRoad))
    {
      m_closerRoadTimeS = 0.0;
      SetPath({road->first});
      place = FindOnPath(point, info.m_bearing);
    }
    m_isOnOtherRoad = road.has_value();
  }

  if (!place)
  {
    m_lostTimeS += elapsedS;
    if (m_lostTimeS > kMaxLostTimeS)
      ForgetPath();
    if (m_camera)
    {
      m_camera->m_distanceM -= std::max(info.m_speed, 0.0) * elapsedS;
      if (m_camera->m_distanceM < 0)
      {
        m_passedCameras.push_back(m_camera->m_position);
        m_camera.reset();
      }
    }
    return m_camera;
  }

  m_lostTimeS = 0.0;
  m_isOnOtherRoad = false;

  for (auto const & camera : m_pathCameras)
    if (camera.m_distanceM < place->m_distanceM && !IsPassed(camera.m_position))
      m_passedCameras.push_back(camera.m_position);
  std::erase_if(m_passedCameras, [&point](m2::PointD const & camera)
  { return mercator::DistanceOnEarth(camera, point) > kForgetPassedCameraM; });

  double distanceM = place->m_distanceM;
  if (place->m_edgeIdx > 0)
  {
    distanceM -= place->m_edgeStartM;
    SetPath({m_path.begin() + place->m_edgeIdx, m_path.end()});
  }

  m_camera.reset();
  auto const next = std::ranges::find_if(m_pathCameras, [&](CameraAhead const & camera)
  { return camera.m_distanceM >= distanceM && !IsPassed(camera.m_position); });
  if (next != m_pathCameras.end() && next->m_distanceM - distanceM <= kLookAheadM)
  {
    m_camera = *next;
    m_camera->m_distanceM -= distanceM;
  }
  return m_camera;
}

void SpeedCameraTracker::Reset()
{
  ForgetPath();
  m_passedCameras.clear();
}

std::optional<SpeedCameraTracker::Place> SpeedCameraTracker::FindOnPath(m2::PointD const & point,
                                                                        double bearingDeg) const
{
  double const rad = math::DegToRad(bearingDeg);
  m2::PointD const direction(std::sin(rad), std::cos(rad));
  double const minCos = std::cos(math::DegToRad(kMaxAngleToPathDeg));

  std::optional<Place> place;
  double minDistanceM = kMatchRadiusM;
  double edgeStartM = 0.0;
  for (size_t i = 0; i < m_path.size(); ++i)
  {
    auto const & start = m_path[i].GetStartPoint();
    auto const & end = m_path[i].GetEndPoint();
    if (m2::DotProduct(direction, m_path[i].GetDirection().Normalize()) >= minCos)
    {
      auto const projection = m2::ParametrizedSegment<m2::PointD>(start, end).ClosestPointTo(point);
      double const distanceM = mercator::DistanceOnEarth(point, projection);
      if (distanceM < minDistanceM)
      {
        minDistanceM = distanceM;
        place = {i, edgeStartM, edgeStartM + mercator::DistanceOnEarth(start, projection), distanceM};
        // The path may end at a camera: the car has to go past the end to pass it.
        if (i + 1 == m_path.size() && m2::DotProduct(point - end, end - start) > 0)
          place->m_distanceM += distanceM;
      }
    }
    edgeStartM += mercator::DistanceOnEarth(start, end);
  }
  return place;
}

void SpeedCameraTracker::SetPath(std::vector<Edge> && start)
{
  double lookAheadM = kLookAheadM;
  for (size_t i = 1; i < start.size(); ++i)
    lookAheadM -= mercator::DistanceOnEarth(start[i].GetStartPoint(), start[i].GetEndPoint());

  auto const next = FollowRoad(m_graph, m_traits, start.back(), lookAheadM);
  m_path = std::move(start);
  m_path.insert(m_path.end(), next.begin() + 1, next.end());

  m_pathCameras.clear();
  double edgeStartM = 0.0;
  for (auto const & edge : m_path)
  {
    double const lengthM = mercator::DistanceOnEarth(edge.GetStartPoint(), edge.GetEndPoint());
    for (auto const & camera : m_getCameras(edge))
    {
      double const distanceM = edgeStartM + lengthM * camera.m_coef;
      // A camera on a point shared by two segments belongs to both of them.
      if (!m_pathCameras.empty() && distanceM - m_pathCameras.back().m_distanceM < kSameCameraDistanceM)
      {
        // kNoSpeedInfo is greater than any known limit.
        auto & maxSpeedKmH = m_pathCameras.back().m_maxSpeedKmH;
        maxSpeedKmH = std::min(maxSpeedKmH, camera.m_maxSpeedKmPH);
        continue;
      }
      m_pathCameras.emplace_back(distanceM, camera.m_maxSpeedKmPH,
                                 edge.GetStartPoint() + edge.GetDirection() * camera.m_coef);
    }
    edgeStartM += lengthM;
  }
}

void SpeedCameraTracker::ForgetPath()
{
  m_path.clear();
  m_pathCameras.clear();
  m_camera.reset();
  m_lostTimeS = 0.0;
  m_isOnOtherRoad = false;
}

bool SpeedCameraTracker::IsPassed(m2::PointD const & camera) const
{
  return std::ranges::any_of(m_passedCameras, [&camera](m2::PointD const & passed)
  { return mercator::DistanceOnEarth(passed, camera) < kSameCameraDistanceM; });
}
}  // namespace routing
