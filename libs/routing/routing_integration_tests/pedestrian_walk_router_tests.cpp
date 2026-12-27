#include "testing/testing.hpp"

#include "routing/routing_integration_tests/routing_test_tools.hpp"

#include "map/pedestrian_walk_router.hpp"

#include "timetable/journey_planner.hpp"

#include "routing/route.hpp"
#include "routing/routing_options.hpp"
#include "routing/vehicle_mask.hpp"

#include "geometry/distance_on_sphere.hpp"
#include "geometry/latlon.hpp"
#include "geometry/mercator.hpp"

#include "base/cancellable.hpp"
#include "base/timer.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <thread>
#include <vector>

namespace pedestrian_walk_router_tests
{
using namespace routing;
using Direction = timetable::WalkRouter::Direction;
using Path = timetable::WalkRouter::Path;

uint32_t constexpr kMaxWalkSec = 40 * 60;
ms::LatLon constexpr kCapitole(43.6045, 1.4440);
ms::LatLon constexpr kCountryside(43.4610, 1.3270);

std::vector<ms::LatLon> GridAround(ms::LatLon const & point)
{
  double constexpr kStepDeg = 0.0035;

  std::vector<ms::LatLon> points;
  for (int i = -4; i <= 4; ++i)
    for (int j = -4; j <= 4; ++j)
      points.emplace_back(point.m_lat + i * kStepDeg, point.m_lon + j * kStepDeg);
  return points;
}

class WalkRouterTest
{
public:
  WalkRouterTest()
  {
    std::vector<platform::LocalCountryFile> files;
    integration::GetAllLocalFiles(files);
    m_fetcher = integration::CreateFeaturesFetcher(files);
    m_infoGetter = integration::CreateCountryInfoGetter();
    m_walk = std::make_unique<PedestrianWalkRouter>(integration::CreateVehicleRouter(
        m_fetcher->GetDataSource(), *m_infoGetter, m_traffic, files, VehicleType::Pedestrian));
  }

protected:
  std::optional<Path> Route(ms::LatLon const & from, ms::LatLon const & to)
  {
    return m_walk->Route(from, to, base::Cancellable());
  }

  // The roads to avoid are kept in the settings, where another test or the user may have left some.
  RoutingOptionSetter const m_avoidNothing{0 /* roadsMask */, VehicleType::Pedestrian};
  traffic::TrafficCache m_traffic;
  std::shared_ptr<FeaturesFetcher> m_fetcher;
  std::unique_ptr<storage::CountryInfoGetter> m_infoGetter;
  std::unique_ptr<PedestrianWalkRouter> m_walk;
};

UNIT_CLASS_TEST(WalkRouterTest, PedestrianWalkRouter_RouteIsThatOfTheRouter)
{
  auto const & components = integration::GetVehicleComponents(VehicleType::Pedestrian);
  for (auto const & point : {kCapitole, kCountryside})
  {
    for (auto const & stop : GridAround(point))
    {
      auto const [route, code] =
          integration::CalculateRoute(components, mercator::FromLatLon(point), {0., 0.}, mercator::FromLatLon(stop));
      auto const path = Route(point, stop);
      TEST_EQUAL(path.has_value(), code == RouterResultCode::NoError, (stop));
      if (!path)
        continue;
      TEST_EQUAL(path->m_sec, std::ceil(route->GetTotalTimeSec()), (stop));
      TEST_ALMOST_EQUAL_ABS(path->m_distanceM, route->GetTotalDistanceMeters(), 1.0, (stop));
      TEST(AlmostEqualAbs(path->m_points.front(), point, 1e-6), (path->m_points.front()));
      TEST(AlmostEqualAbs(path->m_points.back(), stop, 1e-6), (path->m_points.back(), stop));
      double lengthM = 0;
      for (size_t i = 1; i < path->m_points.size(); ++i)
      {
        TEST(!(path->m_points[i - 1] == path->m_points[i]), (stop));
        lengthM += ms::DistanceOnEarth(path->m_points[i - 1], path->m_points[i]);
      }
      TEST_ALMOST_EQUAL_ABS(path->m_distanceM, lengthM, 1.0, (stop));
    }
  }
}

// The planner searches again when a route takes longer than the time it was given before, be it by one second.
UNIT_CLASS_TEST(WalkRouterTest, PedestrianWalkRouter_RouteAgreesWithWalkTimes)
{
  size_t compared = 0, longer = 0;
  for (auto const & point : {kCapitole, kCountryside})
  {
    auto const stops = GridAround(point);
    for (auto const direction : {Direction::FromPoint, Direction::ToPoint})
    {
      auto const times = m_walk->WalkTimes(point, stops, kMaxWalkSec, direction, base::Cancellable());
      TEST_EQUAL(times.size(), stops.size(), ());
      for (size_t i = 0; i < stops.size(); ++i)
      {
        if (!times[i])
          continue;
        auto const path = direction == Direction::FromPoint ? Route(point, stops[i]) : Route(stops[i], point);
        TEST(path, (stops[i]));
        ++compared;
        if (path->m_sec > *times[i])
          ++longer;
        if (path->m_sec != *times[i])
          LOG(LINFO, ("Route:", path->m_sec, "wave:", *times[i], i, direction == Direction::FromPoint));
      }
      TEST(m_walk->WalkTimes(point, stops, kMaxWalkSec, direction, base::Cancellable()) == times,
           ("the routes leave the graph as it was"));
    }
  }
  LOG(LINFO, ("Compared:", compared, "longer:", longer));
  TEST_GREATER(compared, 200, ());
  TEST_LESS(longer * 20, compared, (longer, compared));
}
}  // namespace pedestrian_walk_router_tests
