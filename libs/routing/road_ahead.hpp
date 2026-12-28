#pragma once

#include "routing/road_graph.hpp"

#include "indexer/feature_decl.hpp"

#include "geometry/point2d.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace routing
{
struct RoadTraits
{
  std::string m_name;
  std::string m_ref;
  bool m_onRoundabout = false;
};

using RoadTraitsFn = std::function<RoadTraits(FeatureID const &)>;

/// @return The closest road that goes along |bearingDeg| (14 degrees at most). It may be far from |point|, because the
/// graph of real maps gives all the roads of the index cells around |point|.
std::optional<IRoadGraph::EdgeProjectionT> FindRoadAlongBearing(IRoadGraph const & graph, m2::PointD const & point,
                                                                double bearingDeg);

double constexpr kMatchRadiusM = 25.0;  // tune on-device

/// Same as FindRoadAlongBearing(), but the road is less than |kMatchRadiusM| away from |point|.
std::optional<IRoadGraph::EdgeProjectionT> MatchRoad(IRoadGraph const & graph, m2::PointD const & point,
                                                     double bearingDeg);

/// @return The road that a car takes after |start|, the first edge is |start|. It finishes |lengthM| after the end of
/// |start|, or at the first junction where it is not clear which way the car goes.
std::vector<Edge> FollowRoad(IRoadGraph const & graph, RoadTraitsFn const & traits, Edge const & start, double lengthM);
}  // namespace routing
