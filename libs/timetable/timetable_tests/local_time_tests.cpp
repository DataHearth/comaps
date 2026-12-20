#include "testing/testing.hpp"

#include "timetable/local_time.hpp"

#include <string>

namespace local_time_tests
{
using namespace timetable;

int64_t Utc(Date date, uint32_t secOfDay)
{
  return int64_t{date.ToDays()} * 86400 + secOfDay;
}

// Europe/Paris around the 2027 switch to summer time.
int32_t ParisOffset(std::string const &, int64_t utcSec)
{
  return utcSec < Utc({2027, 3, 28}, 3600) ? 3600 : 7200;
}

UNIT_TEST(LocalTime_ToLocal)
{
  auto local = ToLocal(Utc({2027, 3, 28}, 3000), "Europe/Paris", ParisOffset);
  TEST_EQUAL(local.m_date, (Date{2027, 3, 28}), ());
  TEST_EQUAL(local.m_secOfDay, 6600u, ());

  local = ToLocal(Utc({2026, 12, 20}, 23 * 3600 + 1800), "Europe/Paris", ParisOffset);
  TEST_EQUAL(local.m_date, (Date{2026, 12, 21}), ());
  TEST_EQUAL(local.m_secOfDay, 1800u, ());
}

UNIT_TEST(LocalTime_ServiceTimeToUtc)
{
  int64_t const departure = ServiceTimeToUtc({2027, 3, 28}, 11400, "Europe/Paris", ParisOffset);
  TEST_EQUAL(departure, Utc({2027, 3, 28}, 4200), ());
  TEST_EQUAL(departure - Utc({2027, 3, 28}, 3000), 1200, ());
}

UNIT_TEST(LocalTime_AfterMidnight)
{
  TEST_EQUAL(ServiceTimeToUtc({2026, 12, 20}, 88200, "Europe/Paris", ParisOffset),
             Utc({2026, 12, 20}, 23 * 3600 + 1800), ());
}
}  // namespace local_time_tests
