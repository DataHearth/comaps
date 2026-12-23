#include "testing/testing.hpp"

#include "routing/index_graph_loader.hpp"
#include "routing/route.hpp"
#include "routing/routing_helpers.hpp"
#include "routing/speed_camera.hpp"
#include "routing/speed_camera_manager.hpp"
#include "routing/turns_notification_manager.hpp"

#include "routing/routing_tests/tools.hpp"

#include "platform/location.hpp"

#include "geometry/mercator.hpp"
#include "geometry/point_with_altitude.hpp"

#include <map>
#include <memory>
#include <vector>

namespace speed_camera_manager_tests
{
using namespace routing;

using Cams = std::vector<RouteSegment::SpeedCamera>;

uint8_t constexpr kNoLimit = SpeedCameraOnRoute::kNoSpeedInfo;

m2::PointD OnEquator(double lon)
{
  return mercator::FromLatLon(0.0, lon);
}

double D(double lon1, double lon2)
{
  return mercator::DistanceOnEarth(OnEquator(lon1), OnEquator(lon2));
}

/// @param lons Longitudes of the route points on the equator.
/// @param cameras Keys are indices of route segments. Segment |i| ends at |lons[i]|.
std::shared_ptr<Route> MakeCameraRoute(std::vector<double> const & lons, std::map<size_t, Cams> const & cameras)
{
  // The first point is doubled, since info about 1st point will be lost.
  std::vector<m2::PointD> geometry = {OnEquator(lons.front())};
  for (double const lon : lons)
    geometry.push_back(OnEquator(lon));

  std::vector<RouteSegment> segments;
  RouteSegmentsFrom({}, geometry, {}, {}, segments);
  FillSegmentInfo(std::vector<double>(segments.size(), 0.0), segments);
  for (auto const & [idx, cams] : cameras)
    segments[idx].SetSpeedCameraInfo(Cams(cams));

  auto route = std::make_shared<Route>("TestRouter", 0 /* route id */);
  route->SetRoutingSettings(GetRoutingSettings(VehicleType::Car));
  route->SetGeometry(geometry.begin(), geometry.end());
  route->SetSubroteAttrs(std::vector<Route::SubrouteAttrs>({Route::SubrouteAttrs(
      geometry::PointWithAltitude(geometry.front(), geometry::kDefaultAltitudeMeters),
      geometry::PointWithAltitude(geometry.back(), geometry::kDefaultAltitudeMeters), 0, segments.size())}));
  route->SetRouteSegments(std::move(segments));
  return route;
}

class Drive
{
public:
  Drive(std::vector<double> const & lons, std::map<size_t, Cams> const & cameras)
    : m_route(MakeCameraRoute(lons, cameras))
    , m_manager(m_notificationManager)
  {
    m_manager.SetRoute(m_route);
  }

  SpeedCameraOnRoute const & MoveTo(double lon)
  {
    location::GpsInfo info;
    info.m_latitude = 0.0;
    info.m_longitude = lon;
    info.m_horizontalAccuracy = 2;
    info.m_speed = 20.0;

    TEST(m_route->MoveIterator(info), (lon));
    m_manager.OnLocationPositionChanged(info);
    return m_manager.GetClosestCamForTests();
  }

private:
  std::shared_ptr<Route> m_route;
  turns::sound::NotificationManager m_notificationManager;
  SpeedCameraManager m_manager;
};

void TestCameras(Cams const & actual, Cams const & expected)
{
  TEST_EQUAL(actual.size(), expected.size(), (actual));
  for (size_t i = 0; i < actual.size(); ++i)
  {
    TEST(actual[i].EqualCoef(expected[i]), (actual, expected));
    TEST_EQUAL(actual[i].m_maxSpeedKmPH, expected[i].m_maxSpeedKmPH, (actual, expected));
  }
}

UNIT_TEST(SpeedCameraManager_FirstCheckedSegment)
{
  Drive drive({0, 0.002, 0.004}, {{1, {{0.5, 80}}}});

  auto const & cam = drive.MoveTo(0);
  TEST(cam.IsValid(), ());
  TEST_ALMOST_EQUAL_ABS(cam.m_distFromBeginMeters, D(0, 0.001), 1.0, ());
}

UNIT_TEST(SpeedCameraManager_CameraBeyondLookAhead)
{
  std::vector<double> lons;
  for (size_t i = 0; i <= 20; ++i)
    lons.push_back(0.003 * i);
  Drive drive(lons, {{12, {{0.25, 80}}}, {13, {{0.25, 50}}}});

  for (size_t i = 0; i <= 30; ++i)
    drive.MoveTo(0.001 * i);

  auto const first = drive.MoveTo(0.031);
  drive.MoveTo(0.033);
  auto const second = drive.MoveTo(0.035);
  TEST(first.IsValid(), ());
  TEST(second.IsValid(), ());
  TEST_ALMOST_EQUAL_ABS(first.m_distFromBeginMeters, D(0, 0.03375), 1.0, ());
  TEST_ALMOST_EQUAL_ABS(second.m_distFromBeginMeters, D(0, 0.03675), 1.0, ());
}

UNIT_TEST(SpeedCameraManager_SeveralCamerasOnSegment)
{
  Drive drive({0, 0.002, 0.006}, {{2, {{0.25, 80}, {0.75, 50}}}});

  auto const first = drive.MoveTo(0);
  TEST(first.IsValid(), ());
  TEST_ALMOST_EQUAL_ABS(first.m_distFromBeginMeters, D(0, 0.003), 1.0, ());

  drive.MoveTo(0.0015);
  auto const second = drive.MoveTo(0.0035);
  TEST(second.IsValid(), ());
  TEST_ALMOST_EQUAL_ABS(second.m_distFromBeginMeters, D(0, 0.005), 1.0, ());
}

UNIT_TEST(SpeedCameraManager_SameCameraOnTwoSegments)
{
  Drive drive({0, 0.002, 0.004}, {{1, {{1.0, kNoLimit}}}, {2, {{0.0, 80}}}});

  auto const & cam = drive.MoveTo(0);
  TEST(cam.IsValid(), ());
  TEST_EQUAL(cam.m_maxSpeedKmH, 80, ());

  drive.MoveTo(0.0015);
  TEST(!drive.MoveTo(0.0025).IsValid(), ());
}

UNIT_TEST(GetCamerasAlongSegment_Backward)
{
  Cams const cams = {{0.2, 80}, {0.7, 50}};
  TestCameras(GetCamerasAlongSegment(cams, true /* isForward */), {{0.2, 80}, {0.7, 50}});
  TestCameras(GetCamerasAlongSegment(cams, false /* isForward */), {{0.3, 50}, {0.8, 80}});
}

UNIT_TEST(GetCamerasOnPart_Smoke)
{
  Cams const cams = {{0.0, 50}, {0.5, 80}, {1.0, 30}};
  TestCameras(GetCamerasOnPart(cams, 400, 0, 400), cams);
  TestCameras(GetCamerasOnPart(cams, 400, 100, 400), {{1.0 / 3.0, 80}, {1.0, 30}});
  TestCameras(GetCamerasOnPart(cams, 400, 0, 250), {{0.0, 50}, {0.8, 80}});
  TestCameras(GetCamerasOnPart(cams, 400, 250, 350), {});
  TestCameras(GetCamerasOnPart(cams, 400, 200, 200), {});
}
}  // namespace speed_camera_manager_tests
