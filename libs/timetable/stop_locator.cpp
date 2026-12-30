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
using Cell = std::pair<uint64_t, StopIdx>;
using Child = std::pair<StopIdx, StopIdx>;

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
  m_cells.reserve(tt.StopCount());
  for (StopIdx i = 0; i < tt.StopCount(); ++i)
  {
    m_cells.emplace_back(CellKey(CellCoord(tt.StopPos(i).m_lat), CellCoord(tt.StopPos(i).m_lon)), i);
    if (tt.StopParent(i) != kInvalidIdx)
      m_children.emplace_back(tt.StopParent(i), i);
  }
  std::sort(m_cells.begin(), m_cells.end());
  std::sort(m_children.begin(), m_children.end());
  m_children.shrink_to_fit();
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
           (distanceM <= sameNameRadiusM && AreNamesCompatible(name, m_tt.StopName(stop)));
  });
}

std::vector<StopIdx> StopLocator::Find(ms::LatLon const & point, double radiusM,
                                       std::function<bool(StopIdx, double)> const & accept) const
{
  double const latSpan = radiusM / kMetersPerDegree;
  double const lonSpan = latSpan / std::max(std::cos(point.m_lat * M_PI / 180), 1e-6);

  std::set<StopIdx> result;
  for (int32_t lat = CellCoord(point.m_lat - latSpan); lat <= CellCoord(point.m_lat + latSpan); ++lat)
  {
    for (int32_t lon = CellCoord(point.m_lon - lonSpan); lon <= CellCoord(point.m_lon + lonSpan); ++lon)
    {
      for (auto const & [cell, stop] : std::ranges::equal_range(m_cells, CellKey(lat, lon), {}, &Cell::first))
      {
        double const distanceM = ms::DistanceOnEarth(point, m_tt.StopPos(stop));
        if (distanceM > radiusM || !accept(stop, distanceM))
          continue;
        StopIdx const group = m_tt.StopParent(stop) == kInvalidIdx ? stop : m_tt.StopParent(stop);
        result.insert(group);
        for (auto const & [parent, child] : std::ranges::equal_range(m_children, group, {}, &Child::first))
          result.insert(child);
      }
    }
  }

  std::vector<std::pair<double, StopIdx>> byDistance;
  for (StopIdx const stop : result)
    byDistance.emplace_back(ms::DistanceOnEarth(point, m_tt.StopPos(stop)), stop);
  std::sort(byDistance.begin(), byDistance.end());

  std::vector<StopIdx> sorted;
  sorted.reserve(byDistance.size());
  for (auto const & [dist, stop] : byDistance)
    sorted.push_back(stop);
  return sorted;
}
}  // namespace timetable
