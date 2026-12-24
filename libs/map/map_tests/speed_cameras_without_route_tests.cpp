#include "testing/testing.hpp"

#include "map/framework.hpp"
#include "map/routing_manager.hpp"
#include "map/routing_mark.hpp"

#include "drape_frontend/visual_params.hpp"

#include "routing/speed_camera.hpp"
#include "routing/speed_camera_manager.hpp"
#include "routing/speed_camera_tracker.hpp"

#include "indexer/data_source.hpp"
#include "indexer/mwm_set.hpp"

#include "platform/country_file.hpp"
#include "platform/local_country_file.hpp"
#include "platform/location.hpp"
#include "platform/settings.hpp"

#include "geometry/latlon.hpp"
#include "geometry/mercator.hpp"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace speed_cameras_without_route_tests
{
using namespace routing;

ms::LatLon const kOnRoad(53.8928, 27.56);

class Fixture
{
public:
  Fixture()
  {
    settings::Delete("SpeedCamerasWithoutRoute");
    df::VisualParams::Init(1.0, 1024);
    // The framework deletes the file of a deregistered map, and doesn't know the country of the test map.
    m_manager.GetCallbacksForTests().m_dataSourceGetter = [this]() -> DataSource & { return m_dataSource; };
    m_manager.GetCallbacksForTests().m_countryParentNameGetterFn = [](std::string const &) { return std::string(); };
    m_manager.SetTurnNotificationsLocale("en");
    m_cameras.SetMode(SpeedCameraManagerMode::Always);
    RegisterMap();
  }

  ~Fixture() { settings::Delete("SpeedCamerasWithoutRoute"); }

  void RegisterMap()
  {
    m_mwmId = m_dataSource.RegisterMap(platform::LocalCountryFile::MakeForTesting("minsk-pass")).first;
    TEST(m_mwmId.IsAlive(), ());
  }

  void RemoveMap() { m_dataSource.DeregisterMap(platform::CountryFile("minsk-pass")); }

  SpeedCameraWarnings Update()
  {
    location::GpsInfo info;
    info.m_latitude = kOnRoad.m_lat;
    info.m_longitude = kOnRoad.m_lon;
    info.m_bearing = 90;
    info.m_speed = 20;
    return m_manager.UpdateSpeedCamerasWithoutRoute(info);
  }

  /// There are no cameras on the test map.
  void ShowAlert()
  {
    m_cameras.OnCameraAhead(CameraAhead{100, 50, mercator::FromLatLon(kOnRoad)}, 20);
    std::vector<std::string> voices;
    m_cameras.GenerateNotifications(voices);
    TEST(m_cameras.GetAlert(), ());
  }

  bool IsMapOpen() const { return m_mwmId.GetInfo()->GetNumRefs() > 0; }

  FrozenDataSource m_dataSource;
  Framework m_framework{FrameworkParams(false /* m_enableDiffs */)};
  RoutingManager & m_manager = m_framework.GetRoutingManager();
  SpeedCameraManager & m_cameras = m_manager.GetSpeedCamManager();
  MwmSet::MwmId m_mwmId;
};

UNIT_TEST(SpeedCamerasWithoutRoute_MapRemoved)
{
  Fixture f;
  f.Update();
  TEST(f.IsMapOpen(), ());

  f.RemoveMap();
  f.Update();
  TEST(!f.m_mwmId.IsAlive(), ());

  f.RegisterMap();
  f.Update();
  TEST(f.IsMapOpen(), ());
}

UNIT_TEST(SpeedCamerasWithoutRoute_MapRemovedDuringAlert)
{
  Fixture f;
  f.Update();
  f.ShowAlert();

  f.RemoveMap();
  f.m_manager.GetRoadSpeedLimitMps(kOnRoad.m_lat, kOnRoad.m_lon, 90);
  f.m_manager.StopSpeedCamerasWithoutRoute();
  TEST(!f.m_cameras.GetAlert(), ());
}

UNIT_TEST(SpeedCamerasWithoutRoute_Stop)
{
  Fixture f;
  std::function<void()> const stops[] = {[&f] { f.m_manager.StopSpeedCamerasWithoutRoute(); },
                                         [&f]
  {
    f.m_manager.EnableSpeedCamerasWithoutRoute(false);
    f.Update();
  }, [&f]
  {
    f.m_cameras.SetMode(SpeedCameraManagerMode::Never);
    f.Update();
  }};

  for (auto const & stop : stops)
  {
    f.m_manager.EnableSpeedCamerasWithoutRoute(true);
    f.m_cameras.SetMode(SpeedCameraManagerMode::Always);
    f.Update();
    f.ShowAlert();
    TEST(f.IsMapOpen(), ());

    stop();
    TEST(!f.IsMapOpen(), ());
    f.m_cameras.SetMode(SpeedCameraManagerMode::Always);
    TEST(!f.m_cameras.GetAlert(), ());
  }
}

UNIT_TEST(SpeedCamerasWithoutRoute_Setting)
{
  Fixture f;
  TEST(f.m_manager.AreSpeedCamerasWithoutRouteEnabled(), ());
  f.m_manager.EnableSpeedCamerasWithoutRoute(false);
  TEST(!f.m_manager.AreSpeedCamerasWithoutRouteEnabled(), ());
}

UNIT_TEST(SpeedCamerasWithoutRoute_SpeedLimitCache)
{
  Fixture f;
  f.Update();
  f.m_manager.ResetRoadSpeedLimitCache();
  TEST(f.IsMapOpen(), ());
}

UNIT_TEST(SpeedCamerasWithoutRoute_RouteStarted)
{
  Fixture f;
  f.m_manager.SetRouteBuildingListener([](RouterResultCode, storage::CountriesSet const &) {});
  f.Update();
  f.ShowAlert();

  RouteMarkData start;
  start.m_position = mercator::FromLatLon(kOnRoad);
  f.m_manager.AddRoutePoint(std::move(start));
  RouteMarkData finish;
  finish.m_pointType = RouteMarkType::Finish;
  finish.m_position = mercator::FromLatLon({53.9, 27.57});
  f.m_manager.AddRoutePoint(std::move(finish));
  f.m_manager.BuildRoute();
  TEST(f.m_manager.IsRoutingActive(), ());
  TEST(!f.m_cameras.GetAlert(), ());

  // The camera of the route stays.
  f.ShowAlert();
  TEST(!f.Update().m_alert, ());
  f.m_manager.StopSpeedCamerasWithoutRoute();
  TEST(f.m_cameras.GetAlert(), ());

  f.m_manager.CloseRouting(true /* remove route points */);
  TEST(!f.m_cameras.GetAlert(), ());
}
}  // namespace speed_cameras_without_route_tests
