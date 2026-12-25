#include "testing/testing.hpp"

#include "routing/speed_camera_matcher.hpp"

#include "routing/routing_tests/road_graph_builder.hpp"

#include "geometry/point2d.hpp"

#include <cmath>
#include <cstddef>
#include <vector>

namespace speed_camera_matcher_tests
{
using namespace routing;
using namespace routing_test;

using Indices = std::vector<size_t>;

m2::PointD const kCamera = PointInMeters(0, 0);
m2::PointD const kEast(1, 0);
m2::PointD const kWest(-1, 0);

/// Two-way road that goes from west to east, |yM| to the north of the camera.
RoadNearCamera TwoWay(double yM, HighwayType type = HighwayType::HighwayPrimary)
{
  RoadNearCamera road;
  road.m_distanceM = std::abs(yM);
  road.m_projection = PointInMeters(0, yM);
  road.m_direction = kEast;
  road.m_isMinor = type == HighwayType::HighwayTrack || type == HighwayType::HighwayService;
  road.m_type = type;
  return road;
}

RoadNearCamera OneWay(double yM, m2::PointD const & direction, HighwayType type = HighwayType::HighwayMotorway)
{
  auto road = TwoWay(yM, type);
  road.m_direction = direction;
  road.m_isOneWay = true;
  return road;
}

UNIT_TEST(ChooseCameraRoads_TwoWay)
{
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(-9, kWest, HighwayType::HighwayPrimary), TwoWay(5)}), Indices({1}), ());
}

UNIT_TEST(ChooseCameraRoads_BetweenCarriageways)
{
  // Driving on the right, then on the left.
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(8, kWest), OneWay(-5, kEast)}), Indices({1, 0}), ());
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(8, kEast), OneWay(-5, kWest)}), Indices({1, 0}), ());
}

UNIT_TEST(ChooseCameraRoads_OuterEdge)
{
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(4, kEast), OneWay(18, kWest)}), Indices({0}), ());
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(4, kWest), OneWay(18, kEast)}), Indices({0}), ());
}

UNIT_TEST(ChooseCameraRoads_SameDirection)
{
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(5, kEast), OneWay(-8, kEast)}), Indices({0}), ());
}

UNIT_TEST(ChooseCameraRoads_OppositeIsTwoWay)
{
  auto twoWay = OneWay(-8, kWest);
  twoWay.m_isOneWay = false;
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(5, kEast), twoWay}), Indices({0}), ());
}

UNIT_TEST(ChooseCameraRoads_OtherClass)
{
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(5, kEast), OneWay(-8, kWest, HighwayType::HighwayMotorwayLink)}),
             Indices({0}), ());
}

UNIT_TEST(ChooseCameraRoads_SkipsMinor)
{
  TEST_EQUAL(ChooseCameraRoads(kCamera, {TwoWay(10, HighwayType::HighwayTrack), OneWay(20, kEast)}), Indices({1}), ());
}

UNIT_TEST(ChooseCameraRoads_OnlyMinor)
{
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(31, kEast), TwoWay(5, HighwayType::HighwayService)}), Indices({1}), ());
}

UNIT_TEST(ChooseCameraRoads_Slip)
{
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(15, kEast), OneWay(6, kEast, HighwayType::HighwayMotorwayLink)}),
             Indices({1}), ());
}

UNIT_TEST(ChooseCameraRoads_OtherLayer)
{
  auto bridge = OneWay(-10, kWest);
  bridge.m_layer = 1;
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(8, kEast), bridge}), Indices({0}), ());
}

UNIT_TEST(ChooseCameraRoads_TooFar)
{
  TEST(ChooseCameraRoads(kCamera, {OneWay(31, kEast)}).empty(), ());
}
}  // namespace speed_camera_matcher_tests
