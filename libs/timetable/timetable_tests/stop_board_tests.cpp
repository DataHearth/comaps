#include "testing/testing.hpp"

#include "timetable/realtime_matcher.hpp"
#include "timetable/stop_board.hpp"
#include "timetable/timetable_builder.hpp"
#include "timetable/timetable_tests_support/fake_realtime_lookup.hpp"

#include <memory>
#include <string>
#include <vector>

namespace stop_board_tests
{
using namespace timetable;

int64_t Utc(Date date, uint32_t secOfDay)
{
  return int64_t{date.ToDays()} * 86400 + secOfDay;
}

std::vector<int64_t> Times(BoardRow const & row)
{
  std::vector<int64_t> times;
  for (BoardDeparture const & d : row.m_departures)
    times.push_back(d.m_timeUtc);
  return times;
}

// Europe/Paris around the 2027 switch to summer time.
int32_t ParisOffset(std::string const &, int64_t utcSec)
{
  return utcSec < Utc({2027, 3, 28}, 3600) ? 3600 : 7200;
}

std::vector<Date> Days(Date from, Date to)
{
  std::vector<Date> days;
  for (int32_t day = from.ToDays(); day <= to.ToDays(); ++day)
    days.push_back(Date::FromDays(day));
  return days;
}

TimetableBuilder EmptyNetwork(std::vector<Date> const & days)
{
  TimetableBuilder b;
  b.SetAgency("Test", "Europe/Paris");
  for (std::string const name : {"X", "Y"})
    b.AddStop({name, name, {}, kInvalidIdx});
  auto const service = b.AddService("S");
  for (Date const day : days)
    b.AddServiceDate(service, day);
  return b;
}

// One route from X to Y, leaving X at each of |starts|.
Timetable Line(std::string const & name, std::vector<uint32_t> const & starts,
               std::vector<Date> const & days = Days({2026, 12, 14}, {2026, 12, 27}))
{
  auto b = EmptyNetwork(days);
  auto const route = b.AddRoute({name, name, "Line " + name});
  for (uint32_t const start : starts)
    b.AddTrip(name + std::to_string(start), "Y", route, 0,
              {{0, start, start, false}, {1, start + 600, start + 600, false}});
  return b.Build();
}

UNIT_TEST(StopBoard_MergesNetworks)
{
  auto const metro = Line("A", {8 * 3600 + 120, 8 * 3600 + 540});
  auto const coach = Line("352", {8 * 3600 + 300});
  int64_t const now = Utc({2026, 12, 20}, 7 * 3600);
  auto const board = BuildStopBoard({{"L", "Coach", &coach, {0}}, {"M", "Metro", &metro, {0}}}, now, ParisOffset);
  TEST_EQUAL(board.m_status, StopBoard::Status::Ok, ());
  TEST_EQUAL(board.m_rows.size(), 2, ());
  TEST_EQUAL(board.m_rows[0].m_networkId, "M", ());
  TEST_EQUAL(board.m_rows[0].m_route.m_shortName, "A", ());
  TEST_EQUAL(board.m_rows[0].m_headsign, "Y", ());
  TEST_EQUAL(Times(board.m_rows[0]), (std::vector<int64_t>{now + 120, now + 540}), ());
  TEST_EQUAL(board.m_rows[1].m_networkId, "L", ());
  TEST_EQUAL(board.m_rows[1].m_route.m_shortName, "352", ());
  TEST_EQUAL(Times(board.m_rows[1]), (std::vector<int64_t>{now + 300}), ());
  TEST(board.m_expired.empty(), ());
}

UNIT_TEST(StopBoard_AfterMidnight)
{
  auto const night = Line("N", {24 * 3600 + 1800});
  // 2026-12-21 00:20 in Paris: the 24:30 trip of the 20th leaves in 10 minutes.
  int64_t const now = Utc({2026, 12, 20}, 23 * 3600 + 1200);
  auto const board = BuildStopBoard({{"N", "Night", &night, {0}}}, now, ParisOffset);
  TEST_EQUAL(board.m_status, StopBoard::Status::Ok, ());
  TEST_EQUAL(board.m_rows.size(), 1, ());
  TEST_EQUAL(board.m_rows[0].m_departures.front().m_timeUtc, now + 600, ());
  TEST(!board.m_rows[0].m_nextDay, ());
}

UNIT_TEST(StopBoard_NextDay)
{
  auto const day = Line("D", {8 * 3600, 22 * 3600});
  int64_t const now = Utc({2026, 12, 20}, 22 * 3600);
  auto board = BuildStopBoard({{"D", "Day", &day, {0}}}, now, ParisOffset);
  TEST_EQUAL(board.m_status, StopBoard::Status::NoMoreToday, ());
  TEST_EQUAL(board.m_rows.size(), 1, ());
  TEST(board.m_rows[0].m_nextDay, ());
  TEST_EQUAL(board.m_rows[0].m_departures.front().m_timeUtc, Utc({2026, 12, 21}, 7 * 3600), ());

  auto const evening = Line("E", {23 * 3600 + 1800});
  board = BuildStopBoard({{"D", "Day", &day, {0}}, {"E", "Evening", &evening, {0}}}, now, ParisOffset);
  TEST_EQUAL(board.m_status, StopBoard::Status::Ok, ());
  TEST_EQUAL(board.m_rows.size(), 2, ());
  TEST_EQUAL(board.m_rows[0].m_networkId, "E", ());
  TEST(!board.m_rows[0].m_nextDay, ());
  TEST_EQUAL(board.m_rows[1].m_networkId, "D", ());
  TEST(board.m_rows[1].m_nextDay, ());
}

UNIT_TEST(StopBoard_Expired)
{
  auto const old = Line("O", {8 * 3600}, Days({2026, 11, 1}, {2026, 11, 30}));
  auto const valid = Line("V", {8 * 3600});
  int64_t const now = Utc({2026, 12, 20}, 6 * 3600);
  auto board = BuildStopBoard({{"O", "Old", &old, {0}}, {"V", "Valid", &valid, {0}}}, now, ParisOffset);
  TEST_EQUAL(board.m_status, StopBoard::Status::Ok, ());
  TEST_EQUAL(board.m_rows.size(), 1, ());
  TEST_EQUAL(board.m_rows[0].m_networkId, "V", ());
  TEST_EQUAL(board.m_expired.size(), 1, ());
  TEST_EQUAL(board.m_expired[0].m_networkId, "O", ());
  TEST_EQUAL(board.m_expired[0].m_networkName, "Old", ());
  TEST_EQUAL(board.m_expired[0].m_validTo, (Date{2026, 11, 30}), ());

  board = BuildStopBoard({{"O", "Old", &old, {0}}}, now, ParisOffset);
  TEST_EQUAL(board.m_status, StopBoard::Status::Expired, ());
  TEST(board.m_rows.empty(), ());
  TEST_EQUAL(board.m_expired.size(), 1, ());
}

UNIT_TEST(StopBoard_NotYetValid)
{
  auto const future = Line("F", {8 * 3600}, Days({2027, 1, 4}, {2027, 6, 30}));
  auto const valid = Line("V", {8 * 3600});
  int64_t const now = Utc({2026, 12, 20}, 6 * 3600);
  auto board = BuildStopBoard({{"F", "Future", &future, {0}}}, now, ParisOffset);
  TEST_EQUAL(board.m_status, StopBoard::Status::NoService, ());
  TEST(board.m_rows.empty(), ());
  TEST(board.m_expired.empty(), ());

  board = BuildStopBoard({{"F", "Future", &future, {0}}, {"V", "Valid", &valid, {0}}}, now, ParisOffset);
  TEST_EQUAL(board.m_status, StopBoard::Status::Ok, ());
  TEST_EQUAL(board.m_rows.size(), 1, ());
  TEST_EQUAL(board.m_rows[0].m_networkId, "V", ());
  TEST(board.m_expired.empty(), ());
}

UNIT_TEST(StopBoard_StartsTomorrow)
{
  auto const future = Line("F", {8 * 3600}, Days({2026, 12, 21}, {2027, 6, 30}));
  int64_t const sundayEvening = Utc({2026, 12, 20}, 19 * 3600);
  auto const board = BuildStopBoard({{"F", "Future", &future, {0}}}, sundayEvening, ParisOffset);
  TEST_EQUAL(board.m_status, StopBoard::Status::NoMoreToday, ());
  TEST_EQUAL(board.m_rows.size(), 1, ());
  TEST(board.m_rows[0].m_nextDay, ());
  TEST_EQUAL(board.m_rows[0].m_departures[0].m_timeUtc, Utc({2026, 12, 21}, 7 * 3600), ());
  TEST(board.m_expired.empty(), ());
}

UNIT_TEST(StopBoard_NoSource)
{
  int64_t const saturday = Utc({2026, 12, 19}, 9 * 3600);
  auto board = BuildStopBoard({}, saturday, ParisOffset);
  TEST_EQUAL(board.m_status, StopBoard::Status::NoNetwork, ());
  TEST(board.m_rows.empty(), ());

  auto days = Days({2026, 12, 14}, {2026, 12, 18});
  auto const nextWeek = Days({2026, 12, 21}, {2026, 12, 25});
  days.insert(days.end(), nextWeek.begin(), nextWeek.end());
  auto const weekdays = Line("W", {8 * 3600}, days);
  board = BuildStopBoard({{"W", "Weekdays", &weekdays, {0}}}, saturday, ParisOffset);
  TEST_EQUAL(board.m_status, StopBoard::Status::NoService, ());
  TEST(board.m_rows.empty(), ());
}

UNIT_TEST(StopBoard_TerminusOnly)
{
  auto b = EmptyNetwork(Days({2026, 12, 14}, {2026, 12, 27}));
  auto const toY = b.AddRoute({"1", "1", "Line 1"});
  auto const toX = b.AddRoute({"2", "2", "Line 2"});
  b.AddTrip("1", "Y", toY, 0, {{0, 8 * 3600, 8 * 3600, false}, {1, 8 * 3600 + 600, 8 * 3600 + 600, false}});
  b.AddTrip("2", "X", toX, 0, {{1, 9 * 3600, 9 * 3600, false}, {0, 9 * 3600 + 600, 9 * 3600 + 600, false}});
  auto const tt = b.Build();
  auto const board = BuildStopBoard({{"T", "Test", &tt, {1 /* Y */}}}, Utc({2026, 12, 20}, 6 * 3600), ParisOffset);
  TEST_EQUAL(board.m_rows.size(), 1, ());
  TEST_EQUAL(board.m_rows[0].m_route.m_shortName, "2", ());
}

UNIT_TEST(StopBoard_CarriesRealtime)
{
  Date const sunday{2026, 12, 20};
  auto const metro = Line("M", {8 * 3600, 8 * 3600 + 600, 8 * 3600 + 1200});
  auto const coach = Line("C", {8 * 3600 + 30});
  tests_support::FakeRealtimeLookup lookup(metro);
  lookup.Set(sunday, "M28800", 0 /* X */, {true /* known */, 60, false /* cancelled */});
  lookup.Set(sunday, "M29400", 0, {true /* known */, 0, true /* cancelled */});
  int64_t const now = Utc(sunday, 7 * 3600);

  BoardSource metroSource{"M", "Metro", &metro, {0}};
  metroSource.m_realtime = &lookup;
  auto board = BuildStopBoard({{"C", "Coach", &coach, {0}}, metroSource}, now, ParisOffset);
  TEST_EQUAL(board.m_rows.size(), 2, ());
  // The coach leaves at 08:00:30, before the delayed metro at 08:01.
  TEST_EQUAL(board.m_rows[0].m_networkId, "C", ());
  TEST_EQUAL(board.m_rows[0].m_departures[0], (BoardDeparture{now + 30, now + 30, false, false}), ());
  auto const & row = board.m_rows[1];
  TEST_EQUAL(row.m_networkId, "M", ());
  TEST_EQUAL(row.m_departures.size(), 3, ());
  TEST_EQUAL(row.m_departures[0], (BoardDeparture{now + 60, now, true /* realtime */, false}), ());
  TEST_EQUAL(row.m_departures[1], (BoardDeparture{now + 600, now + 600, true /* realtime */, true /* cancelled */}),
             ());
  TEST_EQUAL(row.m_departures[2], (BoardDeparture{now + 1200, now + 1200, false, false}), ());

  // With its first departure cancelled, the metro row is placed by its next one, at 08:10.
  auto const bus = Line("B", {8 * 3600 + 300});
  lookup.Set(sunday, "M28800", 0, {true /* known */, 0, true /* cancelled */});
  board = BuildStopBoard({metroSource, {"B", "Bus", &bus, {0}}}, now, ParisOffset);
  TEST_EQUAL(board.m_rows.size(), 2, ());
  TEST_EQUAL(board.m_rows[0].m_networkId, "B", ());
  TEST_EQUAL(board.m_rows[1].m_networkId, "M", ());
  TEST(board.m_rows[1].m_departures[0].m_cancelled, ());
}
RtAlert Alert(std::string title, std::string text, RtSelector selector = {})
{
  RtAlert alert;
  alert.m_title.push_back({"", std::move(title)});
  alert.m_text.push_back({"", std::move(text)});
  alert.m_selectors.push_back(std::move(selector));
  return alert;
}

std::vector<std::shared_ptr<RealtimeIndex const>> Alerts(std::vector<RtAlert> alerts, int64_t nowUtc)
{
  return {std::make_shared<RealtimeIndex const>(RtFeed{nowUtc, {}, std::move(alerts)}, nowUtc)};
}

// "network/scope/title" for each alert of |board|.
std::vector<std::string> Describe(StopBoard const & board)
{
  std::vector<std::string> out;
  for (BoardAlert const & alert : board.m_alerts)
    out.push_back(alert.m_networkId + "/" + DebugPrint(alert.m_scope) + "/" + alert.m_title);
  return out;
}

using Strings = std::vector<std::string>;

UNIT_TEST(StopBoard_AlertsOrderAndDuplicates)
{
  auto const metro = Line("A", {8 * 3600});
  auto const coach = Line("352", {8 * 3600 + 300});
  int64_t const now = Utc({2026, 12, 20}, 7 * 3600);
  RtSelector atX, lineA, line352;
  atX.m_stopId = "X";
  lineA.m_routeId = "A";
  line352.m_routeId = "352";

  SharedTripIds const metroShared(metro), coachShared(coach);
  NetworkRealtime const metroRt(
      metro, metroShared,
      Alerts({Alert("strike", "all day"), Alert("slow", "works", lineA), Alert("lift", "broken", atX)}, now), now,
      ParisOffset);
  NetworkRealtime const coachRt(
      coach, coachShared,
      Alerts({Alert("detour", "via Z", line352), Alert("strike", "all day"), Alert("crowd", "event")}, now), now,
      ParisOffset);

  BoardSource metroSource{"M", "Metro", &metro, {0}};
  metroSource.m_alertSource = &metroRt;
  BoardSource coachSource{"C", "Coach", &coach, {0}};
  coachSource.m_alertSource = &coachRt;
  auto const board = BuildStopBoard({metroSource, coachSource}, now, ParisOffset);
  TEST_EQUAL(Describe(board),
             (Strings{"M/Stop/lift", "M/Line/slow", "C/Line/detour", "M/Network/strike", "C/Network/crowd"}), ());
  TEST_EQUAL(board.m_alerts[0].m_text, "broken", ());
}

UNIT_TEST(StopBoard_TripAlertsFollowShownDepartures)
{
  auto const metro = Line("A", {8 * 3600, 8 * 3600 + 600});
  int64_t const now = Utc({2026, 12, 20}, 7 * 3600);
  RtSelector first, second;
  first.m_tripRefs = {"A28800"};
  second.m_tripRefs = {"A29400"};
  SharedTripIds const shared(metro);
  NetworkRealtime const rt(metro, shared, Alerts({Alert("first", "", first), Alert("second", "", second)}, now), now,
                           ParisOffset);
  BoardSource source{"M", "Metro", &metro, {0}};
  source.m_alertSource = &rt;
  TEST_EQUAL(Describe(BuildStopBoard({source}, now, ParisOffset, 1 /* maxPerRow */)), Strings{"M/Line/first"}, ());
  TEST_EQUAL(Describe(BuildStopBoard({source}, now, ParisOffset)), (Strings{"M/Line/first", "M/Line/second"}), ());
}

UNIT_TEST(StopBoard_AlertsLanguage)
{
  auto const metro = Line("A", {8 * 3600});
  int64_t const now = Utc({2026, 12, 20}, 7 * 3600);
  RtAlert alert;
  alert.m_title = {{"en", "Strike"}, {"fr", "Grève"}};
  SharedTripIds const shared(metro);
  NetworkRealtime const rt(metro, shared, Alerts({alert}, now), now, ParisOffset);
  BoardSource source{"M", "Metro", &metro, {0}};
  source.m_alertSource = &rt;
  TEST_EQUAL(Describe(BuildStopBoard({source}, now, ParisOffset, 3, "fr")), Strings{"M/Network/Grève"}, ());
}

UNIT_TEST(StopBoard_ExpiredNetworkHasNoAlerts)
{
  auto const old = Line("O", {8 * 3600}, Days({2026, 11, 1}, {2026, 11, 30}));
  int64_t const now = Utc({2026, 12, 20}, 6 * 3600);
  SharedTripIds const shared(old);
  NetworkRealtime const rt(old, shared, Alerts({Alert("strike", "all day")}, now), now, ParisOffset);
  BoardSource source{"O", "Old", &old, {0}};
  source.m_realtime = &rt;
  source.m_alertSource = &rt;
  auto const board = BuildStopBoard({source}, now, ParisOffset);
  TEST_EQUAL(board.m_status, StopBoard::Status::Expired, ());
  TEST(board.m_alerts.empty(), ());

  // A network that has not started yet is not out of date: its alerts count.
  auto const future = Line("F", {8 * 3600}, Days({2027, 1, 4}, {2027, 6, 30}));
  SharedTripIds const futureShared(future);
  NetworkRealtime const futureRt(future, futureShared, Alerts({Alert("new network", "from January")}, now), now,
                                 ParisOffset);
  BoardSource futureSource{"F", "Future", &future, {0}};
  futureSource.m_alertSource = &futureRt;
  auto const futureBoard = BuildStopBoard({futureSource}, now, ParisOffset);
  TEST_EQUAL(futureBoard.m_status, StopBoard::Status::NoService, ());
  TEST_EQUAL(Describe(futureBoard), Strings{"F/Network/new network"}, ());
}

UNIT_TEST(StopBoard_NoRealtimeIsUnchanged)
{
  auto const metro = Line("A", {8 * 3600 + 120, 8 * 3600 + 540});
  auto const coach = Line("352", {8 * 3600 + 300});
  int64_t const now = Utc({2026, 12, 20}, 7 * 3600);
  auto const board = BuildStopBoard({{"L", "Coach", &coach, {0}}, {"M", "Metro", &metro, {0}}}, now, ParisOffset);
  TEST(board.m_alerts.empty(), ());
  TEST_EQUAL(board.m_status, StopBoard::Status::Ok, ());
  TEST_EQUAL(board.m_rows.size(), 2, ());
  TEST_EQUAL(board.m_rows[0].m_networkId, "M", ());
  TEST_EQUAL(board.m_rows[0].m_departures[0], (BoardDeparture{now + 120, now + 120, false, false}), ());
  TEST_EQUAL(board.m_rows[0].m_departures[1], (BoardDeparture{now + 540, now + 540, false, false}), ());
  TEST_EQUAL(board.m_rows[1].m_networkId, "L", ());
  TEST_EQUAL(board.m_rows[1].m_departures[0], (BoardDeparture{now + 300, now + 300, false, false}), ());
}
}  // namespace stop_board_tests
