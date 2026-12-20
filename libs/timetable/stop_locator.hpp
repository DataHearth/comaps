#pragma once

#include "timetable/timetable.hpp"

#include "geometry/latlon.hpp"

#include <cstdint>
#include <functional>
#include <string_view>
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

  // Stops within |anyNameRadiusM|, plus stops within |sameNameRadiusM| whose name is compatible with |name|;
  // both sets extended to parents and siblings like FindNear, without duplicates, sorted by distance.
  std::vector<StopIdx> FindForMapObject(ms::LatLon const & point, std::string_view name, double anyNameRadiusM,
                                        double sameNameRadiusM) const;

private:
  // Stops within |radiusM| for which |accept|(stop, distance) holds, extended and sorted like FindNear.
  std::vector<StopIdx> Find(ms::LatLon const & point, double radiusM,
                            std::function<bool(StopIdx, double)> const & accept) const;

  Timetable const & m_tt;
  std::unordered_map<uint64_t, std::vector<StopIdx>> m_cells;
  std::unordered_map<StopIdx, std::vector<StopIdx>> m_children;
};
}  // namespace timetable
