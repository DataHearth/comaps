#pragma once

#include "timetable/timetable.hpp"

#include <cstdint>
#include <string>

namespace timetable
{
inline constexpr uint32_t kTimetableFormatVersion = 2;

void Serialize(Timetable const & tt, Writer & writer);

enum class LoadStatus
{
  Ok,
  BadMagic,
  UnsupportedVersion,
  Corrupted
};

std::string DebugPrint(LoadStatus status);

// Also reads version 1, which had none of the drop-off and phone marks, approximate times, transfers and shapes.
LoadStatus Deserialize(Reader const & reader, Timetable & out);

// Closing a file only hands its data to the OS: without a sync, a power cut after renaming it can leave an empty
// file under the final name.
bool SyncToDisk(std::string const & path);

// Writes to "<path>.tmp", then renames onto |path|. Returns false on failure, |path| is then intact.
bool SaveAtomically(Timetable const & tt, std::string const & path);
LoadStatus LoadFromFile(std::string const & path, Timetable & out);
}  // namespace timetable
