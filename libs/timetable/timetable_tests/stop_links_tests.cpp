#include "testing/testing.hpp"

#include "timetable/stop_links.hpp"
#include "timetable/timetable_tests_support/journey_network.hpp"

#include "geometry/distance_on_sphere.hpp"

#include <algorithm>
#include <vector>

namespace stop_links_tests
{
using namespace timetable;
using namespace timetable::tests_support;

UNIT_TEST(StopLinks_EstimatesTheWalk)
{
  auto const tt = JourneyNetwork();
  StopLinks const links({&tt});

  auto const fromB = links.From({0, kStopB});
  TEST_EQUAL(fromB.size(), 1, ());
  TEST(fromB[0].m_to == (StopRef{0, kStopC}), ());
  TEST_EQUAL(fromB[0].m_walkSec, 76, ());
  TEST_EQUAL(fromB[0].m_connectionSec, 136, ());
  TEST_EQUAL(links.SameStopSec({0, kStopB}), 60, ());

  auto const fromC = links.From({0, kStopC});
  TEST_EQUAL(fromC.size(), 1, ());
  TEST(fromC[0].m_to == (StopRef{0, kStopB}), ());
  TEST(links.From({0, kStopA}).empty(), ());
}

UNIT_TEST(StopLinks_Between)
{
  auto first = FourStops();
  AddLine1(first);
  AddLine2(first);
  auto second = FourStops();
  AddLine2(second);
  auto const tt1 = first.Build(), tt2 = second.Build();
  StopLinks const links({&tt1, &tt2});

  StopRef const from{0, kStopB};
  TEST_EQUAL(links.From(from).size(), 2, ());
  for (StopRef const to : {StopRef{0, kStopC}, StopRef{1, kStopC}})
  {
    auto const * link = links.Between(from, to);
    TEST(link && link->m_to == to, (to.m_network));
  }
  // Out of reach before, between and after those, and the stop itself.
  for (StopRef const to : {StopRef{0, kStopA}, StopRef{0, kStopB}, StopRef{0, kStopD}, StopRef{1, kStopD}})
    TEST(!links.Between(from, to), (to.m_network, to.m_stop));
  TEST(!links.Between({0, kStopA}, from), ());
}

UNIT_TEST(StopLinks_TenMinutesAtMost)
{
  // 641 m as the crow flies take ten minutes.
  auto const linkCount = [](double metersNorth)
  {
    auto b = EmptyJourneyNetwork();
    b.AddStop({"A", "A", {43.6, 1.44}});
    b.AddStop({"B", "B", {43.6 + metersNorth / 111317, 1.44}});
    AddRide(b, "1", 0, 0, 1, Sec(8, 0), Sec(8, 10));
    auto const tt = b.Build();
    return StopLinks({&tt}).From({0, 0}).size();
  };
  TEST_EQUAL(linkCount(700), 0, ());
  TEST_EQUAL(linkCount(642), 0, ());
  TEST_EQUAL(linkCount(640), 1, ());
}

UNIT_TEST(StopLinks_AcrossNetworks)
{
  auto first = FourStops();
  AddLine1(first);
  auto second = FourStops();
  AddLine2(second);
  auto const tt1 = first.Build(), tt2 = second.Build();
  StopLinks const links({&tt1, &tt2});

  auto const fromB = links.From({0, kStopB});
  TEST_EQUAL(fromB.size(), 1, ());
  TEST(fromB[0].m_to == (StopRef{1, kStopC}), ());
  TEST_EQUAL(fromB[0].m_walkSec, 76, ());
  auto const fromC = links.From({1, kStopC});
  TEST_EQUAL(fromC.size(), 1, ());
  TEST(fromC[0].m_to == (StopRef{0, kStopB}), ());
}

UNIT_TEST(StopLinks_IgnoresStopsWithoutTrips)
{
  auto b = FourStops();
  AddLine1(b);
  auto const tt = b.Build();
  StopLinks const links({&tt});
  for (StopIdx const stop : {kStopA, kStopB, kStopC, kStopD})
    TEST(links.From({0, stop}).empty(), (stop));
}

UNIT_TEST(StopLinks_PublishedTimeReplacesTheEstimate)
{
  auto const fromB = [](uint32_t publishedSec)
  {
    auto b = FourStops();
    AddLine1(b);
    AddLine2(b);
    b.AddTransfer(kStopB, kStopC, publishedSec);
    auto const tt = b.Build();
    StopLinks const links({&tt});

    // The other direction keeps its estimate.
    auto const fromC = links.From({0, kStopC});
    TEST_EQUAL(fromC.size(), 1, ());
    TEST_EQUAL(fromC[0].m_connectionSec, 136, ());

    auto const found = links.From({0, kStopB});
    return std::vector(found.begin(), found.end());
  };

  auto links = fromB(240);
  TEST_EQUAL(links.size(), 1, ());
  TEST(links[0].m_to == (StopRef{0, kStopC}), ());
  TEST_EQUAL(links[0].m_walkSec, 76, ());
  TEST_EQUAL(links[0].m_connectionSec, 240, ());

  // The walk takes no longer than the whole transfer.
  links = fromB(60);
  TEST_EQUAL(links.size(), 1, ());
  TEST_EQUAL(links[0].m_walkSec, 60, ());
  TEST_EQUAL(links[0].m_connectionSec, 60, ());

  TEST(fromB(kForbiddenTransfer).empty(), ());

  // As far as a damaged file goes.
  links = fromB(kForbiddenTransfer - 1);
  TEST_EQUAL(links.size(), 1, ());
  TEST_EQUAL(links[0].m_connectionSec, 24 * 3600, ());
}

UNIT_TEST(StopLinks_PublishedPairOutOfReach)
{
  auto b = EmptyJourneyNetwork();
  b.AddStop({"A", "A", {43.6, 1.44}});
  b.AddStop({"B", "B", {43.6 + 900.0 / 111317, 1.44}});
  b.AddStop({"no-trip", "", {43.6, 1.44}});
  AddRide(b, "1", 0, 0, 1, Sec(8, 0), Sec(8, 10));
  b.AddTransfer(0, 1, 900);
  b.AddTransfer(0, 2, 60);
  b.AddTransfer(2, 0, 60);
  auto const tt = b.Build();
  StopLinks const links({&tt});

  auto const fromA = links.From({0, 0});
  TEST_EQUAL(fromA.size(), 1, ());
  TEST(fromA[0].m_to == (StopRef{0, 1}), ());
  TEST_EQUAL(fromA[0].m_walkSec, EstimateWalkSec(ms::DistanceOnEarth(tt.StopPos(0), tt.StopPos(1))), ());
  TEST_EQUAL(fromA[0].m_connectionSec, 900, ());
  TEST(links.From({0, 1}).empty(), ());
  TEST(links.From({0, 2}).empty(), ());
}

UNIT_TEST(StopLinks_PublishedTimesStayInTheirNetwork)
{
  auto first = FourStops();
  AddLine1(first);
  AddLine2(first);
  first.AddTransfer(kStopB, kStopB, 180);
  first.AddTransfer(kStopB, kStopC, kForbiddenTransfer);
  auto const tt1 = first.Build(), tt2 = JourneyNetwork();
  StopLinks const links({&tt1, &tt2});

  std::vector<StopRef> reached;
  for (auto const & link : links.From({0, kStopB}))
    reached.push_back(link.m_to);
  TEST(reached == (std::vector<StopRef>{{1, kStopB}, {1, kStopC}}), ());
  TEST_EQUAL(links.From({1, kStopB}).size(), 3, ());
  TEST_EQUAL(links.SameStopSec({0, kStopB}), 180, ());
  TEST_EQUAL(links.SameStopSec({0, kStopC}), 60, ());
  TEST_EQUAL(links.SameStopSec({1, kStopB}), 60, ());
}

UNIT_TEST(StopLinks_ForbiddenAtTheSameStop)
{
  auto b = FourStops();
  AddLine1(b);
  b.AddTransfer(kStopB, kStopB, kForbiddenTransfer);
  auto const tt = b.Build();
  TEST(!StopLinks({&tt}).SameStopSec({0, kStopB}), ());
}
}  // namespace stop_links_tests
