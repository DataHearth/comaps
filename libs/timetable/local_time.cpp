#include "timetable/local_time.hpp"

namespace timetable
{
namespace
{
int64_t constexpr kSecPerDay = 24 * 3600;
int64_t constexpr kHalfDay = 12 * 3600;
}  // namespace

LocalInstant ToLocal(int64_t utcSec, std::string const & timezone, UtcOffsetFn const & offset)
{
  int64_t const local = utcSec + offset(timezone, utcSec);
  int64_t days = local / kSecPerDay;
  int64_t sec = local % kSecPerDay;
  if (sec < 0)
  {
    sec += kSecPerDay;
    --days;
  }
  return {Date::FromDays(static_cast<int32_t>(days)), static_cast<uint32_t>(sec)};
}

int64_t ServiceTimeToUtc(Date serviceDate, uint32_t secOfServiceDay, std::string const & timezone,
                         UtcOffsetFn const & offset)
{
  int64_t const noonUtc = int64_t{serviceDate.ToDays()} * kSecPerDay + kHalfDay;
  int64_t const noonLocal = noonUtc - offset(timezone, noonUtc);
  return noonLocal - kHalfDay + secOfServiceDay;
}
}  // namespace timetable
