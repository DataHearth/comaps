#include "testing/testing.hpp"

#include "routing/road_ahead.hpp"

#include "routing/routing_tests/road_graph_builder.hpp"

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
}  // namespace road_ahead_tests
