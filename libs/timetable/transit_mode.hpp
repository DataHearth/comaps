#pragma once

#include <cstdint>
#include <string>

namespace timetable
{
enum class Mode : uint8_t
{
  Bus,
  Tram,
  Metro,
  Rail,
  Ferry,
  AerialLift,
  Funicular,
  Other
};

// One bit per Mode.
using Modes = uint8_t;
inline constexpr Modes kAllModes = 0xFF;

constexpr Modes ModeBit(Mode mode)
{
  return static_cast<Modes>(1u << static_cast<uint8_t>(mode));
}

constexpr bool Has(Modes modes, Mode mode)
{
  return (modes & ModeBit(mode)) != 0;
}

// Basic GTFS route_type values and the extended ones of the Google Transit reference.
Mode ModeOfRouteType(uint16_t routeType);

std::string DebugPrint(Mode mode);
}  // namespace timetable
