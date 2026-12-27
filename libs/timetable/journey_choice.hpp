#pragma once

#include "timetable/journey.hpp"
#include "timetable/journey_search.hpp"

#include <cstddef>
#include <functional>
#include <vector>

namespace timetable
{
// The |count| journeys to offer, sorted by departure. The one that arrives first, or leaves last for ArriveBy, is
// always there. Journeys that take the same lines are offered together, wherever one gets on or off, only when there
// are not enough different ones: first those on other trips, then those from or to other stops of the same trips.
// |sources| are those that the networks of the rides refer to.
// Those for which |isLastResort| holds only take the places left by the others, by the same rules, unless they beat all
// of them on time. The best of the others has a place too, from two places on.
std::vector<Journey> ChooseJourneys(std::vector<Journey> candidates, JourneyTime::Kind kind,
                                    std::vector<JourneySource> const & sources, size_t count = 3,
                                    std::function<bool(Journey const &)> const & isLastResort = {});
}  // namespace timetable
