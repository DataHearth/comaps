#include "testing/testing.hpp"

#include "routing/index_graph_loader.hpp"
#include "routing/route.hpp"
#include "routing/speed_camera.hpp"
#include "routing/speed_camera_manager.hpp"
#include "routing/turns_notification_manager.hpp"

#include "routing/routing_tests/tools.hpp"

#include "platform/location.hpp"
#include "platform/measurement_utils.hpp"
#include "platform/settings.hpp"

#include "geometry/mercator.hpp"

#include "base/thread.hpp"

#include <map>
#include <memory>
#include <string>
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

double LonAt(double distanceM)
{
  return distanceM / D(0, 1);
}

class Drive
{
public:
  Drive(std::vector<double> const & lons, std::map<size_t, Cams> const & cameras,
        SpeedCameraManagerMode mode = SpeedCameraManagerMode::Always)
    : m_route(MakeCameraRoute(lons, cameras))
    , m_manager(m_notificationManager)
  {
    m_notificationManager.SetLocaleWithJsonForTesting(R"({
        "in_50_meters": "50", "in_100_meters": "100", "in_150_meters": "150", "in_200_meters": "200",
        "in_250_meters": "250", "in_300_meters": "300", "in_350_meters": "350", "in_400_meters": "400",
        "in_500_meters": "500", "speed_camera": "camera"})",
                                                      "en");
    m_manager.SetMode(mode);
    m_manager.SetSpeedCamShowCallback([this](m2::PointD const &, double) { ++m_shownCount; });
    m_manager.SetRoute(m_route);
  }

  SpeedCameraOnRoute const & MoveTo(double lon, double speedKmpH = 72.0)
  {
    location::GpsInfo info;
    info.m_latitude = 0.0;
    info.m_longitude = lon;
    info.m_horizontalAccuracy = 2;
    info.m_speed = measurement_utils::KmphToMps(speedKmpH);

    TEST(m_route->MoveIterator(info), (lon));
    m_manager.OnLocationPositionChanged(info);
    return m_manager.GetClosestCamForTests();
  }

  /// Moves with one measure per second and listens to every signal.
  void Ride(double fromM, double toM, double speedKmpH)
  {
    for (double distanceM = fromM; distanceM <= toM; distanceM += measurement_utils::KmphToMps(speedKmpH))
    {
      MoveTo(LonAt(distanceM), speedKmpH);
      m_manager.GenerateNotifications(m_voices);
      if (m_manager.ShouldPlayBeepSignal())
        ++m_beeps;
      if (m_manager.GetAlert())
        ++m_alerts;
    }
  }

  std::shared_ptr<Route> m_route;
  turns::sound::NotificationManager m_notificationManager;
  SpeedCameraManager m_manager;

  std::vector<std::string> m_voices;
  size_t m_beeps = 0;
  size_t m_alerts = 0;
  size_t m_shownCount = 0;
};

using Voices = std::vector<std::string>;

std::vector<double> const kRoad = {0, LonAt(2000)};

/// A camera is 1000 meters after the beginning of |kRoad|.
std::map<size_t, Cams> OneCamera(uint8_t limitKmpH)
{
  return {{1, {{0.5, limitKmpH}}}};
}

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

UNIT_TEST(SpeedCameraManager_DefaultModeIsAlways)
{
  turns::sound::NotificationManager notificationManager;

  settings::Delete("speed_cam_mode");
  TEST_EQUAL(SpeedCameraManager(notificationManager).GetMode(), SpeedCameraManagerMode::Always, ());

  SpeedCameraManager(notificationManager).SetMode(SpeedCameraManagerMode::Auto);
  TEST_EQUAL(SpeedCameraManager(notificationManager).GetMode(), SpeedCameraManagerMode::Auto, ());

  settings::Delete("speed_cam_mode");
}

UNIT_TEST(SpeedCameraManager_AlwaysMode)
{
  Drive drive(kRoad, OneCamera(80));
  drive.Ride(0, 1500, 70);
  TEST_EQUAL(drive.m_voices, Voices({"200, camera", "100, camera"}), ());
  TEST_EQUAL(drive.m_beeps, 0, ());
  TEST_EQUAL(drive.m_shownCount, 1, ());
}

UNIT_TEST(SpeedCameraManager_AutoMode)
{
  {
    Drive drive(kRoad, OneCamera(80), SpeedCameraManagerMode::Auto);
    drive.Ride(0, 1500, 70);
    TEST(drive.m_voices.empty(), (drive.m_voices));
    TEST_EQUAL(drive.m_beeps, 0, ());
    TEST_EQUAL(drive.m_alerts, 0, ());
  }
  {
    Drive drive(kRoad, OneCamera(80), SpeedCameraManagerMode::Auto);
    drive.Ride(0, 1500, 100);
    TEST_EQUAL(drive.m_voices, Voices({"300, camera", "100, camera"}), ());
    TEST_EQUAL(drive.m_beeps, 1, ());
    TEST_GREATER(drive.m_alerts, 0, ());
  }
  {
    // The driver slows down after the first announcement.
    Drive drive(kRoad, OneCamera(80), SpeedCameraManagerMode::Auto);
    drive.Ride(0, 740, 100);
    TEST_EQUAL(drive.m_voices, Voices({"300, camera"}), ());
    TEST(drive.m_manager.GetAlert()->m_limitExceeded, ());

    drive.Ride(760, 990, 70);
    TEST_EQUAL(drive.m_voices.size(), 1, (drive.m_voices));
    TEST_EQUAL(drive.m_beeps, 0, ());
    TEST(drive.m_manager.GetAlert(), ());
    TEST(!drive.m_manager.GetAlert()->m_limitExceeded, ());
  }
}

UNIT_TEST(SpeedCameraManager_AutoModeUnknownLimit)
{
  Drive drive(kRoad, OneCamera(kNoLimit), SpeedCameraManagerMode::Auto);
  drive.Ride(0, 950, 70);
  TEST_EQUAL(drive.m_voices, Voices({"200, camera", "100, camera"}), ());
  TEST_EQUAL(drive.m_beeps, 0, ());
  TEST(drive.m_manager.GetAlert(), ());
  TEST_LESS(drive.m_manager.GetAlert()->m_limitMps, 0, ());
  TEST(!drive.m_manager.GetAlert()->m_limitExceeded, ());
}

UNIT_TEST(SpeedCameraManager_NeverMode)
{
  Drive drive(kRoad, OneCamera(80), SpeedCameraManagerMode::Never);
  drive.Ride(0, 1500, 100);
  TEST(drive.m_voices.empty(), (drive.m_voices));
  TEST_EQUAL(drive.m_beeps, 0, ());
  TEST_EQUAL(drive.m_alerts, 0, ());
  TEST_EQUAL(drive.m_shownCount, 0, ());
}

UNIT_TEST(SpeedCameraManager_NeverModeSetNearCamera)
{
  Drive drive(kRoad, OneCamera(80));
  drive.Ride(0, 740, 100);
  TEST(drive.m_manager.GetAlert(), ());
  drive.m_manager.SetMode(SpeedCameraManagerMode::Never);
  TEST(!drive.m_manager.GetAlert(), ());
}

UNIT_TEST(SpeedCameraManager_AlertLifetime)
{
  Drive drive(kRoad, OneCamera(80));
  drive.Ride(0, 700, 90);
  TEST(!drive.m_manager.GetAlert(), ());

  for (double const distanceM : {760.0, 800.0, 900.0, 995.0})
  {
    drive.Ride(distanceM, distanceM, 90);
    auto const alert = drive.m_manager.GetAlert();
    TEST(alert, (distanceM));
    TEST_ALMOST_EQUAL_ABS(alert->m_distanceM, 1000.0 - distanceM, 1.0, ());
    TEST_ALMOST_EQUAL_ABS(alert->m_limitMps, measurement_utils::KmphToMps(80), 1e-6, ());
    TEST(alert->m_limitExceeded, (distanceM));
  }

  drive.MoveTo(LonAt(1005), 90);
  TEST(!drive.m_manager.GetAlert(), ());
}

UNIT_TEST(SpeedCameraManager_VoiceKeptUntilRead)
{
  Drive drive(kRoad, OneCamera(80));
  drive.MoveTo(LonAt(700), 90);
  drive.MoveTo(LonAt(750), 90);
  drive.MoveTo(LonAt(800), 90);

  Voices voices;
  drive.m_manager.GenerateNotifications(voices);
  drive.m_manager.GenerateNotifications(voices);
  TEST_EQUAL(voices, Voices({"200, camera"}), ());
}

// Platforms read notifications at each GPS measure, when the last known position is up to 200 ms old.
UNIT_TEST(SpeedCameraManager_VoiceAtNearestGpsMeasure)
{
  Drive drive(kRoad, OneCamera(kNoLimit));
  // It is 373 meters to the camera here and less than 366 meters after the sleep.
  drive.MoveTo(LonAt(627), 130);
  threads::Sleep(200);

  Voices voices;
  drive.m_manager.GenerateNotifications(voices);
  TEST_EQUAL(voices, Voices({"350, camera"}), ());
}

// There are no new positions when the car leaves the route.
UNIT_TEST(SpeedCameraManager_NoVoiceWithoutNewPosition)
{
  Drive drive(kRoad, OneCamera(kNoLimit));
  drive.MoveTo(LonAt(600), 130);

  Voices voices;
  drive.m_manager.GenerateNotifications(voices);
  threads::Sleep(1000);
  drive.m_manager.GenerateNotifications(voices);
  TEST(voices.empty(), (voices));
}

// The route finishes just after the camera, so the last measure moves the route and not the manager.
UNIT_TEST(SpeedCameraManager_PassedBeforeRead)
{
  Drive drive(kRoad, OneCamera(80));
  drive.Ride(740, 850, 90);
  TEST_EQUAL(drive.m_voices, Voices({"250, camera"}), ());
  TEST(drive.m_manager.GetAlert(), ());
  drive.MoveTo(LonAt(980), 90);

  location::GpsInfo info;
  info.m_longitude = LonAt(1005);
  info.m_horizontalAccuracy = 2;
  TEST(drive.m_route->MoveIterator(info), ());

  Voices voices;
  drive.m_manager.GenerateNotifications(voices);
  TEST(voices.empty(), (voices));
  TEST(!drive.m_manager.GetAlert(), ());
}

UNIT_TEST(SpeedCameraManager_CloseCameras)
{
  Drive drive(kRoad, {{1, {{0.5, 80}, {0.53, 80}}}});
  drive.Ride(0, 1000, 90);
  TEST_EQUAL(drive.m_voices, Voices({"250, camera", "100, camera"}), ());

  drive.Ride(1010, 1500, 90);
  TEST_EQUAL(drive.m_voices, Voices({"250, camera", "100, camera", "50, camera"}), ());
}

UNIT_TEST(SpeedCameraManager_RouteRebuilt)
{
  Drive drive(kRoad, OneCamera(80));
  drive.Ride(0, 800, 90);
  TEST_EQUAL(drive.m_voices, Voices({"250, camera"}), ());

  drive.m_manager.Reset();
  TEST(!drive.m_manager.GetAlert(), ());

  drive.m_route = MakeCameraRoute({LonAt(850), LonAt(2000)}, {{1, {{150.0 / 1150.0, 80}}}});
  drive.m_manager.SetRoute(drive.m_route);
  drive.Ride(850, 1500, 90);
  TEST_EQUAL(drive.m_voices, Voices({"250, camera", "150, camera"}), ());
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
