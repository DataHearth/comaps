#include "map/transit_feature_modes.hpp"

#include "indexer/classificator.hpp"
#include "indexer/feature_data.hpp"
#include "indexer/ftypes_matcher.hpp"

#include "base/assert.hpp"

#include <algorithm>
#include <utility>
#include <vector>

std::string DebugPrint(TransitPlace place)
{
  switch (place)
  {
  case TransitPlace::None: return "None";
  case TransitPlace::Stop: return "Stop";
  case TransitPlace::Station: return "Station";
  }
  UNREACHABLE();
}

TransitPlace TransitPlaceOf(feature::TypesHolder const & types)
{
  // An entrance takes the departures of its station, whose platforms lie some way off.
  static uint32_t const kAerialwayStation = classif().GetTypeByPath({"aerialway", "station"});
  static uint32_t const kSubwayEntrance = classif().GetTypeByPath({"railway", "subway_entrance"});
  bool const otherStation = std::ranges::any_of(types, [](uint32_t type)
  {
    uint32_t const twoLevels = ftype::Trunc(type, 2);
    return twoLevels == kAerialwayStation || twoLevels == kSubwayEntrance;
  });

  // IsRailwayStationChecker compares types truncated to two levels, so it also covers railway-station-subway.
  if (otherStation || ftypes::IsRailwayStationChecker::Instance()(types))
    return TransitPlace::Station;
  if (ftypes::IsPublicTransportStopChecker::Instance()(types))
    return TransitPlace::Stop;
  return TransitPlace::None;
}

timetable::Modes TransitModesOf(feature::TypesHolder const & types)
{
  using timetable::Mode;
  using timetable::ModeBit;
  static timetable::Modes constexpr kRailBound =
      ModeBit(Mode::Rail) | ModeBit(Mode::Metro) | ModeBit(Mode::Tram) | ModeBit(Mode::Funicular);

  // A type takes the modes of the first entry it falls under, so the more specific paths come first.
  static std::vector<std::pair<uint32_t, timetable::Modes>> const kModesByType = []
  {
    Classificator const & c = classif();
    return std::vector<std::pair<uint32_t, timetable::Modes>>{
        {c.GetTypeByPath({"railway", "station", "subway"}), ModeBit(Mode::Metro)},
        {c.GetTypeByPath({"railway", "station", "monorail"}), ModeBit(Mode::Metro)},
        {c.GetTypeByPath({"railway", "station", "light_rail"}), ModeBit(Mode::Tram) | ModeBit(Mode::Metro)},
        {c.GetTypeByPath({"railway", "station", "funicular"}), ModeBit(Mode::Funicular)},
        // Many metro and tram stations are mapped without their kind.
        {c.GetTypeByPath({"railway", "station"}), kRailBound},
        {c.GetTypeByPath({"building", "train_station"}), kRailBound},
        {c.GetTypeByPath({"railway", "halt"}), kRailBound},
        {c.GetTypeByPath({"railway", "tram_stop"}), ModeBit(Mode::Tram)},
        {c.GetTypeByPath({"highway", "bus_stop"}), ModeBit(Mode::Bus)},
        {c.GetTypeByPath({"amenity", "bus_station"}), ModeBit(Mode::Bus)},
        {c.GetTypeByPath({"amenity", "ferry_terminal"}), ModeBit(Mode::Ferry)},
        {c.GetTypeByPath({"aerialway", "station"}), ModeBit(Mode::AerialLift)},
        {c.GetTypeByPath({"railway", "subway_entrance"}), ModeBit(Mode::Metro)},
    };
  }();

  timetable::Modes modes = 0;
  for (uint32_t const type : types)
  {
    for (auto const & [pathType, pathModes] : kModesByType)
    {
      if (ftype::Trunc(type, ftype::GetLevel(pathType)) == pathType)
      {
        modes |= pathModes;
        break;
      }
    }
  }
  return modes == 0 ? timetable::kAllModes : modes;
}
