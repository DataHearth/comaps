#include "testing/testing.hpp"

#include "timetable/local_time.hpp"
#include "timetable/realtime_matcher.hpp"
#include "timetable/timetable_builder.hpp"

#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace realtime_matcher_tests
{
using namespace timetable;

std::string const kTimezone = "Europe/Paris";
Date constexpr kDay{2026, 12, 20};
Date constexpr kDayBefore{2026, 12, 19};
Date constexpr kDayAfter{2026, 12, 21};
uint32_t constexpr kT1Start = 8 * 3600;
uint32_t constexpr kT2Start = 8 * 3600 + 600;
uint32_t constexpr kLegSec = 300;
enum : uint32_t
{
  kA,
  kB,
  kC,
  kD
};

int32_t ParisOffset(std::string const &, int64_t)
{
  return 3600;
}

int64_t Utc(Date serviceDate, uint32_t secOfServiceDay)
{
  return ServiceTimeToUtc(serviceDate, secOfServiceDay, kTimezone, ParisOffset);
}

// T1 at position |pos| on kDay.
int64_t T1At(uint32_t pos)
{
  return Utc(kDay, kT1Start + pos * kLegSec);
}

int64_t const kNow = Utc(kDay, kT1Start - 600);

TimetableBuilder EmptyNetwork()
{
  TimetableBuilder b;
  b.SetAgency("Test", kTimezone);
  for (std::string const name : {"A", "B", "C", "D"})
    b.AddStop({name, name, {}, kInvalidIdx});
  b.AddRoute({"R14", "14", "Line 14"});
  auto const service = b.AddService("S");
  for (uint8_t day = 14; day <= 27; ++day)
    b.AddServiceDate(service, Date{2026, 12, day});
  return b;
}

void AddTrip(TimetableBuilder & b, std::string const & id, uint32_t start, std::vector<StopIdx> const & stops,
             RouteIdx route = 0, std::string const & headsign = "Marengo")
{
  std::vector<StopTime> times;
  for (uint32_t i = 0; i < stops.size(); ++i)
    times.push_back({stops[i], start + i * kLegSec, start + i * kLegSec, false});
  b.AddTrip(id, headsign, route, 0, times);
}

// Line 14 to Marengo over A, B, C, D: T1 at 08:00, T2 at 08:10.
Timetable Network()
{
  auto b = EmptyNetwork();
  AddTrip(b, "T1", kT1Start, {kA, kB, kC, kD});
  AddTrip(b, "T2", kT2Start, {kA, kB, kC, kD});
  return b.Build();
}

struct TripRef
{
  PatternIdx m_pattern;
  uint32_t m_tripInPattern;
};

// The |nth| trip with this id, by start time.
TripRef Locate(Timetable const & tt, std::string_view id, uint32_t nth = 0)
{
  for (PatternIdx pattern = 0; pattern < tt.PatternCount(); ++pattern)
  {
    auto const trips = tt.TripsOf(pattern);
    for (uint32_t i = 0; i < trips.size(); ++i)
      if (tt.TripId(trips[i]) == id && nth-- == 0)
        return {pattern, i};
  }
  TEST(false, ("No trip", id));
  return {};
}

std::shared_ptr<RealtimeIndex const> Index(std::vector<RtTripUpdate> trips, int64_t timestampUtc = kNow)
{
  return std::make_shared<RealtimeIndex const>(RtFeed{timestampUtc, std::move(trips), {}}, kNow);
}

struct Matcher
{
  Matcher(Timetable const & tt, std::vector<std::shared_ptr<RealtimeIndex const>> feeds, int64_t nowUtc = kNow)
    : m_tt(tt)
    , m_ids(tt)
    , m_realtime(tt, m_ids, std::move(feeds), nowUtc, ParisOffset)
  {}

  Matcher(Timetable const & tt, std::vector<RtTripUpdate> trips) : Matcher(tt, {Index(std::move(trips))}) {}

  // "unknown", "deleted", "cancelled" or the signed delay in seconds.
  std::string At(std::string_view tripId, uint32_t pos, Date serviceDate = kDay, uint32_t nth = 0) const
  {
    return Describe(tripId, pos, serviceDate, nth, &RtPassage::m_delaySec);
  }

  // The same for the arrival.
  std::string ArrivalAt(std::string_view tripId, uint32_t pos) const
  {
    return Describe(tripId, pos, kDay, 0 /* nth */, &RtPassage::m_arrivalDelaySec);
  }

  RtTripUpdate const * Matched(std::string_view tripId, Date serviceDate = kDay) const
  {
    auto const trip = Locate(m_tt, tripId);
    return m_realtime.MatchedTrip(serviceDate, trip.m_pattern, trip.m_tripInPattern);
  }

  Timetable const & m_tt;
  TimetableIds m_ids;
  NetworkRealtime m_realtime;

private:
  std::string Describe(std::string_view tripId, uint32_t pos, Date serviceDate, uint32_t nth,
                       int32_t RtPassage::* delay) const
  {
    auto const trip = Locate(m_tt, tripId, nth);
    RtPassage const passage = m_realtime.Find(serviceDate, trip.m_pattern, trip.m_tripInPattern, pos);
    if (!passage.m_known)
      return "unknown";
    if (passage.m_deleted)
      return "deleted";
    if (passage.m_cancelled)
      return "cancelled";
    return (passage.*delay < 0 ? "" : "+") + std::to_string(passage.*delay);
  }
};

RtStopUpdate Delay(std::string stopId, int32_t delaySec)
{
  RtStopUpdate stop;
  stop.m_stopId = std::move(stopId);
  stop.m_delaySec = delaySec;
  return stop;
}

RtStopUpdate Call(std::string stopId, int64_t aimedUtc, int32_t delaySec)
{
  RtStopUpdate stop;
  stop.m_stopId = std::move(stopId);
  stop.m_aimedUtc = aimedUtc;
  stop.m_expectedUtc = aimedUtc + delaySec;
  return stop;
}

RtTripUpdate Update(std::string tripId, std::vector<RtStopUpdate> stops)
{
  RtTripUpdate update;
  update.m_tripId = std::move(tripId);
  update.m_stops = std::move(stops);
  return update;
}

UNIT_TEST(Matcher_GtfsRtDelayPropagates)
{
  auto const tt = Network();
  {
    Matcher const m(tt, {Update("T1", {Delay("B", 120)})});
    TEST_EQUAL(m.At("T1", kA), "unknown", ());
    TEST_EQUAL(m.At("T1", kB), "+120", ());
    TEST_EQUAL(m.At("T1", kC), "+120", ());
    TEST_EQUAL(m.At("T1", kD), "+120", ());
    TEST_EQUAL(m.At("T2", kB), "unknown", ());
  }
  {
    Matcher const m(tt, {Update("T1", {Delay("B", 120), Delay("D", 0)})});
    TEST_EQUAL(m.At("T1", kC), "+120", ());
    TEST_EQUAL(m.At("T1", kD), "+0", ());
  }
}

UNIT_TEST(Matcher_GtfsRtAbsoluteTime)
{
  auto const tt = Network();
  RtStopUpdate stop;
  stop.m_stopId = "B";
  stop.m_expectedUtc = T1At(kB) + 180;
  // The time wins over a delay given next to it.
  stop.m_delaySec = 999;
  Matcher const m(tt, {Update("T1", {stop})});
  TEST_EQUAL(m.At("T1", kB), "+180", ());
  TEST_EQUAL(m.At("T1", kC), "+180", ());
}

UNIT_TEST(Matcher_GtfsRtTripDelayOnly)
{
  auto const tt = Network();
  auto update = Update("T1", {});
  update.m_delaySec = -60;
  Matcher const m(tt, {update});
  for (uint32_t pos : {kA, kB, kC, kD})
    TEST_EQUAL(m.At("T1", pos), "-60", (pos));
  TEST_EQUAL(m.At("T2", kA), "unknown", ());

  update.m_stops = {Delay("C", 30)};
  Matcher const withStop(tt, {update});
  TEST_EQUAL(withStop.At("T1", kB), "-60", ());
  TEST_EQUAL(withStop.At("T1", kC), "+30", ());
  TEST_EQUAL(withStop.At("T1", kD), "+30", ());
}

// W calls at A, B, C and D, kLegSec apart, and waits kWaitSec at B and C.
uint32_t constexpr kWaitSec = 60;
uint32_t constexpr kArrivesB = kT1Start + kLegSec;
uint32_t constexpr kArrivesC = kArrivesB + kWaitSec + kLegSec;

Timetable WaitingNetwork()
{
  auto b = EmptyNetwork();
  uint32_t constexpr kArrivesD = kArrivesC + kWaitSec + kLegSec;
  b.AddTrip("W", "Marengo", 0, 0,
            {{kA, kT1Start, kT1Start, false},
             {kB, kArrivesB, kArrivesB + kWaitSec, false},
             {kC, kArrivesC, kArrivesC + kWaitSec, false},
             {kD, kArrivesD, kArrivesD, false}});
  return b.Build();
}

UNIT_TEST(Matcher_ArrivalApartFromDeparture)
{
  auto const tt = WaitingNetwork();

  auto delays = Delay("B", 300);
  delays.m_arrivalDelaySec = 120;

  RtStopUpdate times;
  times.m_stopId = "B";
  times.m_expectedUtc = Utc(kDay, kArrivesB + kWaitSec) + 300;
  times.m_arrivalExpectedUtc = Utc(kDay, kArrivesB) + 120;
  // The time wins over a delay given next to it.
  times.m_arrivalDelaySec = 999;

  // The feed counts from its own scheduled times, a minute after those of the installed timetable.
  auto calls = Call("B", Utc(kDay, kArrivesB + kWaitSec) + 60, 300);
  calls.m_arrivalAimedUtc = Utc(kDay, kArrivesB) + 60;
  calls.m_arrivalExpectedUtc = calls.m_arrivalAimedUtc + 120;

  for (auto const & stop : {delays, times, calls})
  {
    Matcher const m(tt, {Update("W", {stop})});
    TEST_EQUAL(m.At("W", kB), "+300", ());
    TEST_EQUAL(m.ArrivalAt("W", kB), "+120", ());
    // The last known delay holds for both.
    TEST_EQUAL(m.At("W", kC), "+300", ());
    TEST_EQUAL(m.ArrivalAt("W", kC), "+300", ());
    TEST_EQUAL(m.ArrivalAt("W", kD), "+300", ());
    TEST_EQUAL(m.ArrivalAt("W", kA), "unknown", ());
  }
}

UNIT_TEST(Matcher_ArrivalWithoutItsOwnTime)
{
  auto const tt = WaitingNetwork();
  {
    Matcher const m(tt, {Update("W", {Delay("B", 300)})});
    TEST_EQUAL(m.At("W", kB), "+300", ());
    TEST_EQUAL(m.ArrivalAt("W", kB), "+300", ());
  }
  {
    // The scheduled arrival alone is no estimate.
    auto stop = Call("B", Utc(kDay, kArrivesB + kWaitSec), 300);
    stop.m_arrivalAimedUtc = Utc(kDay, kArrivesB);
    Matcher const m(tt, {Update("W", {stop})});
    TEST_EQUAL(m.ArrivalAt("W", kB), "+300", ());
  }
  {
    auto update = Update("W", {});
    update.m_delaySec = 90;
    Matcher const m(tt, {update});
    TEST_EQUAL(m.At("W", kB), "+90", ());
    TEST_EQUAL(m.ArrivalAt("W", kB), "+90", ());
  }
}

// What the decoders make of a stop that gives nothing for the departure. 0 or nullopt: not given.
RtStopUpdate ArrivalOnly(std::string stopId, int64_t expectedUtc, std::optional<int32_t> delaySec = {},
                         int64_t aimedUtc = 0)
{
  RtStopUpdate stop;
  stop.m_stopId = std::move(stopId);
  stop.m_aimedUtc = stop.m_arrivalAimedUtc = aimedUtc;
  stop.m_expectedUtc = stop.m_arrivalExpectedUtc = expectedUtc;
  stop.m_delaySec = stop.m_arrivalDelaySec = delaySec;
  stop.m_isArrivalOnly = true;
  return stop;
}

UNIT_TEST(Matcher_ArrivalOnly)
{
  auto const tt = WaitingNetwork();
  int64_t const arrivesB = Utc(kDay, kArrivesB);
  for (int32_t const delaySec : {0, 120, -30})
  {
    std::string const expected = (delaySec < 0 ? "" : "+") + std::to_string(delaySec);
    // The feed of the last one counts from its own scheduled time.
    for (auto const & stop : {ArrivalOnly("B", arrivesB + delaySec), ArrivalOnly("B", 0, delaySec),
                              ArrivalOnly("B", arrivesB + 20 + delaySec, {}, arrivesB + 20)})
    {
      Matcher const m(tt, {Update("W", {stop})});
      TEST_EQUAL(m.At("W", kA), "unknown", ());
      for (uint32_t pos : {kB, kC, kD})
      {
        TEST_EQUAL(m.At("W", pos), expected, (pos));
        TEST_EQUAL(m.ArrivalAt("W", pos), expected, (pos));
      }
    }
  }

  auto const withoutWait = Network();
  Matcher const m(withoutWait, {Update("T1", {ArrivalOnly("B", T1At(kB) + 120)})});
  for (uint32_t pos : {kB, kC, kD})
  {
    TEST_EQUAL(m.At("T1", pos), "+120", (pos));
    TEST_EQUAL(m.ArrivalAt("T1", pos), "+120", (pos));
  }
}

UNIT_TEST(Matcher_LateArrivalLeavesOnTime)
{
  // The wait makes up for the delay. Both times are given and are the same: this is not a stop with an arrival only.
  auto const tt = WaitingNetwork();
  RtStopUpdate stop;
  stop.m_stopId = "B";
  stop.m_expectedUtc = stop.m_arrivalExpectedUtc = Utc(kDay, kArrivesB + kWaitSec);
  Matcher const m(tt, {Update("W", {stop})});
  TEST_EQUAL(m.ArrivalAt("W", kB), "+60", ());
  TEST_EQUAL(m.At("W", kB), "+0", ());
  TEST_EQUAL(m.At("W", kC), "+0", ());
}

UNIT_TEST(Matcher_ArrivalEstimateWithScheduledDeparture)
{
  // SIRI only. Nothing tells when the vehicle leaves: the stop stays unknown, with its estimated arrival.
  auto const tt = WaitingNetwork();
  auto stop = Call("B", Utc(kDay, kArrivesB + kWaitSec), 0);
  stop.m_expectedUtc = 0;
  stop.m_arrivalAimedUtc = Utc(kDay, kArrivesB);
  stop.m_arrivalExpectedUtc = stop.m_arrivalAimedUtc + 120;
  Matcher const m(tt, {Update("W", {Delay("A", 30), stop})});
  TEST_EQUAL(m.At("W", kA), "+30", ());
  TEST_EQUAL(m.At("W", kB), "unknown", ());
  TEST_EQUAL(m.At("W", kC), "+30", ());
}

int32_t constexpr kDaySec = 86400;

UNIT_TEST(Matcher_DelayOfADayAtMost)
{
  auto const tt = WaitingNetwork();
  int64_t const arrivesB = Utc(kDay, kArrivesB), leavesB = arrivesB + kWaitSec;
  auto const matcher = [&tt](RtStopUpdate const & stop, std::optional<int32_t> tripDelaySec = {})
  {
    auto update = Update("W", {stop});
    update.m_startDate = kDay;
    update.m_delaySec = tripDelaySec;
    return std::make_unique<Matcher>(tt, std::vector{update});
  };
  auto const testDelays = [](Matcher const & m, std::string const & arrival, std::string const & departure)
  {
    TEST_EQUAL(m.ArrivalAt("W", kB), arrival, ());
    TEST_EQUAL(m.At("W", kB), departure, ());
    TEST_EQUAL(m.At("W", kC), departure, ());
    TEST_EQUAL(m.ArrivalAt("W", kC), departure, ());
  };

  for (int32_t const longest : {kDaySec, -kDaySec})
  {
    int32_t const tooLong = longest > 0 ? longest + 1 : longest - 1;
    std::string const known = (longest < 0 ? "" : "+") + std::to_string(longest);

    RtStopUpdate stop;
    stop.m_stopId = "B";
    stop.m_arrivalExpectedUtc = arrivesB + longest;
    stop.m_expectedUtc = leavesB + 300;
    testDelays(*matcher(stop), known, "+300");
    stop.m_arrivalExpectedUtc = arrivesB + tooLong;
    testDelays(*matcher(stop), "+300", "+300");

    stop.m_arrivalExpectedUtc = arrivesB + 120;
    stop.m_expectedUtc = leavesB + longest;
    testDelays(*matcher(stop), "+120", known);
    stop.m_expectedUtc = leavesB + tooLong;
    testDelays(*matcher(stop), "+120", "+120");

    // Neither can be true: the last known delay goes on after the stop.
    stop.m_arrivalExpectedUtc = arrivesB + tooLong;
    auto const unknown = matcher(stop, 30);
    TEST_EQUAL(unknown->At("W", kA), "+30", ());
    TEST_EQUAL(unknown->At("W", kB), "unknown", ());
    TEST_EQUAL(unknown->At("W", kC), "+30", ());

    // The delay given next to a time that cannot be true.
    stop.m_arrivalDelaySec = 60;
    stop.m_delaySec = 90;
    testDelays(*matcher(stop), "+60", "+90");

    RtStopUpdate delays;
    delays.m_stopId = "B";
    delays.m_arrivalDelaySec = longest;
    delays.m_delaySec = 300;
    testDelays(*matcher(delays), known, "+300");
    delays.m_arrivalDelaySec = tooLong;
    testDelays(*matcher(delays), "+300", "+300");
    delays.m_arrivalDelaySec = 120;
    delays.m_delaySec = tooLong;
    testDelays(*matcher(delays), "+120", "+120");

    testDelays(*matcher(ArrivalOnly("B", arrivesB + longest)), known, known);
    testDelays(*matcher(ArrivalOnly("B", arrivesB + tooLong)), "unknown", "unknown");

    TEST_EQUAL(matcher(Delay("X", 0), longest)->At("W", kA), known, ());
    TEST_EQUAL(matcher(Delay("X", 0), tooLong)->At("W", kA), "unknown", ());
  }
}

UNIT_TEST(Matcher_TimeOfOne)
{
  // Some feeds write 1 for no time. The update gives no start_date: this must not move the trip to another day.
  auto const tt = WaitingNetwork();
  RtStopUpdate stop;
  stop.m_stopId = "B";
  stop.m_arrivalExpectedUtc = 1;
  stop.m_expectedUtc = Utc(kDay, kArrivesB + kWaitSec) + 300;
  {
    Matcher const m(tt, {Update("W", {stop})});
    TEST_EQUAL(m.ArrivalAt("W", kB), "+300", ());
    TEST_EQUAL(m.At("W", kB), "+300", ());
  }
  std::swap(stop.m_arrivalExpectedUtc, stop.m_expectedUtc);
  stop.m_arrivalExpectedUtc = Utc(kDay, kArrivesB) + 120;
  {
    Matcher const m(tt, {Update("W", {stop})});
    TEST_EQUAL(m.ArrivalAt("W", kB), "+120", ());
    TEST_EQUAL(m.At("W", kB), "+120", ());
    TEST_EQUAL(m.At("W", kD), "+120", ());
  }
  stop.m_arrivalExpectedUtc = 1;
  RtStopUpdate next;
  next.m_stopId = "C";
  next.m_expectedUtc = Utc(kDay, kArrivesC + kWaitSec) + 90;
  {
    Matcher const m(tt, {Update("W", {stop, next})});
    TEST_EQUAL(m.At("W", kB), "unknown", ());
    TEST_EQUAL(m.At("W", kC), "+90", ());
  }
}

UNIT_TEST(Matcher_AbsurdTimes)
{
  auto const tt = WaitingNetwork();
  int64_t constexpr kMin = std::numeric_limits<int64_t>::min();
  int64_t constexpr kMax = std::numeric_limits<int64_t>::max();
  for (int64_t const absurd : {kMin, kMax, int64_t{-1} << 40, int64_t{1} << 40})
  {
    auto stop = Call("B", Utc(kDay, kArrivesB + kWaitSec), 300);
    stop.m_arrivalExpectedUtc = absurd;
    Matcher const m(tt, {Update("W", {stop})});
    TEST_EQUAL(m.At("W", kB), "+300", (absurd));
    TEST_EQUAL(m.ArrivalAt("W", kB), "+300", (absurd));
  }

  // The difference of these two wraps around to 1.
  auto both = Call("B", kMax, 0);
  both.m_expectedUtc = kMin;
  auto update = Update("W", {both});
  update.m_startDate = kDay;
  TEST_EQUAL(Matcher(tt, {update}).At("W", kB), "unknown", ());

  RtStopUpdate stop;
  stop.m_stopId = "B";
  stop.m_expectedUtc = kMin;
  TEST(Matcher(tt, {Update("W", {stop})}).Matched("W", kDayBefore), ());
  stop.m_expectedUtc = kMax;
  TEST(Matcher(tt, {Update("W", {stop})}).Matched("W", kDayAfter), ());
}

UNIT_TEST(Matcher_AbsurdTimeDoesNotChooseTheDay)
{
  // Without start_date nor any time that can be true, the update is for the trip running now or the nearest to it.
  auto const tt = WaitingNetwork();
  auto const testDays = [&tt](RtTripUpdate const & update, uint32_t pos, std::string const & today, int64_t absurd)
  {
    Matcher const m(tt, {update});
    TEST_EQUAL(m.At("W", pos, kDayBefore), "unknown", (absurd));
    TEST_EQUAL(m.At("W", pos), today, (absurd));
    TEST_EQUAL(m.At("W", pos, kDayAfter), "unknown", (absurd));
  };

  int64_t const inMs = Utc(kDay, kArrivesB) * 1000;
  for (int64_t const absurd :
       {int64_t{1}, int64_t{-1}, inMs, std::numeric_limits<int64_t>::min(), std::numeric_limits<int64_t>::max()})
  {
    RtStopUpdate timeOnly;
    timeOnly.m_stopId = "B";
    timeOnly.m_expectedUtc = absurd;

    auto withDelay = timeOnly;
    withDelay.m_delaySec = 120;
    testDays(Update("W", {withDelay}), kB, "+120", absurd);
    testDays(Update("W", {ArrivalOnly("B", absurd, 120)}), kB, "+120", absurd);

    auto withArrivalDelay = timeOnly;
    withArrivalDelay.m_arrivalDelaySec = 120;
    testDays(Update("W", {withArrivalDelay}), kB, "+120", absurd);

    testDays(Update("W", {timeOnly, Delay("C", 120)}), kC, "+120", absurd);

    auto ofTrip = Update("W", {timeOnly});
    ofTrip.m_delaySec = 120;
    testDays(ofTrip, kA, "+120", absurd);

    auto cancelled = Update("W", {timeOnly});
    cancelled.m_cancelled = true;
    testDays(cancelled, kB, "cancelled", absurd);

    auto deleted = Update("W", {timeOnly});
    deleted.m_deleted = true;
    testDays(deleted, kB, "deleted", absurd);

    auto skipped = timeOnly;
    skipped.m_skipped = true;
    testDays(Update("W", {skipped}), kB, "cancelled", absurd);
  }
}

UNIT_TEST(Matcher_GtfsRtCancelledTrip)
{
  auto const tt = Network();
  auto update = Update("T1", {Delay("B", 120)});
  update.m_cancelled = true;
  Matcher const m(tt, {update});
  for (uint32_t pos : {kA, kB, kC, kD})
    TEST_EQUAL(m.At("T1", pos), "cancelled", (pos));
  TEST_EQUAL(m.At("T2", kB), "unknown", ());
}

UNIT_TEST(Matcher_GtfsRtDeletedTrip)
{
  auto const tt = Network();
  auto update = Update("T1", {Delay("B", 120)});
  update.m_deleted = true;
  Matcher const m(tt, {update});
  for (uint32_t pos : {kA, kB, kC, kD})
    TEST_EQUAL(m.At("T1", pos), "deleted", (pos));
  TEST_EQUAL(m.At("T2", kB), "unknown", ());
}

UNIT_TEST(Matcher_GtfsRtSkippedStop)
{
  auto const tt = Network();
  RtStopUpdate skipped;
  skipped.m_stopId = "B";
  skipped.m_skipped = true;
  Matcher const m(tt, {Update("T1", {Delay("A", 90), skipped})});
  TEST_EQUAL(m.At("T1", kA), "+90", ());
  TEST_EQUAL(m.At("T1", kB), "cancelled", ());
  TEST_EQUAL(m.At("T1", kC), "+90", ());
  TEST_EQUAL(m.At("T1", kD), "+90", ());
}

UNIT_TEST(Matcher_GtfsRtNoData)
{
  auto const tt = Network();
  RtStopUpdate noData;
  noData.m_stopId = "B";
  noData.m_noData = true;
  {
    Matcher const m(tt, {Update("T1", {Delay("A", 90), noData})});
    TEST_EQUAL(m.At("T1", kA), "+90", ());
    TEST_EQUAL(m.At("T1", kB), "unknown", ());
    TEST_EQUAL(m.At("T1", kC), "unknown", ());
    TEST_EQUAL(m.At("T1", kD), "unknown", ());
  }
  {
    Matcher const m(tt, {Update("T1", {Delay("A", 90), noData, Delay("D", 30)})});
    TEST_EQUAL(m.At("T1", kC), "unknown", ());
    TEST_EQUAL(m.At("T1", kD), "+30", ());
  }
}

UNIT_TEST(Matcher_StartDateSelectsTheDay)
{
  auto const tt = Network();
  auto update = Update("T1", {Delay("B", 120)});
  update.m_startDate = kDayBefore;
  Matcher const m(tt, {update});
  TEST_EQUAL(m.At("T1", kB), "unknown", ());
  TEST_EQUAL(m.At("T1", kB, kDayBefore), "+120", ());
  TEST(!m.Matched("T1"), ());
}

// Review focus: a trip of the day before still runs after midnight, and its update gives no start_date.
UNIT_TEST(Matcher_NoStartDateAfterMidnight)
{
  uint32_t constexpr kLeaves = 24 * 3600 + 30 * 60;
  uint32_t constexpr kArrives = 24 * 3600 + 50 * 60;
  auto b = EmptyNetwork();
  b.AddTrip("N", "Marengo", 0, 0, {{kA, kLeaves, kLeaves, false}, {kB, kArrives, kArrives, false}});
  auto const tt = b.Build();
  // 00:35 on kDayAfter: the trip of kDay is between its two stops.
  int64_t const now = Utc(kDay, 24 * 3600 + 35 * 60);
  {
    RtStopUpdate stop;
    stop.m_stopId = "B";
    stop.m_expectedUtc = Utc(kDay, kArrives) + 120;
    Matcher const m(tt, {Index({Update("N", {stop})})}, now);
    TEST_EQUAL(m.At("N", kB, kDay), "+120", ());
    TEST_EQUAL(m.At("N", kB, kDayAfter), "unknown", ());
    TEST_EQUAL(m.At("N", kB, kDayBefore), "unknown", ());
    TEST(m.Matched("N", kDay), ());
    TEST(!m.Matched("N", kDayAfter), ());
  }
  {
    Matcher const m(tt, {Index({Update("N", {Delay("B", 120)})})}, now);
    TEST_EQUAL(m.At("N", kB, kDay), "+120", ());
    TEST_EQUAL(m.At("N", kB, kDayAfter), "unknown", ());
  }
  {
    // 23:00 on kDayAfter: the trip of kDay is long over, the one of kDayAfter leaves in an hour and a half.
    Matcher const m(tt, {Index({Update("N", {Delay("B", 120)})})}, Utc(kDayAfter, 23 * 3600));
    TEST_EQUAL(m.At("N", kB, kDayAfter), "+120", ());
    TEST_EQUAL(m.At("N", kB, kDay), "unknown", ());
  }
}

UNIT_TEST(Matcher_LoopVisitsStopTwice)
{
  auto b = EmptyNetwork();
  AddTrip(b, "L", kT1Start, {kA, kB, kC, kB, kD});
  auto const tt = b.Build();
  Matcher const m(tt, {Update("L", {Delay("B", 60), Delay("B", 300)})});
  TEST_EQUAL(m.At("L", 0), "unknown", ());
  TEST_EQUAL(m.At("L", 1), "+60", ());
  TEST_EQUAL(m.At("L", 2), "+60", ());
  TEST_EQUAL(m.At("L", 3), "+300", ());
  TEST_EQUAL(m.At("L", 4), "+300", ());
}

RtStopUpdate SequenceDelay(uint32_t sequence, int32_t delaySec)
{
  RtStopUpdate stop;
  stop.m_stopSequence = sequence;
  stop.m_delaySec = delaySec;
  return stop;
}

UNIT_TEST(Matcher_StopSequenceOnly)
{
  auto const tt = Network();
  {
    Matcher const m(
        tt, {Update("T1", {SequenceDelay(1, 10), SequenceDelay(2, 20), SequenceDelay(3, 30), SequenceDelay(4, 40)})});
    TEST_EQUAL(m.At("T1", kA), "+10", ());
    TEST_EQUAL(m.At("T1", kB), "+20", ());
    TEST_EQUAL(m.At("T1", kC), "+30", ());
    TEST_EQUAL(m.At("T1", kD), "+40", ());
  }
  {
    Matcher const m(tt, {Update("T1", {SequenceDelay(0, 10), SequenceDelay(3, 40)})});
    TEST_EQUAL(m.At("T1", kA), "+10", ());
    TEST_EQUAL(m.At("T1", kC), "+10", ());
    TEST_EQUAL(m.At("T1", kD), "+40", ());
  }
  {
    Matcher const m(tt, {Update("T1", {SequenceDelay(10, 10), SequenceDelay(20, 20)})});
    for (uint32_t pos : {kA, kB, kC, kD})
      TEST_EQUAL(m.At("T1", pos), "unknown", (pos));
    TEST(m.Matched("T1"), ());
  }
  {
    // Sequences 1 and 2 could count from 0 or from 1.
    Matcher const m(tt, {Update("T1", {SequenceDelay(1, 10), SequenceDelay(2, 20)})});
    for (uint32_t pos : {kA, kB, kC, kD})
      TEST_EQUAL(m.At("T1", pos), "unknown", (pos));
  }
  {
    // The stop id of one update tells that they count from 1.
    auto first = SequenceDelay(1, 10);
    first.m_stopId = "A";
    Matcher const m(tt, {Update("T1", {first, SequenceDelay(2, 20)})});
    TEST_EQUAL(m.At("T1", kA), "+10", ());
    TEST_EQUAL(m.At("T1", kB), "+20", ());
  }
}

// The delays of trip |id| at each position of its pattern.
std::string Delays(Timetable const & tt, std::string_view id, RtTripUpdate const & update)
{
  Matcher const m(tt, {update});
  std::string delays;
  for (uint32_t pos = 0; pos < tt.Pattern(Locate(tt, id).m_pattern).size(); ++pos)
    delays += (pos == 0 ? "" : " ") + m.At(id, pos);
  return delays;
}

RtStopUpdate Numbered(uint32_t sequence, RtStopUpdate stop)
{
  stop.m_stopSequence = sequence;
  return stop;
}

UNIT_TEST(Matcher_StopsOutOfSequence)
{
  auto const tt = Network();
  // Numbers with gaps, which are not positions.
  auto const a = Numbered(5, Delay("A", 10)), b = Numbered(8, Delay("B", 20)), c = Numbered(20, Delay("C", 30)),
             d = Numbered(100, Delay("D", 40));
  for (auto const & stops : {std::vector{a, b, c, d}, std::vector{d, c, b, a}, std::vector{c, a, d, b}})
    TEST_EQUAL(Delays(tt, "T1", Update("T1", stops)), "+10 +20 +30 +40", ());

  // Numbers alone.
  TEST_EQUAL(Delays(tt, "T1", Update("T1", {SequenceDelay(4, 40), SequenceDelay(1, 10), SequenceDelay(2, 20)})),
             "+10 +20 +20 +40", ());

  // The order is not known without all the numbers: the one of the feed stays.
  TEST_EQUAL(Delays(tt, "T1", Update("T1", {c, a, Delay("D", 40), b})), "unknown unknown +30 +40", ());
}

UNIT_TEST(Matcher_LoopOutOfSequence)
{
  auto b = EmptyNetwork();
  AddTrip(b, "L", kT1Start, {kA, kB, kC, kB, kD});
  auto const tt = b.Build();
  auto const first = Numbered(2, Delay("B", 60)), middle = Numbered(3, Delay("C", 120)),
             second = Numbered(4, Delay("B", 300));
  for (auto const & stops : {std::vector{first, middle, second}, std::vector{second, first, middle},
                             std::vector{second, middle, first}, std::vector{middle, second, first}})
    TEST_EQUAL(Delays(tt, "L", Update("L", stops)), "unknown +60 +120 +300 +300", ());

  // Twice the same number: the order of the feed decides between the two.
  auto const again = Numbered(2, Delay("B", 300));
  TEST_EQUAL(Delays(tt, "L", Update("L", {middle, first, again})), "unknown +60 +60 +300 +300", ());
}

// Of a trip that ends where it starts, a feed that leaves out the stops already passed only has the last call.
UNIT_TEST(Matcher_LoopWithoutItsStart)
{
  auto b = EmptyNetwork();
  AddTrip(b, "L", kT1Start, {kA, kB, kC, kD, kA});
  auto const tt = b.Build();
  RtStopUpdate last;
  last.m_stopId = "A";
  last.m_expectedUtc = Utc(kDay, kT1Start + 4 * kLegSec);
  // Counted from 0, then from 1.
  for (uint32_t const sequence : {4, 5})
  {
    TEST_EQUAL(Delays(tt, "L", Update("L", {Numbered(sequence, last)})), "unknown unknown unknown unknown +0",
               (sequence));
  }
}

UNIT_TEST(Matcher_CallsOutOfSequence)
{
  auto const tt = Network();
  // Found by the calls, most of which must be those of the trip in the right order.
  auto const a = Numbered(1, Call("A", T1At(kA), 10)), b = Numbered(2, Call("B", T1At(kB), 20)),
             c = Numbered(3, Call("C", T1At(kC), 30)), d = Numbered(4, Call("D", T1At(kD), 40));
  for (auto const & stops : {std::vector{a, b, c, d}, std::vector{d, c, b, a}})
    TEST_EQUAL(Delays(tt, "T1", Update("other", stops)), "+10 +20 +30 +40", ());
}

UNIT_TEST(Matcher_FrequencyTripsNeedStartTime)
{
  auto b = EmptyNetwork();
  AddTrip(b, "F", kT1Start, {kA, kB, kC, kD});
  AddTrip(b, "F", kT2Start, {kA, kB, kC, kD});
  auto const tt = b.Build();
  TEST(TimetableIds(tt).IsSharedTripId("F"), ());
  TEST(!TimetableIds(Network()).IsSharedTripId("T1"), ());

  auto update = Update("F", {Delay("B", 120)});
  {
    Matcher const m(tt, {update});
    TEST_EQUAL(m.At("F", kB, kDay, 0), "unknown", ());
    TEST_EQUAL(m.At("F", kB, kDay, 1), "unknown", ());
  }
  update.m_startSec = kT2Start;
  {
    Matcher const m(tt, {update});
    TEST_EQUAL(m.At("F", kB, kDay, 0), "unknown", ());
    TEST_EQUAL(m.At("F", kB, kDay, 1), "+120", ());
  }
}

UNIT_TEST(Matcher_NewestFeedWins)
{
  auto const tt = Network();
  auto const older = Index({Update("T1", {Delay("B", 60)})}, kNow - 90);
  auto const newer = Index({Update("T1", {Delay("B", 240)})}, kNow - 10);
  TEST_EQUAL(Matcher(tt, {older, newer}).At("T1", kB), "+240", ());
  TEST_EQUAL(Matcher(tt, {newer, older}).At("T1", kB), "+240", ());
  TEST_EQUAL(Matcher(tt, {older}).At("T1", kB), "+60", ());
  TEST_EQUAL(Matcher(tt, std::vector<std::shared_ptr<RealtimeIndex const>>{}).At("T1", kB), "unknown", ());
}

UNIT_TEST(Matcher_IndexTimestamp)
{
  TEST_EQUAL(RealtimeIndex(RtFeed{}, 1234).TimestampUtc(), 1234, ());
  TEST_EQUAL(RealtimeIndex(RtFeed{99, {}, {}}, 1234).TimestampUtc(), 99, ());
  // The clocks of the operator and of the phone may differ, and any number may come from the feed.
  TEST_EQUAL(RealtimeIndex(RtFeed{1235, {}, {}}, 1234).TimestampUtc(), 1234, ());
  TEST_EQUAL(RealtimeIndex(RtFeed{std::numeric_limits<int64_t>::max(), {}, {}}, 1234).TimestampUtc(), 1234, ());
}

UNIT_TEST(Matcher_FeedFromTheFutureDoesNotWin)
{
  auto const tt = Network();
  auto const index = [](int64_t delaySec, int64_t timestampUtc, int64_t fetchedAtUtc)
  {
    return std::make_shared<RealtimeIndex const>(RtFeed{timestampUtc, {Update("T1", {Delay("B", delaySec)})}, {}},
                                                 fetchedAtUtc);
  };
  auto const older = index(60, kNow + 3600, kNow - 90);
  auto const newer = index(240, kNow - 10, kNow - 5);
  TEST_EQUAL(Matcher(tt, {older, newer}).At("T1", kB), "+240", ());
}

UNIT_TEST(Matcher_SiriByJourneyId)
{
  auto const tt = Network();
  {
    Matcher const m(tt, {Update("T1", {Call("B", T1At(kB), 60)})});
    TEST_EQUAL(m.At("T1", kB), "+60", ());
    TEST_EQUAL(m.At("T2", kB), "unknown", ());
  }
  {
    Matcher const m(tt,
                    {Update("bordeaux:ServiceJourney:T1:LOC", {Call("bordeaux:StopPoint:BP:B:LOC", T1At(kB), 60),
                                                               Call("bordeaux:StopPoint:BP:D:LOC", T1At(kD), -30)})});
    TEST_EQUAL(m.At("T1", kA), "unknown", ());
    TEST_EQUAL(m.At("T1", kB), "+60", ());
    TEST_EQUAL(m.At("T1", kC), "+60", ());
    TEST_EQUAL(m.At("T1", kD), "-30", ());
    TEST_EQUAL(m.At("T2", kB), "unknown", ());
  }
  {
    // A technical id that names two journeys names none.
    Matcher const m(tt, {Update("x:ServiceJourney:T1:LOC", {Call("B", T1At(kB) + 3600, 60)}),
                         Update("y:ServiceJourney:T1:LOC", {Call("B", T1At(kB) + 7200, 90)})});
    TEST_EQUAL(m.At("T1", kB), "unknown", ());
  }
}

UNIT_TEST(Matcher_SiriByStopAndAimedTime)
{
  auto const tt = Network();
  Matcher const m(tt, {Update("SNCF:2026-12-20:1234", {Call("x:StopPoint:B:LOC", T1At(kB) + 20, 300)})});
  // Asked at C first: the journey is found through B, where the feed has its only call.
  TEST_EQUAL(m.At("T1", kC), "+300", ());
  TEST_EQUAL(m.At("T1", kA), "unknown", ());
  TEST_EQUAL(m.At("T1", kB), "+300", ());
  TEST_EQUAL(m.At("T1", kD), "+300", ());
  for (uint32_t pos : {kA, kB, kC, kD})
    TEST_EQUAL(m.At("T2", pos), "unknown", (pos));
  TEST_EQUAL(m.At("T1", kB, kDayBefore), "unknown", ());
}

UNIT_TEST(Matcher_SiriMatchedFromALaterStop)
{
  auto const tt = Network();
  Matcher const m(tt, {Update("other", {Call("C", T1At(kC), 120), Call("D", T1At(kD), 60)})});
  TEST_EQUAL(m.At("T1", kD), "+60", ());
  TEST_EQUAL(m.At("T1", kC), "+120", ());
  TEST_EQUAL(m.At("T1", kB), "unknown", ());
  auto const * matched = m.Matched("T1");
  TEST(matched, ());
  TEST_EQUAL(matched->m_tripId, "other", ());
}

UNIT_TEST(Matcher_SiriAmbiguousStopThenUniqueStop)
{
  auto const tt = Network();
  Matcher const m(tt, {Update("u1", {Call("B", T1At(kB), 60), Call("C", T1At(kC) + 1800, 60)}),
                       Update("u2", {Call("B", T1At(kB) + 30, 240), Call("C", T1At(kC), 240)})});
  TEST_EQUAL(m.At("T1", kB), "+240", ());
  TEST_EQUAL(m.Matched("T1")->m_tripId, "u2", ());
}

// Seen on the SNCF feed: the trip is not in the feed, and a train of another line leaves the station in its minute.
UNIT_TEST(Matcher_SiriLoneCallOfAnotherJourney)
{
  auto const tt = Network();
  Matcher const m(tt, {Update("other", {Call("B", T1At(kB), 4200), Call("X", T1At(kB) + 600, 4200),
                                        Call("Y", T1At(kB) + 1200, 4200)})});
  for (uint32_t pos : {kA, kB, kC, kD})
    TEST_EQUAL(m.At("T1", pos), "unknown", (pos));
  TEST(!m.Matched("T1"), ());

  // The same stops at other times: the 08:05 of another day type, say.
  Matcher const shifted(tt, {Update("other", {Call("A", T1At(kA) - 120, 0), Call("B", T1At(kB), 0),
                                              Call("C", T1At(kC) + 180, 0), Call("D", T1At(kD) + 300, 0)})});
  TEST(!shifted.Matched("T1"), ());

  // One stop of the journey was retimed: it is still the trip.
  Matcher const retimed(tt, {Update("other", {Call("A", T1At(kA), 0), Call("B", T1At(kB), 60),
                                              Call("C", T1At(kC) + 180, 0), Call("D", T1At(kD), 0)})});
  TEST(retimed.Matched("T1"), ());
  TEST_EQUAL(retimed.At("T1", kB), "+60", ());

  // Seen on the SNCF feed too: the journey goes on after the last stop of the installed trip.
  std::vector<RtStopUpdate> calls;
  for (uint32_t pos : {kA, kB, kC, kD})
    calls.push_back(Call(std::string(1, 'A' + pos), T1At(pos), 30));
  for (uint32_t pos = 4; pos < 10; ++pos)
    calls.push_back(Call("X" + std::to_string(pos), T1At(pos), 30));
  Matcher const longer(tt, {Update("other", calls)});
  TEST_EQUAL(longer.At("T1", kB), "+30", ());
}

UNIT_TEST(Matcher_MatchIsSearchedOncePerTrip)
{
  auto const tt = Network();
  Matcher const m(tt, {Update("other", {Call("B", T1At(kB), 300)})});
  TEST_EQUAL(m.m_realtime.MatchSearchesForTesting(), 0, ());
  TEST_EQUAL(m.At("T1", kA), "unknown", ());
  TEST_EQUAL(m.m_realtime.MatchSearchesForTesting(), 1, ());
  for (uint32_t pos : {kB, kC, kD})
    TEST_EQUAL(m.At("T1", pos), "+300", (pos));
  TEST(m.Matched("T1"), ());
  TEST_EQUAL(m.m_realtime.MatchSearchesForTesting(), 1, ());

  // A trip without real time is not looked for again either.
  TEST_EQUAL(m.At("T2", kA), "unknown", ());
  TEST_EQUAL(m.At("T2", kB), "unknown", ());
  TEST(!m.Matched("T2"), ());
  TEST_EQUAL(m.m_realtime.MatchSearchesForTesting(), 2, ());
}

UNIT_TEST(Matcher_SiriTieBrokenByLineThenDestination)
{
  auto b = EmptyNetwork();
  RouteIdx const line22 = b.AddRoute({"R22", "22", "Line 22"});
  AddTrip(b, "T14", kT1Start, {kA, kB});
  AddTrip(b, "T22", kT1Start, {kA, kB}, line22, "Borderouge");
  auto const tt = b.Build();

  auto first = Update("u1", {Call("A", T1At(kA), 60), Call("B", T1At(kB), 60)});
  auto second = Update("u2", {Call("A", T1At(kA), 120), Call("B", T1At(kB), 120)});
  {
    Matcher const m(tt, {first, second});
    TEST_EQUAL(m.At("T14", kA), "unknown", ());
    TEST_EQUAL(m.At("T22", kA), "unknown", ());
  }
  {
    auto u1 = first, u2 = second;
    u1.m_lineName = "14";
    u2.m_routeId = "x:Line:R22:LOC";
    Matcher const m(tt, {u2, u1});
    TEST_EQUAL(m.At("T14", kA), "+60", ());
    TEST_EQUAL(m.At("T22", kA), "+120", ());
  }
  {
    auto u1 = first, u2 = second;
    u1.m_destination = "MARENGO";
    u2.m_destination = "borderouge";
    Matcher const m(tt, {u2, u1});
    TEST_EQUAL(m.At("T14", kA), "+60", ());
    TEST_EQUAL(m.At("T22", kA), "+120", ());
  }
  {
    // Two journeys of the line: the destination decides among them.
    auto u1 = first, u2 = second;
    u1.m_lineName = u2.m_lineName = "14";
    u2.m_destination = "Marengo";
    Matcher const m(tt, {u1, u2});
    TEST_EQUAL(m.At("T14", kA), "+120", ());
    TEST_EQUAL(m.At("T22", kA), "unknown", ());
  }
}

// Two lines of the timetable have the same name.
UNIT_TEST(Matcher_SiriLineIdBeforeItsName)
{
  auto b = EmptyNetwork();
  RouteIdx const other = b.AddRoute({"R14b", "14", "Another line 14"});
  // Of a careless archive: the journeys that name no line are not of this one.
  b.AddRoute({"", "9", "Line without id"});
  AddTrip(b, "T14", kT1Start, {kA, kB});
  AddTrip(b, "T14b", kT1Start, {kA, kB}, other);
  auto const tt = b.Build();

  auto u1 = Update("u1", {Call("A", T1At(kA), 60), Call("B", T1At(kB), 60)});
  auto u2 = Update("u2", {Call("A", T1At(kA), 120), Call("B", T1At(kB), 120)});
  u1.m_lineName = u2.m_lineName = "14";
  u1.m_destination = u2.m_destination = "Marengo";
  {
    Matcher const m(tt, {u1, u2});
    TEST_EQUAL(m.At("T14", kA), "unknown", ());
  }
  u1.m_routeId = "R14";
  u2.m_routeId = "R14b";
  {
    Matcher const m(tt, {u1, u2});
    TEST_EQUAL(m.At("T14", kA), "+60", ());
    TEST_EQUAL(m.At("T14b", kA), "+120", ());
  }
  // The journey of the other line is the only one in the feed.
  {
    Matcher const m(tt, {u2});
    TEST_EQUAL(m.At("T14", kA), "unknown", ());
    TEST_EQUAL(m.At("T14b", kA), "+120", ());
  }
  // The destination does not bring it back either: it only tells apart what is left.
  {
    auto u3 = Update("u3", {Call("A", T1At(kA), 180), Call("B", T1At(kB), 180)});
    u3.m_destination = "Marengo";
    Matcher const m(tt, {u2, u3});
    TEST_EQUAL(m.At("T14", kA), "+180", ());
    TEST_EQUAL(m.At("T14b", kA), "+120", ());
  }
  // An id that no line of the timetable has leaves the name to decide.
  u1.m_routeId = "x:Line:9:LOC";
  u2.m_lineName = "22";
  {
    Matcher const m(tt, {u1, u2});
    TEST_EQUAL(m.At("T14", kA), "+60", ());
    TEST_EQUAL(m.At("T14b", kA), "unknown", ());
  }
}

UNIT_TEST(Matcher_SiriCancelledCall)
{
  auto const tt = Network();
  auto cancelled = Call("B", T1At(kB), 0);
  cancelled.m_expectedUtc = 0;
  cancelled.m_skipped = true;
  Matcher const m(tt, {Update("other", {Call("A", T1At(kA), 60), cancelled, Call("C", T1At(kC), 30)})});
  TEST_EQUAL(m.At("T1", kA), "+60", ());
  TEST_EQUAL(m.At("T1", kB), "cancelled", ());
  TEST_EQUAL(m.At("T1", kC), "+30", ());
}

UNIT_TEST(Matcher_SiriNoExpectedTime)
{
  auto const tt = Network();
  auto aimedOnly = Call("B", T1At(kB), 0);
  aimedOnly.m_expectedUtc = 0;
  Matcher const m(tt, {Update("other", {aimedOnly})});
  TEST(m.Matched("T1"), ());
  for (uint32_t pos : {kA, kB, kC, kD})
    TEST_EQUAL(m.At("T1", pos), "unknown", (pos));
}

UNIT_TEST(Matcher_MatchedTrip)
{
  auto const tt = Network();
  Matcher const m(tt, {Update("T1", {Delay("B", 120)})});
  auto const * matched = m.Matched("T1");
  TEST(matched, ());
  TEST_EQUAL(matched->m_tripId, "T1", ());
  TEST(!m.Matched("T2"), ());
  TEST(!m.Matched("T1", kDayAfter), ());
}

TimetableBuilder NetworkOfStops(std::vector<std::string> const & ids)
{
  TimetableBuilder b;
  b.SetAgency("Test", kTimezone);
  for (auto const & id : ids)
    b.AddStop({id, id, {}, kInvalidIdx});
  b.AddRoute({"R14", "14", "Line 14"});
  auto const service = b.AddService("S");
  for (Date const day : {kDayBefore, kDay, kDayAfter})
    b.AddServiceDate(service, day);
  return b;
}

// As in the timetable of Atoumod, where the ids end in the name of the network.
std::vector<std::string> const kIdsOfOneNetwork = {"FR:76540:ZE:A:NET1", "FR:76540:ZE:B:NET1", "FR:76540:ZE:C:NET1",
                                                   "FR:76540:ZE:D:NET1"};

UNIT_TEST(Matcher_StopsWithTheSameEnding)
{
  auto b = NetworkOfStops(kIdsOfOneNetwork);
  AddTrip(b, "T1", kT1Start, {kA, kB, kC, kD});
  auto const tt = b.Build();
  {
    Matcher const m(tt, {Update("T1", {Delay(kIdsOfOneNetwork[kB], 120), Delay(kIdsOfOneNetwork[kD], 60)})});
    TEST_EQUAL(m.At("T1", kA), "unknown", ());
    TEST_EQUAL(m.At("T1", kB), "+120", ());
    TEST_EQUAL(m.At("T1", kC), "+120", ());
    TEST_EQUAL(m.At("T1", kD), "+60", ());
  }
  // The ending that all of them share names none.
  for (std::string const ref : {"NET1", "FR:76540:ZE:X:NET1"})
  {
    Matcher const m(tt, {Update("T1", {Delay(ref, 120)})});
    for (uint32_t pos : {kA, kB, kC, kD})
      TEST_EQUAL(m.At("T1", pos), "unknown", (ref, pos));
  }
}

UNIT_TEST(Matcher_CallsAtStopsWithTheSameEnding)
{
  auto b = NetworkOfStops(kIdsOfOneNetwork);
  AddTrip(b, "T1", kT1Start, {kA, kB});
  AddTrip(b, "T2", kT1Start, {kC, kD});
  auto const tt = b.Build();
  auto const journey = [&](std::string const & id, uint32_t from, uint32_t to, int32_t delaySec)
  {
    return Update(id, {Call(kIdsOfOneNetwork[from], T1At(0), delaySec), Call(kIdsOfOneNetwork[to], T1At(1), delaySec)});
  };
  Matcher const m(tt, {journey("u1", kA, kB, 60), journey("u2", kC, kD, 120)});
  TEST_EQUAL(m.At("T1", 0), "+60", ());
  TEST_EQUAL(m.At("T2", 0), "+120", ());

  // W is only known by its arrival at A. Another stop has a call in the minute it leaves, and B has two in its own.
  auto b2 = NetworkOfStops(kIdsOfOneNetwork);
  b2.AddTrip("W", "Marengo", 0, 0,
             {{kA, kT1Start, kT1Start + 120, false}, {kB, kT1Start + 600, kT1Start + 600, false}});
  auto const waiting = b2.Build();
  Matcher const arrival(
      waiting, {Update("u1", {Call(kIdsOfOneNetwork[kA], T1At(0), 60), Call(kIdsOfOneNetwork[kB], T1At(0) + 600, 60)}),
                Update("u2", {Call(kIdsOfOneNetwork[kC], T1At(0) + 120, 90)}),
                Update("u3", {Call(kIdsOfOneNetwork[kB], T1At(0) + 600, 30)})});
  TEST_EQUAL(arrival.At("W", 1), "+60", ());
}

UNIT_TEST(Matcher_LinesWithTheSameEnding)
{
  auto b = EmptyNetwork();
  auto const line1 = b.AddRoute({"NET1:Line:1A:LOC", "", "One"});
  auto const line2 = b.AddRoute({"NET2:Line:1A:LOC", "", "Two"});
  AddTrip(b, "T1", kT1Start, {kA, kB}, line1);
  AddTrip(b, "T2", kT1Start, {kA, kB}, line2);
  auto const tt = b.Build();
  auto u1 = Update("u1", {Call("A", T1At(kA), 60), Call("B", T1At(kB), 60)});
  auto u2 = Update("u2", {Call("A", T1At(kA), 120), Call("B", T1At(kB), 120)});
  u1.m_routeId = "NET1:Line:1A:LOC";
  u2.m_routeId = "NET2:Line:1A:LOC";
  {
    Matcher const m(tt, {u1, u2});
    TEST_EQUAL(m.At("T1", kA), "+60", ());
    TEST_EQUAL(m.At("T2", kA), "+120", ());
  }
  {
    u2.m_routeId = "1A";
    Matcher const m(tt, {u1, u2});
    TEST_EQUAL(m.At("T1", kA), "+60", ());
    TEST_EQUAL(m.At("T2", kA), "unknown", ());
  }
}

// The copies may come in any order among the ids.
UNIT_TEST(Matcher_SameEndingAsAnIdGivenTwice)
{
  std::string const twice = "NET1:5", once = "NET2:5";
  for (auto const & ids :
       {std::vector{twice, twice, once}, std::vector{twice, once, twice}, std::vector{once, twice, twice}})
  {
    auto b = NetworkOfStops(ids);
    AddTrip(b, "T1", kT1Start, {0, 1, 2});
    auto const tt = b.Build();
    for (StopIdx stop : {0, 1, 2})
    {
      TEST(!TimetableIds(tt).NamesStop("5", stop), (ids, stop));
      TEST_EQUAL(TimetableIds(tt).NamesStop(twice, stop), ids[stop] == twice, (ids, stop));
    }

    auto lines = EmptyNetwork();
    std::vector<RouteIdx> routes;
    for (auto const & id : ids)
      routes.push_back(lines.AddRoute({id, "", ""}));
    AddTrip(lines, "T1", kT1Start, {kA, kB});
    auto const ttOfLines = lines.Build();
    for (size_t i = 0; i < ids.size(); ++i)
    {
      TEST(!TimetableIds(ttOfLines).NamesRoute("5", routes[i]), (ids, i));
      TEST_EQUAL(TimetableIds(ttOfLines).NamesRoute(twice, routes[i]), ids[i] == twice, (ids, i));
    }
  }
}

// As in the timetable of Atoumod, where each network numbers its own trips.
std::string const kTrip997 = "ATOUMOD005:ServiceJourney:997:LOC", kOther997 = "ATOUMOD042:ServiceJourney:997:LOC";

Timetable TripsWithTheSameEnding()
{
  auto b = EmptyNetwork();
  AddTrip(b, kTrip997, kT1Start, {kA, kB, kC, kD});
  AddTrip(b, kOther997, kT2Start, {kA, kB, kC, kD});
  AddTrip(b, "ATOUMOD042:ServiceJourney:998:LOC", kT2Start + 600, {kA, kB, kC, kD});
  return b.Build();
}

UNIT_TEST(Matcher_TripsWithTheSameEnding)
{
  auto const tt = TripsWithTheSameEnding();
  auto const update = [](std::string const & id, auto && change)
  {
    auto u = Update(id, {});
    change(u);
    return u;
  };
  auto const cancel = [](RtTripUpdate & u) { u.m_cancelled = true; };
  auto const remove = [](RtTripUpdate & u) { u.m_deleted = true; };
  auto const delay = [](RtTripUpdate & u) { u.m_delaySec = 300; };
  auto const delayAtB = [](RtTripUpdate & u) { u.m_stops = {Delay("B", 120)}; };

  for (auto const & [named, other] : {std::pair(kTrip997, kOther997), std::pair(kOther997, kTrip997)})
  {
    Matcher const cancelled(tt, {update(named, cancel)}), deleted(tt, {update(named, remove)}),
        late(tt, {update(named, delay)}), lateAtB(tt, {update(named, delayAtB)});
    TEST_EQUAL(cancelled.At(named, kB), "cancelled", ());
    TEST_EQUAL(deleted.At(named, kB), "deleted", ());
    TEST_EQUAL(late.At(named, kB), "+300", ());
    TEST_EQUAL(lateAtB.At(named, kB), "+120", ());
    for (Matcher const * m : {&cancelled, &deleted, &late, &lateAtB})
      TEST_EQUAL(m->At(other, kB), "unknown", (named));
  }

  // The ending of both names neither, alone or behind a prefix that the timetable does not have.
  for (std::string const ref : {"997", "ATOUMOD001:ServiceJourney:997:LOC"})
  {
    Matcher const m(tt, {update(ref, cancel)});
    TEST_EQUAL(m.At(kTrip997, kB), "unknown", (ref));
    TEST_EQUAL(m.At(kOther997, kB), "unknown", (ref));
  }
  Matcher const m(tt, {update("998", cancel)});
  TEST_EQUAL(m.At("ATOUMOD042:ServiceJourney:998:LOC", kB), "cancelled", ());
}

// Both run at the same minutes. The feed says nothing of the second one.
UNIT_TEST(Matcher_SiriIdOfANamesake)
{
  auto b = EmptyNetwork();
  for (std::string const & id : {kTrip997, kOther997, std::string("other")})
    AddTrip(b, id, kT1Start, {kA, kB, kC, kD});
  auto const tt = b.Build();
  auto journey = Update(kTrip997, {Call("A", T1At(kA), 60), Call("B", T1At(kB), 60), Call("D", T1At(kD), 60)});
  {
    Matcher const m(tt, {journey});
    TEST_EQUAL(m.At(kTrip997, kB), "+60", ());
    TEST_EQUAL(m.At(kOther997, kB), "unknown", ());
    TEST_EQUAL(m.At("other", kB), "unknown", ());
  }
  journey.m_cancelled = true;
  {
    Matcher const m(tt, {journey});
    TEST_EQUAL(m.At(kTrip997, kB), "cancelled", ());
    TEST_EQUAL(m.At(kOther997, kB), "unknown", ());
    TEST_EQUAL(m.At("other", kB), "unknown", ());
  }
  // The ending alone does not say which of the two.
  journey.m_tripId = "NET3:ServiceJourney:997:LOC";
  {
    Matcher const m(tt, {journey});
    TEST_EQUAL(m.At(kTrip997, kB), "unknown", ());
    TEST_EQUAL(m.At("other", kB), "unknown", ("the journey is one of them"));
  }
  // It does when a single trip has it.
  journey.m_tripId = "NET3:ServiceJourney:other:LOC";
  {
    Matcher const m(tt, {journey});
    TEST_EQUAL(m.At("other", kB), "cancelled", ());
    TEST_EQUAL(m.At(kTrip997, kB), "unknown", ());
    TEST_EQUAL(m.At(kOther997, kB), "unknown", ());
  }
  // An id that names no trip says nothing against its calls.
  journey.m_tripId = "u1";
  {
    Matcher const m(tt, {journey});
    TEST_EQUAL(m.At(kOther997, kB), "cancelled", ());
    TEST_EQUAL(m.At("other", kB), "cancelled", ());
  }
}

UNIT_TEST(Matcher_SiriIdOfAnotherTripDoesNotHideTheJourney)
{
  auto b = EmptyNetwork();
  // Of a careless archive: a journey without id is not this trip.
  for (std::string const & id : {"T14", "T15", ""})
    AddTrip(b, id, kT1Start, {kA, kB});
  auto const tt = b.Build();

  auto named = Update("T15", {Call("A", T1At(kA), 60), Call("B", T1At(kB), 60)});
  auto unnamed = Update("", {Call("A", T1At(kA), 120), Call("B", T1At(kB), 120)});
  named.m_lineName = unnamed.m_lineName = "14";
  for (auto const & trips : {std::vector{named, unnamed}, std::vector{unnamed, named}})
  {
    Matcher const m(tt, trips);
    TEST_EQUAL(m.At("T14", kA), "+120", ());
    TEST_EQUAL(m.At("T15", kA), "+60", ());
  }
  // Left alone, it is still not taken without a line nor a destination.
  unnamed.m_lineName.clear();
  TEST_EQUAL(Matcher(tt, {named, unnamed}).At("T14", kA), "unknown", ());
}

// The id is that of both, and SIRI does not give the start that tells them apart: the calls do.
UNIT_TEST(Matcher_SiriIdGivenTwice)
{
  auto b = EmptyNetwork();
  AddTrip(b, "T", kT1Start, {kA, kB});
  AddTrip(b, "T", kT2Start, {kA, kB});
  auto const tt = b.Build();
  Matcher const m(tt, {Update("T", {Call("A", T1At(kA), 60), Call("B", T1At(kB), 60)})});
  TEST_EQUAL(m.At("T", kA, kDay, 0 /* nth */), "+60", ());
  TEST_EQUAL(m.At("T", kA, kDay, 1 /* nth */), "unknown", ());
}

UNIT_TEST(Matcher_FrequencyTripsWithTheSameEnding)
{
  // The ids in every order. An id that several trips have is still one id.
  std::string const twice = "NET1:5", once = "NET2:5";
  for (auto const & ids :
       {std::vector{twice, twice, once}, std::vector{twice, once, twice}, std::vector{once, twice, twice}})
  {
    auto b = EmptyNetwork();
    for (uint32_t i = 0; i < ids.size(); ++i)
      AddTrip(b, ids[i], kT1Start + i * 600, {kA, kB});
    auto const tt = b.Build();
    TEST(TimetableIds(tt).IsSharedTripId(twice), (ids));
    TEST(!TimetableIds(tt).IsSharedTripId(once), (ids));
    TEST_EQUAL(Matcher(tt, {Update(twice, {Delay("A", 60)})}).At(once, kA), "unknown", (ids));
  }

  auto b = EmptyNetwork();
  AddTrip(b, twice, kT1Start, {kA, kB});
  AddTrip(b, twice, kT2Start, {kA, kB});
  auto const tt = b.Build();
  auto update = Update("5", {Delay("A", 60)});
  update.m_startSec = kT2Start;
  Matcher const m(tt, {update});
  TEST_EQUAL(m.At(twice, kA, kDay, 0), "unknown", ());
  TEST_EQUAL(m.At(twice, kA, kDay, 1), "+60", ());
}

UNIT_TEST(Matcher_IdsWithAnotherPrefix)
{
  std::string const bare = "87175000", prefixed = "FR:ScheduledStopPoint::87175000";
  for (auto const & [inTimetable, inFeed] : {std::pair(bare, prefixed), std::pair(prefixed, bare)})
  {
    auto b = NetworkOfStops({"FR:ScheduledStopPoint::87313437", inTimetable, "FR:ScheduledStopPoint::87171926"});
    AddTrip(b, "T1", kT1Start, {kA, kB, kC});
    auto const tt = b.Build();
    Matcher const m(tt, {Update("T1", {Delay(inFeed, 120)})});
    TEST_EQUAL(m.At("T1", kA), "unknown", (inFeed));
    TEST_EQUAL(m.At("T1", kB), "+120", (inFeed));
  }

  // An archive that gives a stop twice still has one stop of that name.
  auto b = NetworkOfStops({prefixed, "B", prefixed});
  AddTrip(b, "T1", kT1Start, {kA, kB});
  auto const tt = b.Build();
  TEST_EQUAL(Matcher(tt, {Update("T1", {Delay(bare, 120)})}).At("T1", kA), "+120", ());
}

UNIT_TEST(Matcher_StopNumberedAsItsStation)
{
  auto b = NetworkOfStops({"FR:StopPlace:5"});
  auto const quay = b.AddStop({"FR:Quay:5", "", {}, 0});
  auto const other = b.AddStop({"FR:Quay:6", "", {}, 0});
  AddTrip(b, "T1", kT1Start, {quay, other});
  auto const tt = b.Build();
  for (std::string const ref : {"5", "FR:Quay:5", "x:StopPoint:5:LOC"})
  {
    Matcher const m(tt, {Update("T1", {Delay(ref, 120)})});
    TEST_EQUAL(m.At("T1", 0), "+120", (ref));
  }
}

RtSelector StopSelector(std::string stopId)
{
  RtSelector selector;
  selector.m_stopId = std::move(stopId);
  return selector;
}

RtSelector RouteSelector(std::string routeId)
{
  RtSelector selector;
  selector.m_routeId = std::move(routeId);
  return selector;
}

RtSelector RouteTypeSelector(int32_t routeType)
{
  RtSelector selector;
  selector.m_routeType = routeType;
  return selector;
}

RtSelector TripSelector(std::string ref)
{
  RtSelector selector;
  selector.m_tripRefs.push_back(std::move(ref));
  return selector;
}

RtAlert Alert(std::string title, std::vector<RtSelector> selectors)
{
  RtAlert alert;
  alert.m_title.push_back({"", std::move(title)});
  alert.m_selectors = std::move(selectors);
  return alert;
}

std::shared_ptr<RealtimeIndex const> AlertIndex(std::vector<RtAlert> alerts, std::vector<RtTripUpdate> trips = {})
{
  return std::make_shared<RealtimeIndex const>(RtFeed{kNow, std::move(trips), std::move(alerts)}, kNow);
}

// "title/Scope" for each of |alerts|.
std::vector<std::string> Describe(std::vector<BoardAlert> const & alerts)
{
  std::vector<std::string> out;
  for (BoardAlert const & alert : alerts)
  {
    TEST(alert.m_networkId.empty(), ());
    out.push_back(alert.m_title + "/" + DebugPrint(alert.m_scope));
  }
  return out;
}

std::vector<std::string> AlertsAt(Matcher const & m, std::vector<StopIdx> const & stops, Modes modes = kAllModes,
                                  std::vector<BoardTrip> const & shown = {}, std::string_view lang = {})
{
  return Describe(m.m_realtime.Alerts(stops, modes, shown, lang));
}

using Strings = std::vector<std::string>;

BoardTrip Shown(Timetable const & tt, std::string_view tripId)
{
  auto const trip = Locate(tt, tripId);
  return {kDay, trip.m_pattern, trip.m_tripInPattern};
}

UNIT_TEST(Alerts_ByStop)
{
  auto const tt = Network();
  Matcher const m(tt, {AlertIndex({Alert("works", {StopSelector("B")})})});
  TEST_EQUAL(AlertsAt(m, {kB}), Strings{"works/Stop"}, ());
  TEST_EQUAL(AlertsAt(m, {kA, kB}), Strings{"works/Stop"}, ());
  TEST_EQUAL(AlertsAt(m, {kA}), Strings{}, ());
}

UNIT_TEST(Alerts_ByParentStation)
{
  TimetableBuilder b;
  b.SetAgency("Test", kTimezone);
  auto const station = b.AddStop({"FR:StopArea:P", "P", {}, kInvalidIdx});
  auto const quay = b.AddStop({"Q", "Q", {}, station});
  auto const next = b.AddStop({"R", "R", {}, kInvalidIdx});
  b.AddRoute({"R14", "14", "Line 14"});
  auto const service = b.AddService("S");
  b.AddServiceDate(service, kDay);
  b.AddTrip("T1", "R", 0, service, {{quay, kT1Start, kT1Start, false}, {next, kT1Start + 60, kT1Start + 60, false}});
  auto const tt = b.Build();

  Matcher const m(tt, {AlertIndex({Alert("lift", {StopSelector("FR:StopArea:P")}), Alert("quay", {StopSelector("Q")}),
                                   Alert("next", {StopSelector("R")})})});
  TEST_EQUAL(AlertsAt(m, {quay}), (Strings{"lift/Stop", "quay/Stop"}), ());
  TEST_EQUAL(AlertsAt(m, {next}), Strings{"next/Stop"}, ());
}

UNIT_TEST(Alerts_ByLineAtTheStop)
{
  auto b = EmptyNetwork();
  auto const other = b.AddRoute({"R15", "15", "Line 15"});
  AddTrip(b, "T1", kT1Start, {kA, kB, kC, kD});
  AddTrip(b, "T9", kT1Start, {kC, kD}, other);
  auto const tt = b.Build();
  Matcher const m(tt, {AlertIndex({Alert("14", {RouteSelector("R14")}), Alert("15", {RouteSelector("R15")})})});
  TEST_EQUAL(AlertsAt(m, {kA}), Strings{"14/Line"}, ());
  TEST_EQUAL(AlertsAt(m, {kC}), (Strings{"14/Line", "15/Line"}), ());
}

UNIT_TEST(Alerts_ByStopWithTheSameEnding)
{
  auto b = NetworkOfStops(kIdsOfOneNetwork);
  AddTrip(b, "T1", kT1Start, {kA, kB, kC, kD});
  auto const tt = b.Build();
  Matcher const m(tt, {AlertIndex({Alert("works", {StopSelector(kIdsOfOneNetwork[kB])}),
                                   Alert("nowhere", {StopSelector("FR:76540:ZE:X:NET1")})})});
  TEST_EQUAL(AlertsAt(m, {kB}), Strings{"works/Stop"}, ());
  TEST_EQUAL(AlertsAt(m, {kA, kC, kD}), Strings{}, ());
}

UNIT_TEST(Alerts_ByLineWithTheSameEnding)
{
  auto b = EmptyNetwork();
  auto const line1 = b.AddRoute({"NET1:Line:1A:LOC", "1A", "One"});
  auto const line2 = b.AddRoute({"NET2:Line:1A:LOC", "1A", "Two"});
  AddTrip(b, "T1", kT1Start, {kA, kB}, line1);
  AddTrip(b, "T2", kT1Start, {kC, kD}, line2);
  AddTrip(b, "T3", kT1Start, {kD, kA});
  auto const tt = b.Build();
  Matcher const m(
      tt, {AlertIndex({Alert("two", {RouteSelector("NET2:Line:1A:LOC")}), Alert("nowhere", {RouteSelector("1A")}),
                       Alert("prefixed", {RouteSelector("NET1:Line:R14:LOC")})})});
  TEST_EQUAL(AlertsAt(m, {kB}), Strings{}, ());
  TEST_EQUAL(AlertsAt(m, {kC}), Strings{"two/Line"}, ());
  TEST_EQUAL(AlertsAt(m, {kA}), Strings{"prefixed/Line"}, ());
}

// Naolib numbers its quays and its stations apart: quay 747 is Pirmil, station 747 is Gare d'Indre.
UNIT_TEST(Alerts_ByStopNumberedAsAStation)
{
  auto b = NetworkOfStops({"FR:StopPlace:5", "FR:StopPlace:8"});
  auto const ofStation5 = b.AddStop({"FR:Quay:6", "", {}, 0});
  auto const ofStation8 = b.AddStop({"FR:Quay:5", "", {}, 1});
  auto const elsewhere = b.AddStop({"FR:Quay:7", "", {}, kInvalidIdx});
  AddTrip(b, "T1", kT1Start, {ofStation5, ofStation8, elsewhere});
  auto const at = [](Timetable const & tt, StopIdx stop)
  {
    Matcher const m(
        tt, {AlertIndex({Alert("quay", {StopSelector("FR:Quay:5")}), Alert("station", {StopSelector("FR:StopPlace:5")}),
                         Alert("both", {StopSelector("5")})})});
    return AlertsAt(m, {stop});
  };
  auto const tt = b.Build();
  TEST_EQUAL(at(tt, ofStation5), (Strings{"station/Stop", "both/Stop"}), ());
  TEST_EQUAL(at(tt, ofStation8), (Strings{"quay/Stop", "both/Stop"}), ());
  TEST_EQUAL(at(tt, elsewhere), Strings{}, ());

  // The same when 5 is the number of two quays, and so names none of them.
  b = NetworkOfStops({"FR:StopPlace:5", "FR:Quay:5", "BE:Quay:5"});
  auto const child = b.AddStop({"FR:Quay:6", "", {}, 0});
  AddTrip(b, "T1", kT1Start, {child, 1, 2});
  auto const twoQuays = b.Build();
  TEST_EQUAL(at(twoQuays, child), (Strings{"station/Stop", "both/Stop"}), ());
  TEST_EQUAL(at(twoQuays, 1), Strings{"quay/Stop"}, ());
  TEST_EQUAL(at(twoQuays, 2), Strings{}, ());
}

UNIT_TEST(Alerts_ByRouteType)
{
  auto const tt = Network();
  Matcher const m(tt, {AlertIndex({Alert("buses", {RouteTypeSelector(3)}), Alert("metro", {RouteTypeSelector(1)})})});
  TEST_EQUAL(AlertsAt(m, {kA}), Strings{"buses/Line"}, ());
}

UNIT_TEST(Alerts_WholeNetwork)
{
  auto const tt = Network();
  Matcher const m(tt, {AlertIndex({Alert("strike", {}), Alert("weather", {RtSelector{}})})});
  TEST_EQUAL(AlertsAt(m, {kA}), (Strings{"strike/Network", "weather/Network"}), ());
}

UNIT_TEST(Alerts_AllSelectorFieldsMustHold)
{
  auto const tt = Network();
  auto elsewhere = RouteSelector("R14");
  elsewhere.m_stopId = "Z";
  auto here = RouteSelector("R14");
  here.m_stopId = "A";
  // The most precise selector that holds gives the scope.
  Matcher const m(tt, {AlertIndex({Alert("elsewhere", {elsewhere}), Alert("here", {RtSelector{}, here}),
                                   Alert("line", {elsewhere, RouteSelector("R14")})})});
  TEST_EQUAL(AlertsAt(m, {kA}), (Strings{"here/Stop", "line/Line"}), ());
}

UNIT_TEST(Alerts_TripOnlyWhenShown)
{
  auto const tt = Network();
  {
    Matcher const m(tt, {AlertIndex({Alert("T1 late", {TripSelector("T1")})})});
    TEST_EQUAL(AlertsAt(m, {kA}, kAllModes, {Shown(tt, "T1")}), Strings{"T1 late/Line"}, ());
    TEST_EQUAL(AlertsAt(m, {kA}, kAllModes, {Shown(tt, "T2")}), Strings{}, ());
    TEST_EQUAL(AlertsAt(m, {kA}), Strings{}, ());
  }
  {
    auto update = Update("T2", {Delay("B", 60)});
    update.m_refs = {"849418"};
    Matcher const m(tt, {AlertIndex({Alert("train", {TripSelector("849418")})}, {update})});
    TEST_EQUAL(AlertsAt(m, {kA}, kAllModes, {Shown(tt, "T2")}), Strings{"train/Line"}, ());
    TEST_EQUAL(AlertsAt(m, {kA}, kAllModes, {Shown(tt, "T1")}), Strings{}, ());
  }
}

UNIT_TEST(Alerts_EmptyTripRef)
{
  auto b = EmptyNetwork();
  AddTrip(b, "", kT1Start, {kA, kB});
  auto const tt = b.Build();
  Matcher const m(tt, {AlertIndex({Alert("nothing", {TripSelector("")})})});
  TEST_EQUAL(AlertsAt(m, {kA}, kAllModes, {Shown(tt, "")}), Strings{}, ());
}

UNIT_TEST(Alerts_ByTripWithTheSameEnding)
{
  auto const tt = TripsWithTheSameEnding();
  auto const alerts = [&](std::vector<RtAlert> const & given, std::vector<RtTripUpdate> const & updates)
  {
    Matcher const m(tt, {AlertIndex(given, updates)});
    std::vector<Strings> out;
    for (std::string const id : {kTrip997, kOther997, std::string("ATOUMOD042:ServiceJourney:998:LOC")})
      out.push_back(AlertsAt(m, {kA}, kAllModes, {Shown(tt, id)}));
    return out;
  };
  std::vector const given = {Alert("one", {TripSelector(kTrip997)}), Alert("none", {TripSelector("997")}),
                             Alert("nowhere", {TripSelector("ATOUMOD001:ServiceJourney:997:LOC")}),
                             Alert("998", {TripSelector("998")})};
  std::vector<Strings> const expected = {{"one/Line"}, {}, {"998/Line"}};
  TEST_EQUAL(alerts(given, {}), expected, ());
  // The same with the trips in the feed, both or the one that the alert does not name.
  auto const u1 = Update(kTrip997, {Delay("A", 60)}), u2 = Update(kOther997, {Delay("A", 60)});
  TEST_EQUAL(alerts(given, {u1, u2}), expected, ());
  TEST_EQUAL(alerts(given, {u2}), expected, ());
}

// The ids of the feed are not those of the timetable: the journeys are found by their calls.
UNIT_TEST(Alerts_ByJourneyWithTheSameEnding)
{
  auto const tt = Network();
  auto const journey = [](std::string const & id, uint32_t start)
  { return Update(id, {Call("A", Utc(kDay, start), 60), Call("B", Utc(kDay, start + kLegSec), 60)}); };
  auto const u1 = journey("x:5", kT1Start), u2 = journey("y:5", kT2Start);
  std::vector const given = {Alert("one", {TripSelector("x:5")}), Alert("ending", {TripSelector("5")})};
  {
    Matcher const m(tt, {AlertIndex(given, {u1, u2})});
    TEST_EQUAL(AlertsAt(m, {kA}, kAllModes, {Shown(tt, "T1")}), Strings{"one/Line"}, ());
    TEST_EQUAL(AlertsAt(m, {kA}, kAllModes, {Shown(tt, "T2")}), Strings{}, ());
  }
  Matcher const m(tt, {AlertIndex(given, {u1})});
  TEST_EQUAL(AlertsAt(m, {kA}, kAllModes, {Shown(tt, "T1")}), (Strings{"one/Line", "ending/Line"}), ());
}

UNIT_TEST(Alerts_Periods)
{
  auto const tt = Network();
  auto const alert = [](std::string title, std::vector<std::pair<int64_t, int64_t>> periods)
  {
    auto a = Alert(std::move(title), {});
    a.m_periods = std::move(periods);
    return a;
  };
  Matcher const m(tt, {AlertIndex({
                          alert("before", {{kNow + 60, kNow + 3600}}),
                          alert("after", {{kNow - 3600, kNow}}),
                          alert("second", {{kNow - 7200, kNow - 3600}, {kNow - 60, kNow + 60}}),
                          alert("none", {}),
                          alert("open end", {{kNow - 60, 0}}),
                          alert("open start", {{0, kNow + 1}}),
                      })});
  TEST_EQUAL(AlertsAt(m, {kA}), (Strings{"second/Network", "none/Network", "open end/Network", "open start/Network"}),
             ());
}

UNIT_TEST(Alerts_Language)
{
  auto const tt = Network();
  RtAlert alert;
  alert.m_title = {{"en", "Strike"}, {"FR", "Grève"}};
  alert.m_text = {{"en", "No metro"}, {"fr-FR", "Pas de métro"}};
  RtAlert textOnly;
  textOnly.m_text = {{"en", "Lift out of order"}};
  RtAlert empty;
  empty.m_title = {{"en", ""}};
  Matcher const m(tt, {AlertIndex({alert, textOnly, empty})});

  auto const texts = [&](std::string_view lang)
  {
    std::vector<std::string> out;
    for (BoardAlert const & a : m.m_realtime.Alerts({kA}, kAllModes, {}, lang))
      out.push_back(a.m_title + "|" + a.m_text);
    return out;
  };
  TEST_EQUAL(texts("fr"), (Strings{"Grève|Pas de métro", "Lift out of order|"}), ());
  TEST_EQUAL(texts("de"), (Strings{"Strike|No metro", "Lift out of order|"}), ());
  TEST_EQUAL(texts(""), (Strings{"Strike|No metro", "Lift out of order|"}), ());
}

UNIT_TEST(Alerts_ModesFilterLines)
{
  auto b = EmptyNetwork();
  auto const metro = b.AddRoute({"M1", "1", "Metro 1", 0xFFFFFF, 0, 1});
  AddTrip(b, "T1", kT1Start, {kA, kB});
  AddTrip(b, "M", kT1Start, {kA, kB}, metro);
  auto const tt = b.Build();
  Matcher const m(tt, {AlertIndex({Alert("bus 14", {RouteSelector("R14")}), Alert("buses", {RouteTypeSelector(3)}),
                                   Alert("metro 1", {RouteSelector("M1")})})});
  TEST_EQUAL(AlertsAt(m, {kA}, ModeBit(Mode::Metro)), Strings{"metro 1/Line"}, ());
  TEST_EQUAL(AlertsAt(m, {kA}), (Strings{"bus 14/Line", "buses/Line", "metro 1/Line"}), ());
}

UNIT_TEST(AlertsFor_LinesAndStopsOfAJourney)
{
  auto b = EmptyNetwork();
  auto const metro = b.AddRoute({"M1", "1", "Metro 1", 0xFFFFFF, 0, 1});
  AddTrip(b, "T1", kT1Start, {kA, kB, kC});
  AddTrip(b, "M", kT1Start, {kA, kC, kD}, metro);
  auto const tt = b.Build();
  auto metroAtA = RouteSelector("M1");
  metroAtA.m_stopId = "A";
  Matcher const m(
      tt, {AlertIndex({Alert("14", {RouteSelector("R14")}), Alert("metro 1", {RouteSelector("M1")}),
                       Alert("buses", {RouteTypeSelector(3)}), Alert("metros", {RouteTypeSelector(1)}),
                       Alert("metro 1 at A", {metroAtA}), Alert("A", {StopSelector("A")}),
                       Alert("B", {StopSelector("B")}), Alert("C", {StopSelector("C")}),
                       Alert("network", {RtSelector{}}), Alert("C or 14", {StopSelector("C"), RouteSelector("R14")}),
                       Alert("T1", {TripSelector("T1")}), Alert("M", {TripSelector("M")})})});

  auto const alertsFor = [&](std::vector<RouteIdx> const & routes, std::vector<BoardTrip> const & shown)
  { return Describe(m.m_realtime.AlertsFor({kA, kC}, routes, shown, {})); };
  // From A to C on line 14.
  TEST_EQUAL(alertsFor({0}, {Shown(tt, "T1")}),
             (Strings{"14/Line", "buses/Line", "A/Stop", "C/Stop", "network/Network", "C or 14/Stop", "T1/Line"}), ());
  TEST_EQUAL(alertsFor({metro}, {Shown(tt, "M")}),
             (Strings{"metro 1/Line", "metros/Line", "metro 1 at A/Stop", "A/Stop", "C/Stop", "network/Network",
                      "C or 14/Stop", "M/Line"}),
             ());
  TEST_EQUAL(alertsFor({}, {}), (Strings{"A/Stop", "C/Stop", "network/Network", "C or 14/Stop"}), ());
}
}  // namespace realtime_matcher_tests
