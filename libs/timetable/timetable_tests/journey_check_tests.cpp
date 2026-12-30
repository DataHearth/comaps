#include "testing/testing.hpp"

#include "timetable/journey_check.hpp"
#include "timetable/timetable_tests_support/fake_realtime_lookup.hpp"
#include "timetable/timetable_tests_support/journey_network.hpp"

#include "base/cancellable.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace journey_check_tests
{
using namespace timetable;
using namespace timetable::tests_support;

Date constexpr kTuesday{2026, 12, 15};
uint32_t constexpr kAccessSec = 120, kEgressSec = 180;
// What is left in TwoRides() of the five minutes between the trips, after the walk of 76 s and the margin.
int32_t constexpr kSpareSec = 164;

RtPassage constexpr kSkipped{true, 0, true};
RtPassage constexpr kDeleted{true, 0, false, true};

RtPassage LateBy(int32_t sec)
{
  return {true, sec, false, false, sec};
}

int64_t At(uint32_t hour, uint32_t minute, uint32_t second = 0)
{
  return JourneyUtc(kTuesday, Sec(hour, minute, second));
}

// A to B at 08:00, then C to D at 08:15.
TimetableBuilder TwoRides()
{
  auto b = FourStops();
  AddLine1(b);
  AddRide(b, "2", 1, kStopC, kStopD, Sec(8, 15), Sec(8, 25));
  return b;
}

// The only journey from |from| to |to| on a timetable, and what it takes to check it again.
struct Chosen
{
  explicit Chosen(Timetable timetable, StopIdx from = kStopA, StopIdx to = kStopD)
    : m_tt(std::move(timetable))
    , m_links({&m_tt})
    , m_realtime(m_tt)
  {
    base::Cancellable const cancellable;
    JourneySearch search({{"net", &m_tt}}, m_links, JourneyOffset, cancellable);
    auto const journeys = search.Run({{{0, from}, kAccessSec}}, {{{0, to}, kEgressSec}}, At(7, 0), At(9, 0));
    TEST_EQUAL(journeys.size(), 1, ());
    m_journey = journeys[0];
  }

  void Set(std::string const & tripId, std::vector<RtPassage> const & passages)
  {
    for (uint32_t pos = 0; pos < passages.size(); ++pos)
      m_realtime.Set(kTuesday, tripId, pos, passages[pos]);
  }

  JourneyBreak Recheck() { return RecheckWith(&m_realtime); }

  JourneyBreak RecheckWith(RealtimeLookup const * realtime)
  {
    return RecheckJourney(m_journey, {{"net", &m_tt, realtime}}, m_links,
                          {std::exchange(m_checkedUtc, m_nowUtc), m_nowUtc});
  }

  Timetable const m_tt;
  StopLinks const m_links;
  FakeRealtimeLookup m_realtime;
  Journey m_journey;
  int64_t m_nowUtc = At(7, 0), m_checkedUtc = m_nowUtc;
};

UNIT_TEST(JourneyCheck_DelayWithoutConsequence)
{
  Chosen chosen(TwoRides().Build());
  JourneyRide const & first = chosen.m_journey.m_rides[0];
  JourneyRide const & second = chosen.m_journey.m_rides[1];
  auto const planned = TimesOf(chosen.m_journey);
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
  TEST_EQUAL(TimesOf(chosen.m_journey), planned, ());

  chosen.Set("1", {LateBy(120), LateBy(120)});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
  TEST_EQUAL(first.m_departureUtc, At(8, 2), ());
  TEST_EQUAL(first.m_arrivalUtc, At(8, 12), ());
  TEST_EQUAL(first.m_scheduledDepartureUtc, At(8, 0), ());
  TEST_EQUAL(first.m_scheduledArrivalUtc, At(8, 10), ());
  TEST(first.m_realtimeDeparture && first.m_realtimeArrival, ());
  TEST_EQUAL(second.m_departureUtc, At(8, 15), ());
  TEST(!second.m_realtimeDeparture && !second.m_realtimeArrival, ());
  // Two minutes of walk and the margin before the first ride, three minutes of walk after the last one.
  TEST_EQUAL(chosen.m_journey.m_departureUtc, At(7, 59), ());
  TEST_EQUAL(chosen.m_journey.m_arrivalUtc, At(8, 28), ());

  chosen.Set("2", {LateBy(0), LateBy(40)});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
  TEST_EQUAL(second.m_arrivalUtc, At(8, 25, 40), ());
  TEST(second.m_realtimeDeparture && second.m_realtimeArrival, ());
  TEST_EQUAL(chosen.m_journey.m_arrivalUtc, At(8, 28, 40), ());
}

UNIT_TEST(JourneyCheck_MissedConnection)
{
  Chosen chosen(TwoRides().Build());
  // Only the arrival counts, not the departure from the same stop.
  chosen.Set("1", {LateBy(0), {true, 0, false, false, 300}});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::MissedConnection, ());
  TEST_EQUAL(chosen.m_journey.m_rides[0].m_arrivalUtc, At(8, 15), ());

  chosen.Set("1", {LateBy(0), LateBy(kSpareSec)});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
  chosen.Set("1", {LateBy(0), LateBy(kSpareSec + 1)});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::MissedConnection, ());

  // The next ride waits, or is late too.
  chosen.Set("2", {LateBy(1), LateBy(0)});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
  // It leaves early.
  chosen.Set("1", {LateBy(0), LateBy(0)});
  chosen.Set("2", {LateBy(-kSpareSec - 1), LateBy(0)});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::MissedConnection, ());
}

UNIT_TEST(JourneyCheck_Cancelled)
{
  Chosen chosen(TwoRides().Build());
  auto const planned = TimesOf(chosen.m_journey);
  using Passages = std::vector<RtPassage>;
  for (std::string const id : {"1", "2"})
  {
    for (auto const & passages : {Passages{kSkipped, kSkipped}, Passages{kDeleted, kDeleted}})
    {
      chosen.Set(id, {LateBy(60), LateBy(60)});
      TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, (id));
      TEST_NOT_EQUAL(TimesOf(chosen.m_journey), planned, (id));
      chosen.Set(id, passages);
      TEST_EQUAL(chosen.Recheck(), JourneyBreak::Cancelled, (id));
      TEST_EQUAL(TimesOf(chosen.m_journey), planned, (id));
    }
    chosen.Set(id, {{}, {}});
  }

  // It wins over a missed connection, and the other ride is still refreshed.
  chosen.Set("1", {LateBy(600), LateBy(600)});
  chosen.Set("2", {kSkipped, kSkipped});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::Cancelled, ());
  TEST_EQUAL(chosen.m_journey.m_rides[0].m_departureUtc, At(8, 10), ());
  TEST_EQUAL(chosen.m_journey.m_departureUtc, At(8, 7), ());
}

// Only the ride concerned is marked, and only while it is.
UNIT_TEST(JourneyCheck_BreakOfEachRide)
{
  using Breaks = std::vector<JourneyBreak>;
  Chosen chosen(TwoRides().Build());
  auto const breaks = [&chosen]
  {
    chosen.Recheck();
    Breaks breaks;
    for (JourneyRide const & ride : chosen.m_journey.m_rides)
      breaks.push_back(ride.m_break);
    return breaks;
  };
  TEST_EQUAL(breaks(), Breaks({JourneyBreak::None, JourneyBreak::None}), ());
  chosen.Set("2", {kDeleted, kDeleted});
  TEST_EQUAL(breaks(), Breaks({JourneyBreak::None, JourneyBreak::Cancelled}), ());
  chosen.Set("1", {LateBy(0), LateBy(kSpareSec + 1)});
  TEST_EQUAL(breaks(), Breaks({JourneyBreak::None, JourneyBreak::Cancelled}), ("late for nothing"));
  chosen.Set("2", {LateBy(0), LateBy(0)});
  TEST_EQUAL(breaks(), Breaks({JourneyBreak::None, JourneyBreak::MissedConnection}), ());
  chosen.Set("1", {kSkipped, LateBy(kSpareSec + 1)});
  TEST_EQUAL(breaks(), Breaks({JourneyBreak::Cancelled, JourneyBreak::None}), ("nothing to be late with"));
  chosen.Set("1", {LateBy(0), LateBy(0)});
  TEST_EQUAL(breaks(), Breaks({JourneyBreak::None, JourneyBreak::None}), ());

  // A trip that the timetable does not have.
  chosen.m_journey.m_rides[1].m_tripInPattern = 100;
  TEST_EQUAL(breaks(), Breaks({JourneyBreak::None, JourneyBreak::Cancelled}), ());
}

// The trip runs late, but no longer calls at one of the two stops.
UNIT_TEST(JourneyCheck_OneEndSkipped)
{
  for (size_t const i : {0, 1})
  {
    Chosen chosen(TwoRides().Build());
    JourneyRide const & ride = chosen.m_journey.m_rides[i];
    std::string const id = i == 0 ? "1" : "2";

    chosen.Set(id, {LateBy(60), LateBy(90)});
    TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, (i));
    chosen.Set(id, {kSkipped, LateBy(90)});
    TEST_EQUAL(chosen.Recheck(), JourneyBreak::Cancelled, (i));
    TEST_EQUAL(ride.m_departureUtc, ride.m_scheduledDepartureUtc, (i));
    TEST_EQUAL(ride.m_arrivalUtc, ride.m_scheduledArrivalUtc + 90, (i));
    TEST(!ride.m_realtimeDeparture && ride.m_realtimeArrival, (i));

    chosen.Set(id, {LateBy(60), kSkipped});
    TEST_EQUAL(chosen.Recheck(), JourneyBreak::Cancelled, (i));
    TEST_EQUAL(ride.m_departureUtc, ride.m_scheduledDepartureUtc + 60, (i));
    TEST_EQUAL(ride.m_arrivalUtc, ride.m_scheduledArrivalUtc, (i));
    TEST(ride.m_realtimeDeparture && !ride.m_realtimeArrival, (i));

    // The feed says nothing about the other end.
    chosen.Set(id, {{}, kSkipped});
    TEST_EQUAL(chosen.Recheck(), JourneyBreak::Cancelled, (i));
    TEST_EQUAL(ride.m_departureUtc, ride.m_scheduledDepartureUtc, (i));
    TEST(!ride.m_realtimeDeparture && !ride.m_realtimeArrival, (i));
  }
}

UNIT_TEST(JourneyCheck_StopSkippedOnTheWay)
{
  auto b = FourStops();
  b.AddTrip("1", "", 0, 0,
            {{kStopA, Sec(8, 0), Sec(8, 0), false},
             {kStopB, Sec(8, 10), Sec(8, 11), false},
             {kStopD, Sec(8, 30), Sec(8, 30), false}});
  auto const tt = b.Build();
  {
    Chosen chosen(tt);
    chosen.Set("1", {LateBy(0), kSkipped, LateBy(-60)});
    TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
    TEST_EQUAL(chosen.m_journey.m_rides[0].m_arrivalUtc, At(8, 29), ());
  }
  {
    // The feed says nothing about B, but the trip cannot be there before it leaves A.
    Chosen chosen(tt, kStopA, kStopB);
    chosen.Set("1", {LateBy(900)});
    TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
    TEST_EQUAL(chosen.m_journey.m_rides[0].m_arrivalUtc, At(8, 15), ());
    TEST(chosen.m_journey.m_rides[0].m_realtimeArrival, ());
  }
}

UNIT_TEST(JourneyCheck_RealtimeGone)
{
  Chosen chosen(TwoRides().Build());
  auto const planned = TimesOf(chosen.m_journey);
  FakeRealtimeLookup const empty(chosen.m_tt);
  for (RealtimeLookup const * gone : std::vector<RealtimeLookup const *>{nullptr, &empty})
  {
    chosen.Set("1", {LateBy(300), LateBy(300)});
    chosen.Set("2", {LateBy(0), LateBy(0)});
    TEST_EQUAL(chosen.Recheck(), JourneyBreak::MissedConnection, ());
    TEST_NOT_EQUAL(TimesOf(chosen.m_journey), planned, ());
    TEST_EQUAL(chosen.RecheckWith(gone), JourneyBreak::None, ());
    TEST_EQUAL(TimesOf(chosen.m_journey), planned, ());
  }
}

// A feed soon forgets the stops that a trip has left, then the trip.
UNIT_TEST(JourneyCheck_PassedStopKeepsItsDelay)
{
  Chosen chosen(TwoRides().Build());
  JourneyRide const & first = chosen.m_journey.m_rides[0];
  JourneyRide const & second = chosen.m_journey.m_rides[1];
  chosen.Set("1", {LateBy(120), LateBy(120)});
  chosen.Set("2", {LateBy(60), LateBy(60)});
  chosen.m_nowUtc = At(8, 1);
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());

  chosen.m_nowUtc = At(8, 3);
  chosen.Set("1", {{}, LateBy(150)});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
  TEST_EQUAL(first.m_departureUtc, At(8, 2), ());
  TEST(first.m_realtimeDeparture, ());
  TEST_EQUAL(first.m_arrivalUtc, At(8, 12, 30), ());
  TEST_EQUAL(chosen.m_journey.m_departureUtc, At(7, 59), ());

  // What was still to come is not an estimate any more.
  chosen.Set("1", {{}, {}});
  chosen.Set("2", {{}, {}});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
  TEST_EQUAL(first.m_departureUtc, At(8, 2), ());
  TEST_EQUAL(first.m_arrivalUtc, At(8, 10), ());
  TEST(first.m_realtimeDeparture && !first.m_realtimeArrival, ());
  TEST_EQUAL(second.m_departureUtc, At(8, 15), ());
  TEST(!second.m_realtimeDeparture, ());

  chosen.Set("1", {{}, LateBy(150)});
  chosen.m_nowUtc = At(8, 12);
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
  for (bool const hasFeed : {true, false})
  {
    chosen.Set("1", {{}, {}});
    chosen.m_nowUtc += 60;
    TEST_EQUAL(chosen.RecheckWith(hasFeed ? &chosen.m_realtime : nullptr), JourneyBreak::None, (hasFeed));
    TEST_EQUAL(first.m_departureUtc, At(8, 2), (hasFeed));
    TEST_EQUAL(first.m_arrivalUtc, At(8, 12, 30), (hasFeed));
    TEST(first.m_realtimeDeparture && first.m_realtimeArrival, (hasFeed));
  }

  // The feed still decides as long as it says something.
  chosen.Set("1", {LateBy(130), LateBy(160)});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
  TEST_EQUAL(first.m_departureUtc, At(8, 2, 10), ());
  TEST_EQUAL(first.m_arrivalUtc, At(8, 12, 40), ());
  chosen.Set("1", {kDeleted, kDeleted});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::Cancelled, ());
  TEST_EQUAL(first.m_departureUtc, At(8, 0), ());
}

UNIT_TEST(JourneyCheck_PassedStopBeforeTheScheduledArrival)
{
  Chosen chosen(TwoRides().Build());
  JourneyRide const & first = chosen.m_journey.m_rides[0];
  chosen.Set("1", {LateBy(840), LateBy(600)});
  chosen.m_nowUtc = At(8, 13);
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::MissedConnection, ());
  chosen.m_nowUtc = At(8, 14);
  chosen.Set("1", {{}, {}});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::MissedConnection, ());
  TEST_EQUAL(first.m_departureUtc, At(8, 14), ());
  TEST_EQUAL(first.m_arrivalUtc, At(8, 14), ("not before the departure"));
  TEST(!first.m_realtimeArrival, ());
}

UNIT_TEST(JourneyCheck_LeftJustBeforeTheEstimate)
{
  for (bool const hasLeft : {true, false})
  {
    Chosen chosen(TwoRides().Build());
    chosen.Set("1", {LateBy(120), LateBy(120)});
    chosen.m_nowUtc = At(8, 0);
    TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
    chosen.Set("1", {{}, {}});
    chosen.m_nowUtc = hasLeft ? At(8, 1) : At(8, 0, 59);
    TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
    TEST_EQUAL(chosen.m_journey.m_rides[0].m_departureUtc, hasLeft ? At(8, 2) : At(8, 0), ());
  }
}

// Nobody looked at the feed for a while: the panel was closed.
UNIT_TEST(JourneyCheck_OldEstimateOfAPassedStop)
{
  for (bool const isOld : {false, true})
  {
    Chosen chosen(TwoRides().Build());
    chosen.Set("1", {LateBy(120), LateBy(120)});
    chosen.m_nowUtc = isOld ? At(7, 56, 59) : At(7, 57);
    TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
    for (int64_t const nowUtc : {At(8, 10), At(8, 11)})
    {
      chosen.m_nowUtc = nowUtc;
      TEST_EQUAL(chosen.RecheckWith(nullptr), JourneyBreak::None, ());
      JourneyRide const & ride = chosen.m_journey.m_rides[0];
      TEST_EQUAL(ride.m_departureUtc, isOld ? At(8, 0) : At(8, 2), (isOld, nowUtc));
      TEST_EQUAL(ride.m_realtimeDeparture, !isOld, (isOld, nowUtc));
      TEST_EQUAL(ride.m_arrivalUtc, At(8, 10), (isOld, nowUtc));
    }
  }
}

// The feed says nothing about B, but a delay before it moves it too.
UNIT_TEST(JourneyCheck_PassedStopMovedByTheOneBefore)
{
  auto b = FourStops();
  b.AddTrip("1", "", 0, 0,
            {{kStopA, Sec(8, 0), Sec(8, 0), false},
             {kStopB, Sec(8, 11), Sec(8, 11), false},
             {kStopD, Sec(8, 30), Sec(8, 30), false}});
  Chosen chosen(b.Build(), kStopB);
  JourneyRide const & ride = chosen.m_journey.m_rides[0];
  chosen.m_nowUtc = At(8, 14);
  chosen.Set("1", {LateBy(900)});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
  TEST_EQUAL(ride.m_departureUtc, At(8, 15), ());
  chosen.m_nowUtc = At(8, 16);
  chosen.Set("1", {LateBy(1200)});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
  TEST_EQUAL(ride.m_departureUtc, At(8, 20), ());
}

// Both rides are late, and the feed is lost between them: what was known of the first one says nothing of the change.
UNIT_TEST(JourneyCheck_FeedLostDuringAChange)
{
  // Another feed of the network, such as its alerts, may still be there.
  for (bool const hasOtherFeed : {false, true})
  {
    Chosen chosen(TwoRides().Build());
    chosen.Set("1", {LateBy(360), LateBy(360)});
    chosen.Set("2", {LateBy(420), LateBy(420)});
    chosen.m_nowUtc = At(8, 16);
    TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
    chosen.Set("1", {{}, {}});
    chosen.Set("2", {{}, {}});
    for (int64_t const nowUtc : {At(8, 17), At(8, 18)})
    {
      chosen.m_nowUtc = nowUtc;
      TEST_EQUAL(chosen.RecheckWith(hasOtherFeed ? &chosen.m_realtime : nullptr), JourneyBreak::None,
                 (hasOtherFeed, nowUtc));
      TEST_EQUAL(chosen.m_journey.m_rides[0].m_arrivalUtc, At(8, 16), (hasOtherFeed, nowUtc));
    }

    // The feed is back.
    chosen.Set("2", {LateBy(60), LateBy(60)});
    TEST_EQUAL(chosen.Recheck(), JourneyBreak::MissedConnection, (hasOtherFeed));
  }
}

UNIT_TEST(JourneyCheck_OnlyTheNextRideIsLost)
{
  Chosen chosen(TwoRides().Build());
  chosen.Set("1", {LateBy(360), LateBy(360)});
  chosen.Set("2", {LateBy(420), LateBy(420)});
  chosen.m_nowUtc = At(8, 12);
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, ());
  chosen.Set("2", {{}, {}});
  for (int64_t const nowUtc : {At(8, 13), At(8, 14)})
  {
    chosen.m_nowUtc = nowUtc;
    TEST_EQUAL(chosen.Recheck(), JourneyBreak::None, (nowUtc));
    TEST_EQUAL(chosen.m_journey.m_rides[1].m_departureUtc, At(8, 15), (nowUtc));
  }
  // Too late even if the second one still is.
  chosen.Set("1", {LateBy(900), LateBy(900)});
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::MissedConnection, ());
}

UNIT_TEST(JourneyCheck_FeedLostWhileTheNextRideIsOnTime)
{
  Chosen chosen(TwoRides().Build());
  chosen.Set("1", {LateBy(210), LateBy(210)});
  chosen.Set("2", {LateBy(0), LateBy(0)});
  chosen.m_nowUtc = At(8, 13);
  TEST_EQUAL(chosen.Recheck(), JourneyBreak::MissedConnection, ());
  for (int64_t const nowUtc : {At(8, 13, 30), At(8, 14)})
  {
    chosen.m_nowUtc = nowUtc;
    TEST_EQUAL(chosen.RecheckWith(nullptr), JourneyBreak::MissedConnection, (nowUtc));
  }
}

// Nothing was ever known of the second ride: losing the feed does not make its connection possible again.
UNIT_TEST(JourneyCheck_FeedLostAfterAMissedConnection)
{
  for (bool const hasOtherFeed : {false, true})
  {
    Chosen chosen(TwoRides().Build());
    chosen.Set("1", {LateBy(360), LateBy(360)});
    chosen.m_nowUtc = At(8, 16);
    TEST_EQUAL(chosen.Recheck(), JourneyBreak::MissedConnection, ());
    chosen.Set("1", {{}, {}});
    for (int64_t const nowUtc : {At(8, 17), At(8, 18)})
    {
      chosen.m_nowUtc = nowUtc;
      TEST_EQUAL(chosen.RecheckWith(hasOtherFeed ? &chosen.m_realtime : nullptr), JourneyBreak::MissedConnection,
                 (hasOtherFeed, nowUtc));
    }
  }
}

// The latest arrival of the first ride of |chosen| that still leaves time to change, in seconds after the schedule.
int32_t LongestDelay(Chosen & chosen)
{
  int32_t constexpr kMaxSec = 900;
  for (int32_t sec = kMaxSec; sec >= -kMaxSec; --sec)
  {
    chosen.Set("1", {LateBy(-kMaxSec), LateBy(sec)});
    if (chosen.Recheck() == JourneyBreak::None)
      return sec;
  }
  return std::numeric_limits<int32_t>::min();
}

UNIT_TEST(JourneyCheck_ConnectionTime)
{
  {
    Chosen chosen(TwoRides().Build());
    TEST_EQUAL(LongestDelay(chosen), kSpareSec, ());
    // The way by the streets, once it is known.
    chosen.m_journey.m_walks[1].m_sec = 200;
    TEST_EQUAL(LongestDelay(chosen), 40, ());
  }
  {
    // The published time counts, whatever the walk is.
    auto b = TwoRides();
    b.AddTransfer(kStopB, kStopC, 180);
    Chosen chosen(b.Build());
    chosen.m_journey.m_walks[1].m_sec = 20;
    TEST_EQUAL(LongestDelay(chosen), 120, ());
    // It is for the way between the two stops only.
    chosen.m_journey.m_walks[1].m_vias = {0};
    TEST_EQUAL(LongestDelay(chosen), 220, ());
  }
  for (bool const isPublished : {false, true})
  {
    auto b = FourStops();
    AddLine1(b);
    AddRide(b, "2", 1, kStopB, kStopD, Sec(8, 15), Sec(8, 25));
    if (isPublished)
      b.AddTransfer(kStopB, kStopB, 200);
    Chosen chosen(b.Build());
    TEST_EQUAL(LongestDelay(chosen), isPublished ? 100 : 240, ());
    chosen.m_journey.m_walks[1].m_vias = {0};
    chosen.m_journey.m_walks[1].m_sec = 150;
    TEST_EQUAL(LongestDelay(chosen), 90, ());
  }
}

UNIT_TEST(JourneyCheck_ForbiddenSince)
{
  for (StopIdx const from : {kStopB, kStopC})
  {
    auto const network = [from](bool isForbidden)
    {
      auto b = FourStops();
      AddLine1(b);
      AddRide(b, "2", 1, from, kStopD, Sec(8, 15), Sec(8, 25));
      if (isForbidden)
        b.AddTransfer(kStopB, from, kForbiddenTransfer);
      return b.Build();
    };
    Chosen chosen(network(false));
    auto const forbidden = network(true);
    TEST_EQUAL(RecheckJourney(chosen.m_journey, {{"net", &forbidden}}, StopLinks({&forbidden}), {}),
               JourneyBreak::MissedConnection, (from));
  }
}

UNIT_TEST(JourneyCheck_AnotherTimetable)
{
  Chosen chosen(TwoRides().Build());
  chosen.Set("1", {LateBy(60), LateBy(60)});
  Journey const planned = chosen.m_journey;
  using Change = std::function<void(JourneyRide &)>;
  std::vector<Change> const changes{
      [](JourneyRide & r) { r.m_network = 1; },       [](JourneyRide & r) { r.m_pattern = 2; },
      [](JourneyRide & r) { r.m_tripInPattern = 1; }, [](JourneyRide & r) { r.m_alightPos = 2; },
      [](JourneyRide & r) { r.m_boardPos = 1; },      [](JourneyRide & r) { std::swap(r.m_boardPos, r.m_alightPos); },
  };
  for (size_t i = 0; i < changes.size(); ++i)
  {
    for (size_t ride = 0; ride < 2; ++ride)
    {
      chosen.m_journey = planned;
      changes[i](chosen.m_journey.m_rides[ride]);
      TEST_EQUAL(chosen.Recheck(), JourneyBreak::Cancelled, (i, ride));
      TEST_EQUAL(TimesOf(chosen.m_journey), TimesOf(planned), (i, ride));
    }
  }
}
}  // namespace journey_check_tests
