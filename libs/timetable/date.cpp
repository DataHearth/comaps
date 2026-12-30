#include "timetable/date.hpp"

#include <chrono>

namespace timetable
{
namespace
{
std::chrono::year_month_day ToYmd(Date const & d)
{
  return {std::chrono::year(d.m_year), std::chrono::month(d.m_month), std::chrono::day(d.m_day)};
}

bool ParseDigits(std::string_view s, uint32_t & out)
{
  if (s.empty() || s.size() > 9)
    return false;
  out = 0;
  for (char const c : s)
  {
    if (c < '0' || c > '9')
      return false;
    out = out * 10 + (c - '0');
  }
  return true;
}
}  // namespace

int32_t Date::ToDays() const
{
  return std::chrono::sys_days(ToYmd(*this)).time_since_epoch().count();
}

Date Date::FromDays(int32_t days)
{
  std::chrono::year_month_day const ymd{std::chrono::sys_days(std::chrono::days(days))};
  return {static_cast<uint16_t>(static_cast<int>(ymd.year())), static_cast<uint8_t>(unsigned(ymd.month())),
          static_cast<uint8_t>(unsigned(ymd.day()))};
}

uint8_t Date::Weekday() const
{
  return static_cast<uint8_t>((std::chrono::weekday(std::chrono::sys_days(ToYmd(*this))).c_encoding() + 6) % 7);
}

std::string DebugPrint(Date const & date)
{
  return std::to_string(date.m_year) + '-' + std::to_string(date.m_month) + '-' + std::to_string(date.m_day);
}

std::optional<Date> ParseGtfsDate(std::string_view s)
{
  uint32_t year, month, day;
  if (s.size() != 8 || !ParseDigits(s.substr(0, 4), year) || !ParseDigits(s.substr(4, 2), month) ||
      !ParseDigits(s.substr(6, 2), day))
  {
    return std::nullopt;
  }

  Date const date{static_cast<uint16_t>(year), static_cast<uint8_t>(month), static_cast<uint8_t>(day)};
  if (month == 0 || month > 12 || day == 0 || !ToYmd(date).ok())
    return std::nullopt;
  return date;
}

std::optional<uint32_t> ParseGtfsTime(std::string_view s)
{
  auto const first = s.find(':');
  if (first == std::string_view::npos || s.size() != first + 6 || s[first + 3] != ':')
    return std::nullopt;

  uint32_t h, m, sec;
  if (!ParseDigits(s.substr(0, first), h) || !ParseDigits(s.substr(first + 1, 2), m) ||
      !ParseDigits(s.substr(first + 4, 2), sec) || m > 59 || sec > 59)
  {
    return std::nullopt;
  }
  return h * 3600 + m * 60 + sec;
}
}  // namespace timetable
