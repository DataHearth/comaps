#include "routing/road_ahead.hpp"

#include "routing/index_router.hpp"

#include "geometry/mercator.hpp"

#include "base/math.hpp"

#include <cmath>
#include <limits>
#include <vector>

namespace routing
{
namespace
{
double constexpr kMatchRadiusM = 25.0;  // tune on-device
}  // namespace

std::optional<IRoadGraph::EdgeProjectionT> FindRoadAlongBearing(IRoadGraph const & graph, m2::PointD const & point,
                                                                double bearingDeg)
{
  double const rad = math::DegToRad(bearingDeg);  // bearing: clockwise from north
  m2::PointD const direction(std::sin(rad), std::cos(rad));

  std::vector<IRoadGraph::EdgeProjectionT> candidates;
  graph.FindClosestEdges(mercator::RectByCenterXYAndSizeInMeters(point, kMatchRadiusM), 4, candidates);

  // Same selection as IndexRouter::PointsOnEdgesSnapping::FindClosestCodirectionalEdge (private there).
  IndexRouter::BestEdgeComparator cmp(point, direction);
  std::optional<IRoadGraph::EdgeProjectionT> best;
  double bestDist = std::numeric_limits<double>::max();
  for (auto const & c : candidates)
  {
    if (!cmp.IsAlmostCodirectional(c.first))
      continue;
    double const d = cmp.GetSquaredDist(c.first);
    if (d < bestDist)
    {
      bestDist = d;
      best = c;
    }
  }
  return best;
}

std::optional<IRoadGraph::EdgeProjectionT> MatchRoad(IRoadGraph const & graph, m2::PointD const & point,
                                                     double bearingDeg)
{
  auto const road = FindRoadAlongBearing(graph, point, bearingDeg);
  if (road && mercator::DistanceOnEarth(point, road->second.GetPoint()) < kMatchRadiusM)
    return road;
  return {};
}
}  // namespace routing
