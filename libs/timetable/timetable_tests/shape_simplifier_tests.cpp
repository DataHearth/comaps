#include "testing/testing.hpp"

#include "timetable/shape_simplifier.hpp"

#include "geometry/distance_on_sphere.hpp"

#include "base/math.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace shape_simplifier_tests
{
using namespace timetable;

ms::LatLon At(double eastM, double northM)
{
  double constexpr kLat = 43.6;
  double const degree = ms::DistanceOnEarth(0, 0, 1, 0);
  return {kLat + northM / degree, 1.44 + eastM / (degree * std::cos(math::DegToRad(kLat)))};
}

// Adds points every |stepM| up to |to|, itself included.
void DrawTo(std::vector<ms::LatLon> & shape, ms::LatLon const & to, double stepM = 10)
{
  ms::LatLon const from = shape.back();
  int const count = std::max(1, static_cast<int>(std::lround(ms::DistanceOnEarth(from, to) / stepM)));
  for (int i = 1; i <= count; ++i)
  {
    double const k = static_cast<double>(i) / count;
    shape.emplace_back(from.m_lat + (to.m_lat - from.m_lat) * k, from.m_lon + (to.m_lon - from.m_lon) * k);
  }
}

// Length of the path from each stop to the next.
std::vector<double> Legs(FittedShape const & fitted)
{
  std::vector<double> legs;
  for (size_t stop = 1; stop < fitted.m_stopPoints.size(); ++stop)
  {
    double lengthM = 0;
    for (uint32_t i = fitted.m_stopPoints[stop - 1]; i < fitted.m_stopPoints[stop]; ++i)
      lengthM += ms::DistanceOnEarth(fitted.m_points[i], fitted.m_points[i + 1]);
    legs.push_back(lengthM);
  }
  return legs;
}

void TestLegs(FittedShape const & fitted, std::vector<double> const & expected)
{
  auto const legs = Legs(fitted);
  TEST_EQUAL(legs.size(), expected.size(), ());
  for (size_t i = 0; i < legs.size(); ++i)
    TEST_ALMOST_EQUAL_ABS(legs[i], expected[i], 2.0, (i, legs));
}

void TestStopsNear(FittedShape const & fitted, std::vector<ms::LatLon> const & stops, double maxM)
{
  TEST_EQUAL(fitted.m_stopPoints.size(), stops.size(), ());
  for (size_t i = 0; i < stops.size(); ++i)
    TEST_LESS(ms::DistanceOnEarth(stops[i], fitted.m_points[fitted.m_stopPoints[i]]), maxM, (i));
}

// Then the same line run the other way, where what happens at the last stop happens at the first one.
void TestLegsBothWays(std::vector<ms::LatLon> shape, std::vector<ms::LatLon> stops, std::vector<double> legs)
{
  for (bool const reversed : {false, true})
  {
    auto const fitted = FitShape(shape, stops);
    TEST(fitted, (reversed));
    TestLegs(*fitted, legs);
    std::ranges::reverse(shape);
    std::ranges::reverse(stops);
    std::ranges::reverse(legs);
  }
}

UNIT_TEST(FitShape_StraightLine)
{
  std::vector<ms::LatLon> shape = {At(0, 0)};
  DrawTo(shape, At(990, 0));
  TEST_EQUAL(shape.size(), 100, ());

  std::vector<ms::LatLon> const stops = {At(0, -8), At(503, -8), At(990, -8)};
  auto const fitted = FitShape(shape, stops);
  TEST(fitted, ());
  TEST_EQUAL(fitted->m_points.size(), 3, ());
  TEST_EQUAL(fitted->m_stopPoints, (std::vector<uint32_t>{0, 1, 2}), ());
  TestStopsNear(*fitted, stops, 8.1);
  TestLegs(*fitted, {503, 487});
}

UNIT_TEST(FitShape_StopsOnOneSegment)
{
  std::vector<ms::LatLon> const shape = {At(0, 0), At(1000, 0)};
  auto const fitted = FitShape(shape, std::vector{At(100, 5), At(400, 5), At(900, 5)});
  TEST(fitted, ());
  TEST_EQUAL(fitted->m_stopPoints, (std::vector<uint32_t>{0, 1, 2}), ());
  TestLegs(*fitted, {300, 500});

  // The second stop is a little behind the first: the path must not go back.
  auto const swapped = FitShape(shape, std::vector{At(100, 5), At(90, 5), At(900, 5)});
  TEST(swapped, ());
  TEST_EQUAL(swapped->m_stopPoints, (std::vector<uint32_t>{0, 0, 1}), ());

  auto const swappedLast = FitShape(shape, std::vector{At(100, 5), At(990, 5), At(980, 5)});
  TEST(swappedLast, ());
  TEST_EQUAL(swappedLast->m_stopPoints, (std::vector<uint32_t>{0, 1, 1}), ());
}

UNIT_TEST(FitShape_Tolerance)
{
  std::vector<ms::LatLon> const stops = {At(0, 0), At(1000, 0)};
  auto const pointCount = [&](double bumpM, double toleranceM)
  {
    auto const fitted = FitShape(std::vector{At(0, 0), At(500, bumpM), At(1000, 0)}, stops, toleranceM);
    TEST(fitted, ());
    return fitted->m_points.size();
  };
  TEST_EQUAL(pointCount(4, 5), 2, ());
  TEST_EQUAL(pointCount(6, 5), 3, ());
  TEST_EQUAL(pointCount(6, 7), 2, ());
}

UNIT_TEST(FitShape_DropsWhatNoStopNeeds)
{
  std::vector<ms::LatLon> shape = {At(0, 300)};
  DrawTo(shape, At(0, 0));
  DrawTo(shape, At(1000, 0));
  DrawTo(shape, At(1000, 300));
  std::vector<ms::LatLon> const stops = {At(200, 5), At(800, 5)};
  auto const fitted = FitShape(shape, stops);
  TEST(fitted, ());
  TEST_EQUAL(fitted->m_points.size(), 2, ());
  TestStopsNear(*fitted, stops, 5.1);
}

// Six stops every 200 m on the way out, then six on the way back, each |aheadM| further along the street than the one
// it faces. The last one on the way out is at 1000 m. |sideM|: from the middle of the street to the way out.
void TestOutAndBack(double aheadM, double sideM, double streetM)
{
  std::vector<ms::LatLon> stops;
  for (int i = 0; i < 6; ++i)
    stops.push_back(At(200 * i, -6));
  for (int i = 5; i >= 0; --i)
    stops.push_back(At(200 * i + aheadM, 6));

  std::vector<ms::LatLon> shape = {At(-100, sideM)};
  DrawTo(shape, At(streetM, sideM));
  DrawTo(shape, At(streetM, -sideM));
  DrawTo(shape, At(-100, -sideM));

  auto const fitted = FitShape(shape, stops);
  TEST(fitted, ());
  TEST(std::ranges::is_sorted(fitted->m_stopPoints), ());
  TestStopsNear(*fitted, stops, 6.1 + std::abs(sideM));
  std::vector<double> legs(11, 200);
  legs[5] = 2 * (streetM - 1000) - aheadM;
  TestLegs(*fitted, legs);
}

UNIT_TEST(FitShape_OutAndBackOnTheSameStreet)
{
  // The same line both ways.
  TestOutAndBack(-60, 0, 1200);
  // Two lines, each on the side of its stops.
  TestOutAndBack(-60, -2, 1200);
  TestOutAndBack(60, -2, 1200);
  // Each on the other side: the nearest point of every stop is on the wrong way, only the order tells.
  TestOutAndBack(-60, 2, 1000);
}

UNIT_TEST(FitShape_Loop)
{
  std::vector<ms::LatLon> shape = {At(0, 0)};
  DrawTo(shape, At(600, 0));
  DrawTo(shape, At(600, 600));
  DrawTo(shape, At(0, 600));
  DrawTo(shape, At(0, 0));
  std::vector<ms::LatLon> const stops = {At(0, 0), At(605, 300), At(300, 605), At(0, 0)};
  auto const fitted = FitShape(shape, stops);
  TEST(fitted, ());
  TestStopsNear(*fitted, stops, 5.1);
  TestLegs(*fitted, {900, 600, 900});
}

UNIT_TEST(FitShape_LoopBeforeTheLastStop)
{
  // The shape passes the terminus, goes round the block and ends there, a little further from the stop.
  std::vector<ms::LatLon> shape = {At(0, 0)};
  DrawTo(shape, At(1200, 0));
  DrawTo(shape, At(1200, 200));
  DrawTo(shape, At(1000, 200));
  DrawTo(shape, At(1000, 0.5));
  auto const fitted = FitShape(shape, std::vector{At(0, -5), At(500, -5), At(1000, -5)});
  TEST(fitted, ());
  TestLegs(*fitted, {500, 1300});
}

UNIT_TEST(FitShape_LoopAfterTheFirstStop)
{
  // The shape starts at the first stop, goes round the block and passes the stop again, a little nearer.
  std::vector<ms::LatLon> shape = {At(1000, 0.5)};
  DrawTo(shape, At(1000, 200));
  DrawTo(shape, At(1200, 200));
  DrawTo(shape, At(1200, 0));
  DrawTo(shape, At(0, 0));
  auto const fitted = FitShape(shape, std::vector{At(1000, -5), At(500, -5), At(0, -5)});
  TEST(fitted, ());
  TestLegs(*fitted, {1300, 500});
}

UNIT_TEST(FitShape_LoopsDrawnPastTheStops)
{
  // Loops at both ends, whose drawing begins before the first stop and ends after the last one: the ends of the shape
  // themselves are clearly further from the stops than the other passes.
  std::vector<ms::LatLon> shape = {At(5.5, -20)};
  DrawTo(shape, At(5.5, 200), 30);
  DrawTo(shape, At(-200, 200));
  DrawTo(shape, At(-200, 0));
  DrawTo(shape, At(1200, 0));
  DrawTo(shape, At(1200, 200));
  DrawTo(shape, At(994.5, 200));
  DrawTo(shape, At(994.5, -20), 30);
  auto const fitted = FitShape(shape, std::vector{At(0, -5), At(500, -5), At(1000, -5)});
  TEST(fitted, ());
  TestLegs(*fitted, {1310.5, 1310.5});
}

UNIT_TEST(FitShape_LoopThenDrawingPastTheStop)
{
  std::vector<ms::LatLon> const stops = {At(0, -5), At(500, -5), At(1000, -5)};
  // The shape passes the terminus, goes round the block, passes it again a little further from it and goes on.
  auto const loop = [](double pastM, double sideM = 0.5)
  {
    std::vector<ms::LatLon> shape = {At(0, 0)};
    DrawTo(shape, At(1200, 0), 5);
    DrawTo(shape, At(1200, 200), 5);
    DrawTo(shape, At(900, 200), 5);
    DrawTo(shape, At(900, sideM), 5);
    DrawTo(shape, At(1000 + pastM, sideM), 5);
    return shape;
  };
  TestLegsBothWays(loop(8), stops, {500, 1499.5});
  TestLegsBothWays(loop(28), stops, {500, 1499.5});
  TestLegsBothWays(loop(32), stops, {500, 500});
  // Another street: the second pass is clearly further from the stop.
  TestLegsBothWays(loop(8, 2), stops, {500, 500});

  // Less than 30 m from the stop as the crow flies, more along the shape.
  auto turning = loop(20);
  DrawTo(turning, At(1020, 15), 5);
  TestLegsBothWays(turning, stops, {500, 500});
}

UNIT_TEST(FitShape_TurnAfterTheStop)
{
  // The way out is a single segment, of which only the last metres are near the end of the shape.
  TestLegsBothWays({At(0, 0), At(1028, 0), At(1028, 0.5), At(1000, 0.5)}, {At(0, -5), At(500, -5), At(1000, -5)},
                   {500, 556.5});
}

UNIT_TEST(FitShape_ShortTurnAtTheStop)
{
  // The whole turn is shorter than what a shape may go on past the terminus: it is not drawn.
  TestLegsBothWays({At(0, 0), At(1010, 0), At(1010, 0.5), At(1000, 0.5)}, {At(0, -5), At(500, -5), At(1000, -5)},
                   {500, 500});
}

UNIT_TEST(FitShape_DrawingFarPastTheStop)
{
  // 30 m from its end the shape is almost as near to the stop, but this is the same pass.
  std::vector<ms::LatLon> shape = {At(0, 0)};
  DrawTo(shape, At(1036, 0), 5);
  TestLegsBothWays(shape, {At(0, -20), At(500, -20), At(1000, -20)}, {500, 500});
}

UNIT_TEST(FitShape_StopsInTheWrongOrderNearTheEnd)
{
  std::vector<ms::LatLon> shape = {At(0, 0)};
  DrawTo(shape, At(1005, 0), 5);
  TestLegsBothWays(shape, {At(0, -5), At(1000, -5), At(990, -5)}, {995, 0});
}

UNIT_TEST(FitShape_TripOnTheWayOutOnly)
{
  // The shape passes the last stop again on the way back, but does not end there.
  for (double const stepM : {10, 3000})
  {
    std::vector<ms::LatLon> shape = {At(0, 0)};
    DrawTo(shape, At(3000, 0), stepM);
    DrawTo(shape, At(0, 0), stepM);
    auto const fitted = FitShape(shape, std::vector{At(0, -5), At(500, -5), At(1000, -5)});
    TEST(fitted, ());
    TestLegs(*fitted, {500, 500});
  }
}

UNIT_TEST(FitShape_StopAwayFromTheShape)
{
  std::vector<ms::LatLon> shape = {At(0, 0)};
  DrawTo(shape, At(3000, 0));
  TEST(FitShape(shape, std::vector{At(0, 0), At(1500, 490), At(3000, 0)}), ());
  TEST(!FitShape(shape, std::vector{At(0, 0), At(1500, 600), At(3000, 0)}), ());
  TEST(!FitShape(shape, std::vector{At(0, 0), At(1500, 0), At(3600, 0)}), ());
}

UNIT_TEST(FitShape_ShapeOfTheOtherWay)
{
  std::vector<ms::LatLon> shape = {At(3000, 0)};
  DrawTo(shape, At(0, 0));
  TEST(!FitShape(shape, std::vector{At(0, 0), At(1500, 0), At(3000, 0)}), ());

  // On a single segment too: the second stop would be drawn at the first one.
  std::vector<ms::LatLon> const segment = {At(0, 0), At(3000, 0)};
  TEST(FitShape(segment, std::vector{At(1000, 0), At(600, 0), At(3000, 0)}), ());
  TEST(!FitShape(segment, std::vector{At(1000, 0), At(400, 0), At(3000, 0)}), ());
}

UNIT_TEST(FitShape_FarStretchesDoNotHideTheRest)
{
  // The shape leaves the area of the stops, then comes back with segments of very different lengths.
  std::vector<ms::LatLon> shape = {At(0, 0)};
  DrawTo(shape, At(2000, 0));
  DrawTo(shape, At(2000, 9000), 1000);
  DrawTo(shape, At(0, 9000), 3);
  DrawTo(shape, At(0, 700), 8300);
  DrawTo(shape, At(1000, 700), 1);
  std::vector<ms::LatLon> const stops = {At(1000, 0), At(1000, 9000), At(500, 700)};
  auto const fitted = FitShape(shape, stops);
  TEST(fitted, ());
  TestStopsNear(*fitted, stops, 0.1);
  TestLegs(*fitted, {11000, 9800});
}

UNIT_TEST(FitShape_EveryPointFurtherThanTheLast)
{
  // The worst case of the simplification, which must not exhaust the stack.
  int constexpr kCount = 100000;
  std::vector<ms::LatLon> shape;
  for (int i = 0; i < kCount; ++i)
    shape.push_back(At(i, i % 2 == 0 ? 10 * i : -10 * i));
  auto const fitted = FitShape(shape, std::vector{shape.front(), shape.back()});
  TEST(fitted, ());
  TEST_GREATER(fitted->m_points.size(), kCount * 99 / 100, ());
}

UNIT_TEST(FitShape_TooManyPlaces)
{
  // Every segment is within reach of every stop: 500,000 places, then one more segment.
  std::vector<ms::LatLon> stops(1000, At(10, 0));
  stops.front() = At(0, 0);
  std::vector<ms::LatLon> shape;
  for (int i = 0; i <= 500; ++i)
    shape.push_back(At(i % 2 * 10, 0));
  TEST(FitShape(shape, stops), ());
  shape.push_back(At(10, 0));
  TEST(!FitShape(shape, stops), ());
}

UNIT_TEST(FitShape_NotALine)
{
  std::vector<ms::LatLon> const stops = {At(0, 0), At(100, 0)};
  TEST(!FitShape({}, stops), ());
  TEST(!FitShape(std::vector{At(50, 0)}, stops), ());
  TEST(!FitShape(std::vector{At(50, 0), At(50, 0)}, stops), ());
}
}  // namespace shape_simplifier_tests
