#pragma once

#include "timetable/timetable.hpp"

#include "geometry/latlon.hpp"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace timetable
{
class StopLocator
{
public:
  explicit StopLocator(Timetable const & tt);

  // Stops within |radiusM| meters, extended to every stop sharing their parent (and to the parent itself),
  // without duplicates, sorted by increasing distance.
  std::vector<StopIdx> FindNear(ms::LatLon const & point, double radiusM) const;

private:
  Timetable const & m_tt;
  std::unordered_map<uint64_t, std::vector<StopIdx>> m_cells;
  std::unordered_map<StopIdx, std::vector<StopIdx>> m_children;
};
}  // namespace timetable
