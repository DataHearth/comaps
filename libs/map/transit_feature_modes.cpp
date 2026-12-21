#include "map/transit_feature_modes.hpp"

#include "indexer/classificator.hpp"
#include "indexer/feature_data.hpp"

#include <utility>
#include <vector>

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
