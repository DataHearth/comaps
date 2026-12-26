#include "timetable/realtime_policy.hpp"

#include <algorithm>

namespace timetable
{
std::optional<uint32_t> RefreshIntervalSec(uint64_t sizeBytes, Connection connection, RefreshPolicy policy)
{
  if (!policy.m_enabled)
    return std::nullopt;
  if (sizeBytes <= kHeavyFeedBytes || !policy.m_saveData)
    return kLightRefreshSec;
  // A connection of unknown kind (VPN, Ethernet) is spared like mobile data.
  if (connection == Connection::Wifi)
    return kHeavyWifiRefreshSec;
  return std::nullopt;
}

uint32_t RetryDelaySec(uint32_t intervalSec, uint32_t doublings)
{
  uint32_t delay = intervalSec;
  for (uint32_t i = 0; i < doublings && delay > 0 && delay < kMaxRetrySec; ++i)
    delay *= 2;
  return std::max(intervalSec, std::min(delay, kMaxRetrySec));
}

bool IsFresh(int64_t feedTimestampUtc, int64_t nowUtc)
{
  // Not the difference, which can overflow: a feed may give any number.
  return feedTimestampUtc >= nowUtc - kFeedMaxAgeSec;
}

std::string DebugPrint(Connection connection)
{
  switch (connection)
  {
  case Connection::None: return "None";
  case Connection::Wifi: return "Wifi";
  case Connection::Mobile: return "Mobile";
  }
  return {};
}
}  // namespace timetable
