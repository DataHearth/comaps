#pragma once

#include "timetable/realtime.hpp"
#include "timetable/realtime_feed.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace timetable
{
// SIRI-Lite answer, XML or JSON, told apart by the first non-blank byte.
// nullopt unless |body| is a whole document that carries a delivery, and when it reports an error and nothing else.
std::optional<RtFeed> DecodeSiri(std::string_view body);
// Streams XML in 64 KiB chunks; the file is never held as one string. JSON is loaded whole.
std::optional<RtFeed> DecodeSiriFile(std::string const & path);
// Dispatches on the spec; GTFS-RT files are read whole.
std::optional<RtFeed> DecodeFeedFile(RealtimeFeed::Spec spec, std::string const & path);
}  // namespace timetable
