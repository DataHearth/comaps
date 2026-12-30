#pragma once

#include "timetable/transit_mode.hpp"

namespace feature
{
class TypesHolder;
}  // namespace feature

#include <string>

// Whether the place page of a map object shows departures: a stop matches the networks' stops by distance and
// name, a station takes every stop around it because its platforms can lie some way off.
enum class TransitPlace
{
  None,
  Stop,
  Station
};

std::string DebugPrint(TransitPlace place);

TransitPlace TransitPlaceOf(feature::TypesHolder const & types);

// Modes of the public transport serving a stop or station of the map, from its OSM types; every mode when its types
// do not tell.
timetable::Modes TransitModesOf(feature::TypesHolder const & types);
