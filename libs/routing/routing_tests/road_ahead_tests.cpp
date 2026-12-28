#include "testing/testing.hpp"

#include "routing/road_ahead.hpp"

#include "routing/routing_tests/road_graph_builder.hpp"

#include "base/math.hpp"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace road_ahead_tests
{
using namespace routing;
using namespace routing_test;

UNIT_TEST(MatchRoad_PicksRoadAlongBearing)
{
  OnewayRoadGraphMockSource graph;
  graph.AddRoad({PointInMeters(-100, 0), PointInMeters(0, 0), PointInMeters(100, 0)});
  graph.AddRoad({PointInMeters(0, -100), PointInMeters(0, 0), PointInMeters(0, 100)});

  auto const east = MatchRoad(graph, PointInMeters(5, 5), 90);
  TEST(east, ());
  TEST_EQUAL(east->first.GetFeatureId(), MakeTestFeatureID(0), ());
  TEST(east->first.IsForward(), ());

  auto const north = MatchRoad(graph, PointInMeters(5, 5), 0);
  TEST(north, ());
  TEST_EQUAL(north->first.GetFeatureId(), MakeTestFeatureID(1), ());
  TEST(north->first.IsForward(), ());
}

UNIT_TEST(MatchRoad_OnewayAgainstBearing)
{
  OnewayRoadGraphMockSource graph;
  graph.AddRoad({PointInMeters(0, 0), PointInMeters(100, 0)}, false /* bidirectional */);

  TEST(MatchRoad(graph, PointInMeters(50, 5), 90), ());
  TEST(!MatchRoad(graph, PointInMeters(50, 5), 270), ());
}

UNIT_TEST(MatchRoad_TooFar)
{
  OnewayRoadGraphMockSource graph;
  graph.AddRoad({PointInMeters(0, 0), PointInMeters(100, 0)});

  TEST(MatchRoad(graph, PointInMeters(50, 20), 90), ());
  TEST(!MatchRoad(graph, PointInMeters(50, 40), 90), ());
}

/// @return Point |lengthM| meters away from (0, 0), after a left turn of |angleDeg| for a car that goes to the east.
m2::PointD AfterTurn(double angleDeg, double lengthM = 100)
{
  double const rad = math::DegToRad(angleDeg);
  return PointInMeters(lengthM * std::cos(rad), lengthM * std::sin(rad));
}

/// Follows |graph| from the road 0, that goes to the east and finishes in (0, 0).
std::vector<uint32_t> Follow(OnewayRoadGraphMockSource const & graph, double lengthM = 50)
{
  auto const start = MatchRoad(graph, PointInMeters(-50, 0), 90);
  TEST(start, ());

  std::vector<uint32_t> roads;
  for (auto const & edge :
       FollowRoad(graph, [&graph](FeatureID const & id) { return graph.GetTraits(id); }, start->first, lengthM))
    roads.push_back(edge.GetFeatureId().m_index);
  return roads;
}

RoadTraits Name(std::string const & name)
{
  return {name, ""};
}

RoadTraits Ref(std::string const & ref)
{
  return {"", ref};
}

using Roads = std::vector<uint32_t>;

UNIT_TEST(FollowRoad_SameRefThroughJunction)
{
  OnewayRoadGraphMockSource graph;
  graph.AddRoad({PointInMeters(-100, 0), PointInMeters(0, 0)}, true, Ref("D10"));
  graph.AddRoad({PointInMeters(0, 0), AfterTurn(0)});
  graph.AddRoad({PointInMeters(0, 0), AfterTurn(40)}, true, Ref("D10"));
  TEST_EQUAL(Follow(graph), Roads({0, 2}), ());
}

UNIT_TEST(FollowRoad_SameNameWithoutRef)
{
  OnewayRoadGraphMockSource graph;
  graph.AddRoad({PointInMeters(-100, 0), PointInMeters(0, 0)}, true, Name("Rue A"));
  graph.AddRoad({AfterTurn(200), PointInMeters(0, 0), AfterTurn(20)}, true, Name("Rue B"));
  graph.AddRoad({PointInMeters(0, 0), AfterTurn(40)}, true, Name("Rue A"));
  TEST_EQUAL(Follow(graph), Roads({0, 2}), ());
}

UNIT_TEST(FollowRoad_OneOfSeveralRefs)
{
  OnewayRoadGraphMockSource graph;
  graph.AddRoad({PointInMeters(-100, 0), PointInMeters(0, 0)}, true, Ref("D10;D20"));
  graph.AddRoad({PointInMeters(0, 0), AfterTurn(0)}, true, Ref("D2"));
  graph.AddRoad({PointInMeters(0, 0), AfterTurn(40)}, true, Ref("D20"));
  TEST_EQUAL(Follow(graph), Roads({0, 2}), ());
}

UNIT_TEST(FollowRoad_StraightWhenUnnamed)
{
  OnewayRoadGraphMockSource graph;
  graph.AddRoad({PointInMeters(-100, 0), PointInMeters(0, 0)});
  graph.AddRoad({PointInMeters(0, 0), AfterTurn(90)});
  graph.AddRoad({PointInMeters(0, 0), AfterTurn(5)});
  TEST_EQUAL(Follow(graph), Roads({0, 2}), ());
}

UNIT_TEST(FollowRoad_StopsAtFork)
{
  OnewayRoadGraphMockSource graph;
  graph.AddRoad({PointInMeters(-100, 0), PointInMeters(0, 0)});
  graph.AddRoad({PointInMeters(0, 0), AfterTurn(15)});
  graph.AddRoad({PointInMeters(0, 0), AfterTurn(-15)});
  TEST_EQUAL(Follow(graph), Roads({0}), ());
}

UNIT_TEST(FollowRoad_StopsAtRoundabout)
{
  OnewayRoadGraphMockSource graph;
  graph.AddRoad({PointInMeters(-100, 0), PointInMeters(0, 0)}, true, Ref("D10"));
  graph.AddRoad(
      {PointInMeters(0, 0), PointInMeters(20, -20), PointInMeters(40, 0), PointInMeters(20, 20), PointInMeters(0, 0)},
      false /* bidirectional */, {"", "D10", true /* onRoundabout */});
  TEST_EQUAL(Follow(graph), Roads({0}), ());
}

UNIT_TEST(FollowRoad_MotorwayExit)
{
  OnewayRoadGraphMockSource graph;
  graph.AddRoad({PointInMeters(-100, 0), PointInMeters(0, 0)}, false /* bidirectional */, Ref("A6"));
  graph.AddRoad({PointInMeters(0, 0), AfterTurn(-10)}, false /* bidirectional */);
  graph.AddRoad({PointInMeters(0, 0), AfterTurn(0)}, false /* bidirectional */, Ref("A6"));
  TEST_EQUAL(Follow(graph), Roads({0, 2}), ());
}

UNIT_TEST(FollowRoad_DeadEndAndUTurn)
{
  OnewayRoadGraphMockSource graph;
  graph.AddRoad({PointInMeters(-100, 0), PointInMeters(0, 0)});
  TEST_EQUAL(Follow(graph), Roads({0}), ());
}

UNIT_TEST(FollowRoad_Length)
{
  OnewayRoadGraphMockSource graph;
  graph.AddRoad({PointInMeters(-100, 0), PointInMeters(0, 0), PointInMeters(100, 0), PointInMeters(200, 0),
                 PointInMeters(300, 0), PointInMeters(400, 0)});
  TEST_EQUAL(Follow(graph, 250), Roads({0, 0, 0, 0}), ());
}

UNIT_TEST(FollowRoad_RoadInTwoMaps)
{
  OnewayRoadGraphMockSource graph;
  graph.AddRoad({PointInMeters(-100, 0), PointInMeters(0, 0)});
  graph.AddRoad({PointInMeters(-100, 0), PointInMeters(0, 0)});
  graph.AddRoad({PointInMeters(0, 0), AfterTurn(20)});
  graph.AddRoad({PointInMeters(0, 0), AfterTurn(20)});
  TEST_EQUAL(Follow(graph), Roads({0, 2}), ());
}

UNIT_TEST(FollowRoad_ZeroLengthSegment)
{
  OnewayRoadGraphMockSource graph;
  graph.AddRoad({PointInMeters(-100, 0), PointInMeters(0, 0)});
  graph.AddRoad({PointInMeters(0, 0), PointInMeters(0, 0), AfterTurn(40)});
  TEST_EQUAL(Follow(graph), Roads({0, 1}), ());
}
}  // namespace road_ahead_tests
