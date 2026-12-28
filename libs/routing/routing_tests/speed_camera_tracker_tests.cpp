#include "testing/testing.hpp"

#include "routing/speed_camera_tracker.hpp"

#include "routing/routing_tests/road_graph_builder.hpp"

#include "platform/location.hpp"

#include "geometry/mercator.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace speed_camera_tracker_tests
{
using namespace routing;
using namespace routing_test;

using Cams = std::vector<RouteSegment::SpeedCamera>;

uint8_t constexpr kNoLimit = SpeedCameraOnRoute::kNoSpeedInfo;

class Drive
{
public:
  void AddCameras(uint32_t road, uint32_t segment, Cams const & cameras) { m_cameras[{road, segment}] = cameras; }

  std::optional<CameraAhead> MoveTo(double xM, double yM, double bearingDeg = 90.0, double speedMpS = 10.0)
  {
    m_time += 1.0;
    location::GpsInfo info;
    auto const latLon = mercator::ToLatLon(PointInMeters(xM, yM));
    info.m_latitude = latLon.m_lat;
    info.m_longitude = latLon.m_lon;
    info.m_bearing = bearingDeg;
    info.m_speed = speedMpS;
    info.m_timestamp = m_time;
    return m_tracker.Update(info);
  }

  OnewayRoadGraphMockSource m_graph;
  std::map<std::pair<uint32_t, uint32_t>, Cams> m_cameras;
  SpeedCameraTracker m_tracker{m_graph, [this](FeatureID const & id) { return m_graph.GetTraits(id); },
                               [this](Edge const & edge)
  {
    auto const it = m_cameras.find({edge.GetFeatureId().m_index, edge.GetSegId()});
    return it != m_cameras.end() && edge.IsForward() ? it->second : Cams();
  }};
  double m_time = 0.0;
};

void TestCamera(std::optional<CameraAhead> const & camera, double distanceM, uint8_t maxSpeedKmH)
{
  TEST(camera, (distanceM));
  TEST_ALMOST_EQUAL_ABS(camera->m_distanceM, distanceM, 1.0, ());
  TEST_EQUAL(int{camera->m_maxSpeedKmH}, int{maxSpeedKmH}, (distanceM));
}

UNIT_TEST(SpeedCameraTracker_Distance)
{
  Drive drive;
  drive.m_graph.AddRoad({PointInMeters(0, 0), PointInMeters(200, 0), PointInMeters(400, 0), PointInMeters(600, 0)});
  drive.AddCameras(0, 2, {{0.4, 80}});

  for (double xM = 0; xM < 480; xM += 10)
  {
    auto const camera = drive.MoveTo(xM, 3);
    TestCamera(camera, 480 - xM, 80);
    TEST_LESS(mercator::DistanceOnEarth(camera->m_position, PointInMeters(480, 0)), 1.0, (xM));
  }
  TEST(!drive.MoveTo(490, 3), ());
}

UNIT_TEST(SpeedCameraTracker_BeyondLookAhead)
{
  Drive drive;
  drive.m_graph.AddRoad({PointInMeters(0, 0), PointInMeters(300, 0), PointInMeters(1000, 0)});
  drive.AddCameras(0, 1, {{4.0 / 7.0, 80}});

  for (double xM = 0; xM < 100; xM += 10)
    TEST(!drive.MoveTo(xM, 0), (xM));
  TestCamera(drive.MoveTo(101, 0), 599, 80);
}

UNIT_TEST(SpeedCameraTracker_DropsPassedCamera)
{
  Drive drive;
  drive.m_graph.AddRoad({PointInMeters(0, 0), PointInMeters(200, 0), PointInMeters(600, 0)});
  drive.AddCameras(0, 0, {{0.5, 50}});
  drive.AddCameras(0, 1, {{0.5, 80}});

  TestCamera(drive.MoveTo(98, 0), 2, 50);
  TestCamera(drive.MoveTo(102, 0), 298, 80);
  TestCamera(drive.MoveTo(97, 0), 303, 80);

  // The camera is found again when the car comes back from afar.
  drive.MoveTo(250, 0);
  drive.MoveTo(110, 0, 270);
  drive.MoveTo(100, 0, 270);
  drive.MoveTo(90, 0, 270);
  drive.MoveTo(20, 0, 90);
  TestCamera(drive.MoveTo(30, 0, 90), 70, 50);
}

UNIT_TEST(SpeedCameraTracker_SharedPoint)
{
  Drive drive;
  drive.m_graph.AddRoad({PointInMeters(0, 0), PointInMeters(200, 0), PointInMeters(400, 0)});
  drive.AddCameras(0, 0, {{1.0, kNoLimit}});
  drive.AddCameras(0, 1, {{0.0, 80}});

  TestCamera(drive.MoveTo(100, 0), 100, 80);
  TestCamera(drive.MoveTo(195, 0), 5, 80);
  TEST(!drive.MoveTo(202, 0), ());
  TEST(!drive.MoveTo(197, 0), ());
}

UNIT_TEST(SpeedCameraTracker_BehindAmbiguousTurn)
{
  Drive drive;
  drive.m_graph.AddRoad({PointInMeters(0, 0), PointInMeters(200, 0)});
  drive.m_graph.AddRoad({PointInMeters(200, 0), PointInMeters(386.6, 50)});
  drive.m_graph.AddRoad({PointInMeters(200, 0), PointInMeters(386.6, -50)});
  drive.AddCameras(1, 0, {{50 / 193.2, 80}});

  for (double xM = 0; xM <= 200; xM += 7)
    TEST(!drive.MoveTo(xM, 0), (xM));

  std::optional<CameraAhead> camera;
  double distanceM = 0;
  while (!camera && distanceM < 50)
  {
    distanceM += 7;
    camera = drive.MoveTo(200 + distanceM * 186.6 / 193.2, distanceM * 50 / 193.2, 75);
  }
  TestCamera(camera, 50 - distanceM, 80);
}

UNIT_TEST(SpeedCameraTracker_ParallelRoad)
{
  Drive drive;
  drive.m_graph.AddRoad({PointInMeters(0, 0), PointInMeters(1000, 0)});
  drive.m_graph.AddRoad({PointInMeters(0, 12), PointInMeters(1000, 12)});
  drive.AddCameras(0, 0, {{0.55, 80}});
  drive.AddCameras(1, 0, {{0.55, 30}});

  std::array<double, 7> constexpr kNoiseM = {0, 8, 7, -8, 8, 8, -5};
  for (size_t i = 0; i * 10 < 550; ++i)
    TestCamera(drive.MoveTo(i * 10.0, kNoiseM[i % kNoiseM.size()]), 550 - i * 10.0, 80);
}

UNIT_TEST(SpeedCameraTracker_WrongParallelRoad)
{
  Drive drive;
  drive.m_graph.AddRoad({PointInMeters(0, 0), PointInMeters(1000, 0)});
  drive.m_graph.AddRoad({PointInMeters(0, 14), PointInMeters(1000, 14)});
  drive.AddCameras(0, 0, {{0.55, 80}});
  drive.AddCameras(1, 0, {{0.55, 30}});

  // A GPS error of 5 seconds.
  for (double xM = 0; xM < 100; xM += 10)
    TestCamera(drive.MoveTo(xM, xM < 50 ? 0 : 14), 550 - xM, 80);
  for (double xM = 100; xM < 150; xM += 10)
    TestCamera(drive.MoveTo(xM, 0), 550 - xM, 80);

  // The car is on the other road, and some positions are between the roads.
  std::array<double, 4> constexpr kPositionsM = {14, 14, 14, 6};
  for (size_t i = 15; i < 55; ++i)
  {
    auto const camera = drive.MoveTo(i * 10.0, kPositionsM[i % kPositionsM.size()]);
    if (i >= 40)
      TestCamera(camera, 550 - i * 10.0, 30);
  }
}

UNIT_TEST(SpeedCameraTracker_OnePositionOnOtherRoad)
{
  Drive drive;
  drive.m_graph.AddRoad({PointInMeters(0, 0), PointInMeters(1000, 0)});
  drive.m_graph.AddRoad({PointInMeters(0, 40), PointInMeters(1000, 40)});
  drive.AddCameras(0, 0, {{0.5, 80}});
  drive.AddCameras(1, 0, {{0.5, 30}});

  TestCamera(drive.MoveTo(100, 0), 400, 80);
  TestCamera(drive.MoveTo(110, 40), 390, 80);
  TestCamera(drive.MoveTo(120, 0), 380, 80);
  TestCamera(drive.MoveTo(130, 40), 370, 80);
  TestCamera(drive.MoveTo(140, 40), 360, 30);
}

UNIT_TEST(SpeedCameraTracker_LateBearingInBend)
{
  Drive drive;
  drive.m_graph.AddRoad({PointInMeters(0, 0), PointInMeters(200, 0), PointInMeters(200, 300)});
  // A bridge over the bend, along the late bearing.
  drive.m_graph.AddRoad({PointInMeters(100, -119), PointInMeters(300, 119)});
  drive.AddCameras(0, 1, {{0.5, 80}});
  drive.AddCameras(1, 0, {{0.9, 30}});

  for (double xM = 150; xM <= 200; xM += 10)
    TestCamera(drive.MoveTo(xM, 0, 90), 350 - xM, 80);
  for (double yM = 10; yM <= 40; yM += 10)
    TestCamera(drive.MoveTo(200, yM, 40), 150 - yM, 80);
}

UNIT_TEST(SpeedCameraTracker_StoppedWithoutBearing)
{
  Drive drive;
  drive.m_graph.AddRoad({PointInMeters(0, 0), PointInMeters(400, 0)});
  drive.AddCameras(0, 0, {{0.5, 80}});

  TestCamera(drive.MoveTo(140, 0), 60, 80);
  for (size_t i = 0; i < 60; ++i)
    TestCamera(drive.MoveTo(140, i % 5, -1, 0), 60, 80);
  // The bearing is wrong at the first position after the stop.
  TestCamera(drive.MoveTo(145, 0, 200, 5), 55, 80);
  TestCamera(drive.MoveTo(150, 0), 50, 80);
}

UNIT_TEST(SpeedCameraTracker_MovingWithoutBearing)
{
  Drive drive;
  drive.m_graph.AddRoad({PointInMeters(0, 0), PointInMeters(400, 0)});
  drive.AddCameras(0, 0, {{0.75, 80}});

  TestCamera(drive.MoveTo(100, 0), 200, 80);
  TestCamera(drive.MoveTo(110, 0, -1), 190, 80);
  TestCamera(drive.MoveTo(120, 0, -1), 180, 80);
  TestCamera(drive.MoveTo(130, 0), 170, 80);
}

UNIT_TEST(SpeedCameraTracker_CameraAtEndOfPath)
{
  Drive drive;
  drive.m_graph.AddRoad({PointInMeters(0, 0), PointInMeters(200, 0)});
  // The path ends at this fork.
  drive.m_graph.AddRoad({PointInMeters(200, 0), PointInMeters(386.6, 50)});
  drive.m_graph.AddRoad({PointInMeters(200, 0), PointInMeters(386.6, -50)});
  drive.AddCameras(0, 0, {{1.0, 80}});

  TestCamera(drive.MoveTo(190, 0), 10, 80);
  TestCamera(drive.MoveTo(198, 0), 2, 80);
  TEST(!drive.MoveTo(203, 0), ());
  TEST(!drive.MoveTo(210, 2), ());
}

UNIT_TEST(SpeedCameraTracker_ExtendsPath)
{
  Drive drive;
  std::vector<m2::PointD> points;
  for (double xM = 0; xM <= 2000; xM += 100)
    points.push_back(PointInMeters(xM, 0));
  drive.m_graph.AddRoad(std::move(points));
  drive.AddCameras(0, 15, {{0.5, 80}});

  for (double xM = 0; xM < 950; xM += 10)
    TEST(!drive.MoveTo(xM, 0), (xM));
  for (double xM = 951; xM < 1550; xM += 10)
    TestCamera(drive.MoveTo(xM, 0), 1550 - xM, 80);
}

UNIT_TEST(SpeedCameraTracker_LostMatch)
{
  Drive drive;
  drive.m_graph.AddRoad({PointInMeters(0, 0), PointInMeters(400, 0)});
  drive.AddCameras(0, 0, {{0.75, 80}});

  TestCamera(drive.MoveTo(100, 0), 200, 80);
  TestCamera(drive.MoveTo(110, 60), 190, 80);
  TestCamera(drive.MoveTo(120, 60), 180, 80);
  drive.MoveTo(130, 60);
  TEST(!drive.MoveTo(140, 60), ());
  TestCamera(drive.MoveTo(150, 0), 150, 80);
}

UNIT_TEST(SpeedCameraTracker_PassedWhileLost)
{
  Drive drive;
  drive.m_graph.AddRoad({PointInMeters(0, 0), PointInMeters(400, 0)});
  drive.AddCameras(0, 0, {{0.75, 80}});

  TestCamera(drive.MoveTo(285, 0), 15, 80);
  TestCamera(drive.MoveTo(295, 60), 5, 80);
  TEST(!drive.MoveTo(305, 60), ());
  TEST(!drive.MoveTo(297, 0), ());
}

UNIT_TEST(SpeedCameraTracker_Reset)
{
  Drive drive;
  drive.m_graph.AddRoad({PointInMeters(0, 0), PointInMeters(400, 0)});
  drive.AddCameras(0, 0, {{0.5, 80}});

  TestCamera(drive.MoveTo(140, 0), 60, 80);
  drive.m_tracker.Reset();
  TEST(!drive.MoveTo(140, 0, -1, 0), ());
}
}  // namespace speed_camera_tracker_tests
