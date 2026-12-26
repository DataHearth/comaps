#include "routing/speed_camera_matcher.hpp"

#include "routing/index_graph_loader.hpp"
#include "routing/routing_helpers.hpp"

#include "routing_common/car_model.hpp"

#include "indexer/data_source.hpp"
#include "indexer/feature.hpp"
#include "indexer/feature_data.hpp"
#include "indexer/ftypes_matcher.hpp"
#include "indexer/scales.hpp"

#include "geometry/mercator.hpp"
#include "geometry/parametrized_segment.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <tuple>
#include <utility>

#include "3party/ankerl/unordered_dense.h"

namespace routing
{
namespace
{
double constexpr kMinParallelCos = 0.8;
double constexpr kMaxOnRoadDistanceM = 0.5;
// The first scale where maps have cameras. Reading a whole map at the upper scale is much slower.
int constexpr kCameraScale = 13;

// The generator looks for the road of a camera in a square of 10 m around it. Maps have rounded coordinates.
double constexpr kMaxCameraToEntryM = 10.5;

// Cameras closer to each other than this distance are one camera.
double constexpr kDuplicateCameraDistanceM = 1.0;

// The distance is greater than the length of the road that SpeedCameraTracker looks at, so the next roads need no other
// reading.
double constexpr kReadRadiusM = 1000.0;

double constexpr kMaxDouble = std::numeric_limits<double>::max();

struct Camera
{
  m2::PointD m_point;
  std::vector<RoadNearCamera> m_roads;
  bool m_isOnRoad = false;
  // The entry of the map for this camera is on the closest road, near the projection of the camera: the distance to the
  // road, the distance to the projection, the limit.
  std::tuple<double, double, uint8_t> m_entry{kMaxDouble, kMaxDouble, SpeedCameraOnRoute::kNoSpeedInfo};
};

/// A slip road is as important as its main road.
int GetImportance(HighwayType type)
{
  switch (type)
  {
  case HighwayType::HighwayMotorway:
  case HighwayType::HighwayMotorwayLink: return 5;
  case HighwayType::HighwayTrunk:
  case HighwayType::HighwayTrunkLink: return 4;
  case HighwayType::HighwayPrimary:
  case HighwayType::HighwayPrimaryLink: return 3;
  case HighwayType::HighwaySecondary:
  case HighwayType::HighwaySecondaryLink: return 2;
  case HighwayType::HighwayTertiary:
  case HighwayType::HighwayTertiaryLink: return 1;
  default: return 0;
  }
}

bool IsSlipRoad(HighwayType type)
{
  switch (type)
  {
  case HighwayType::HighwayMotorwayLink:
  case HighwayType::HighwayTrunkLink:
  case HighwayType::HighwayPrimaryLink:
  case HighwayType::HighwaySecondaryLink:
  case HighwayType::HighwayTertiaryLink: return true;
  default: return false;
  }
}

/// @return True if a camera that is almost as close to both roads is on |road|, not on |other|.
bool IsBiggerRoad(RoadNearCamera const & road, RoadNearCamera const & other)
{
  if (road.m_isMinor || IsSlipRoad(road.m_type))
    return false;
  int const importance = GetImportance(road.m_type);
  int const otherImportance = GetImportance(other.m_type);
  return importance > otherImportance || (importance == otherImportance && IsSlipRoad(other.m_type));
}

RoadNearCamera GetRoadNearCamera(FeatureType & ft, m2::PointD const & camera)
{
  RoadNearCamera road;
  road.m_isOneWay = ftypes::IsOneWayChecker::Instance()(ft);
  road.m_layer = ft.GetLayer();

  double minSquaredDistance = kMaxDouble;
  for (uint32_t i = 0; i + 1 < ft.GetPointsCount(); ++i)
  {
    auto const & start = ft.GetPoint(i);
    auto const & end = ft.GetPoint(i + 1);
    // Mini-roundabouts have zero-length segments.
    if (start == end)
      continue;

    auto const projection = m2::ParametrizedSegment<m2::PointD>(start, end).ClosestPointTo(camera);
    double const squaredDistance = projection.SquaredLength(camera);
    if (squaredDistance >= minSquaredDistance)
      continue;

    minSquaredDistance = squaredDistance;
    road.m_segment = {ft.GetID().m_index, i};
    road.m_coef = mercator::DistanceOnEarth(start, projection) / mercator::DistanceOnEarth(start, end);
    road.m_projection = projection;
    road.m_direction = (end - start).Normalize();
  }
  road.m_distanceM = mercator::DistanceOnEarth(camera, road.m_projection);
  return road;
}
}  // namespace

std::vector<size_t> ChooseCameraRoads(m2::PointD const & camera, std::vector<RoadNearCamera> const & roads)
{
  std::vector<size_t> closest;
  for (size_t i = 0; i < roads.size(); ++i)
    if (roads[i].m_distanceM <= kMaxCameraToRoadM)
      closest.push_back(i);
  if (closest.empty())
    return {};

  std::ranges::stable_sort(closest, {}, [&roads](size_t i) { return roads[i].m_distanceM; });
  auto const major = std::ranges::find_if(closest, [&roads](size_t i) { return !roads[i].m_isMinor; });
  size_t chosen = major != closest.end() ? *major : closest.front();
  if (major != closest.end())
  {
    double const maxDistanceM = roads[chosen].m_distanceM + kSameDistanceToCameraM;
    for (size_t i : closest)
      if (roads[i].m_distanceM <= maxDistanceM && IsBiggerRoad(roads[i], roads[chosen]))
        chosen = i;
  }

  auto const & road = roads[chosen];
  if (!road.m_isOneWay)
    return {chosen};

  // The first parallel road on the other side of the camera. A carriageway behind it is not opposite to the road.
  auto const next = std::ranges::find_if(closest, [&](size_t i)
  {
    auto const & other = roads[i];
    return other.m_isMinor == road.m_isMinor && other.m_layer == road.m_layer &&
           std::abs(m2::DotProduct(other.m_direction, road.m_direction)) > kMinParallelCos &&
           m2::DotProduct(other.m_projection - camera, road.m_projection - camera) < 0.0;
  });
  if (next == closest.end())
    return {chosen};

  auto const & other = roads[*next];
  if (!other.m_isOneWay || other.m_type != road.m_type || m2::DotProduct(other.m_direction, road.m_direction) > 0.0)
    return {chosen};
  return {chosen, *next};
}

SpeedCamerasMapT LoadSpeedCameras(DataSource const & dataSource, MwmSet::MwmHandle const & handle,
                                  m2::RectD const & rect)
{
  SpeedCamerasMapT entries;
  (void)ReadSpeedCamsFromMwm(*handle.GetValue(), entries);

  std::vector<Camera> cameras;
  dataSource.ForEachInRectForMWM([&](FeatureType & ft)
  {
    if (ft.GetGeomType() == feature::GeomType::Point && ftypes::IsSpeedCamChecker::Instance()(ft) &&
        rect.IsPointInside(ft.GetCenter()))
      cameras.emplace_back().m_point = ft.GetCenter();
  }, rect, kCameraScale, handle.GetId());

  // For each entry, the distance to the closest camera and its index in |cameras|.
  ankerl::unordered_dense::map<RouteSegment::SpeedCamera const *, std::pair<double, size_t>> closestCameras;
  for (size_t i = 0; i < cameras.size(); ++i)
  {
    auto & camera = cameras[i];
    auto const roadsRect = mercator::RectByCenterXYAndSizeInMeters(camera.m_point, kMaxCameraToRoadM);
    auto const entryRect = mercator::RectByCenterXYAndSizeInMeters(camera.m_point, kMaxCameraToEntryM);
    dataSource.ForEachInRectForMWM([&](FeatureType & ft)
    {
      feature::TypesHolder const types(ft);
      if (ft.GetGeomType() != feature::GeomType::Line || !IsCarRoad(types))
        return;

      ft.ParseGeometry(FeatureType::BEST_GEOMETRY);
      auto road = GetRoadNearCamera(ft, camera.m_point);
      uint32_t const featureId = ft.GetID().m_index;
      for (auto it = entries.lower_bound({featureId, 0}); it != entries.end() && it->first.GetFeatureId() == featureId;
           ++it)
      {
        auto const & start = ft.GetPoint(it->first.GetPointId());
        auto const & end = ft.GetPoint(it->first.GetPointId() + 1);
        for (auto const & entry : it->second)
        {
          auto const position = start + (end - start) * entry.m_coef;
          double const distanceM = mercator::DistanceOnEarth(camera.m_point, position);
          if (distanceM > kMaxCameraToRoadM)
            continue;

          auto const [closest, isNew] = closestCameras.try_emplace(&entry, distanceM, i);
          if (!isNew)
            closest->second = std::min(closest->second, {distanceM, i});
          camera.m_isOnRoad |= distanceM < kMaxOnRoadDistanceM;
          if (!entryRect.IsPointInside(position))
            continue;

          double const toProjectionM = mercator::DistanceOnEarth(road.m_projection, position);
          camera.m_entry =
              std::min(camera.m_entry,
                       {road.m_distanceM, std::max(toProjectionM, kDuplicateCameraDistanceM), entry.m_maxSpeedKmPH});
        }
      }

      // Some paths where cars are allowed have no type for cars.
      if (auto const type = CarModel::AllLimitsInstance().GetHighwayType(types))
      {
        road.m_type = *type;
        road.m_isMinor = type == HighwayType::HighwayTrack || type == HighwayType::HighwayService;
        camera.m_roads.push_back(road);
      }
    }, roadsRect, scales::GetUpperScale(), handle.GetId());
  }

  SpeedCamerasMapT result;
  std::vector<RoadNearCamera const *> announcedRoads;
  auto const announce = [&](RoadNearCamera const & road, Camera const & camera)
  {
    result[road.m_segment].emplace_back(road.m_coef, std::get<uint8_t>(camera.m_entry));
    announcedRoads.push_back(&road);
  };

  std::vector<bool> isMoved(cameras.size());
  std::vector<std::pair<RoadNearCamera const *, Camera const *>> oppositeRoads;
  for (size_t i = 0; i < cameras.size(); ++i)
  {
    auto const & camera = cameras[i];
    if (camera.m_isOnRoad)
      continue;
    auto const chosen = ChooseCameraRoads(camera.m_point, camera.m_roads);
    if (chosen.empty())
      continue;

    isMoved[i] = true;
    announce(camera.m_roads[chosen.front()], camera);
    if (chosen.size() > 1)
      oppositeRoads.emplace_back(&camera.m_roads[chosen.back()], &camera);
  }

  for (auto const & [road, camera] : oppositeRoads)
  {
    auto const isNear = [&road](RoadNearCamera const * other)
    {
      return other->m_segment.GetFeatureId() == road->m_segment.GetFeatureId() &&
             mercator::DistanceOnEarth(other->m_projection, road->m_projection) < kMinCameraGapM;
    };
    if (std::ranges::none_of(announcedRoads, isNear))
      announce(*road, *camera);
  }

  for (auto const & [segment, segmentEntries] : entries)
    for (auto const & entry : segmentEntries)
    {
      auto const closest = closestCameras.find(&entry);
      if (closest == closestCameras.end() || !isMoved[closest->second.second])
        result[segment].push_back(entry);
    }
  return result;
}

std::vector<RouteSegment::SpeedCamera> SpeedCamerasNearRoad::Get(DataSource const & dataSource,
                                                                 MwmSet::MwmHandle const & handle,
                                                                 SegmentCoord const & segment, m2::PointD const & start,
                                                                 m2::PointD const & end, bool isForward)
{
  auto const getRectAround = [&start, &end](double sizeM)
  {
    auto rect = mercator::RectByCenterXYAndSizeInMeters(start, sizeM);
    rect.Add(mercator::RectByCenterXYAndSizeInMeters(end, sizeM));
    return rect;
  };

  // A camera of the segment can be left out because of another one that is farther.
  if (!m_rect.IsRectInside(getRectAround(kMaxCameraToRoadM + kMinCameraGapM)))
  {
    m_rect = getRectAround(kReadRadiusM);
    m_cameras = LoadSpeedCameras(dataSource, handle, m_rect);
  }

  auto const it = m_cameras.find(segment);
  if (it == m_cameras.end())
    return {};
  return GetCamerasAlongSegment(it->second, isForward);
}
}  // namespace routing
