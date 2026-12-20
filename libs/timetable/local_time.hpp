#pragma once

#include "timetable/date.hpp"

#include <cstdint>
#include <functional>
#include <string>

namespace timetable
{
// Offset from UTC in seconds of |timezone| (an IANA id) at |utcSec|. Implementations return the offset of the
// device for an unknown or empty id.
using UtcOffsetFn = std::function<int32_t(std::string const & timezone, int64_t utcSec)>;

struct LocalInstant
{
  Date m_date;
  uint32_t m_secOfDay;
};

LocalInstant ToLocal(int64_t utcSec, std::string const & timezone, UtcOffsetFn const & offset);
// GTFS times count from noon minus 12 h of the service day, in the network's timezone.
int64_t ServiceTimeToUtc(Date serviceDate, uint32_t secOfServiceDay, std::string const & timezone,
                         UtcOffsetFn const & offset);
}  // namespace timetable
