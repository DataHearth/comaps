#pragma once

#include "geometry/latlon.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace timetable
{
struct FittedShape
{
  std::vector<ms::LatLon> m_points;
  // Index in m_points of each stop, not decreasing.
  std::vector<uint32_t> m_stopPoints;
};

// Cuts |shape| at the projection of each stop, in order, then simplifies each piece to |toleranceM|. What lies before
// the first stop and after the last one is dropped. nullopt when the stops cannot all be projected in order within
// 500 m, or when the shape passes near them too many times: the pattern is then drawn straight.
std::optional<FittedShape> FitShape(std::span<ms::LatLon const> shape, std::span<ms::LatLon const> stops,
                                    double toleranceM = 5.0);
}  // namespace timetable
