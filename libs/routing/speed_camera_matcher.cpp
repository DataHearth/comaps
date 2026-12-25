#include "routing/speed_camera_matcher.hpp"

#include <algorithm>

namespace routing
{
namespace
{
double constexpr kMaxRoadDistanceM = 30.0;
double constexpr kMaxOppositeCos = -0.8;
}  // namespace

std::vector<size_t> ChooseCameraRoads(m2::PointD const & camera, std::vector<RoadNearCamera> const & roads)
{
  std::vector<size_t> closest;
  for (size_t i = 0; i < roads.size(); ++i)
    if (roads[i].m_distanceM <= kMaxRoadDistanceM)
      closest.push_back(i);
  if (closest.empty())
    return {};

  std::ranges::stable_sort(closest, {}, [&roads](size_t i) { return roads[i].m_distanceM; });
  auto const major = std::ranges::find_if(closest, [&roads](size_t i) { return !roads[i].m_isMinor; });
  size_t const chosen = major != closest.end() ? *major : closest.front();

  auto const & road = roads[chosen];
  if (!road.m_isOneWay)
    return {chosen};

  auto const opposite = std::ranges::find_if(closest, [&](size_t i)
  {
    auto const & other = roads[i];
    return other.m_isOneWay && other.m_type == road.m_type && other.m_layer == road.m_layer &&
           m2::DotProduct(other.m_direction, road.m_direction) < kMaxOppositeCos &&
           m2::DotProduct(other.m_projection - camera, road.m_projection - camera) < 0.0;
  });
  if (opposite == closest.end())
    return {chosen};
  return {chosen, *opposite};
}
}  // namespace routing
