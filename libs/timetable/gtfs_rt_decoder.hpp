#pragma once

#include "timetable/realtime.hpp"

#include <optional>
#include <string_view>

namespace timetable
{
// Trip updates and alerts of a GTFS-RT FeedMessage; vehicle positions are left out.
// nullopt when |bytes| is not a complete protocol buffers message.
std::optional<RtFeed> DecodeGtfsRt(std::string_view bytes);
}  // namespace timetable
