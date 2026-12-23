#include "testing/testing.hpp"

#include "timetable/local_time.hpp"
#include "timetable/realtime_matcher.hpp"
#include "timetable/timetable_builder.hpp"

#include <memory>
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
    , m_shared(tt)
    , m_realtime(tt, m_shared, std::move(feeds), nowUtc, ParisOffset)
  {}

  Matcher(Timetable const & tt, std::vector<RtTripUpdate> trips) : Matcher(tt, {Index(std::move(trips))}) {}

  // "unknown", "cancelled" or the signed delay in seconds.
  std::string At(std::string_view tripId, uint32_t pos, Date serviceDate = kDay, uint32_t nth = 0) const
  {
    auto const trip = Locate(m_tt, tripId, nth);
    RtPassage const passage = m_realtime.Find(serviceDate, trip.m_pattern, trip.m_tripInPattern, pos);
    if (!passage.m_known)
      return "unknown";
    if (passage.m_cancelled)
      return "cancelled";
    return (passage.m_delaySec < 0 ? "" : "+") + std::to_string(passage.m_delaySec);
  }

  RtTripUpdate const * Matched(std::string_view tripId, Date serviceDate = kDay) const
  {
    auto const trip = Locate(m_tt, tripId);
    return m_realtime.MatchedTrip(serviceDate, trip.m_pattern, trip.m_tripInPattern);
  }

  Timetable const & m_tt;
  SharedTripIds m_shared;
  NetworkRealtime m_realtime;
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

UNIT_TEST(Matcher_FrequencyTripsNeedStartTime)
{
  auto b = EmptyNetwork();
  AddTrip(b, "F", kT1Start, {kA, kB, kC, kD});
  AddTrip(b, "F", kT2Start, {kA, kB, kC, kD});
  auto const tt = b.Build();
  TEST(SharedTripIds(tt).Contains("F"), ());
  TEST(!SharedTripIds(Network()).Contains("T1"), ());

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
}  // namespace realtime_matcher_tests
