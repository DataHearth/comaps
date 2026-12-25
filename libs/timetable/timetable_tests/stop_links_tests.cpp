#include "testing/testing.hpp"

#include "timetable/stop_links.hpp"
#include "timetable/timetable_tests_support/journey_network.hpp"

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
}  // namespace stop_links_tests
