#include "testing/testing.hpp"

#include "timetable/departures.hpp"
#include "timetable/timetable_builder.hpp"
#include "timetable/transit_mode.hpp"

#include <string>

namespace departures_tests
{
using namespace timetable;

TimetableBuilder EmptyNetwork()
{
  TimetableBuilder b;
  b.SetAgency("Test", "Europe/Paris");
  for (std::string const name : {"A", "B", "C"})
    b.AddStop({name, name, {}, kInvalidIdx});
  b.AddRoute({"1", "1", "Line 1"});
  b.AddRoute({"2", "2", "Line 2"});
  auto const week = b.AddService("WK");
  for (uint8_t day = 14; day <= 18; ++day)
    b.AddServiceDate(week, Date{2026, 12, day});
  return b;
}

Timetable Network()
{
  auto b = EmptyNetwork();
  for (uint32_t start : {28800u, 29400u, 30000u, 30600u})
  {
    b.AddTrip("1C" + std::to_string(start), "C", 0, 0,
              {{0, start, start, false}, {1, start + 300, start + 300, false}, {2, start + 720, start + 720, false}});
  }
  uint32_t const fromC = 28920;
  b.AddTrip("1A", "A", 0, 0,
            {{2, fromC, fromC, false}, {1, fromC + 420, fromC + 420, false}, {0, fromC + 720, fromC + 720, false}});
  for (uint32_t start : {85800u, 87600u})
    b.AddTrip("2C" + std::to_string(start), "C", 1, 0,
              {{0, start, start, false}, {2, start + 600, start + 600, false}});
  return b.Build();
}

UNIT_TEST(Departures_RowsPerRouteAndHeadsign)
{
  auto const d = GetDepartures(Network(), {1 /* B */}, Date{2026, 12, 15}, 8 * 3600);
  TEST_EQUAL(d.m_status, Departures::Status::Ok, ());
  TEST_EQUAL(d.m_rows.size(), 2, ());
  TEST_EQUAL(d.m_rows[0].m_headsign, "C", ());
  TEST_EQUAL(d.m_rows[0].m_departures.size(), 3, ());
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_waitSec, 300, ());
  TEST_EQUAL(d.m_rows[0].m_departures[2].m_waitSec, 1500, ());
  TEST_EQUAL(d.m_rows[1].m_headsign, "A", ());
  TEST_EQUAL(d.m_rows[1].m_departures[0].m_waitSec, 540, ());
}

UNIT_TEST(Departures_TerminusHasNoDepartures)
{
  auto const d = GetDepartures(Network(), {2 /* C */}, Date{2026, 12, 15}, 8 * 3600);
  TEST_EQUAL(d.m_rows.size(), 1, ());
  TEST_EQUAL(d.m_rows[0].m_headsign, "A", ());
}

UNIT_TEST(Departures_AfterMidnightBelongsToPreviousServiceDay)
{
  // Mercredi 00:05 : la course de 24:20 du mardi part dans 15 minutes.
  auto const d = GetDepartures(Network(), {0 /* A */}, Date{2026, 12, 16}, 300, 1);
  TEST_EQUAL(d.m_rows[0].m_route, 1, ());
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_waitSec, 900, ());
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_serviceDate, (Date{2026, 12, 15}), ());
  // Lundi 00:05 : pas de service la veille (dimanche), donc pas cette course.
  auto const monday = GetDepartures(Network(), {0}, Date{2026, 12, 14}, 300, 1);
  TEST_EQUAL(monday.m_rows[0].m_departures[0].m_waitSec, 8 * 3600 - 300, ());
}

UNIT_TEST(Departures_NoMoreTodayThenNoServiceThenExpired)
{
  // Mardi 23:55, arrêt B : plus rien aujourd'hui, premier départ mercredi 08:05.
  auto d = GetDepartures(Network(), {1}, Date{2026, 12, 15}, 23 * 3600 + 55 * 60, 1);
  TEST_EQUAL(d.m_status, Departures::Status::NoMoreToday, ());
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_serviceDate, (Date{2026, 12, 16}), ());
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_waitSec, 5 * 60 + 8 * 3600 + 5 * 60, ());
  // Vendredi 23:55 : rien samedi.
  d = GetDepartures(Network(), {1}, Date{2026, 12, 18}, 23 * 3600 + 55 * 60);
  TEST_EQUAL(d.m_status, Departures::Status::NoService, ());
  d = GetDepartures(Network(), {1}, Date{2026, 12, 19}, 8 * 3600);
  TEST_EQUAL(d.m_status, Departures::Status::Expired, ());
  TEST(d.m_rows.empty(), ());
  d = GetDepartures(Network(), {1}, Date{2026, 12, 1}, 8 * 3600);
  TEST_EQUAL(d.m_status, Departures::Status::Expired, ());
}

UNIT_TEST(Departures_StartsTomorrow)
{
  // Dimanche 23:55, la veille du premier jour de validité : premier départ lundi 08:05.
  auto d = GetDepartures(Network(), {1}, Date{2026, 12, 13}, 23 * 3600 + 55 * 60, 1);
  TEST_EQUAL(d.m_status, Departures::Status::NoMoreToday, ());
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_serviceDate, (Date{2026, 12, 14}), ());
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_waitSec, 5 * 60 + 8 * 3600 + 5 * 60, ());
  d = GetDepartures(Network(), {1}, Date{2026, 12, 12}, 23 * 3600 + 55 * 60);
  TEST_EQUAL(d.m_status, Departures::Status::Expired, ());
}

UNIT_TEST(Departures_OnlyRequestedModes)
{
  TimetableBuilder b = EmptyNetwork();
  b.AddRoute({"M", "M", "Metro", 0x000000, 0xFFFFFF, 1});
  for (auto const & [id, route] : {std::pair{"bus", RouteIdx{0}}, std::pair{"metro", RouteIdx{2}}})
    b.AddTrip(id, id, route, 0, {{0, 28800, 28800, false}, {1, 29100, 29100, false}});
  auto const tt = b.Build();
  TEST_EQUAL(tt.StopModes(0), ModeBit(Mode::Bus) | ModeBit(Mode::Metro), ());
  TEST_EQUAL(tt.StopModes(2), Modes{0}, ("C is never visited"));

  auto d = GetDepartures(tt, {0}, Date{2026, 12, 15}, 8 * 3600 - 60, 3, ModeBit(Mode::Metro));
  TEST_EQUAL(d.m_rows.size(), 1, ());
  TEST_EQUAL(d.m_rows[0].m_headsign, "metro", ());
  d = GetDepartures(tt, {0}, Date{2026, 12, 15}, 8 * 3600 - 60);
  TEST_EQUAL(d.m_rows.size(), 2, ());
  d = GetDepartures(tt, {0}, Date{2026, 12, 15}, 8 * 3600 - 60, 3, ModeBit(Mode::Ferry));
  TEST_EQUAL(d.m_status, Departures::Status::NoService, ());
}

UNIT_TEST(Departures_NoPickupAndLoop)
{
  TimetableBuilder b = EmptyNetwork();  // mêmes arrêts, lignes et service que Network(), sans course
  // Boucle A→B→A→C ; la montée est interdite au second passage en A.
  b.AddTrip("loop", "C", 0, 0,
            {{0, 28800, 28800, false}, {1, 29100, 29100, false}, {0, 29400, 29400, true}, {2, 29700, 29700, false}});
  auto d = GetDepartures(b.Build(), {0}, Date{2026, 12, 15}, 8 * 3600 - 60);
  TEST_EQUAL(d.m_rows[0].m_departures.size(), 1, ());
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_waitSec, 60, ());

  TimetableBuilder b2 = EmptyNetwork();
  b2.AddTrip("loop", "C", 0, 0,
             {{0, 28800, 28800, false}, {1, 29100, 29100, false}, {0, 29400, 29400, false}, {2, 29700, 29700, false}});
  d = GetDepartures(b2.Build(), {0}, Date{2026, 12, 15}, 8 * 3600 - 60);
  TEST_EQUAL(d.m_rows[0].m_departures.size(), 2, ());
  TEST_EQUAL(d.m_rows[0].m_departures[1].m_waitSec, 660, ());
}

UNIT_TEST(Departures_SeveralStopsMergeIntoOneRow)
{
  auto const d = GetDepartures(Network(), {0, 1}, Date{2026, 12, 15}, 8 * 3600 - 60, 2);
  // Ligne 0 direction C : la course de 08:00 compte une fois (en A), puis celle de 08:10.
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_waitSec, 60, ());
  TEST_EQUAL(d.m_rows[0].m_departures[1].m_waitSec, 660, ());
  // À 08:02, la course de 08:00 a quitté A mais passe encore en B à 08:05.
  auto const later = GetDepartures(Network(), {0, 1}, Date{2026, 12, 15}, 8 * 3600 + 120, 2);
  TEST_EQUAL(later.m_rows[0].m_departures[0].m_waitSec, 180, ());
  TEST_EQUAL(later.m_rows[0].m_departures[1].m_waitSec, 480, ());
}
}  // namespace departures_tests
