#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace timetable
{
uint64_t constexpr kSmallFeedBytes = 100 * 1024;
uint64_t constexpr kHeavyFeedBytes = 2 * 1024 * 1024;
uint32_t constexpr kLightRefreshSec = 30;
uint32_t constexpr kSavingRefreshSec = 120;
uint32_t constexpr kMaxRetrySec = 300;
int64_t constexpr kFeedMaxAgeSec = 300;

enum class Connection : uint8_t
{
  None,
  Wifi,
  Mobile
};

struct RefreshPolicy
{
  bool m_enabled = true;
  bool m_saveData = true;
  bool operator==(RefreshPolicy const &) const = default;
};

// Seconds between two automatic downloads; nullopt: only when the user asks. |sizeBytes| 0: unknown, counts as light.
std::optional<uint32_t> RefreshIntervalSec(uint64_t sizeBytes, Connection connection, RefreshPolicy policy);
// |intervalSec| doubled |doublings| times, at most kMaxRetrySec, never below |intervalSec|.
// The caller passes the consecutive failures minus one: the first retry waits the plain interval.
uint32_t RetryDelaySec(uint32_t intervalSec, uint32_t doublings);
bool IsFresh(int64_t feedTimestampUtc, int64_t nowUtc);

std::string DebugPrint(Connection connection);
}  // namespace timetable
