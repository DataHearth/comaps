#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace timetable
{
namespace tests_support
{
// Protocol buffers wire format, to compose GTFS-RT feeds field by field.
inline std::string Varint(uint64_t value)
{
  std::string bytes;
  while (value >= 0x80)
  {
    bytes += static_cast<char>((value & 0x7F) | 0x80);
    value >>= 7;
  }
  bytes += static_cast<char>(value);
  return bytes;
}

inline std::string Field(uint32_t number, uint64_t value)
{
  return Varint(uint64_t{number} << 3) + Varint(value);
}

inline std::string Field(uint32_t number, std::string_view bytes)
{
  return Varint(uint64_t{number} << 3 | 2) + Varint(bytes.size()) + std::string(bytes);
}
}  // namespace tests_support
}  // namespace timetable
