#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace timetable
{
// One name for a feed that lists several agencies: what those running more than half of the routes start with,
// the names themselves when there are at most three, else the first two and how many follow. A feed often adds
// an operator or two to its own agencies, sometimes more of them than it has agencies of its own, so neither the
// first one nor the most frequent name is the network.
// |routeCounts| is parallel to |agencyNames|; when it is empty or all zeros every agency weighs the same.
std::string NetworkDisplayName(std::vector<std::string> const & agencyNames,
                               std::vector<size_t> const & routeCounts = {});
}  // namespace timetable
