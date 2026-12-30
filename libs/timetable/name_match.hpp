#pragma once

#include <string_view>

namespace timetable
{
// True when both names are non-empty after normalization and every word of one is a word of the other.
// Normalization: lower case, accents removed, punctuation as separator, the words
// "de du des la le les l d a au aux en et" dropped, and these abbreviations expanded:
// st→saint, ste→sainte, ch→chemin, av→avenue, ctre→centre, cial→commercial, lot→lotissement, pl→place, rte→route.
bool AreNamesCompatible(std::string_view a, std::string_view b);
}  // namespace timetable
