#include "routing/road_ahead.hpp"

#include "routing/index_router.hpp"
#include "routing/turns.hpp"

#include "coding/point_coding.hpp"

#include "geometry/mercator.hpp"

#include "base/math.hpp"
#include "base/stl_helpers.hpp"
#include "base/string_utils.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace routing
{
namespace
{
double constexpr kMatchRadiusM = 25.0;  // tune on-device

struct Exit
{
  Edge m_edge;
  RoadTraits m_traits;
  double m_angleDeg = 0.0;  // Absolute angle of the turn, 0 is straight on.
};

double GetTurnAngleDeg(Edge const & from, Edge const & to)
{
  return math::RadToDeg(
      std::abs(turns::PiMinusTwoVectorsAngle(from.GetEndPoint(), from.GetStartPoint(), to.GetEndPoint())));
}

std::vector<Edge> GetExits(IRoadGraph const & graph, Edge const & edge)
{
  auto const isSame = [](m2::PointD const & lhs, m2::PointD const & rhs)
  { return AlmostEqualAbs(lhs, rhs, kMwmPointAccuracy); };

  IRoadGraph::EdgeListT outgoing;
  graph.GetOutgoingEdges(edge.GetEndJunction(), outgoing);

  std::vector<Edge> exits;
  for (auto const & exit : outgoing)
  {
    // A U-turn or a zero-length segment, which mini-roundabouts have.
    if (isSame(exit.GetEndPoint(), edge.GetStartPoint()) || isSame(exit.GetEndPoint(), edge.GetEndPoint()))
      continue;

    // A road that crosses the border of a map is in both maps.
    if (std::ranges::none_of(exits,
                             [&](Edge const & other) { return isSame(exit.GetEndPoint(), other.GetEndPoint()); }))
      exits.push_back(exit);
  }
  return exits;
}

bool IsSameRoad(RoadTraits const & from, RoadTraits const & to)
{
  if (from.m_ref.empty())
    return !from.m_name.empty() && from.m_name == to.m_name;

  auto const refs = strings::Tokenize(from.m_ref, ";");
  return std::ranges::any_of(strings::Tokenize(to.m_ref, ";"),
                             [&refs](auto const & ref) { return base::IsExist(refs, ref); });
}

/// @return Nothing if it is not clear where the car goes after |edge|.
std::optional<Edge> ChooseExit(IRoadGraph const & graph, RoadTraitsFn const & traits, Edge const & edge)
{
  double constexpr kMaxSameRoadAngleDeg = 60.0;
  double constexpr kMaxStraightAngleDeg = 30.0;
  double constexpr kMinAngleToNextExitDeg = 30.0;

  std::vector<Exit> exits;
  for (auto const & exit : GetExits(graph, edge))
    exits.emplace_back(exit, traits(exit.GetFeatureId()), GetTurnAngleDeg(edge, exit));

  if (exits.empty() || std::ranges::any_of(exits, [](Exit const & exit) { return exit.m_traits.m_onRoundabout; }))
    return {};
  if (exits.size() == 1)
    return exits.front().m_edge;

  auto const current = traits(edge.GetFeatureId());
  auto const isSameRoad = [&](Exit const & exit)
  { return exit.m_angleDeg <= kMaxSameRoadAngleDeg && IsSameRoad(current, exit.m_traits); };
  if (std::ranges::count_if(exits, isSameRoad) == 1)
    return std::ranges::find_if(exits, isSameRoad)->m_edge;

  std::ranges::sort(exits, {}, &Exit::m_angleDeg);
  if (exits[0].m_angleDeg <= kMaxStraightAngleDeg &&
      exits[1].m_angleDeg - exits[0].m_angleDeg >= kMinAngleToNextExitDeg)
    return exits[0].m_edge;
  return {};
}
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

std::vector<Edge> FollowRoad(IRoadGraph const & graph, RoadTraitsFn const & traits, Edge const & start, double lengthM)
{
  std::vector<Edge> path = {start};
  double pathLengthM = 0.0;
  while (pathLengthM < lengthM)
  {
    auto const next = ChooseExit(graph, traits, path.back());
    if (!next)
      break;
    pathLengthM += mercator::DistanceOnEarth(next->GetStartPoint(), next->GetEndPoint());
    path.push_back(*next);
  }
  return path;
}
}  // namespace routing
