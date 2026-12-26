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
  auto const service = HighwayType::HighwayService;
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(8, kWest, service), OneWay(-5, kEast, service)}), Indices({1, 0}), ());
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

UNIT_TEST(ChooseCameraRoads_OppositeIsNotNext)
{
  // Between two motorways: the opposite carriageway is behind one that goes in the same direction.
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(6, kWest), OneWay(-11, kWest), OneWay(-28, kEast)}), Indices({0}), ());
  // Between a road and its slip road.
  auto const slip = HighwayType::HighwayPrimaryLink;
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(4, kEast, slip), TwoWay(-10), OneWay(-20, kWest, slip)}), Indices({0}),
             ());
}

UNIT_TEST(ChooseCameraRoads_NotBetweenCarriageways)
{
  // None of these roads separates the two carriageways: a track, a bridge and a road that crosses them.
  auto bridge = OneWay(-6, kEast);
  bridge.m_layer = 1;
  auto crossing = TwoWay(-7);
  crossing.m_direction = m2::PointD(0, 1);
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(4, kEast), TwoWay(-5, HighwayType::HighwayTrack), bridge, crossing,
                                         OneWay(-9, kWest)}),
             Indices({0, 4}), ());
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

UNIT_TEST(ChooseCameraRoads_BiggerRoadAlmostAsClose)
{
  // A 43 at 45.557361, 5.718154, beside a lane that serves houses.
  auto const lane = TwoWay(-6.5, HighwayType::HighwayUnclassified);
  TEST_EQUAL(ChooseCameraRoads(kCamera, {lane, OneWay(7.1, kEast)}), Indices({1}), ());
  TEST_EQUAL(ChooseCameraRoads(kCamera, {lane, OneWay(11.6, kEast)}), Indices({0}), ());

  // The biggest one, not the closest of the bigger ones.
  TEST_EQUAL(ChooseCameraRoads(kCamera, {lane, TwoWay(7, HighwayType::HighwaySecondary), OneWay(9, kEast)}),
             Indices({2}), ());
  // Roads of the same importance.
  TEST_EQUAL(ChooseCameraRoads(kCamera, {lane, TwoWay(6.6, HighwayType::HighwayResidential)}), Indices({0}), ());
}

UNIT_TEST(ChooseCameraRoads_SlipAlmostAsClose)
{
  auto const motorwaySlip = HighwayType::HighwayMotorwayLink;
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(4.5, kEast, motorwaySlip), OneWay(7.7, kEast)}), Indices({1}), ());
  TEST_EQUAL(ChooseCameraRoads(kCamera, {OneWay(4.5, kEast, motorwaySlip), TwoWay(5)}), Indices({0}), ());
  // The slip road of a bigger road does not replace a road.
  TEST_EQUAL(ChooseCameraRoads(kCamera, {TwoWay(6.7), OneWay(9.7, kEast, HighwayType::HighwayTrunkLink)}), Indices({0}),
             ());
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
