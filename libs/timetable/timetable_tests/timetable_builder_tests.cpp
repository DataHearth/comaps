#include "testing/testing.hpp"

#include "timetable/departures.hpp"
#include "timetable/timetable_builder.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace timetable_builder_tests
{
using namespace timetable;

TimetableBuilder MakeTwoLineNetwork()
{
  TimetableBuilder b;
  b.SetAgency("Test", "Europe/Paris");
  for (std::string const name : {"S0", "S1", "S2", "S3"})
    b.AddStop({name, name, {}, kInvalidIdx});
  b.AddRoute({"L1", "1", "Line 1"});
  auto const week = b.AddService("WEEK");
  for (uint8_t day = 14; day <= 18; ++day)
    b.AddServiceDate(week, Date{2026, 12, day});
  return b;
}

UNIT_TEST(TimetableBuilder_DeduplicatesPatternsAndProfiles)
{
  auto b = MakeTwoLineNetwork();
  // Three trips, same stops, same gaps, departing 08:00, 08:10, 08:20.
  for (uint32_t start : {28800u, 29400u, 30000u})
    b.AddTrip("t" + std::to_string(start), "S3", 0, 0,
              {{0, start, start, false}, {1, start + 120, start + 150, false}, {3, start + 400, start + 400, false}});
  Timetable const tt = b.Build();
  TEST_EQUAL(tt.PatternCount(), 1, ());
  TEST_EQUAL(tt.TripsOf(0).size(), 3, ());
  TEST_EQUAL(tt.TripsOf(0)[0].m_profile, tt.TripsOf(0)[2].m_profile, ());
  TEST_EQUAL(tt.DepartureSec(tt.TripsOf(0)[1], 1), 29400 + 150, ());
  TEST_EQUAL(tt.DepartureSec(tt.TripsOf(0)[1], 2), 29400 + 400, ());
}

UNIT_TEST(TimetableBuilder_MarksSeparatePatternsAndProfiles)
{
  auto b = MakeTwoLineNetwork();
  StopTime const first{0, 28800, 28800, false};
  StopTime const last{3, 29200, 29200, false};
  auto const add = [&](StopTime const & from, StopTime const & to) { return b.AddTrip("t", "S3", 0, 0, {from, to}); };
  auto noDropOff = last, phonePickup = first, phoneDropOff = last, approximate = last;
  noDropOff.m_noDropOff = true;
  phonePickup.m_phonePickup = true;
  phoneDropOff.m_phoneDropOff = true;
  approximate.m_approximate = true;

  TEST_EQUAL(add(first, last), 0, ());
  TEST_EQUAL(add(first, noDropOff), 1, ());
  TEST_EQUAL(add(phonePickup, last), 2, ());
  TEST_EQUAL(add(first, phoneDropOff), 3, ());
  TEST_EQUAL(add(first, approximate), 0, ());
  TEST_EQUAL(add(first, noDropOff), 1, ());

  Timetable const tt = b.Build();
  TEST_EQUAL(tt.PatternCount(), 4, ());
  TEST_EQUAL(tt.ProfileCount(), 2, ());
  TEST(tt.Pattern(1)[1].m_noDropOff, ());
  TEST(tt.Pattern(2)[0].m_phonePickup, ());
  TEST(tt.Pattern(3)[1].m_phoneDropOff, ());
  TEST(tt.Profile(tt.TripsOf(0)[1].m_profile)[1].m_approximate, ());
}

UNIT_TEST(TimetableBuilder_TransfersSorted)
{
  auto b = MakeTwoLineNetwork();
  b.AddTransfer(2, 1, 60);
  b.AddTransfer(0, 3, 180);
  b.AddTransfer(2, 0, kForbiddenTransfer);
  b.AddTransfer(0, 0, 120);
  b.AddTransfer(2, 1, 90);
  Timetable const tt = b.Build();
  std::vector<PublishedTransfer> const expected = {{0, 0, 120}, {0, 3, 180}, {2, 0, kForbiddenTransfer}, {2, 1, 90}};
  TEST(std::ranges::equal(tt.Transfers(), expected), ());
}

UNIT_TEST(TimetableBuilder_PatternShape)
{
  auto b = MakeTwoLineNetwork();
  auto const add = [&](StopIdx to)
  { return b.AddTrip("t", "", 0, 0, {{0, 28800, 28800, false}, {to, 29200, 29200, false}}); };
  std::vector<ms::LatLon> const shape = {{43.60, 1.44}, {43.61, 1.45}, {43.62, 1.46}};

  auto const first = add(1);
  TEST(b.SetPatternShape(first, shape, {0, 2}), ());
  TEST(!b.SetPatternShape(first, shape, {0, 1}), ());
  auto const second = add(2);
  // Written as they are, these would make the whole file unreadable.
  TEST(!b.SetPatternShape(second, {{43.60, 1.44}, {143.61, 1.45}}, {0, 1}), ());
  TEST(!b.SetPatternShape(second, {{43.60, 1.44}, {43.61, -1e300}}, {0, 1}), ());
  TEST(!b.SetPatternShape(second, shape, {0, 3}), ());
  TEST(!b.SetPatternShape(second, shape, {2, 1}), ());
  TEST(!b.SetPatternShape(second, shape, {0, 1, 2}), ());

  Timetable const tt = TimetableBuilder(b).Build();
  TEST_EQUAL(tt.ShapeBetween(first, 0, 1).size(), 3, ());
  TEST(tt.ShapeBetween(second, 0, 1).empty(), ());

  b.ClearPatternShapes();
  TEST(b.SetPatternShape(second, shape, {1, 2}), ());
  Timetable const again = b.Build();
  TEST(again.ShapeBetween(first, 0, 1).empty(), ());
  TEST_EQUAL(again.ShapeBetween(second, 0, 1).size(), 2, ());
}

UNIT_TEST(TimetableBuilder_TripsSortedAndStopVisits)
{
  auto b = MakeTwoLineNetwork();
  b.AddTrip("late", "S3", 0, 0, {{0, 30000, 30000, false}, {3, 30400, 30400, false}});
  b.AddTrip("early", "S3", 0, 0, {{0, 28800, 28800, false}, {3, 29200, 29200, false}});
  Timetable const tt = b.Build();
  TEST_EQUAL(tt.TripId(tt.TripsOf(0)[0]), "early", ());
  TEST_EQUAL(tt.VisitsOf(3).size(), 1, ());
  TEST_EQUAL(tt.VisitsOf(3)[0].m_pos, 1, ());
  TEST_EQUAL(tt.VisitsOf(2).size(), 0, ());
}

UNIT_TEST(TimetableBuilder_ServiceCalendarAndValidity)
{
  auto b = MakeTwoLineNetwork();
  b.RemoveServiceDate(0, Date{2026, 12, 16});
  b.AddTrip("t", "S3", 0, 0, {{0, 28800, 28800, false}, {3, 29200, 29200, false}});
  Timetable const tt = b.Build();
  TEST(tt.IsActive(0, Date{2026, 12, 15}), ());
  TEST(!tt.IsActive(0, Date{2026, 12, 16}), ());
  TEST(!tt.IsActive(0, Date{2026, 12, 19}), ());
  TEST(!tt.IsActive(0, Date{2030, 1, 1}), ());
  TEST_EQUAL(tt.ValidFrom(), (Date{2026, 12, 14}), ());
  TEST_EQUAL(tt.ValidTo(), (Date{2026, 12, 18}), ());
}

UNIT_TEST(TimetableBuilder_ServiceDatesInAnyOrder)
{
  auto b = MakeTwoLineNetwork();
  b.AddServiceDate(0, Date{2026, 12, 10});
  b.RemoveServiceDate(0, Date{2026, 12, 25});
  b.AddServiceDate(0, Date{2026, 12, 25});
  b.RemoveServiceDate(0, Date{2026, 12, 1});
  auto const removedOnly = b.AddService("REMOVED");
  b.RemoveServiceDate(removedOnly, Date{2026, 12, 15});
  b.AddTrip("t", "S3", 0, 0, {{0, 28800, 28800, false}, {3, 29200, 29200, false}});
  b.AddTrip("u", "S3", 0, removedOnly, {{0, 28800, 28800, false}, {3, 29200, 29200, false}});
  Timetable const tt = b.Build();
  TEST(tt.IsActive(0, Date{2026, 12, 10}), ());
  TEST(!tt.IsActive(0, Date{2026, 12, 11}), ());
  TEST(tt.IsActive(0, Date{2026, 12, 14}), ());
  TEST(tt.IsActive(0, Date{2026, 12, 25}), ());
  TEST(!tt.IsActive(removedOnly, Date{2026, 12, 15}), ());
  TEST_EQUAL(tt.ValidFrom(), (Date{2026, 12, 10}), ());
  TEST_EQUAL(tt.ValidTo(), (Date{2026, 12, 25}), ());
}

UNIT_TEST(TimetableBuilder_ValidityEndsWithRegularService)
{
  auto b = MakeTwoLineNetwork();
  auto const main = b.AddService("MAIN");
  auto const tail = b.AddService("TAIL");
  int32_t const first = Date{2026, 12, 14}.ToDays();
  for (int32_t day = first; day < first + 14; ++day)
    b.AddServiceDate(main, Date::FromDays(day));
  for (int32_t day = first + 14; day < first + 21; ++day)
    b.AddServiceDate(tail, Date::FromDays(day));
  for (uint32_t i = 0; i < 20; ++i)
  {
    uint32_t const start = 28800 + i * 600;
    b.AddTrip("m" + std::to_string(i), "S3", 0, main, {{0, start, start, false}, {3, start + 400, start + 400, false}});
  }
  b.AddTrip("t", "S3", 0, tail, {{0, 28800, 28800, false}, {3, 29200, 29200, false}});
  Timetable const tt = b.Build();
  TEST_EQUAL(tt.ValidFrom(), (Date{2026, 12, 14}), ());
  TEST_EQUAL(tt.ValidTo(), (Date{2026, 12, 27}), ());
  TEST_EQUAL(GetDepartures(tt, {0}, Date{2026, 12, 30}, 8 * 3600).m_status, Departures::Status::Expired, ());
}
}  // namespace timetable_builder_tests
