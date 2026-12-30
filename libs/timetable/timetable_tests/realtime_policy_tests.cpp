#include "testing/testing.hpp"

#include "timetable/realtime_policy.hpp"

#include <cstdint>
#include <limits>
#include <optional>

namespace realtime_policy_tests
{
using namespace timetable;

uint64_t constexpr kLight = kSmallFeedBytes;
uint64_t constexpr kMedium = kSmallFeedBytes + 1;
uint64_t constexpr kHeavy = kHeavyFeedBytes + 1;

UNIT_TEST(Policy_RefreshInterval)
{
  RefreshPolicy const saving;
  RefreshPolicy const unlimited{.m_enabled = true, .m_saveData = false};
  RefreshPolicy const disabled{.m_enabled = false, .m_saveData = true};

  for (auto const connection : {Connection::None, Connection::Wifi, Connection::Mobile})
    TEST_EQUAL(RefreshIntervalSec(kLight, connection, saving), std::optional<uint32_t>(30), (connection));

  TEST_EQUAL(RefreshIntervalSec(kHeavy, Connection::Wifi, saving), std::optional<uint32_t>(120), ());
  TEST_EQUAL(RefreshIntervalSec(kHeavy, Connection::Mobile, saving), std::nullopt, ());
  TEST_EQUAL(RefreshIntervalSec(kHeavy, Connection::None, saving), std::nullopt, ());
  TEST_EQUAL(RefreshIntervalSec(kHeavy, Connection::Mobile, unlimited), std::optional<uint32_t>(30), ());
  TEST_EQUAL(RefreshIntervalSec(kHeavy, Connection::Wifi, unlimited), std::optional<uint32_t>(30), ());
  for (auto const size : {kMedium, kHeavyFeedBytes})
  {
    TEST_EQUAL(RefreshIntervalSec(size, Connection::Wifi, saving), std::optional<uint32_t>(30), (size));
    for (auto const connection : {Connection::None, Connection::Mobile})
    {
      TEST_EQUAL(RefreshIntervalSec(size, connection, saving), std::optional<uint32_t>(120), (size, connection));
      TEST_EQUAL(RefreshIntervalSec(size, connection, unlimited), std::optional<uint32_t>(30), (size, connection));
    }
  }
  TEST_EQUAL(RefreshIntervalSec(0, Connection::Mobile, saving), std::optional<uint32_t>(30), ());

  for (auto const connection : {Connection::None, Connection::Wifi, Connection::Mobile})
  {
    for (auto const size : {uint64_t{0}, kLight, kMedium, kHeavy})
    {
      TEST_EQUAL(RefreshIntervalSec(size, connection, disabled), std::nullopt, (size, connection));
      TEST_EQUAL(RefreshIntervalSec(size, connection, {.m_enabled = false, .m_saveData = false}), std::nullopt,
                 (size, connection));
    }
  }
}

UNIT_TEST(Policy_RetryDelay)
{
  TEST_EQUAL(RetryDelaySec(30, 0), 30, ());
  TEST_EQUAL(RetryDelaySec(30, 1), 60, ());
  TEST_EQUAL(RetryDelaySec(30, 2), 120, ());
  TEST_EQUAL(RetryDelaySec(30, 4), 300, ());
  TEST_EQUAL(RetryDelaySec(30, 30), 300, ());
  TEST_EQUAL(RetryDelaySec(30, 1000), 300, ());
  TEST_EQUAL(RetryDelaySec(120, 2), 300, ());
}

UNIT_TEST(Policy_IsFresh)
{
  int64_t constexpr kNow = 1'800'000'000;
  TEST(IsFresh(kNow - 300, kNow), ());
  TEST(!IsFresh(kNow - 301, kNow), ());
  TEST(IsFresh(kNow + 20, kNow), ());
  TEST(IsFresh(kNow, kNow), ());
  // Any number may come from the feed.
  TEST(!IsFresh(std::numeric_limits<int64_t>::min(), kNow), ());
  TEST(IsFresh(std::numeric_limits<int64_t>::max(), kNow), ());
}
}  // namespace realtime_policy_tests
