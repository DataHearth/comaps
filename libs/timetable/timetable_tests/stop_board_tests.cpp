#include "testing/testing.hpp"

#include "timetable/stop_board.hpp"
#include "timetable/timetable_builder.hpp"
#include "timetable/timetable_tests_support/fake_realtime_lookup.hpp"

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
}  // namespace stop_board_tests
