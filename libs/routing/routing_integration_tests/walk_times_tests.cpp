#include "testing/testing.hpp"

#include "routing/routing_integration_tests/routing_test_tools.hpp"

#include "routing/index_router.hpp"
#include "routing/route.hpp"
#include "routing/routing_callbacks.hpp"
#include "routing/routing_options.hpp"
#include "routing/vehicle_mask.hpp"

#include "geometry/mercator.hpp"
#include "geometry/point2d.hpp"

#include "base/cancellable.hpp"
#include "base/math.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <vector>

namespace walk_times_tests
{
using namespace routing;
using mercator::FromLatLon;
using WalkDirection = IndexRouter::WalkDirection;
using Times = std::vector<std::optional<uint32_t>>;

uint32_t constexpr kMaxWalkSec = 20 * 60;
uint32_t constexpr kMaxLongWalkSec = 40 * 60;

m2::PointD Capitole()
{
  return FromLatLon(43.6045, 1.4440);
}

std::vector<m2::PointD> GridAroundCapitole()
{
  double constexpr kStepDeg = 0.003;

  std::vector<m2::PointD> points;
  for (int i = -3; i <= 3; ++i)
    for (int j = -3; j <= 3; ++j)
      points.push_back(FromLatLon(43.6045 + i * kStepDeg, 1.4440 + j * kStepDeg));
  return points;
}

struct Walks
{
  m2::PointD m_point;
  std::vector<m2::PointD> m_stops;
};

// Places in the suburbs and in the countryside, most of them a few meters from a road.
std::vector<Walks> const & SparseWalks()
{
  static std::vector<Walks> const walks = {
      // A stop at the kerb of a road, with other roads which are not connected to it 40 to 150 m away.
      {FromLatLon(43.3999, 1.42065), {FromLatLon(43.3986, 1.41889)}},
      {FromLatLon(43.6333, 1.40887), {FromLatLon(43.6332, 1.40715)}},
      {FromLatLon(43.6732, 1.29037), {FromLatLon(43.6727, 1.28728)}},
      {FromLatLon(43.6, 1.27352), {FromLatLon(43.5986, 1.2789), FromLatLon(43.6073, 1.28006)}},
      {FromLatLon(43.6045, 1.22419), {FromLatLon(43.6073, 1.23326), FromLatLon(43.6029, 1.23098)}},
      // The way of the route is over 20 minutes, a shorter one which the router does not like is under.
      {FromLatLon(43.5856, 1.31279), {FromLatLon(43.5846, 1.30439), FromLatLon(43.5868, 1.30069)}},
      {FromLatLon(43.3267, 1.49369), {FromLatLon(43.3179, 1.50107), FromLatLon(43.3171, 1.50007)}},
      {FromLatLon(43.6796022, 1.4484183), {FromLatLon(43.67563, 1.4384778)}},
      // The nearest road to the stop is over 20 minutes away, the next one is not on the way.
      {FromLatLon(43.3302895, 1.39594573), {FromLatLon(43.3351395, 1.40040554)}},
      // The same, without any reached road where the router looks first.
      {FromLatLon(43.4422951, 1.40349948), {FromLatLon(43.4396821, 1.41661784)}},
      {FromLatLon(43.3863759, 1.43493207), {FromLatLon(43.3829349, 1.43156352)}},
      // The preferred way to the stop, over 20 minutes, leads to a road on the other side of the nearest one.
      {FromLatLon(43.66146, 1.42744), {FromLatLon(43.6529, 1.42324)}},
      // The nearest road to the stop is not connected to the other ones and does not count.
      {FromLatLon(43.560914, 1.5220013), {FromLatLon(43.563685, 1.5122411)}},
      {FromLatLon(43.622828, 1.376565), {FromLatLon(43.629818, 1.3722979)}},
      // A road near the stop is not reached, the route arrives by another one.
      {FromLatLon(43.6196, 1.46698), {FromLatLon(43.6125, 1.4734), FromLatLon(43.617, 1.46724)}},
      // The point and the stops are on the same road, which is not connected to the other ones.
      {FromLatLon(43.391221, 1.441449), {FromLatLon(43.391582, 1.4414491), FromLatLon(43.39053, 1.4411545)}},
      // Short dead ends.
      {FromLatLon(43.584919, 1.2839331), {FromLatLon(43.584789, 1.2840731)}},
      {FromLatLon(43.612737, 1.4732751), {FromLatLon(43.612955, 1.4717045)}},
  };
  return walks;
}

IndexRouter & GetRouter()
{
  return static_cast<IndexRouter &>(integration::GetVehicleComponents(VehicleType::Pedestrian).GetRouter());
}

Times CalculateWalkTimes(m2::PointD const & point, std::vector<m2::PointD> const & stops, uint32_t maxSec,
                         WalkDirection direction)
{
  return GetRouter().CalculateWalkTimes(point, stops, maxSec, direction, base::Cancellable());
}

double GetRouteTime(m2::PointD const & from, m2::PointD const & to)
{
  auto const [route, code] =
      integration::CalculateRoute(integration::GetVehicleComponents(VehicleType::Pedestrian), from, {0., 0.}, to);
  TEST_EQUAL(code, RouterResultCode::NoError, (mercator::ToLatLon(from), mercator::ToLatLon(to)));
  return route->GetTotalTimeSec();
}

void TestTimesMatchRoutes(Walks const & walks, uint32_t maxSec, WalkDirection direction)
{
  auto const & [point, stops] = walks;
  bool const fromPoint = direction == WalkDirection::FromPoint;
  auto const times = CalculateWalkTimes(point, stops, maxSec, direction);
  TEST_EQUAL(times.size(), stops.size(), ());

  for (size_t i = 0; i < stops.size(); ++i)
  {
    double const routeSec = fromPoint ? GetRouteTime(point, stops[i]) : GetRouteTime(stops[i], point);
    double const toleranceSec = std::max(30.0, 0.1 * routeSec);
    if (times[i])
      TEST(AlmostEqualAbs(double(*times[i]), routeSec, toleranceSec),
           (mercator::ToLatLon(point), mercator::ToLatLon(stops[i]), maxSec, fromPoint, *times[i], routeSec));
    else
      TEST_GREATER(routeSec + toleranceSec, maxSec,
                   (mercator::ToLatLon(point), mercator::ToLatLon(stops[i]), fromPoint));
  }
}

// The roads to avoid are kept in the settings, where another test or the user may have left some.
class WalkTimes
{
  RoutingOptionSetter const m_avoidNothing{0 /* roadsMask */, VehicleType::Pedestrian};
};

UNIT_CLASS_TEST(WalkTimes, MatchThePedestrianRoute)
{
  TestTimesMatchRoutes({Capitole(), GridAroundCapitole()}, kMaxWalkSec, WalkDirection::FromPoint);
}

UNIT_CLASS_TEST(WalkTimes, ToPointIsTheReverseRoute)
{
  TestTimesMatchRoutes({Capitole(), GridAroundCapitole()}, kMaxWalkSec, WalkDirection::ToPoint);
}

UNIT_CLASS_TEST(WalkTimes, MatchThePedestrianRouteWhereRoadsAreSparse)
{
  for (auto const & walks : SparseWalks())
    for (auto const maxSec : {kMaxWalkSec, kMaxLongWalkSec})
      for (auto const direction : {WalkDirection::FromPoint, WalkDirection::ToPoint})
        TestTimesMatchRoutes(walks, maxSec, direction);
}

UNIT_CLASS_TEST(WalkTimes, DoNotDependOnTheLimit)
{
  auto allWalks = SparseWalks();
  allWalks.push_back({Capitole(), GridAroundCapitole()});

  for (auto const & [point, stops] : allWalks)
  {
    for (auto const direction : {WalkDirection::FromPoint, WalkDirection::ToPoint})
    {
      auto expected = CalculateWalkTimes(point, stops, kMaxLongWalkSec, direction);
      for (auto & time : expected)
        if (time && *time > kMaxWalkSec)
          time.reset();
      TEST(CalculateWalkTimes(point, stops, kMaxWalkSec, direction) == expected,
           (mercator::ToLatLon(point), direction == WalkDirection::FromPoint));
    }
  }
}

UNIT_CLASS_TEST(WalkTimes, PreferredRoadBehindANearerOne)
{
  // The preferred way to the stop is over the limit and leads to the wrong side of a nearer road. Another one is not.
  uint32_t constexpr kMaxSec = 300;
  std::vector<Walks> const allWalks = {{FromLatLon(43.70993, 1.39103), {FromLatLon(43.71037, 1.38831)}},
                                       {FromLatLon(43.5123959, 1.5216565), {FromLatLon(43.5108251, 1.5226458)}}};

  for (auto const & walks : allWalks)
  {
    for (auto const direction : {WalkDirection::FromPoint, WalkDirection::ToPoint})
    {
      TEST(CalculateWalkTimes(walks.m_point, walks.m_stops, kMaxSec, direction).front(),
           (mercator::ToLatLon(walks.m_point), direction == WalkDirection::FromPoint));
      TestTimesMatchRoutes(walks, kMaxSec, direction);
    }
  }
}

UNIT_CLASS_TEST(WalkTimes, StopsBeyondTheLimit)
{
  uint32_t constexpr kMaxSec = 300;

  auto stops = GridAroundCapitole();
  stops.push_back(FromLatLon(43.6045, 1.4811));  // 3 km to the east

  for (auto const direction : {WalkDirection::FromPoint, WalkDirection::ToPoint})
  {
    auto const times = CalculateWalkTimes(Capitole(), stops, kMaxSec, direction);
    TEST_EQUAL(times.size(), stops.size(), ());
    TEST(!times.back(), ());

    size_t reached = 0;
    for (auto const & time : times)
    {
      if (!time)
        continue;
      TEST_LESS_OR_EQUAL(*time, kMaxSec, ());
      ++reached;
    }
    TEST_GREATER(reached, 1, ());
  }
}

UNIT_CLASS_TEST(WalkTimes, Cancelled)
{
  base::Cancellable cancelled;
  cancelled.Cancel();

  auto const stops = GridAroundCapitole();
  auto const times =
      GetRouter().CalculateWalkTimes(Capitole(), stops, kMaxWalkSec, WalkDirection::FromPoint, cancelled);
  TEST(times == Times(stops.size()), ());
}

UNIT_CLASS_TEST(WalkTimes, CancelledOnTheWay)
{
  class CancelledLater : public base::Cancellable
  {
  public:
    explicit CancelledLater(size_t calls) : m_calls(calls) {}
    bool IsCancelled() const override { return m_calls == 0 || --m_calls == 0; }

  private:
    size_t mutable m_calls;
  };

  auto const stops = GridAroundCapitole();
  for (size_t const calls : {2, 100})
  {
    auto const times =
        GetRouter().CalculateWalkTimes(Capitole(), stops, kMaxWalkSec, WalkDirection::FromPoint, CancelledLater(calls));
    TEST(times == Times(stops.size()), (calls));
  }
}

UNIT_CLASS_TEST(WalkTimes, StopsOnTheRoadOfThePoint)
{
  // Next to a long segment in the countryside.
  double constexpr kLat = 43.4610;
  double constexpr kLon = 1.3270;
  double constexpr kStepDeg = 0.0002;

  auto const point = FromLatLon(kLat, kLon);
  std::vector<m2::PointD> stops;
  for (int i = -1; i <= 1; ++i)
    for (int j = -1; j <= 1; ++j)
      stops.push_back(FromLatLon(kLat + i * kStepDeg, kLon + j * kStepDeg));

  for (auto const direction : {WalkDirection::FromPoint, WalkDirection::ToPoint})
  {
    auto const times = CalculateWalkTimes(point, stops, kMaxWalkSec, direction);
    for (size_t i = 0; i < stops.size(); ++i)
    {
      double const routeSec =
          direction == WalkDirection::FromPoint ? GetRouteTime(point, stops[i]) : GetRouteTime(stops[i], point);
      TEST(times[i], (mercator::ToLatLon(stops[i])));
      TEST_ALMOST_EQUAL_ABS(double(*times[i]), routeSec, 5.0, (mercator::ToLatLon(stops[i])));
    }
  }
}

UNIT_CLASS_TEST(WalkTimes, DoNotDependOnEarlierCalls)
{
  auto const stops = GridAroundCapitole();
  auto const calculate = [&stops] { return CalculateWalkTimes(Capitole(), stops, 600, WalkDirection::ToPoint); };

  GetRouter().ClearState();
  auto const times = calculate();
  TEST(calculate() == times, ());

  auto const routeSec = GetRouteTime(stops.front(), Capitole());
  TEST(calculate() == times, ());
  TEST_EQUAL(GetRouteTime(stops.front(), Capitole()), routeSec, ());

  CalculateWalkTimes(stops.front(), stops, 600, WalkDirection::FromPoint);
  TEST(calculate() == times, ());
}

UNIT_CLASS_TEST(WalkTimes, OutsideTheMaps)
{
  auto const paris = FromLatLon(48.8566, 2.3522);
  auto const ocean = FromLatLon(45.0, -20.0);

  for (auto const direction : {WalkDirection::FromPoint, WalkDirection::ToPoint})
  {
    auto const times = CalculateWalkTimes(Capitole(), {paris, Capitole(), ocean}, kMaxWalkSec, direction);
    TEST_EQUAL(times.size(), 3, ());
    TEST(!times[0], ());
    TEST(times[1], ());
    TEST(!times[2], ());

    for (auto const & point : {paris, ocean})
      TEST(CalculateWalkTimes(point, {Capitole(), point}, kMaxWalkSec, direction) == Times(2), ());
  }

  TEST(CalculateWalkTimes(Capitole(), {}, kMaxWalkSec, WalkDirection::FromPoint).empty(), ());
}
}  // namespace walk_times_tests
