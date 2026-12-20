#include "timetable/stop_locator.hpp"

#include "timetable/name_match.hpp"

#include "geometry/distance_on_sphere.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace timetable
{
namespace
{
double constexpr kCellDeg = 0.005;
double constexpr kMetersPerDegree = 111195.0;

int32_t CellCoord(double deg)
{
  return static_cast<int32_t>(std::floor(deg / kCellDeg));
}

uint64_t CellKey(int32_t latCell, int32_t lonCell)
{
  return (static_cast<uint64_t>(static_cast<uint32_t>(latCell)) << 32) | static_cast<uint32_t>(lonCell);
}
}  // namespace

StopLocator::StopLocator(Timetable const & tt) : m_tt(tt)
{
  auto const & stops = tt.Stops();
  for (StopIdx i = 0; i < stops.size(); ++i)
  {
    m_cells[CellKey(CellCoord(stops[i].m_pos.m_lat), CellCoord(stops[i].m_pos.m_lon))].push_back(i);
    if (stops[i].m_parent != kInvalidIdx)
      m_children[stops[i].m_parent].push_back(i);
  }
}

std::vector<StopIdx> StopLocator::FindNear(ms::LatLon const & point, double radiusM) const
{
  return Find(point, radiusM, [](StopIdx, double) { return true; });
}

std::vector<StopIdx> StopLocator::FindForMapObject(ms::LatLon const & point, std::string_view name,
                                                   double anyNameRadiusM, double sameNameRadiusM) const
{
  return Find(point, std::max(anyNameRadiusM, sameNameRadiusM), [&](StopIdx stop, double distanceM)
  {
    return distanceM <= anyNameRadiusM ||
           (distanceM <= sameNameRadiusM && AreNamesCompatible(name, m_tt.Stops()[stop].m_name));
  });
}

std::vector<StopIdx> StopLocator::Find(ms::LatLon const & point, double radiusM,
                                       std::function<bool(StopIdx, double)> const & accept) const
{
  auto const & stops = m_tt.Stops();
  double const latSpan = radiusM / kMetersPerDegree;
  double const lonSpan = latSpan / std::max(std::cos(point.m_lat * M_PI / 180), 1e-6);

  std::set<StopIdx> result;
  for (int32_t lat = CellCoord(point.m_lat - latSpan); lat <= CellCoord(point.m_lat + latSpan); ++lat)
  {
    for (int32_t lon = CellCoord(point.m_lon - lonSpan); lon <= CellCoord(point.m_lon + lonSpan); ++lon)
    {
      auto const it = m_cells.find(CellKey(lat, lon));
      if (it == m_cells.end())
        continue;
      for (StopIdx const stop : it->second)
      {
        double const distanceM = ms::DistanceOnEarth(point, stops[stop].m_pos);
        if (distanceM > radiusM || !accept(stop, distanceM))
          continue;
        StopIdx const group = stops[stop].m_parent == kInvalidIdx ? stop : stops[stop].m_parent;
        result.insert(group);
        auto const children = m_children.find(group);
        if (children != m_children.end())
          result.insert(children->second.begin(), children->second.end());
      }
    }
  }

  std::vector<std::pair<double, StopIdx>> byDistance;
  for (StopIdx const stop : result)
    byDistance.emplace_back(ms::DistanceOnEarth(point, stops[stop].m_pos), stop);
  std::sort(byDistance.begin(), byDistance.end());

  std::vector<StopIdx> sorted;
  sorted.reserve(byDistance.size());
  for (auto const & [dist, stop] : byDistance)
    sorted.push_back(stop);
  return sorted;
}
}  // namespace timetable
