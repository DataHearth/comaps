#pragma once

#include "timetable/journey.hpp"
#include "timetable/journey_search.hpp"
#include "timetable/stop_links.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace timetable
{
enum class JourneyBreak : uint8_t
{
  None,
  MissedConnection,
  Cancelled
};

std::string DebugPrint(JourneyBreak journeyBreak);

// Refreshes the times and marks of |journey|, and says whether it still holds. Cancelled wins over MissedConnection.
// The times are those that JourneySearch would give with the same |sources|. A ride that does not run, or not from or
// to its stops, goes back to its scheduled times. |links| is built on the timetables of |sources|, in the same order.
// A journey that names a trip or a stop they do not have is Cancelled and left as it is.
JourneyBreak RecheckJourney(Journey & journey, std::vector<JourneySource> const & sources, StopLinks const & links);

// What is left between the rides |i| - 1 and |i| once ready to board. Negative: the connection is missed. nullopt: the
// operator forbids it.
std::optional<int64_t> SpareSec(Journey const & journey, size_t i, std::vector<JourneySource> const & sources,
                                StopLinks const & links);

// Sets the departure and the arrival of |journey| from its rides and its walks. Without rides they stay as they are.
void UpdateEnds(Journey & journey);
}  // namespace timetable
