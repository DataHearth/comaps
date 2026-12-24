#include "testing/testing.hpp"

#include "routing/routing_integration_tests/routing_test_tools.hpp"

#include "routing/routing_tests/tools.hpp"

#include "routing/route.hpp"
#include "routing/routing_callbacks.hpp"
#include "routing/routing_helpers.hpp"
#include "routing/routing_session.hpp"
#include "routing/speed_camera_manager.hpp"

#include "platform/location.hpp"
#include "platform/measurement_utils.hpp"

#include "geometry/distance_on_sphere.hpp"
#include "geometry/point2d.hpp"

#include "base/assert.hpp"

#include <memory>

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
