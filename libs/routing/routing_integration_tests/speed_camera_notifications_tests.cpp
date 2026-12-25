#include "testing/testing.hpp"

#include "routing/routing_integration_tests/routing_test_tools.hpp"

#include "routing/routing_tests/tools.hpp"

#include "routing/index_graph_loader.hpp"
#include "routing/route.hpp"
#include "routing/routing_callbacks.hpp"
#include "routing/routing_helpers.hpp"
#include "routing/routing_session.hpp"
#include "routing/speed_camera_manager.hpp"
#include "routing/speed_camera_matcher.hpp"

#include "indexer/data_source.hpp"

#include "platform/country_file.hpp"
#include "platform/location.hpp"
#include "platform/measurement_utils.hpp"

#include "geometry/distance_on_sphere.hpp"
#include "geometry/parametrized_segment.hpp"
#include "geometry/point2d.hpp"

#include "base/assert.hpp"

#include <memory>
#include <vector>

namespace speed_camera_notifications_tests
{
using namespace routing;
using namespace routing::turns;
using namespace std;

location::GpsInfo MoveTo(ms::LatLon const & coords, double speed = -1)
{
  static auto constexpr kGpsAccuracy = 0.01;

  location::GpsInfo info;
  info.m_horizontalAccuracy = kGpsAccuracy;
  info.m_verticalAccuracy = kGpsAccuracy;
  info.m_latitude = coords.m_lat;
  info.m_longitude = coords.m_lon;
  info.m_speed = speed;
  return info;
}

void ChangePosition(ms::LatLon const & coords, double speedKmPH, RoutingSession & routingSession)
{
  routingSession.OnLocationPositionChanged(
      MoveTo({coords.m_lat, coords.m_lon}, measurement_utils::KmphToMps(speedKmPH)));
}

void InitRoutingSession(ms::LatLon const & from, ms::LatLon const & to, RoutingSession & routingSession,
                        SpeedCameraManagerMode mode)
{
  TRouteResult const routeResult =
      integration::CalculateRoute(integration::GetVehicleComponents(VehicleType::Car), mercator::FromLatLon(from),
                                  m2::PointD::Zero(), mercator::FromLatLon(to));

  Route & route = *routeResult.first;
  RouterResultCode const result = routeResult.second;
  TEST_EQUAL(result, RouterResultCode::NoError, ());

  routingSession.Init(nullptr /* PointCheckCallback */);
  routingSession.SetRoutingSettings(routing::GetRoutingSettings(routing::VehicleType::Car));
  routingSession.AssignRouteForTesting(make_shared<Route>(route), result);
  routingSession.GetSpeedCamManager().SetMode(mode);
}

bool NoCameraFound(RoutingSession & routingSession)
{
  SpeedCameraOnRoute const & closestCamera = routingSession.GetSpeedCamManager().GetClosestCamForTests();
  return !closestCamera.IsValid();
}

/// @return the camera found at the beginning of the route.
SpeedCameraOnRoute FindCamera(ms::LatLon const & from, ms::LatLon const & to)
{
  RoutingSession routingSession;
  InitRoutingSession(from, to, routingSession, SpeedCameraManagerMode::Always);
  ChangePosition(from, 50.0 /* speedKmPH */, routingSession);

  TEST(!NoCameraFound(routingSession), (from, to));
  return routingSession.GetSpeedCamManager().GetClosestCamForTests();
}

double DistanceM(SpeedCameraOnRoute const & camera, ms::LatLon const & point)
{
  return ms::DistanceOnEarth(mercator::ToLatLon(camera.m_position), point);
}

double constexpr kMaxDistanceToNodeM = 25.0;

UNIT_TEST(SpeedCameraNotification_TwoWayRoad)
{
  // https://www.openstreetmap.org/node/2008954700 beside D 820 near Toulouse.
  ms::LatLon const node(43.394057, 1.4298471);
  ms::LatLon const north(43.4005999, 1.428777);
  ms::LatLon const south(43.3874165, 1.433799);

  auto const southward = FindCamera(north, south);
  auto const northward = FindCamera(south, north);
  TEST_LESS(DistanceM(southward, node), kMaxDistanceToNodeM, ());
  TEST_LESS(DistanceM(northward, node), kMaxDistanceToNodeM, ());
  TEST_LESS(DistanceM(northward, mercator::ToLatLon(southward.m_position)), 1.0, ());
}

UNIT_TEST(SpeedCameraNotification_Motorway)
{
  // https://www.openstreetmap.org/node/11115243282 on A 66 near Toulouse.
  auto const camera = FindCamera({43.3790684, 1.610468} /* from */, {43.3858196, 1.6225671} /* to */);
  TEST_LESS(DistanceM(camera, {43.3842371, 1.6187435}), kMaxDistanceToNodeM, ());
}

UNIT_TEST(SpeedCameraNotification_CameraOutOfRoad)
{
  // https://www.openstreetmap.org/node/1133526390 between the carriageways of A 620 in Toulouse. It is not a point
  // of any road, the generator finds the nearest one.
  auto const camera = FindCamera({43.5754864, 1.4449862} /* from */, {43.573864, 1.4493477} /* to */);
  TEST_LESS(DistanceM(camera, {43.5744654, 1.4478818}), kMaxDistanceToNodeM, ());
}

/// @param from, to Points of the road segment beside the camera |node|.
SpeedCameraOnRoute TestCameraOnSegment(ms::LatLon const & from, ms::LatLon const & to, ms::LatLon const & node)
{
  auto const camera = FindCamera(from, to);
  auto const expected =
      mercator::ToLatLon(m2::ParametrizedSegment<m2::PointD>(mercator::FromLatLon(from), mercator::FromLatLon(to))
                             .ClosestPointTo(mercator::FromLatLon(node)));
  TEST_LESS(DistanceM(camera, expected), 1.0, (from, to));
  TEST_ALMOST_EQUAL_ABS(camera.m_distFromBeginMeters, ms::DistanceOnEarth(from, expected), 1.0, (from, to));
  return camera;
}

/// @param from, to Points of the same road segment.
void TestNoCamera(ms::LatLon const & from, ms::LatLon const & to)
{
  RoutingSession routingSession;
  InitRoutingSession(from, to, routingSession, SpeedCameraManagerMode::Always);
  // The route does not take another road.
  TEST_ALMOST_EQUAL_ABS(routingSession.GetRouteForTests()->GetTotalDistanceMeters(), ms::DistanceOnEarth(from, to), 1.0,
                        (from, to));
  ChangePosition(from, 50.0 /* speedKmPH */, routingSession);
  TEST(NoCameraFound(routingSession), (from, to));
}

UNIT_TEST(SpeedCameraNotification_BetweenCarriageways)
{
  // https://www.openstreetmap.org/node/1133526390, 5.8 m and 6.4 m from the carriageways of A 620 in Toulouse.
  ms::LatLon const node(43.5744654, 1.4478818);
  auto const east = TestCameraOnSegment({43.5745064, 1.4476164}, {43.5742577, 1.4482842}, node);
  auto const west = TestCameraOnSegment({43.5743801, 1.4482923}, {43.5748542, 1.4469968}, node);
  TEST(!east.NoSpeed(), ());
  TEST_EQUAL(int{west.m_maxSpeedKmH}, int{east.m_maxSpeedKmH}, ());
}

UNIT_TEST(SpeedCameraNotification_FarFromRoad)
{
  // 11 m from the southbound carriageway of A 63 and 31 m from the northbound one. The map has no road for it.
  ms::LatLon const node(43.7119513, -1.2283431);
  auto const camera = TestCameraOnSegment({43.7130315, -1.2281409}, {43.7085367, -1.2284112}, node);
  TEST(camera.NoSpeed(), ());
  TestNoCamera({43.7078972, -1.2282197}, {43.7123623, -1.2279247});
}

UNIT_TEST(SpeedCameraNotification_FarthestOwnLimit)
{
  // 10.04 m to the south of the place where the map puts it on the road.
  auto const camera = TestCameraOnSegment({49.1364919, 6.6057458}, {49.1356689, 6.608664}, {49.136062, 6.6068911});
  TEST_EQUAL(int{camera.m_maxSpeedKmH}, 130, ());
}

UNIT_TEST(SpeedCameraNotification_BehindTrack)
{
  // 10.7 m from a track and 20.7 m from A 35. The map attaches it to the track.
  TestCameraOnSegment({48.5042595, 7.5756379}, {48.5045811, 7.576177}, {48.5041884, 7.5759383});
}

UNIT_TEST(SpeedCameraNotification_BehindServiceRoad)
{
  // 6.7 m from a service road and 7.5 m from D 813. The map attaches it to the service road.
  TestCameraOnSegment({44.2006851, 0.633515}, {44.2005062, 0.6338315}, {44.2005158, 0.6336625});
  TestNoCamera({44.2005831, 0.6333433}, {44.2004408, 0.6336732});
}

UNIT_TEST(SpeedCameraNotification_OuterEdge)
{
  // On the right of N 124 near Toulouse, 7.3 m from its carriageway and 16 m from the opposite one.
  TestCameraOnSegment({43.6067705, 1.3184895}, {43.6068482, 1.3196348}, {43.6067666, 1.3194041});
  TestNoCamera({43.6069919, 1.3208069}, {43.6066054, 1.3141255});
}

UNIT_TEST(SpeedCameraNotification_BehindAnotherCarriageway)
{
  // On the left of A 3. The southbound carriageway of A 1 is between the camera and the northbound one.
  TestCameraOnSegment({48.9781391, 2.4939676}, {48.9773257, 2.4927552}, {48.9780951, 2.4940159});
  TestNoCamera({48.9768592, 2.492656}, {48.9779208, 2.4942921});
}

UNIT_TEST(SpeedCameraNotification_PointOfCarriageway)
{
  // A point of the southbound carriageway of D 4096, 13 m from the northbound one.
  TestCameraOnSegment({43.8280771, 5.7872133}, {43.8278391, 5.7871382}, {43.8279881, 5.7871865});
  TestNoCamera({43.8278352, 5.7873072}, {43.8283073, 5.7874199});
}

// The rect has no camera, like maps that do not show them.
UNIT_TEST(SpeedCameraNotification_MapWithoutCameraPoints)
{
  FrozenDataSource dataSource;
  auto const mwmId = dataSource
                         .RegisterMap(integration::GetLocalCountryFileByCountryId(
                             platform::CountryFile("France_Midi-Pyrenees_Haute-Garonne")))
                         .first;
  auto const handle = dataSource.GetMwmHandleById(mwmId);
  TEST(handle.IsAlive(), ());

  SpeedCamerasMapT expected;
  TEST(ReadSpeedCamsFromMwm(*handle.GetValue(), expected), ());
  TEST(!expected.empty(), ());

  auto const cameras = LoadSpeedCameras(dataSource, handle, mercator::RectByCenterLatLonAndSizeInMeters(0, 0, 1000));
  TEST_EQUAL(DebugPrint(cameras), DebugPrint(expected), ());
}

/// @return the limits of all the cameras along the route.
vector<int> GetLimitsOnRoute(ms::LatLon const & from, ms::LatLon const & to)
{
  auto const [route, code] =
      integration::CalculateRoute(integration::GetVehicleComponents(VehicleType::Car), mercator::FromLatLon(from),
                                  m2::PointD::Zero(), mercator::FromLatLon(to));
  TEST_EQUAL(code, RouterResultCode::NoError, (from, to));

  vector<int> limits;
  for (auto const & segment : route->GetRouteSegments())
    for (auto const & camera : segment.GetSpeedCams())
      limits.push_back(camera.m_maxSpeedKmPH);
  return limits;
}

UNIT_TEST(SpeedCameraNotification_SplitCarriageway)
{
  // Between the carriageways of A 35 near Mulhouse. The eastbound one is made of two roads that meet beside the
  // camera 47.6071389, 7.5272804.
  TEST_EQUAL(GetLimitsOnRoute({47.6079437, 7.5260492}, {47.6066561, 7.5278061}).size(), 1, ());
}

UNIT_TEST(SpeedCameraNotification_CloseCameras)
{
  // 49.9128835, 4.6418511 and 49.9127505, 4.6420549, one on each side of D 988. The place of the first one on the road
  // is closer to the second one.
  TEST_EQUAL(GetLimitsOnRoute({49.9126193, 4.6416821}, {49.9130217, 4.6430098}), vector<int>({80, 70}), ());
}

UNIT_TEST(SpeedCameraNotification_NoLimitNearCameraWithLimit)
{
  // 49.1543742, 6.8456345 is between the carriageways of A 320. 49.1541953, 6.8457954 is on the right of this one, 11.8
  // m from it: the map has no road for it.
  TEST_EQUAL(GetLimitsOnRoute({49.1539953, 6.8444141}, {49.1548759, 6.8483167}),
             vector<int>({SpeedCameraOnRoute::kNoSpeedInfo}), ());
}

UNIT_TEST(SpeedCameraNotification_CameraForEachCarriageway)
{
  // 47.9583679, 7.3082592 and 47.9584272, 7.3082887 are between the carriageways of D 83, each near its own one.
  TEST_EQUAL(GetLimitsOnRoute({47.9588493, 7.3082968}, {47.9549694, 7.3072722}), vector<int>({110}), ());
  TEST_EQUAL(GetLimitsOnRoute({47.9549712, 7.3074787}, {47.959196, 7.3085677}), vector<int>({90}), ());

  // 43.3278111, 5.3781845 and 43.3279106, 5.3781765 are between the carriageways of A 7, both near the northbound one.
  TEST_EQUAL(GetLimitsOnRoute({43.3301914, 5.3777661}, {43.3259731, 5.3783052}).size(), 1, ());
}

// Test on case when a feature is split by a mini_roundabout or by a turning_loop and
// contains a speed camera. The thing is to pass this test it's necessary to process
// fake road feature ids correctly while speed cameras generation process.
UNIT_TEST(SpeedCameraNotification_CameraOnMiniRoundabout)
{
  RoutingSession routingSession;
  InitRoutingSession({41.201998, 69.109587} /* from */, {41.200358, 69.107051} /* to   */, routingSession,
                     SpeedCameraManagerMode::Never);
  double const speedKmPH = 100.0;
  ChangePosition({41.201998, 69.109587}, speedKmPH, routingSession);
  TEST(!NoCameraFound(routingSession), ());
}

// The route starts, and in the second case also finishes, in the middle of the segment with the camera.
UNIT_TEST(SpeedCameraNotification_CameraOnPartOfSegment)
{
  // D 632 near Toulouse, against the direction of the OSM way.
  ms::LatLon const start(43.5495765, 1.2579206);
  ms::LatLon const camera(43.5490008, 1.2565425);

  for (auto const & finish : {ms::LatLon(43.5469105, 1.2515389), ms::LatLon(43.5489222, 1.2563544)})
    TEST_ALMOST_EQUAL_ABS(FindCamera(start, finish).m_distFromBeginMeters, ms::DistanceOnEarth(start, camera), 1.0,
                          (finish));
}
}  // namespace speed_camera_notifications_tests
