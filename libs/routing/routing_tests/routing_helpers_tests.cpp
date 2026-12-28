#include "testing/testing.hpp"

#include "routing/road_graph.hpp"
#include "routing/route.hpp"
#include "routing/routing_helpers.hpp"
#include "routing/segment.hpp"
#include "routing/turns.hpp"

#include "routing/routing_tests/index_graph_tools.hpp"
#include "routing/routing_tests/tools.hpp"

#include "indexer/feature_altitude.hpp"

#include "geometry/point2d.hpp"
#include "geometry/point_with_altitude.hpp"
#include "geometry/rect2d.hpp"

#include <vector>

namespace routing_test
{
using namespace routing::turns;
using namespace routing;
using namespace std;

UNIT_TEST(FillSegmentInfoSmokeTest)
{
  vector<Segment> const segments = {{0 /* mwmId */, 1 /* featureId */, 0 /* segmentIdx */, true /* forward */}};
  vector<m2::PointD> const junctions = {m2::PointD(0.0 /* x */, 0.0 /* y */), m2::PointD(0.0 /* x */, 0.0 /* y */)};
  vector<turns::TurnItem> const & turnDirs = {{1 /* point index */, CarDirection::ReachedYourDestination}};
  vector<double> const times = {1.0};

  vector<RouteSegment> routeSegments;
  RouteSegmentsFrom(segments, junctions, turnDirs, {}, routeSegments);
  FillSegmentInfo(times, routeSegments);

  TEST_EQUAL(routeSegments.size(), 1, ());
  TEST_EQUAL(routeSegments[0].GetTurn().m_turn, CarDirection::ReachedYourDestination, ());
  TEST(routeSegments[0].GetRoadNameInfo().m_name.empty(), ());
}

UNIT_TEST(FillSegmentInfoTest)
{
  vector<Segment> const segments = {
      {0 /* mwmId */, 1 /* featureId */, 0 /* segmentIdx */, true /* forward */}, {0, 2, 0, true}, {0, 3, 0, true}};
  vector<m2::PointD> const junctions = {m2::PointD(0.0 /* x */, 0.0 /* y */), m2::PointD(0.0 /* x */, 0.0 /* y */),
                                        m2::PointD(0.1 /* x */, 0.0 /* y */), m2::PointD(0.2 /* x */, 0.0 /* y */)};
  vector<turns::TurnItem> const & turnDirs = {{1 /* point index */, CarDirection::None},
                                              {2 /* point index */, CarDirection::TurnRight},
                                              {3 /* point index */, CarDirection::ReachedYourDestination}};
  vector<RouteSegment::RoadNameInfo> const streets = {
      {"zero", "", "", "", "", false}, {"first", "", "", "", "", false}, {"second", "", "", "", "", false}};
  vector<double> const times = {1.0, 2.0, 3.0};

  vector<RouteSegment> segmentInfo;
  RouteSegmentsFrom(segments, junctions, turnDirs, streets, segmentInfo);
  FillSegmentInfo(times, segmentInfo);

  TEST_EQUAL(segmentInfo.size(), 3, ());
  TEST_EQUAL(segmentInfo[1].GetTurn().m_turn, CarDirection::TurnRight, ());
  TEST_EQUAL(segmentInfo[1].GetRoadNameInfo().m_name, string("first"), ());
  TEST_EQUAL(segmentInfo[0].GetSegment(), segments[0], ());

  TEST_EQUAL(segmentInfo[2].GetTurn().m_turn, CarDirection::ReachedYourDestination, ());
  TEST_EQUAL(segmentInfo[2].GetRoadNameInfo().m_name, string("second"), ());
  TEST_EQUAL(segmentInfo[1].GetSegment(), segments[1], ());
}

UNIT_TEST(PolylineInRectTest)
{
  // Empty polyline.
  TEST(!RectCoversPolyline({}, m2::RectD()), ());
  TEST(!RectCoversPolyline({}, m2::RectD(0.0, 0.0, 2.0, 2.0)), ());

  // One point polyline outside the rect.
  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({{m2::PointD(3.0, 3.0), 0 /* altitude */}});
    TEST(!RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 2.0, 2.0)), ());
  }

  // One point polyline inside the rect.
  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({{m2::PointD(1.0, 1.0), 0 /* altitude */}});
    TEST(RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 2.0, 2.0)), ());
  }

  // One point polyline on the rect border.
  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({{m2::PointD(0.0, 0.0), 0 /* altitude */}});
    TEST(RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 2.0, 2.0)), ());
  }

  // Two point polyline touching the rect border.
  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({
        {m2::PointD(-1.0, -1.0), 0 /* altitude */},
        {m2::PointD(0.0, 0.0), 0 /* altitude */},
    });
    TEST(RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 2.0, 2.0)), ());
  }

  // Crossing rect by a segment but no polyline points inside the rect.
  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({
        {m2::PointD(-1.0, -1.0), 0 /* altitude */},
        {m2::PointD(5.0, 5.0), 0 /* altitude */},
    });
    TEST(RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 2.0, 2.0)), ());
  }

  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({
        {m2::PointD(0.0, 1.0), 0 /* altitude */},
        {m2::PointD(100.0, 2.0), 0 /* altitude */},
    });
    TEST(RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 100.0, 1.0)), ());
  }

  // Crossing a rect very close to a corner.
  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({
        {m2::PointD(-1.0, 0.0), 0 /* altitude */},
        {m2::PointD(1.0, 1.9), 0 /* altitude */},
    });
    TEST(RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 1.0, 1.0)), ());
  }

  // Three point polyline crossing the rect.
  {
    auto const junctions = IRoadGraph::PointWithAltitudeVec({
        {m2::PointD(0.0, -1.0), 0 /* altitude */},
        {m2::PointD(1.0, 0.01), 0 /* altitude */},
        {m2::PointD(2.0, -1.0), 0 /* altitude */},
    });
    TEST(RectCoversPolyline(junctions, m2::RectD(0.0, 0.0, 1.0, 1.0)), ());
  }
}
// Counts how many times the edges of a segment are asked for.
class CountingLoader final : public IndexGraphLoader
{
public:
  CountingLoader(unique_ptr<IndexGraph> graph, size_t & count) : m_count(count)
  {
    m_loader.AddGraph(kTestNumMwmId, std::move(graph));
  }

  // IndexGraphLoader overrides:
  IndexGraph & GetIndexGraph(NumMwmId mwmId) override
  {
    ++m_count;
    return m_loader.GetIndexGraph(mwmId);
  }
  Geometry & GetGeometry(NumMwmId mwmId) override { return m_loader.GetGeometry(mwmId); }
  vector<RouteSegment::SpeedCamera> GetSpeedCameraInfo(Segment const &) override { return {}; }
  void Clear() override { m_loader.Clear(); }

private:
  TestIndexGraphLoader m_loader;
  size_t & m_count;
};

// A two-way street of 40 segments (feature 0), a one-way street that leaves it (1), another that comes to it (2) and a
// two-way street of 3 segments on its own (3).
class ConnectivityTest
{
public:
  static size_t constexpr kLimit = 30;

  ConnectivityTest()
  {
    classificator::Load();

    auto geometry = make_unique<TestGeometryLoader>();
    auto const addRoad = [&](uint32_t featureId, bool oneWay, double x, double y, uint32_t segments)
    {
      RoadGeometry::Points points;
      for (uint32_t i = 0; i <= segments; ++i)
        points.emplace_back(x + i * 1e-4, y);
      geometry->AddRoad(featureId, oneWay, 5.0 /* speed */, points);
      for (uint32_t i = 0; i < segments; ++i)
      {
        m_segments.emplace_back(kTestNumMwmId, featureId, i, true /* forward */);
        if (!oneWay)
          m_segments.emplace_back(kTestNumMwmId, featureId, i, false /* forward */);
      }
    };
    addRoad(0, false /* oneWay */, 0.0, 0.0, 40);
    addRoad(1, true, 20e-4, 0.0, 3);
    addRoad(2, true, 17e-4, 0.0, 3);
    addRoad(3, false, 0.0, 1.0, 3);

    auto const estimator = CreateEstimatorForCar(m_noTraffic);
    auto graph = make_unique<IndexGraph>(make_shared<Geometry>(std::move(geometry)), estimator);
    graph->Import({MakeJoint({{0, 20}, {1, 0}, {2, 3}}), MakeJoint({{0, 0}}), MakeJoint({{3, 0}})});
    m_graph = make_unique<SingleVehicleWorldGraph>(nullptr /* crossMwmGraph */,
                                                   make_unique<CountingLoader>(std::move(graph), m_edgeLists),
                                                   estimator, MwmHierarchyHandler());
  }

  traffic::TrafficCache m_noTraffic;
  vector<Segment> m_segments;
  size_t m_edgeLists = 0;
  unique_ptr<SingleVehicleWorldGraph> m_graph;
};

UNIT_CLASS_TEST(ConnectivityTest, ConnectivityCache_SameAnswers)
{
  size_t connectedCount = 0;
  auto reversed = m_segments;
  reverse(reversed.begin(), reversed.end());
  for (auto const & segments : {m_segments, reversed})
  {
    ConnectivityCache cache(*m_graph, kLimit);
    // Twice: what is already known must not change the answer.
    for (int round = 0; round < 2; ++round)
      for (bool const isOutgoing : {true, false})
        for (bool const useRoutingOptions : {true, false})
          for (auto const & segment : segments)
          {
            set<Segment> expected, island;
            bool const isConnected =
                CheckGraphConnectivity(segment, isOutgoing, useRoutingOptions, kLimit, *m_graph, expected);
            TEST_EQUAL(cache.IsConnected(segment, isOutgoing, useRoutingOptions, island), isConnected,
                       (segment, isOutgoing));
            if (isConnected)
              ++connectedCount;
            else
              TEST_EQUAL(island, expected, (segment, isOutgoing));
          }
  }
  // The street, plus the one-way street that leaves it or comes to it according to the direction.
  TEST_EQUAL(connectedCount, 2 * 2 * 2 * 2 * (80 + 3), ());
}

UNIT_CLASS_TEST(ConnectivityTest, ConnectivityCache_StopsAtWhatItKnows)
{
  ConnectivityCache cache(*m_graph, kLimit);
  auto const count = [&](Segment const & segment, bool isOutgoing)
  {
    m_edgeLists = 0;
    set<Segment> island;
    cache.IsConnected(segment, isOutgoing, true /* useRoutingOptions */, island);
    return m_edgeLists;
  };
  Segment const street(kTestNumMwmId, 0, 10, true), next(kTestNumMwmId, 0, 9, true), alone(kTestNumMwmId, 3, 0, true);

  TEST_GREATER(count(street, true), 10, ());
  TEST_EQUAL(count(street, true), 0, ());
  TEST_EQUAL(count(next, true), 1, ());
  // The other way round is another question.
  TEST_GREATER(count(street, false), 10, ());

  TEST_GREATER(count(alone, true), 0, ());
  TEST_EQUAL(count(alone, true), 0, ());
}
}  // namespace routing_test
