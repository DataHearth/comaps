#include "testing/testing.hpp"

#include "timetable/journey_check.hpp"
#include "timetable/journey_search.hpp"
#include "timetable/timetable_tests_support/fake_realtime_lookup.hpp"
#include "timetable/timetable_tests_support/journey_network.hpp"
#include "timetable/timetable_tests_support/naive_journeys.hpp"

#include "base/cancellable.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace journey_search_tests
{
using namespace timetable;
using namespace timetable::tests_support;

Date constexpr kTuesday{2026, 12, 15};
Date constexpr kWednesday{2026, 12, 16};
Date constexpr kSaturday{2026, 12, 19};

StopRef At(StopIdx stop, uint32_t network = 0)
{
  return {network, stop};
}

RtPassage LateBy(int32_t sec)
{
  return {true, sec, false, false, sec};
}

struct Query
{
  std::vector<StopWalk> m_access{{At(kStopA), 120}};
  std::vector<StopWalk> m_egress{{At(kStopD), 180}};
  int64_t m_fromUtc = JourneyUtc(kTuesday, Sec(7, 0));
  int64_t m_toUtc = JourneyUtc(kTuesday, Sec(9, 0));
  std::optional<int64_t> m_arriveByUtc;
  WalkOverrides m_overrides;
  UtcOffsetFn m_offset = JourneyOffset;
};

std::vector<Journey> Search(std::vector<JourneySource> const & sources, Query const & query)
{
  std::vector<Timetable const *> timetables;
  for (auto const & source : sources)
    timetables.push_back(source.m_timetable);
  StopLinks const links(timetables);
  base::Cancellable const cancellable;
  JourneySearch search(sources, links, query.m_offset, cancellable);
  return search.Run(query.m_access, query.m_egress, query.m_fromUtc, query.m_toUtc, query.m_arriveByUtc,
                    query.m_overrides);
}

std::vector<Journey> Search(Timetable const & tt, Query const & query, RealtimeLookup const * realtime = nullptr)
{
  return Search({{"net", &tt, realtime}}, query);
}

std::string TripIdOf(Timetable const & tt, JourneyRide const & ride)
{
  return std::string(tt.TripId(tt.TripsOf(ride.m_pattern)[ride.m_tripInPattern]));
}

UNIT_TEST(JourneySearch_Direct)
{
  auto const tt = JourneyNetwork();
  Query query;
  query.m_egress = {{At(kStopB), 180}};
  auto const journeys = Search(tt, query);
  TEST_EQUAL(journeys.size(), 1, ());

  Journey const & journey = journeys[0];
  TEST_EQUAL(journey.m_departureUtc, JourneyUtc(kTuesday, Sec(7, 57)), ());
  TEST_EQUAL(journey.m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 13)), ());
  TEST_EQUAL(journey.m_walks.size(), 2, ());
  TEST_EQUAL(journey.m_walks[0].m_sec, 120, ());
  TEST_EQUAL(journey.m_walks[1].m_sec, 180, ());
  TEST_EQUAL(journey.WalkMinutes(), 5, ());

  TEST_EQUAL(journey.m_rides.size(), 1, ());
  JourneyRide const & ride = journey.m_rides[0];
  TEST_EQUAL(TripIdOf(tt, ride), "1", ());
  TEST_EQUAL(ride.m_network, 0, ());
  TEST_EQUAL(ride.m_serviceDate, kTuesday, ());
  TEST_EQUAL(ride.m_boardPos, 0, ());
  TEST_EQUAL(ride.m_alightPos, 1, ());
  TEST_EQUAL(ride.m_departureUtc, JourneyUtc(kTuesday, Sec(8, 0)), ());
  TEST_EQUAL(ride.m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 10)), ());
  TEST_EQUAL(ride.m_scheduledDepartureUtc, ride.m_departureUtc, ());
  TEST_EQUAL(ride.m_scheduledArrivalUtc, ride.m_arrivalUtc, ());
  TEST(!ride.m_realtimeDeparture && !ride.m_realtimeArrival, ());
}

UNIT_TEST(JourneySearch_WindowIsHalfOpen)
{
  auto const tt = JourneyNetwork();
  Query query;
  query.m_egress = {{At(kStopB), 180}};
  int64_t const leaveUtc = JourneyUtc(kTuesday, Sec(7, 57));
  auto const count = [&](int64_t fromUtc, int64_t toUtc)
  {
    query.m_fromUtc = fromUtc;
    query.m_toUtc = toUtc;
    return Search(tt, query).size();
  };
  TEST_EQUAL(count(leaveUtc, leaveUtc + 1), 1, ());
  TEST_EQUAL(count(leaveUtc + 1, leaveUtc + 3600), 0, ());
  TEST_EQUAL(count(leaveUtc - 3600, leaveUtc), 0, ());
  TEST_EQUAL(count(leaveUtc, leaveUtc), 0, ());
}

void TestTakes0813(std::vector<JourneySource> const & sources, Query const & query)
{
  auto const journeys = Search(sources, query);
  TEST_EQUAL(journeys.size(), 1, ());
  Journey const & journey = journeys[0];
  TEST_EQUAL(journey.m_departureUtc, JourneyUtc(kTuesday, Sec(7, 57)), ());
  TEST_EQUAL(journey.m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 26)), ());
  TEST_EQUAL(journey.m_rides.size(), 2, ());
  JourneyRide const & second = journey.m_rides[1];
  TEST_EQUAL(second.m_network + 1, sources.size(), ());
  TEST_EQUAL(TripIdOf(*sources[second.m_network].m_timetable, second), "2-0813", ());
  TEST_EQUAL(journey.m_walks.size(), 3, ());
  TEST_EQUAL(journey.m_walks[0].m_sec, 120, ());
  TEST_EQUAL(journey.m_walks[1].m_sec, 76, ());
  TEST_EQUAL(journey.m_walks[2].m_sec, 180, ());
}

UNIT_TEST(JourneySearch_TransferNeedsTheMargin)
{
  auto const tt = JourneyNetwork();
  TestTakes0813({{"net", &tt}}, {});
}

UNIT_TEST(JourneySearch_AcrossNetworks)
{
  auto first = FourStops();
  AddLine1(first);
  auto second = FourStops();
  AddLine2(second);
  auto const tt1 = first.Build(), tt2 = second.Build();
  Query query;
  query.m_egress = {{At(kStopD, 1), 180}};
  TestTakes0813({{"one", &tt1}, {"two", &tt2}}, query);
}

UNIT_TEST(JourneySearch_TwoTransfersAndFourRidesAtMost)
{
  auto b = EmptyJourneyNetwork();
  StopIdx constexpr kLast = 5;
  for (StopIdx stop = 0; stop <= kLast; ++stop)
    b.AddStop({std::to_string(stop), "", {43.6 + 0.01 * stop, 1.44}});
  for (StopIdx stop = 0; stop < kLast; ++stop)
    AddRide(b, std::to_string(stop), 0, stop, stop + 1, Sec(8, 15 * stop), Sec(8, 15 * stop + 10));
  auto const tt = b.Build();

  for (StopIdx stop = 1; stop <= kLast; ++stop)
  {
    Query query;
    query.m_access = {{At(0), 0}};
    query.m_egress = {{At(stop), 0}};
    auto const journeys = Search(tt, query);
    if (stop > kMaxRides)
    {
      TEST(journeys.empty(), ());
      continue;
    }
    TEST_EQUAL(journeys.size(), 1, (stop));
    TEST_EQUAL(journeys[0].m_rides.size(), stop, ());
    TEST_EQUAL(journeys[0].m_walks.size(), stop + 1, ());
    TEST_EQUAL(journeys[0].WalkMinutes(), 0, ());
    TEST_EQUAL(journeys[0].m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 15 * (stop - 1) + 10)), ());
  }
}

UNIT_TEST(JourneySearch_KeepsFewerRides)
{
  auto b = FourStops();
  AddLine1(b);
  AddLine2(b);
  AddRide(b, "direct", 0, kStopA, kStopD, Sec(8, 0), Sec(8, 40));
  auto const tt = b.Build();
  auto const journeys = Search(tt, {});
  TEST_EQUAL(journeys.size(), 2, ());
  TEST_EQUAL(journeys[0].m_rides.size(), 2, ());
  TEST_EQUAL(journeys[1].m_rides.size(), 1, ());
}

UNIT_TEST(JourneySearch_KeepsLessWalking)
{
  auto b = FourStops();
  AddRide(b, "early", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
  AddRide(b, "late", 1, kStopA, kStopD, Sec(8, 0), Sec(8, 24));
  auto const tt = b.Build();

  Query query;
  query.m_egress = {{At(kStopB), 600}, {At(kStopD), 60}};
  auto const journeys = Search(tt, query);
  TEST_EQUAL(journeys.size(), 2, ());
  TEST_EQUAL(journeys[0].m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 20)), ());
  TEST_EQUAL(journeys[0].WalkMinutes(), 12, ());
  TEST_EQUAL(journeys[1].m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 25)), ());
  TEST_EQUAL(journeys[1].WalkMinutes(), 3, ());

  query.m_egress = {{At(kStopB), 60}, {At(kStopD), 60}};
  auto const sameWalk = Search(tt, query);
  TEST_EQUAL(sameWalk.size(), 1, ());
  TEST_EQUAL(TripIdOf(tt, sameWalk[0].m_rides[0]), "early", ());
}

UNIT_TEST(JourneySearch_ComparesWholeWalkMinutes)
{
  auto b = FourStops();
  AddRide(b, "early", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
  AddRide(b, "late", 1, kStopA, kStopD, Sec(8, 0), Sec(8, 24));
  auto const tt = b.Build();
  Query query;
  // With the access, 170 s and 121 s: three minutes both.
  query.m_egress = {{At(kStopB), 50}, {At(kStopD), 1}};
  auto const journeys = Search(tt, query);
  TEST_EQUAL(journeys.size(), 1, ());
  TEST_EQUAL(TripIdOf(tt, journeys[0].m_rides[0]), "early", ());
}

// Two ways to B, 115 s and 70 s on foot: two minutes both, but no longer once the 10 s of the egress are added.
UNIT_TEST(JourneySearch_RoundsTheWalkOnlyOnce)
{
  auto b = FourStops();
  auto const e = b.AddStop({"E", "E", {43.7, 1.44}});
  AddRide(b, "slow", 0, e, kStopB, Sec(7, 50), Sec(8, 11));
  AddRide(b, "fast", 0, kStopA, kStopB, Sec(8, 0), Sec(8, 10));
  AddRide(b, "last", 1, kStopB, kStopD, Sec(8, 20), Sec(8, 30));
  auto const tt = b.Build();
  Query query;
  query.m_access = {{At(kStopA), 115}, {At(e), 70}};
  query.m_egress = {{At(kStopD), 10}};
  auto const journeys = Search(tt, query);
  TEST_EQUAL(journeys.size(), 2, ());
  TEST_EQUAL(TripIdOf(tt, journeys[0].m_rides[0]), "slow", ());
  TEST_EQUAL(journeys[0].WalkMinutes(), 2, ());
  TEST_EQUAL(TripIdOf(tt, journeys[1].m_rides[0]), "fast", ());
  TEST_EQUAL(journeys[1].WalkMinutes(), 3, ());
}

UNIT_TEST(JourneySearch_OvertakingTrip)
{
  auto b = FourStops();
  AddRide(b, "to-a", 0, kStopD, kStopA, Sec(7, 40), Sec(7, 50));
  AddRide(b, "slow", 1, kStopA, kStopB, Sec(8, 0), Sec(8, 30));
  AddRide(b, "express", 1, kStopA, kStopB, Sec(8, 5), Sec(8, 20));
  auto const tt = b.Build();

  Query query;
  query.m_egress = {{At(kStopB), 180}};
  auto const direct = Search(tt, query);
  TEST_EQUAL(direct.size(), 1, ());
  TEST_EQUAL(TripIdOf(tt, direct[0].m_rides[0]), "express", ());

  query.m_access = {{At(kStopD), 0}};
  auto const afterTransfer = Search(tt, query);
  TEST_EQUAL(afterTransfer.size(), 1, ());
  TEST_EQUAL(TripIdOf(tt, afterTransfer[0].m_rides[1]), "express", ());
  TEST_EQUAL(afterTransfer[0].m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 23)), ());
}

UNIT_TEST(JourneySearch_LateTripIsOvertaken)
{
  auto b = FourStops();
  AddRide(b, "to-a", 0, kStopD, kStopA, Sec(7, 40), Sec(7, 50));
  AddRide(b, "first", 1, kStopA, kStopB, Sec(8, 0), Sec(8, 15));
  AddRide(b, "second", 1, kStopA, kStopB, Sec(8, 5), Sec(8, 20));
  auto const tt = b.Build();
  FakeRealtimeLookup realtime(tt);
  realtime.Set(kTuesday, "first", 1, LateBy(600));

  Query query;
  query.m_access = {{At(kStopD), 0}};
  query.m_egress = {{At(kStopB), 0}};
  auto const journeys = Search(tt, query, &realtime);
  TEST_EQUAL(journeys.size(), 1, ());
  TEST_EQUAL(TripIdOf(tt, journeys[0].m_rides[1]), "second", ());
}

UNIT_TEST(JourneySearch_AfterMidnight)
{
  auto b = FourStops();
  AddRide(b, "night", 0, kStopA, kStopB, Sec(24, 35), Sec(24, 45));
  auto const tt = b.Build();
  Query query;
  query.m_egress = {{At(kStopB), 0}};
  query.m_fromUtc = JourneyUtc(kWednesday, Sec(0, 20));
  query.m_toUtc = JourneyUtc(kWednesday, Sec(2, 20));
  auto const journeys = Search(tt, query);
  TEST_EQUAL(journeys.size(), 1, ());
  TEST_EQUAL(journeys[0].m_rides[0].m_serviceDate, kTuesday, ());
  TEST_EQUAL(journeys[0].m_departureUtc, JourneyUtc(kWednesday, Sec(0, 32)), ());
  TEST_EQUAL(journeys[0].m_arrivalUtc, JourneyUtc(kWednesday, Sec(0, 45)), ());
}

UNIT_TEST(JourneySearch_TransferToTheNextServiceDay)
{
  auto b = FourStops();
  AddRide(b, "evening", 0, kStopA, kStopB, Sec(23, 50), Sec(24, 5));
  AddRide(b, "night", 1, kStopC, kStopD, Sec(0, 10), Sec(0, 20));
  auto const tt = b.Build();
  Query query;
  query.m_fromUtc = JourneyUtc(kTuesday, Sec(23, 0));
  query.m_toUtc = JourneyUtc(kTuesday, Sec(25, 0));
  auto const journeys = Search(tt, query);
  TEST_EQUAL(journeys.size(), 1, ());
  TEST_EQUAL(journeys[0].m_rides[0].m_serviceDate, kTuesday, ());
  TEST_EQUAL(journeys[0].m_rides[1].m_serviceDate, kWednesday, ());
  TEST_EQUAL(journeys[0].m_arrivalUtc, JourneyUtc(kWednesday, Sec(0, 23)), ());
}

// The window ends before midnight, the first ride nearly at midnight.
UNIT_TEST(JourneySearch_TransferAfterTheDayOfTheWindow)
{
  auto b = FourStops();
  AddRide(b, "evening", 0, kStopA, kStopB, Sec(21, 55), Sec(23, 58));
  AddRide(b, "next-day", 1, kStopC, kStopD, Sec(0, 10), Sec(0, 20));
  AddRide(b, "same-day", 1, kStopC, kStopD, Sec(24, 40), Sec(24, 50));
  auto const tt = b.Build();
  Query query;
  query.m_fromUtc = JourneyUtc(kTuesday, Sec(21, 45));
  query.m_toUtc = JourneyUtc(kTuesday, Sec(22, 0));

  auto const test = [&]
  {
    auto const journeys = Search(tt, query);
    TEST_EQUAL(journeys.size(), 1, ());
    TEST_EQUAL(TripIdOf(tt, journeys[0].m_rides[1]), "next-day", ());
    TEST_EQUAL(journeys[0].m_rides[1].m_serviceDate, kWednesday, ());
    TEST_EQUAL(journeys[0].m_arrivalUtc, JourneyUtc(kWednesday, Sec(0, 23)), ());
  };
  test();
  query.m_arriveByUtc = JourneyUtc(kWednesday, Sec(0, 23));
  test();
}

// The next service day counts when it starts at most twelve hours after the window.
UNIT_TEST(JourneySearch_NextServiceDayTwelveHoursAway)
{
  auto b = FourStops();
  AddRide(b, "noon", 0, kStopA, kStopB, Sec(11, 55), Sec(23, 58));
  AddRide(b, "next-day", 1, kStopC, kStopD, Sec(0, 10), Sec(0, 20));
  auto const tt = b.Build();
  Query query;
  query.m_fromUtc = JourneyUtc(kTuesday, Sec(11, 0));
  query.m_toUtc = JourneyUtc(kTuesday, Sec(12, 0));
  auto const journeys = Search(tt, query);
  TEST_EQUAL(journeys.size(), 1, ());
  TEST_EQUAL(journeys[0].m_rides[1].m_serviceDate, kWednesday, ());
  --query.m_toUtc;
  TEST(Search(tt, query).empty(), ());
}

// Service days start twelve hours before noon: at 23:00 the day before when the clocks go forward in the night.
UNIT_TEST(JourneySearch_ArriveByBeforeTheClockChange)
{
  int64_t const changeUtc = int64_t{kWednesday.ToDays()} * 86400 + 3600;
  auto b = FourStops();
  AddRide(b, "evening", 0, kStopA, kStopB, Sec(21, 55), Sec(23, 0));
  AddRide(b, "next-day", 1, kStopC, kStopD, Sec(0, 10), Sec(0, 20));
  auto const tt = b.Build();
  Query query;
  query.m_offset = [changeUtc](std::string const &, int64_t utcSec) { return utcSec < changeUtc ? 3600 : 7200; };
  query.m_fromUtc = JourneyUtc(kTuesday, Sec(21, 45));
  query.m_toUtc = JourneyUtc(kTuesday, Sec(22, 0));
  query.m_arriveByUtc = JourneyUtc(kTuesday, Sec(23, 30));
  auto const journeys = Search(tt, query);
  TEST_EQUAL(journeys.size(), 1, ());
  TEST_EQUAL(journeys[0].m_rides[1].m_serviceDate, kWednesday, ());
  TEST_EQUAL(journeys[0].m_arrivalUtc, JourneyUtc(kTuesday, Sec(23, 23)), ());
}

UNIT_TEST(JourneySearch_ClockChange)
{
  // In the night of the 15th to the 16th, 02:00 becomes 03:00.
  int64_t const changeUtc = int64_t{kWednesday.ToDays()} * 86400 + 3600;
  auto b = FourStops();
  AddRide(b, "night", 0, kStopA, kStopB, Sec(25, 30), Sec(26, 30));
  AddRide(b, "morning", 1, kStopC, kStopD, Sec(4, 0), Sec(4, 10));
  auto const tt = b.Build();

  Query query;
  query.m_offset = [changeUtc](std::string const &, int64_t utcSec) { return utcSec < changeUtc ? 3600 : 7200; };
  query.m_fromUtc = changeUtc - 2 * 3600;
  query.m_toUtc = changeUtc + 2 * 3600;
  auto const journeys = Search(tt, query);
  TEST_EQUAL(journeys.size(), 1, ());
  TEST_EQUAL(journeys[0].m_rides.size(), 2, ());

  JourneyRide const & night = journeys[0].m_rides[0];
  TEST_EQUAL(night.m_serviceDate, kTuesday, ());
  TEST_EQUAL(night.m_departureUtc, changeUtc - 1800, ());
  TEST_EQUAL(night.m_arrivalUtc, changeUtc + 1800, ());
  // 04:00 is two hours after midnight UTC, and the clocks changed at one.
  JourneyRide const & morning = journeys[0].m_rides[1];
  TEST_EQUAL(morning.m_serviceDate, kWednesday, ());
  TEST_EQUAL(morning.m_departureUtc, changeUtc + 3600, ());
  TEST_EQUAL(morning.m_arrivalUtc, changeUtc + 4200, ());
  TEST_EQUAL(journeys[0].m_departureUtc, changeUtc - 1800 - 180, ());
  TEST_EQUAL(journeys[0].m_arrivalUtc, changeUtc + 4200 + 180, ());
}

UNIT_TEST(JourneySearch_NoServiceDay)
{
  auto const tt = JourneyNetwork();
  Query query;
  query.m_fromUtc = JourneyUtc(kSaturday, Sec(7, 0));
  query.m_toUtc = JourneyUtc(kSaturday, Sec(9, 0));
  TEST(Search(tt, query).empty(), ());
}

UNIT_TEST(JourneySearch_NoPickup)
{
  auto b = FourStops();
  AddLine1(b);
  b.AddTrip("2", "", 1, 0,
            {{kStopC, Sec(8, 13), Sec(8, 13), true},
             {kStopD, Sec(8, 23), Sec(8, 23), false},
             {kStopA, Sec(8, 33), Sec(8, 33), false}});
  auto const tt = b.Build();
  TEST(Search(tt, {}).empty(), ());

  Query query;
  query.m_egress = {{At(kStopA), 0}};
  query.m_access = {{At(kStopC), 0}};
  TEST(Search(tt, query).empty(), ());
  query.m_access = {{At(kStopD), 0}};
  TEST_EQUAL(Search(tt, query).size(), 1, ());
}

UNIT_TEST(JourneySearch_NoDropOff)
{
  for (bool const byPhone : {false, true})
  {
    auto b = FourStops();
    StopTime atB{kStopB, Sec(8, 10), Sec(8, 10), false};
    (byPhone ? atB.m_phoneDropOff : atB.m_noDropOff) = true;
    b.AddTrip("1", "", 0, 0, {{kStopA, Sec(8, 0), Sec(8, 0), false}, atB, {kStopC, Sec(8, 12), Sec(8, 12), false}});
    AddRide(b, "from-b", 1, kStopB, kStopD, Sec(8, 20), Sec(8, 30));
    auto const tt = b.Build();

    Query query;
    query.m_egress = {{At(kStopB), 0}};
    TEST(Search(tt, query).empty(), (byPhone));

    query.m_egress = {{At(kStopB), 0}, {At(kStopC), 180}};
    auto const toNext = Search(tt, query);
    TEST_EQUAL(toNext.size(), 1, (byPhone));
    TEST_EQUAL(toNext[0].m_rides[0].m_alightPos, 2, ());
    TEST_EQUAL(toNext[0].m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 15)), ());

    // To change at B, one walks back from C.
    query.m_egress = {{At(kStopD), 0}};
    auto const withTransfer = Search(tt, query);
    TEST_EQUAL(withTransfer.size(), 1, (byPhone));
    TEST_EQUAL(withTransfer[0].m_rides[0].m_alightPos, 2, ());
    TEST_EQUAL(withTransfer[0].m_walks[1].m_sec, 76, ());

    query.m_access = {{At(kStopB), 0}};
    query.m_egress = {{At(kStopC), 0}};
    TEST_EQUAL(Search(tt, query).size(), 1, (byPhone));
  }
}

UNIT_TEST(JourneySearch_NoPickupByPhone)
{
  auto b = FourStops();
  AddRide(b, "to-b", 1, kStopD, kStopB, Sec(7, 30), Sec(7, 40));
  StopTime atB{kStopB, Sec(8, 10), Sec(8, 10), false};
  atB.m_phonePickup = true;
  b.AddTrip("1", "", 0, 0, {{kStopA, Sec(8, 0), Sec(8, 0), false}, atB, {kStopC, Sec(8, 20), Sec(8, 20), false}});
  auto const tt = b.Build();

  Query query;
  query.m_egress = {{At(kStopC), 0}};
  query.m_access = {{At(kStopB), 0}};
  TEST(Search(tt, query).empty(), ());
  query.m_access = {{At(kStopA), 0}};
  TEST_EQUAL(Search(tt, query).size(), 1, ());
  // Nor after another ride.
  query.m_access = {{At(kStopD), 0}};
  TEST(Search(tt, query).empty(), ());

  query.m_access = {{At(kStopA), 0}};
  query.m_egress = {{At(kStopB), 0}};
  TEST_EQUAL(Search(tt, query).size(), 1, ());
}

// The first ride arrives at 08:10, and the walk of 76 s with the margin leads to the 08:13.
UNIT_TEST(JourneySearch_PublishedTransferTime)
{
  auto const search = [](uint32_t publishedSec, Query const & query = {})
  {
    auto b = FourStops();
    AddLine1(b);
    AddLine2(b);
    b.AddTransfer(kStopB, kStopC, publishedSec);
    auto const tt = b.Build();
    std::vector<std::string> secondTrips;
    for (auto const & journey : Search(tt, query))
    {
      TEST_EQUAL(journey.m_rides.size(), 2, ());
      secondTrips.push_back(TripIdOf(tt, journey.m_rides[1]));
    }
    return secondTrips;
  };
  std::vector<std::string> const none, at0812{"2-0812"}, at0813{"2-0813"};
  TEST_EQUAL(search(60), at0812, ());
  TEST_EQUAL(search(120), at0812, ());
  TEST_EQUAL(search(121), at0813, ());
  TEST_EQUAL(search(180), at0813, ());
  TEST_EQUAL(search(240), none, ());
  TEST_EQUAL(search(kForbiddenTransfer), none, ());

  Query query;
  for (std::optional<uint32_t> const walkSec : {std::optional(0u), std::optional(500u), std::optional<uint32_t>()})
  {
    query.m_overrides[{At(kStopB), At(kStopC)}] = walkSec;
    TEST_EQUAL(search(60, query), at0812, (walkSec));
    TEST_EQUAL(search(240, query), none, (walkSec));
    TEST_EQUAL(search(kForbiddenTransfer, query), none, (walkSec));
  }
}

UNIT_TEST(JourneySearch_OverrideOfAPublishedTransfer)
{
  auto b = FourStops();
  AddLine1(b);
  AddLine2(b);
  b.AddTransfer(kStopB, kStopC, 180);
  auto const tt = b.Build();
  auto const transferSec = [&tt](Query const & query = {})
  {
    auto const journeys = Search(tt, query);
    TEST_EQUAL(journeys.size(), 1, ());
    TEST_EQUAL(TripIdOf(tt, journeys[0].m_rides[1]), "2-0813", ());
    return journeys[0].m_walks[1].m_sec;
  };
  uint32_t const estimatedSec = transferSec();
  Query query;
  auto & walkSec = query.m_overrides[{At(kStopB), At(kStopC)}];
  TEST_EQUAL(transferSec(query), estimatedSec, ("The operator says that there is a way"));
  walkSec = 170;
  TEST_EQUAL(transferSec(query), 170, ("The time to change stays the same"));
}

UNIT_TEST(JourneySearch_PublishedTimeAtTheSameStop)
{
  auto const search = [](std::optional<uint32_t> publishedSec)
  {
    auto b = FourStops();
    AddLine1(b);
    AddRide(b, "0811", 1, kStopB, kStopD, Sec(8, 11), Sec(8, 21));
    AddRide(b, "0813", 1, kStopB, kStopD, Sec(8, 13), Sec(8, 23));
    if (publishedSec)
      b.AddTransfer(kStopB, kStopB, *publishedSec);
    auto const tt = b.Build();
    auto const journeys = Search(tt, {});
    return journeys.empty() ? std::string() : TripIdOf(tt, journeys[0].m_rides[1]);
  };
  TEST_EQUAL(search({}), "0811", ());
  TEST_EQUAL(search(180), "0813", ());
  TEST_EQUAL(search(181), "", ());
  TEST_EQUAL(search(kForbiddenTransfer), "", ());
}

// Far beyond the walks that the search makes by itself, three times in a row.
UNIT_TEST(JourneySearch_LongPublishedTransfers)
{
  auto b = EmptyJourneyNetwork();
  for (StopIdx stop = 0; stop < 8; ++stop)
    b.AddStop({std::to_string(stop), "", {43.6 + 0.1 * stop, 1.44}});
  for (uint32_t ride = 0; ride < 4; ++ride)
  {
    AddRide(b, std::to_string(ride), 0, 2 * ride, 2 * ride + 1, Sec(8 + 4 * ride, 0), Sec(8 + 4 * ride, 10));
    if (ride > 0)
      b.AddTransfer(2 * ride - 1, 2 * ride, Sec(2, 0));
  }
  auto const tt = b.Build();
  Query query;
  query.m_access = {{At(0), 0}};
  query.m_egress = {{At(7), 0}};
  auto const journeys = Search(tt, query);
  TEST_EQUAL(journeys.size(), 1, ());
  TEST_EQUAL(journeys[0].m_rides.size(), 4, ());
  TEST_EQUAL(journeys[0].WalkMinutes(), 6 * 60, ());
}

UNIT_TEST(JourneySearch_ApproximateTimes)
{
  auto b = FourStops();
  StopTime atB{kStopB, Sec(8, 10), Sec(8, 10), false};
  atB.m_approximate = true;
  b.AddTrip("1", "", 0, 0, {{kStopA, Sec(8, 0), Sec(8, 0), false}, atB, {kStopD, Sec(8, 20), Sec(8, 20), false}});
  auto const tt = b.Build();

  auto const marks = [&tt](StopIdx from, StopIdx to)
  {
    Query query;
    query.m_access = {{At(from), 0}};
    query.m_egress = {{At(to), 0}};
    auto const journeys = Search(tt, query);
    TEST_EQUAL(journeys.size(), 1, (from, to));
    JourneyRide const & ride = journeys[0].m_rides[0];
    return std::pair(ride.m_approximateDeparture, ride.m_approximateArrival);
  };
  TEST_EQUAL(marks(kStopA, kStopB), std::pair(false, true), ());
  TEST_EQUAL(marks(kStopB, kStopD), std::pair(true, false), ());
  TEST_EQUAL(marks(kStopA, kStopD), std::pair(false, false), ());
}

UNIT_TEST(JourneySearch_ArriveBy)
{
  auto const tt = JourneyNetwork();
  Query query;
  query.m_arriveByUtc = JourneyUtc(kTuesday, Sec(8, 26));
  TestTakes0813({{"net", &tt}}, query);
  --*query.m_arriveByUtc;
  TEST(Search(tt, query).empty(), ());
}

UNIT_TEST(JourneySearch_LoopPattern)
{
  auto b = FourStops();
  b.AddTrip("loop", "", 0, 0,
            {{kStopA, Sec(8, 0), Sec(8, 0), false},
             {kStopB, Sec(8, 10), Sec(8, 10), false},
             {kStopA, Sec(8, 20), Sec(8, 21), false},
             {kStopD, Sec(8, 30), Sec(8, 30), false}});
  auto const tt = b.Build();

  auto const onlyRide = [&tt](StopIdx from, StopIdx to)
  {
    Query query;
    query.m_access = {{At(from), 0}};
    query.m_egress = {{At(to), 0}};
    auto const journeys = Search(tt, query);
    TEST_EQUAL(journeys.size(), 1, (from, to));
    TEST_EQUAL(journeys[0].m_rides.size(), 1, (from, to));
    return journeys[0].m_rides[0];
  };
  auto ride = onlyRide(kStopA, kStopD);
  TEST_EQUAL(ride.m_boardPos, 2, ());
  TEST_EQUAL(ride.m_alightPos, 3, ());
  TEST_EQUAL(ride.m_departureUtc, JourneyUtc(kTuesday, Sec(8, 21)), ());
  ride = onlyRide(kStopB, kStopA);
  TEST_EQUAL(ride.m_boardPos, 1, ());
  TEST_EQUAL(ride.m_alightPos, 2, ());
  TEST_EQUAL(ride.m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 20)), ());
  ride = onlyRide(kStopA, kStopB);
  TEST_EQUAL(ride.m_boardPos, 0, ());
  TEST_EQUAL(ride.m_alightPos, 1, ());
}

UNIT_TEST(JourneySearch_DelayBreaksAndMakesTransfers)
{
  auto const tt = JourneyNetwork();
  {
    FakeRealtimeLookup realtime(tt);
    realtime.Set(kTuesday, "1", 0, LateBy(180));
    realtime.Set(kTuesday, "1", 1, LateBy(180));
    TEST(Search(tt, {}, &realtime).empty(), ());
  }
  {
    FakeRealtimeLookup realtime(tt);
    realtime.Set(kTuesday, "2-0812", 0, LateBy(30));
    realtime.Set(kTuesday, "2-0812", 1, LateBy(30));
    auto const journeys = Search(tt, {}, &realtime);
    TEST_EQUAL(journeys.size(), 1, ());
    TEST_EQUAL(journeys[0].m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 25, 30)), ());

    JourneyRide const & first = journeys[0].m_rides[0];
    TEST(!first.m_realtimeDeparture && !first.m_realtimeArrival, ());
    JourneyRide const & second = journeys[0].m_rides[1];
    TEST_EQUAL(TripIdOf(tt, second), "2-0812", ());
    TEST(second.m_realtimeDeparture && second.m_realtimeArrival, ());
    TEST_EQUAL(second.m_departureUtc, JourneyUtc(kTuesday, Sec(8, 12, 30)), ());
    TEST_EQUAL(second.m_scheduledDepartureUtc, JourneyUtc(kTuesday, Sec(8, 12)), ());
    TEST_EQUAL(second.m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 22, 30)), ());
    TEST_EQUAL(second.m_scheduledArrivalUtc, JourneyUtc(kTuesday, Sec(8, 22)), ());
  }
}

// The trip makes up for its late arrival by a shorter stop at B.
UNIT_TEST(JourneySearch_LateArrivalOnTimeDeparture)
{
  auto b = FourStops();
  b.AddTrip("1", "", 0, 0,
            {{kStopA, Sec(8, 0), Sec(8, 0), false},
             {kStopB, Sec(8, 10), Sec(8, 15), false},
             {kStopA, Sec(8, 25), Sec(8, 25), false}});
  AddLine2(b);
  auto const tt = b.Build();
  FakeRealtimeLookup realtime(tt);
  TEST_EQUAL(Search(tt, {}, &realtime).size(), 1, ());
  realtime.Set(kTuesday, "1", 1, {true, 0, false, false, 180});
  TEST(Search(tt, {}, &realtime).empty(), ());

  Query query;
  query.m_egress = {{At(kStopB), 0}};
  auto const toB = Search(tt, query, &realtime);
  TEST_EQUAL(toB.size(), 1, ());
  TEST_EQUAL(toB[0].m_rides[0].m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 13)), ());
  TEST_EQUAL(toB[0].m_rides[0].m_scheduledArrivalUtc, JourneyUtc(kTuesday, Sec(8, 10)), ());
  TEST(toB[0].m_rides[0].m_realtimeArrival, ());

  query.m_access = {{At(kStopB), 0}};
  query.m_egress = {{At(kStopA), 0}};
  auto const fromB = Search(tt, query, &realtime);
  TEST_EQUAL(fromB.size(), 1, ());
  TEST_EQUAL(fromB[0].m_rides[0].m_departureUtc, JourneyUtc(kTuesday, Sec(8, 15)), ());
}

UNIT_TEST(JourneySearch_InconsistentRealtime)
{
  auto b = FourStops();
  b.AddTrip("1", "", 0, 0,
            {{kStopA, Sec(8, 0), Sec(8, 0), false},
             {kStopB, Sec(8, 10), Sec(8, 11), false},
             {kStopD, Sec(8, 15), Sec(8, 15), false}});
  auto const tt = b.Build();

  auto const test = [&](int32_t arrivalDelaySec, uint32_t arrivalAtB, uint32_t departureFromB, uint32_t arrivalAtD)
  {
    FakeRealtimeLookup realtime(tt);
    realtime.Set(kTuesday, "1", 0, LateBy(0));
    realtime.Set(kTuesday, "1", 1, {true, 0, false, false, arrivalDelaySec});
    auto const onlyRide = [&](StopIdx from, StopIdx to)
    {
      Query query;
      query.m_access = {{At(from), 0}};
      query.m_egress = {{At(to), 0}};
      auto const journeys = Search(tt, query, &realtime);
      TEST_EQUAL(journeys.size(), 1, (arrivalDelaySec, from, to));
      return journeys[0].m_rides[0];
    };
    TEST_EQUAL(onlyRide(kStopA, kStopB).m_arrivalUtc, JourneyUtc(kTuesday, arrivalAtB), (arrivalDelaySec));
    auto const fromB = onlyRide(kStopB, kStopD);
    TEST_EQUAL(fromB.m_departureUtc, JourneyUtc(kTuesday, departureFromB), (arrivalDelaySec));
    TEST_EQUAL(fromB.m_arrivalUtc, JourneyUtc(kTuesday, arrivalAtD), (arrivalDelaySec));
  };
  // It arrives at B after it has left it, and even after the time at D.
  test(600, Sec(8, 20), Sec(8, 20), Sec(8, 20));
  // It arrives at B before it has left A.
  test(-1200, Sec(8, 0), Sec(8, 11), Sec(8, 15));
}

// The feed says nothing about B, where the trip cannot be before it has left A.
UNIT_TEST(JourneySearch_DelayNeverGoesBackInTime)
{
  auto b = FourStops();
  b.AddTrip("1", "", 0, 0,
            {{kStopA, Sec(8, 0), Sec(8, 0), false},
             {kStopB, Sec(8, 10), Sec(8, 11), false},
             {kStopD, Sec(8, 30), Sec(8, 30), false}});
  auto const tt = b.Build();
  FakeRealtimeLookup realtime(tt);
  realtime.Set(kTuesday, "1", 0, LateBy(900));

  Query query;
  query.m_egress = {{At(kStopB), 0}};
  auto const toB = Search(tt, query, &realtime);
  TEST_EQUAL(toB.size(), 1, ());
  JourneyRide const & ride = toB[0].m_rides[0];
  TEST_EQUAL(ride.m_departureUtc, JourneyUtc(kTuesday, Sec(8, 15)), ());
  TEST_EQUAL(ride.m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 15)), ());
  TEST(ride.m_realtimeArrival, ());

  query.m_egress = {{At(kStopD), 0}};
  auto const toD = Search(tt, query, &realtime);
  TEST_EQUAL(toD.size(), 1, ());
  TEST_EQUAL(toD[0].m_rides[0].m_arrivalUtc, JourneyUtc(kTuesday, Sec(8, 30)), ());
  TEST(!toD[0].m_rides[0].m_realtimeArrival, ());
}

// The scheduled time of a call without estimate, cancelled or not in the feed, holds no estimate back.
UNIT_TEST(JourneySearch_EarlyAfterACallWithoutEstimate)
{
  auto b = FourStops();
  b.AddTrip("1", "", 0, 0,
            {{kStopA, Sec(8, 0), Sec(8, 0), false},
             {kStopB, Sec(8, 9), Sec(8, 10), false},
             {kStopC, Sec(8, 11), Sec(8, 11), false},
             {kStopD, Sec(8, 20), Sec(8, 20), false}});
  auto const tt = b.Build();
  RtPassage const cancelled{true, 0, true}, unknown;

  using Passages = std::vector<RtPassage>;
  auto const test = [&tt](Passages const & passages, StopIdx from, StopIdx to, uint32_t departure, uint32_t arrival)
  {
    FakeRealtimeLookup realtime(tt);
    for (uint32_t pos = 0; pos < passages.size(); ++pos)
      realtime.Set(kTuesday, "1", pos, passages[pos]);
    Query query;
    query.m_access = {{At(from), 0}};
    query.m_egress = {{At(to), 0}};
    std::vector<JourneySource> const sources{{"net", &tt, &realtime}};
    auto const expected = std::pair(JourneyUtc(kTuesday, departure), JourneyUtc(kTuesday, arrival));
    for (auto const & journeys :
         {Search(sources, query), NaiveJourneys(sources, StopLinks({&tt}), query.m_offset, query.m_access,
                                                query.m_egress, query.m_fromUtc, query.m_toUtc)})
    {
      TEST_EQUAL(journeys.size(), 1, (from, to));
      JourneyRide const & ride = journeys[0].m_rides[0];
      TEST_EQUAL(std::pair(ride.m_departureUtc, ride.m_arrivalUtc), expected, (from, to));
    }
  };

  for (RtPassage const & atB : {cancelled, unknown})
  {
    Passages const early{unknown, atB, LateBy(-180), LateBy(-180)};
    test(early, kStopC, kStopD, Sec(8, 8), Sec(8, 17));
    test(early, kStopA, kStopC, Sec(8, 0), Sec(8, 8));
    // Without estimate at C, the delay at A still pushes it back.
    Passages const late{LateBy(720), atB, unknown, unknown};
    test(late, kStopC, kStopD, Sec(8, 12), Sec(8, 20));
    // Not the scheduled time at the first stop either.
    Passages const earlyFromTheStart{atB, LateBy(-660), LateBy(-660), LateBy(-660)};
    test(earlyFromTheStart, kStopB, kStopC, Sec(7, 59), Sec(8, 0));
    // Two calls in a row.
    Passages const early2{unknown, atB, atB, LateBy(-660)};
    test(early2, kStopA, kStopD, Sec(8, 0), Sec(8, 9));
    // An estimate holds back the next one, over the call between them.
    Passages const contradictory{LateBy(720), atB, LateBy(-180), LateBy(-180)};
    test(contradictory, kStopC, kStopD, Sec(8, 12), Sec(8, 17));
  }
  // The trip is at B before the estimate at C, whatever the schedule says.
  Passages const unknownAtB{unknown, unknown, LateBy(-180), LateBy(-180)};
  test(unknownAtB, kStopB, kStopD, Sec(8, 8), Sec(8, 17));
  test(unknownAtB, kStopA, kStopB, Sec(8, 0), Sec(8, 8));
  test({unknown, unknown, LateBy(-90), unknown}, kStopB, kStopC, Sec(8, 9, 30), Sec(8, 9, 30));
  test({unknown, unknown, {true, 0, false, false, -180}, unknown}, kStopB, kStopC, Sec(8, 8), Sec(8, 8));
  test({unknown, unknown, LateBy(-900), unknown}, kStopA, kStopB, Sec(7, 56), Sec(7, 56));
}

UNIT_TEST(JourneySearch_CancelledAndDeletedTrips)
{
  auto b = FourStops();
  for (std::string const id : {"cancelled", "deleted", "skips-b", "runs"})
  {
    uint32_t const start = id == "cancelled" ? Sec(8, 0)
                         : id == "deleted"   ? Sec(8, 5)
                         : id == "skips-b"   ? Sec(8, 10)
                                             : Sec(8, 20);
    b.AddTrip(id, "", 0, 0,
              {{kStopA, start, start, false},
               {kStopB, start + 300, start + 300, false},
               {kStopD, start + 600, start + 600, false}});
  }
  auto const tt = b.Build();
  FakeRealtimeLookup realtime(tt);
  for (uint32_t pos = 0; pos < 3; ++pos)
  {
    realtime.Set(kTuesday, "cancelled", pos, {true, 0, true});
    realtime.Set(kTuesday, "deleted", pos, {true, 0, false, true});
  }
  realtime.Set(kTuesday, "skips-b", 1, {true, 0, true});

  auto const tripsUsed = [&](StopIdx from, StopIdx to)
  {
    Query query;
    query.m_access = {{At(from), 0}};
    query.m_egress = {{At(to), 0}};
    std::vector<std::string> ids;
    for (auto const & journey : Search(tt, query, &realtime))
      ids.push_back(TripIdOf(tt, journey.m_rides[0]));
    return ids;
  };
  TEST_EQUAL(tripsUsed(kStopA, kStopD), (std::vector<std::string>{"skips-b", "runs"}), ());
  TEST_EQUAL(tripsUsed(kStopA, kStopB), (std::vector<std::string>{"runs"}), ());
  TEST_EQUAL(tripsUsed(kStopB, kStopD), (std::vector<std::string>{"runs"}), ());
}

// A trip that skips a stop comes first at every stop, but only the next one serves that stop.
UNIT_TEST(JourneySearch_SkippedStopAfterATransfer)
{
  auto b = FourStops();
  AddRide(b, "to-a", 0, kStopD, kStopA, Sec(7, 40), Sec(7, 50));
  for (uint32_t const start : {Sec(8, 0), Sec(8, 10)})
  {
    b.AddTrip(start == Sec(8, 0) ? "skips-b" : "runs", "", 1, 0,
              {{kStopA, start, start, false},
               {kStopB, start + 300, start + 300, false},
               {kStopC, start + 600, start + 600, false}});
  }
  auto const tt = b.Build();
  FakeRealtimeLookup realtime(tt);
  realtime.Set(kTuesday, "skips-b", 1, {true, 0, true});

  Query query;
  query.m_access = {{At(kStopD), 0}};
  query.m_egress = {{At(kStopB), 0}};
  auto const journeys = Search(tt, query, &realtime);
  TEST_EQUAL(journeys.size(), 1, ());
  TEST_EQUAL(TripIdOf(tt, journeys[0].m_rides[1]), "runs", ());
}

UNIT_TEST(JourneySearch_StopSkippedByAllTrips)
{
  auto b = FourStops();
  AddRide(b, "to-a", 0, kStopD, kStopA, Sec(7, 40), Sec(7, 50));
  // The last one overtakes the second.
  for (auto const & [id, start, runSec] :
       {std::tuple("first", Sec(8, 0), 600u), {"slow", Sec(8, 10), 1800u}, {"express", Sec(8, 20), 600u}})
  {
    b.AddTrip(id, "", 1, 0,
              {{kStopA, start, start, false},
               {kStopB, start + 300, start + 300, false},
               {kStopC, start + runSec, start + runSec, false}});
  }
  auto const tt = b.Build();
  FakeRealtimeLookup realtime(tt);
  for (auto const * id : {"first", "slow", "express"})
    realtime.Set(kTuesday, id, 1, {true, 0, true});

  auto const tripsUsed = [&](StopIdx from, StopIdx to)
  {
    Query query;
    query.m_access = {{At(from), 0}};
    query.m_egress = {{At(to), 0}};
    std::vector<std::string> ids;
    for (auto const & journey : Search(tt, query, &realtime))
      ids.push_back(TripIdOf(tt, journey.m_rides.back()));
    return ids;
  };
  TEST_EQUAL(tripsUsed(kStopA, kStopC), (std::vector<std::string>{"first", "express"}), ());
  TEST_EQUAL(tripsUsed(kStopD, kStopC), (std::vector<std::string>{"first"}), ());
  TEST(tripsUsed(kStopA, kStopB).empty(), ());
  TEST(tripsUsed(kStopB, kStopC).empty(), ());
}

UNIT_TEST(JourneySearch_Overrides)
{
  auto const tt = JourneyNetwork();
  Query query;
  query.m_overrides[{At(kStopB), At(kStopC)}] = 200;
  TEST(Search(tt, query).empty(), ());
  query.m_overrides[{At(kStopB), At(kStopC)}] = std::nullopt;
  TEST(Search(tt, query).empty(), ());

  query.m_overrides[{At(kStopB), At(kStopC)}] = 60;
  auto const journeys = Search(tt, query);
  TEST_EQUAL(journeys.size(), 1, ());
  TEST_EQUAL(TripIdOf(tt, journeys[0].m_rides[1]), "2-0812", ());
  TEST_EQUAL(journeys[0].m_walks[1].m_sec, 60, ());

  // The other direction keeps its estimate.
  query.m_overrides = {{{At(kStopC), At(kStopB)}, std::nullopt}};
  TestTakes0813({{"net", &tt}}, query);
}

UNIT_TEST(JourneySearch_TieKeepsTheSmallest)
{
  auto const tt = JourneyNetwork();
  Query query;
  query.m_access = {{At(kStopA, 1), 120}, {At(kStopA, 0), 120}};
  query.m_egress = {{At(kStopD, 1), 180}, {At(kStopD, 0), 180}};
  auto const journeys = Search({{"one", &tt}, {"two", &tt}}, query);
  TEST_EQUAL(journeys.size(), 1, ());
  TEST_EQUAL(journeys[0].m_rides[0].m_network, 0, ());
  TEST_EQUAL(journeys[0].m_rides[1].m_network, 0, ());
}

UNIT_TEST(JourneySearch_Cancellable)
{
  auto const tt = JourneyNetwork();
  StopLinks const links({&tt});
  base::Cancellable cancellable;
  JourneySearch search({{"net", &tt}}, links, JourneyOffset, cancellable);
  Query const query;
  auto const run = [&] { return search.Run(query.m_access, query.m_egress, query.m_fromUtc, query.m_toUtc).size(); };
  cancellable.Cancel();
  TEST_EQUAL(run(), 0, ());
  cancellable.Reset();
  TEST_EQUAL(run(), 1, ());
}

UNIT_TEST(JourneySearch_PreparesEachDayOnce)
{
  struct CountingLookup : RealtimeLookup
  {
    RtPassage Find(Date, PatternIdx, uint32_t, uint32_t) const override
    {
      ++m_calls;
      return {};
    }
    mutable size_t m_calls = 0;
  };

  auto const tt = JourneyNetwork();
  StopLinks const links({&tt});
  base::Cancellable const cancellable;
  CountingLookup realtime;
  size_t offsetCalls = 0;
  auto const offset = [&offsetCalls](std::string const &, int64_t)
  {
    ++offsetCalls;
    return 3600;
  };
  JourneySearch search({{"net", &tt, &realtime}}, links, offset, cancellable);
  // Without rides to describe, the lookup only serves to prepare the days.
  auto const run = [&](uint32_t fromSec, uint32_t toSec)
  { TEST(search.Run({}, {}, JourneyUtc(kTuesday, fromSec), JourneyUtc(kTuesday, toSec)).empty(), ()); };

  size_t constexpr kPassagesPerDay = 6;
  run(Sec(7, 0), Sec(9, 0));
  // The eve and the day.
  TEST_EQUAL(realtime.m_calls, 2 * kPassagesPerDay, ());
  // For the start of the window, these two days and the next one, too far away.
  TEST_EQUAL(offsetCalls, 4, ());

  run(Sec(7, 0), Sec(9, 0));
  TEST_EQUAL(realtime.m_calls, 2 * kPassagesPerDay, ());
  TEST_EQUAL(offsetCalls, 8, ());

  run(Sec(20, 0), Sec(22, 0));
  TEST_EQUAL(realtime.m_calls, 3 * kPassagesPerDay, ());
  TEST_EQUAL(offsetCalls, 13, ());
}

class RandomNetworks
{
public:
  explicit RandomNetworks(uint32_t seed) : m_rng(seed) {}

  uint32_t Below(uint32_t limit) { return static_cast<uint32_t>(m_rng() % limit); }

  // Trips start within three hours after each of |startsSec|.
  Timetable MakeTimetable(std::vector<uint32_t> const & startsSec)
  {
    auto b = EmptyJourneyNetwork();
    // Within a square of 2.2 km: a stop can be reached on foot from about a quarter of the others.
    for (uint32_t i = 0; i < kStops; ++i)
      b.AddStop({std::to_string(i), "", {43.6 + 0.0001 * Below(200), 1.44 + 0.0001 * Below(275)}});

    std::vector<std::vector<PatternStop>> lines(8);
    for (auto & line : lines)
      for (uint32_t count = 3 + Below(4); line.size() < count;)
        if (StopIdx const stop = Below(kStops); line.empty() || line.back().m_stop != stop)
          line.push_back({stop, Below(10) == 0, Below(10) == 0, Below(20) == 0, Below(20) == 0});

    for (uint32_t trip = 0; trip < kTrips; ++trip)
    {
      std::vector<StopTime> stopTimes;
      uint32_t sec = startsSec[Below(static_cast<uint32_t>(startsSec.size()))] + 60 * Below(180);
      for (auto const & ps : lines[Below(static_cast<uint32_t>(lines.size()))])
      {
        uint32_t const arrivalSec = sec + 60 * (1 + Below(10));
        sec = arrivalSec + 30 * Below(3);
        stopTimes.push_back(
            {ps.m_stop, arrivalSec, sec, ps.m_noPickup, ps.m_noDropOff, ps.m_phonePickup, ps.m_phoneDropOff});
      }
      b.AddTrip(std::to_string(trip), "", 0, 0, stopTimes);
    }
    for (uint32_t i = 0; i < 40; ++i)
    {
      StopIdx const from = Below(kStops), to = Below(kStops);
      uint32_t const minSec = Below(4) == 0 ? kForbiddenTransfer : Below(900);
      b.AddTransfer(from, to, minSec);
    }
    return b.Build();
  }

  void Disturb(Timetable const & tt, FakeRealtimeLookup & realtime)
  {
    for (Date const date : {kTuesday, kWednesday})
    {
      for (PatternIdx pattern = 0; pattern < tt.PatternCount(); ++pattern)
      {
        auto const stopCount = static_cast<uint32_t>(tt.Pattern(pattern).size());
        uint32_t const closedPos = Below(3) == 0 ? Below(stopCount) : stopCount;
        for (Trip const & trip : tt.TripsOf(pattern))
        {
          auto const set = [&](uint32_t pos, RtPassage const & passage)
          { realtime.Set(date, tt.TripId(trip), pos, passage); };
          auto const delay = [this] { return 30 * static_cast<int32_t>(Below(50)) - 420; };
          uint32_t const event = Below(10);
          if (event < 4)
          {
            for (uint32_t pos = 0; pos < stopCount; ++pos)
              if (Below(2) == 0)
                set(pos, {true, delay(), false, false, delay()});
          }
          else if (event == 4)
            set(Below(stopCount), {true, 0, true});
          if (closedPos < stopCount)
            set(closedPos, {true, 0, true});
          if (event == 5)
            set(closedPos == 0 ? 1 : 0, {true, 0, false, true});
        }
      }
    }
  }

  std::vector<StopWalk> MakeWalks(uint32_t networkCount)
  {
    std::vector<StopWalk> walks;
    for (uint32_t i = 0; i < 3; ++i)
      walks.push_back({MakeStop(networkCount), Below(1200)});
    return walks;
  }

  StopRef MakeStop(uint32_t networkCount) { return {Below(networkCount), Below(kStops)}; }

private:
  static uint32_t constexpr kStops = 12;
  static uint32_t constexpr kTrips = 60;

  std::mt19937 m_rng;
};

UNIT_TEST(JourneySearch_MatchesTheNaiveOne)
{
  uint32_t constexpr kCases = 100;
  size_t journeyCount = 0, transferCount = 0, lateNightCount = 0;
  for (uint32_t i = 0; i < kCases; ++i)
  {
    RandomNetworks random(i);
    bool const atNight = i % 4 == 1;
    bool const isDisturbed = i % 2 == 0 || i % 8 == 1;
    uint32_t const networkCount = i % 5 == 2 ? 2 : 1;

    std::vector<uint32_t> const startsSec = atNight ? std::vector{Sec(22, 30), Sec(0, 0)} : std::vector{Sec(7, 0)};
    std::vector<Timetable> timetables;
    for (uint32_t n = 0; n < networkCount; ++n)
      timetables.push_back(random.MakeTimetable(startsSec));
    std::vector<FakeRealtimeLookup> lookups(timetables.begin(), timetables.end());
    std::vector<JourneySource> sources;
    for (uint32_t n = 0; n < networkCount; ++n)
    {
      if (isDisturbed)
        random.Disturb(timetables[n], lookups[n]);
      sources.push_back({"net", &timetables[n], &lookups[n]});
    }

    Query query;
    query.m_access = random.MakeWalks(networkCount);
    query.m_egress = random.MakeWalks(networkCount);
    query.m_fromUtc = JourneyUtc(kTuesday, atNight ? Sec(23, 0) : Sec(7, 0));
    query.m_toUtc = query.m_fromUtc + 2 * 3600;
    if (i % 3 == 0)
      query.m_arriveByUtc = query.m_toUtc;
    if (i % 3 == 1)
      for (uint32_t n = 0; n < 30; ++n)
        query.m_overrides[{random.MakeStop(networkCount), random.MakeStop(networkCount)}] =
            random.Below(3) == 0 ? std::nullopt : std::optional(random.Below(900));

    auto const journeys = Search(sources, query);
    std::vector<Timetable const *> timetablePtrs;
    for (auto const & tt : timetables)
      timetablePtrs.push_back(&tt);
    auto const expected =
        NaiveJourneys(sources, StopLinks(timetablePtrs), query.m_offset, query.m_access, query.m_egress,
                      query.m_fromUtc, query.m_toUtc, query.m_arriveByUtc, query.m_overrides);
    TEST_EQUAL(CriteriaOf(journeys), CriteriaOf(expected), (i));

    journeyCount += journeys.size();
    transferCount += std::ranges::count_if(journeys, [](Journey const & j) { return j.m_rides.size() > 1; });
    for (auto const & journey : journeys)
    {
      int64_t utc = journey.m_departureUtc;
      for (JourneyRide const & ride : journey.m_rides)
      {
        TEST_LESS_OR_EQUAL(utc, ride.m_departureUtc, (i));
        TEST_LESS_OR_EQUAL(ride.m_departureUtc, ride.m_arrivalUtc, (i));
        utc = ride.m_arrivalUtc;
      }
      TEST_LESS_OR_EQUAL(utc, journey.m_arrivalUtc, (i));
      lateNightCount += atNight && std::ranges::any_of(journey.m_rides, &JourneyRide::m_realtimeDeparture) &&
                        journey.m_rides.back().m_serviceDate == kWednesday;
    }
  }
  // The comparison would also hold on empty answers.
  TEST_GREATER(journeyCount, 300, ());
  TEST_GREATER(transferCount, 200, ());
  TEST_GREATER(lateNightCount, 10, ());
}

// RecheckJourney against the search: it gives the same times, and finds a journey broken only when it is.
UNIT_TEST(JourneySearch_AgreesWithTheRecheck)
{
  std::map<JourneyBreak, size_t> counts;
  for (uint32_t i = 0; i < 60; ++i)
  {
    RandomNetworks random(i);
    bool const atNight = i % 2 == 1;
    auto const tt = random.MakeTimetable(atNight ? std::vector{Sec(22, 30), Sec(0, 0)} : std::vector{Sec(7, 0)});
    FakeRealtimeLookup realtime(tt);
    random.Disturb(tt, realtime);
    StopLinks const links({&tt});
    std::vector<JourneySource> const scheduled{{"net", &tt}}, estimated{{"net", &tt, &realtime}};

    Query query;
    query.m_access = random.MakeWalks(1);
    query.m_egress = random.MakeWalks(1);
    query.m_fromUtc = JourneyUtc(kTuesday, atNight ? Sec(23, 0) : Sec(7, 0));
    query.m_toUtc = query.m_fromUtc + 2 * 3600;

    for (Journey const & found : Search(estimated, query))
    {
      Journey journey = found;
      // Takes the estimates away, to have them set again.
      TEST_NOT_EQUAL(RecheckJourney(journey, scheduled, links, {}), JourneyBreak::Cancelled, (i));
      TEST_EQUAL(RecheckJourney(journey, estimated, links, {}), JourneyBreak::None, (i));
      TEST_EQUAL(TimesOf(journey), TimesOf(found), (i));
    }

    for (Journey const & found : Search(scheduled, query))
    {
      Journey journey = found;
      auto const journeyBreak = RecheckJourney(journey, estimated, links, {});
      ++counts[journeyBreak];
      if (journeyBreak == JourneyBreak::None)
      {
        // It can still be taken, so that the search finds it or a better one.
        Query sameDeparture = query;
        sameDeparture.m_fromUtc = journey.m_departureUtc;
        sameDeparture.m_toUtc = journey.m_departureUtc + 1;
        auto const isAsGood = [&journey](Journey const & other)
        {
          return other.m_arrivalUtc <= journey.m_arrivalUtc && other.m_rides.size() <= journey.m_rides.size() &&
                 other.WalkMinutes() <= journey.WalkMinutes();
        };
        TEST(std::ranges::any_of(Search(estimated, sameDeparture), isAsGood), (i));
      }
      TEST_EQUAL(RecheckJourney(journey, scheduled, links, {}), JourneyBreak::None, (i));
      TEST_EQUAL(TimesOf(journey), TimesOf(found), (i));
    }
  }
  for (auto const journeyBreak : {JourneyBreak::None, JourneyBreak::MissedConnection, JourneyBreak::Cancelled})
    TEST_GREATER(counts[journeyBreak], 20, (journeyBreak));
}
}  // namespace journey_search_tests
