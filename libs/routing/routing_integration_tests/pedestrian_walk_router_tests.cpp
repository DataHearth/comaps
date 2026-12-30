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
using RouteAnswer = timetable::WalkRouter::RouteAnswer;
using Status = RouteAnswer::Status;

uint32_t constexpr kMaxWalkSec = 40 * 60;
uint32_t constexpr kNoLimitSec = 12 * 3600;
ms::LatLon constexpr kCapitole(43.6045, 1.4440);
ms::LatLon constexpr kCountryside(43.4610, 1.3270);
// Two stops 24 m from one another. The second one is on a footway that is not connected to the others.
ms::LatLon constexpr kPlatform(43.593501918, 1.418651645), kOtherPlatform(43.593719557, 1.418665458);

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
  RouteAnswer Route(ms::LatLon const & from, ms::LatLon const & to, uint32_t maxSec = kNoLimitSec)
  {
    return m_walk->Route(from, to, maxSec, base::Cancellable());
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
      auto const [status, path] = Route(point, stop);
      TEST(status == (code == RouterResultCode::NoError ? Status::Found : Status::NoWay), (stop));
      if (status != Status::Found)
        continue;
      TEST_EQUAL(path.m_sec, std::ceil(route->GetTotalTimeSec()), (stop));
      TEST_ALMOST_EQUAL_ABS(path.m_distanceM, route->GetTotalDistanceMeters(), 1.0, (stop));
      TEST(AlmostEqualAbs(path.m_points.front(), point, 1e-6), (path.m_points.front()));
      TEST(AlmostEqualAbs(path.m_points.back(), stop, 1e-6), (path.m_points.back(), stop));
      double lengthM = 0;
      for (size_t i = 1; i < path.m_points.size(); ++i)
      {
        TEST(!(path.m_points[i - 1] == path.m_points[i]), (stop));
        lengthM += ms::DistanceOnEarth(path.m_points[i - 1], path.m_points[i]);
      }
      TEST_ALMOST_EQUAL_ABS(path.m_distanceM, lengthM, 1.0, (stop));

      // The limit does not change the route, down to its last second.
      auto const limited = Route(point, stop, path.m_sec);
      TEST(limited.m_status == Status::Found && limited.m_path.m_points == path.m_points, (stop, path.m_sec));
      TEST(Route(point, stop, path.m_sec - 1).m_status != Status::Found, (stop, path.m_sec));
    }
  }
}

UNIT_CLASS_TEST(WalkRouterTest, PedestrianWalkRouter_LooksWithinTheLimit)
{
  auto const measure = [this](uint32_t maxSec, Status expected)
  {
    base::Timer const timer;
    TEST(Route(kCapitole, kCountryside, maxSec).m_status == expected, (maxSec));
    return timer.ElapsedSeconds();
  };
  measure(kNoLimitSec, Status::Found);  // Loads the roads.
  auto const foundSec = measure(kNoLimitSec, Status::Found);
  auto const refusedSec = measure(kMaxWalkSec, Status::NoWay);
  LOG(LINFO, ("Seconds with the route:", foundSec, "without:", refusedSec));
  TEST_LESS(refusedSec, foundSec / 2, ());
}

UNIT_CLASS_TEST(WalkRouterTest, PedestrianWalkRouter_StopOnAnIsland)
{
  for (auto const & [from, to] : {std::pair(kPlatform, kOtherPlatform), std::pair(kOtherPlatform, kPlatform)})
  {
    auto const [status, path] = Route(from, to, kMaxWalkSec);
    TEST(status == Status::Found, (from, to));
    TEST_LESS(path.m_sec, 180, (from, to));
  }
}

// Tarn is not among the maps of the test.
UNIT_CLASS_TEST(WalkRouterTest, PedestrianWalkRouter_NoMap)
{
  ms::LatLon constexpr kAlbi(43.9280, 2.1480), kAlbiStation(43.9210, 2.1400);
  TEST(Route(kAlbi, kAlbiStation).m_status == Status::NoMap, ());
  TEST(Route(kCapitole, kAlbi).m_status == Status::NoMap, ());
  TEST(Route(kAlbi, kCapitole).m_status == Status::NoMap, ());
  // Abkhazia belongs to two countries of the list of maps, so it has no parent.
  TEST(Route({43.0015, 41.0234}, {43.0050, 41.0300}).m_status == Status::NoMap, ());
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
        auto const [status, path] = direction == Direction::FromPoint ? Route(point, stops[i]) : Route(stops[i], point);
        TEST(status == Status::Found, (stops[i]));
        ++compared;
        if (path.m_sec > *times[i])
          ++longer;
        if (path.m_sec != *times[i])
          LOG(LINFO, ("Route:", path.m_sec, "wave:", *times[i], i, direction == Direction::FromPoint));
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
