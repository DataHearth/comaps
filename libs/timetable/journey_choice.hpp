#pragma once

#include "timetable/journey.hpp"
#include "timetable/journey_search.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace timetable
{
// The |count| journeys to offer, sorted by departure. The one that arrives first, or leaves last for ArriveBy, is
// always there. Left out: a journey that costs more than another one that leaves no earlier and arrives no later. The
// cost is the duration, plus five minutes per ride and one per minute of walk. Journeys that take the same lines are
// offered together, wherever one gets on or off, only when there are not enough different ones within half an hour of
// the best one, penalties included: first those on other trips, then those from or to other stops of the same trips.
// |sources| are those that the networks of the rides refer to. Those for which |isLastResort| holds only take the
// places left by the others, by the same rules, unless they beat all of them on time. The best of the others has a
// place too, from two places on.
std::vector<Journey> ChooseJourneys(std::vector<Journey> candidates, JourneyTime::Kind kind,
                                    std::vector<JourneySource> const & sources, size_t count = 3,
                                    std::function<bool(Journey const &)> const & isLastResort = {});

// The |maxCount| journeys that come next for who goes through all of them: by departure, or for ArriveBy from the
// latest arrival, whatever lines they take. What costs more than another one is left out as above. Only the best of
// those on the same trips is there, and those for which |isLastResort| holds only fill the first |minCount| places.
// Sorted by departure.
std::vector<Journey> ChooseNextJourneys(std::vector<Journey> candidates, JourneyTime::Kind kind, size_t minCount,
                                        size_t maxCount,
                                        std::function<bool(Journey const &)> const & isLastResort = {});

// In seconds. Of two journeys, the one that leaves no later and arrives no earlier is only offered when it costs no
// more.
int64_t CostOf(Journey const & journey);

// Wherever one gets on or off.
bool TakeSameTrips(Journey const & a, Journey const & b);

// Leaves out the ones that another one equals or betters on all of departure, arrival, rides and walk. Sorted by
// departure. For journeys that are not complete: one that costs less may only be earlier for the same next ride.
std::vector<Journey> LeaveOutDominated(std::vector<Journey> journeys);
}  // namespace timetable
