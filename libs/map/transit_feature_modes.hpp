#pragma once

#include "timetable/transit_mode.hpp"

namespace feature
{
class TypesHolder;
}  // namespace feature

// Modes of the public transport serving a stop or station of the map, from its OSM types; every mode when its types
// do not tell.
timetable::Modes TransitModesOf(feature::TypesHolder const & types);
