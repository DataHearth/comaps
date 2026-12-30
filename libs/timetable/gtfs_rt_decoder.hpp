#pragma once

#include "timetable/realtime.hpp"

#include <optional>
#include <string_view>

namespace timetable
{
// Trip updates and alerts of a GTFS-RT FeedMessage; vehicle positions are left out.
// nullopt when |bytes| is not a complete protocol buffers message, or has no header, which the format requires: an
// empty body must not pass for a feed with nothing to report.
std::optional<RtFeed> DecodeGtfsRt(std::string_view bytes);
}  // namespace timetable
