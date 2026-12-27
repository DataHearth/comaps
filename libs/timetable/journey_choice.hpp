#pragma once

#include "timetable/journey.hpp"
#include "timetable/journey_search.hpp"

#include <cstddef>
#include <vector>

namespace timetable
{
// The |count| journeys to offer, sorted by departure. The one that arrives first, or leaves last for ArriveBy, is
// always there. Journeys that take the same lines are offered together, wherever one gets on or off, only when there
// are not enough different ones: first those on other trips, then those from or to other stops of the same trips.
// |sources| are those that the networks of the rides refer to.
std::vector<Journey> ChooseJourneys(std::vector<Journey> candidates, JourneyTime::Kind kind,
                                    std::vector<JourneySource> const & sources, size_t count = 3);
}  // namespace timetable
