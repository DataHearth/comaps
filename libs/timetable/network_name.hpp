#pragma once

#include <string>
#include <vector>

namespace timetable
{
// One name for a feed that lists several agencies: what most of them start with, the names themselves when
// there are at most three, else the first two and how many follow. A feed often adds an operator or two to
// its own agencies, so the first one alone is not the network.
std::string NetworkDisplayName(std::vector<std::string> const & agencyNames);
}  // namespace timetable
