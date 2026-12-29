#include "timetable/transit_mode.hpp"

#include "base/assert.hpp"

namespace timetable
{
Mode ModeOfRouteType(uint16_t routeType)
{
  switch (routeType)
  {
  case 0:
  case 5: return Mode::Tram;
  case 1:
  case 12: return Mode::Metro;
  case 2: return Mode::Rail;
  case 3:
  case 11: return Mode::Bus;
  case 4: return Mode::Ferry;
  case 6: return Mode::AerialLift;
  case 7: return Mode::Funicular;
  }
  switch (routeType / 100)
  {
  case 1: return Mode::Rail;
  case 2:
  case 7:
  case 8: return Mode::Bus;
  case 4: return Mode::Metro;
  case 9: return Mode::Tram;
  case 10:
  case 12: return Mode::Ferry;
  case 13: return Mode::AerialLift;
  case 14: return Mode::Funicular;
  }
  return Mode::Other;
}

std::string_view SymbolOf(Mode mode)
{
  switch (mode)
  {
  case Mode::Bus: return "🚌";
  case Mode::Tram: return "🚊";
  case Mode::Metro: return "🚇";
  case Mode::Rail: return "🚆";
  case Mode::Ferry: return "⛴";
  case Mode::AerialLift: return "🚡";
  case Mode::Funicular: return "🚞";
  case Mode::Other: return "🚏";
  }
  UNREACHABLE();
}

std::string DebugPrint(Mode mode)
{
  switch (mode)
  {
  case Mode::Bus: return "Bus";
  case Mode::Tram: return "Tram";
  case Mode::Metro: return "Metro";
  case Mode::Rail: return "Rail";
  case Mode::Ferry: return "Ferry";
  case Mode::AerialLift: return "AerialLift";
  case Mode::Funicular: return "Funicular";
  case Mode::Other: return "Other";
  }
  UNREACHABLE();
}
}  // namespace timetable
