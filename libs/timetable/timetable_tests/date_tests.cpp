#include "testing/testing.hpp"

#include "timetable/date.hpp"

namespace date_tests
{
using namespace timetable;

UNIT_TEST(Date_RoundTripAndWeekday)
{
  Date const d{2026, 12, 19};
  TEST_EQUAL(Date::FromDays(d.ToDays()), d, ());
  TEST_EQUAL(d.Weekday(), 5, ());  // Saturday
  TEST_EQUAL((Date{2027, 1, 1}).ToDays() - (Date{2026, 12, 31}).ToDays(), 1, ());
  TEST_EQUAL((Date{2028, 3, 1}).ToDays() - (Date{2028, 2, 28}).ToDays(), 2, ());
}

UNIT_TEST(Date_ParseGtfsDate)
{
  TEST_EQUAL(*ParseGtfsDate("20261219"), (Date{2026, 12, 19}), ());
  TEST(!ParseGtfsDate("2026-12-19"), ());
  TEST(!ParseGtfsDate("20261340"), ());
  TEST(!ParseGtfsDate(""), ());
}

UNIT_TEST(Date_ParseGtfsTime)
{
  TEST_EQUAL(*ParseGtfsTime("07:05:00"), 25500, ());
  TEST_EQUAL(*ParseGtfsTime("7:05:00"), 25500, ());
  TEST_EQUAL(*ParseGtfsTime("25:10:30"), 90630, ());
  TEST(!ParseGtfsTime(""), ());
  TEST(!ParseGtfsTime("07:61:00"), ());
  TEST(!ParseGtfsTime("abc"), ());
}
}  // namespace date_tests
