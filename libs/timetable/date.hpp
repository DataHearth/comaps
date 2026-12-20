#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace timetable
{
struct Date
{
  uint16_t m_year = 0;
  uint8_t m_month = 0;
  uint8_t m_day = 0;

  // Days since 1970-01-01.
  int32_t ToDays() const;
  static Date FromDays(int32_t days);
  // 0 = Monday ... 6 = Sunday.
  uint8_t Weekday() const;

  auto operator<=>(Date const &) const = default;
};

std::string DebugPrint(Date const & date);

// "20261219" -> Date. nullopt if the text is not a valid date.
std::optional<Date> ParseGtfsDate(std::string_view s);
// "7:05:00", "25:10:00" -> seconds since the start of the service day. nullopt if empty or invalid.
std::optional<uint32_t> ParseGtfsTime(std::string_view s);
}  // namespace timetable
