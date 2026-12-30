#include "testing/testing.hpp"

#include "map/transit_realtime.hpp"

#include "timetable/realtime_feed.hpp"
#include "timetable/realtime_fetcher.hpp"
#include "timetable/realtime_policy.hpp"
#include "timetable/timetable_tests_support/fake_realtime_fetcher.hpp"
#include "timetable/timetable_tests_support/realtime_bytes.hpp"

#include "platform/platform.hpp"

#include "base/file_name_utils.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace transit_realtime_tests
{
using timetable::Connection;
using timetable::RealtimeFeed;
using timetable::tests_support::FakeRealtimeFetcher;
using timetable::tests_support::Field;
using Access = RealtimeFeed::Access;
using KeyState = TransitRealtime::KeyState;
using Watched = TransitRealtime::Watched;

std::string const kUrl = "https://rt.example.org/secret/path/trip-updates.pb?token=hidden";
std::string const kOtherUrl = "https://rt.example.org/other.pb";
uint64_t constexpr kHeavySize = 3 * 1024 * 1024;
int64_t constexpr kStartUtc = 1'800'000'000;
std::string const kHtml = "<!DOCTYPE html><html><body>Service unavailable</body></html>";

// A GTFS-RT feed that delays T1 by two minutes at A. |timestampUtc| 0: no header timestamp.
std::string DelayFeed(int64_t timestampUtc = 0, size_t padding = 0)
{
  std::string header = Field(1, "2.0");
  if (timestampUtc != 0)
    header += Field(3, static_cast<uint64_t>(timestampUtc));
  auto const stop = Field(4, "A") + Field(3, Field(1, uint64_t{120}));
  auto const tripUpdate = Field(1, Field(1, "T1")) + Field(2, stop);
  auto bytes = Field(1, header) + Field(2, Field(1, "e") + Field(3, tripUpdate));
  if (padding != 0)
    bytes += Field(99, std::string(padding, 'x'));
  return bytes;
}

// What a heavy feed answers: the size of the last answer takes over the one of the directory.
std::string HeavyFeed()
{
  return DelayFeed(0 /* timestampUtc */, kHeavySize);
}

RealtimeFeed Feed(std::string url, uint64_t size = 0, Access access = Access::Open)
{
  RealtimeFeed feed;
  feed.m_url = std::move(url);
  feed.m_size = size;
  feed.m_access = access;
  return feed;
}

// The clock also holds the tasks given to Env::m_runLater, so that only the timer of the object under test can
// start a request when the time moves.
class Fixture
{
public:
  Fixture() : m_dir(GetPlatform().TmpPathForFile("transit_realtime_tests/"))
  {
    std::filesystem::remove_all(m_dir);
    Create();
  }

  ~Fixture()
  {
    m_rt.reset();
    std::filesystem::remove_all(m_dir);
  }

  // Replaces the object by a new one on the same directory.
  void Create()
  {
    m_rt.reset();
    m_tasks.clear();
    TransitRealtime::Env env;
    env.m_nowUtc = [this] { return m_nowUtc; };
    env.m_connection = [this] { return m_connection; };
    env.m_runLater = [this](uint32_t delaySec, std::function<void()> task)
    { m_tasks.push_back({m_nowUtc + delaySec, m_nextOrder++, std::move(task)}); };
    m_rt = std::make_unique<TransitRealtime>(m_dir, m_fetcher, std::move(env), [this]
    {
      ++m_changes;
      if (m_waiting)
        testing::StopEventLoop();
    });
  }

  TransitRealtime & Rt() { return *m_rt; }

  // Runs the gui loop until no download is in progress.
  void Settle()
  {
    WaitUntil([this] { return m_rt->IsIdleForTesting(); });
  }

  // Looks at |isDone| after every change.
  void WaitUntil(std::function<bool()> const & isDone)
  {
    while (!isDone())
    {
      m_waiting = true;
      testing::RunEventLoop();
      m_waiting = false;
    }
  }

  void Watch(std::vector<Watched> networks)
  {
    m_rt->Watch(std::move(networks));
    Settle();
  }

  // Moves the clock and runs, in order, the delayed tasks that come due; each download they start ends at the
  // time of the task.
  void Advance(int64_t sec)
  {
    int64_t const target = m_nowUtc + sec;
    for (;;)
    {
      auto const next = std::min_element(m_tasks.begin(), m_tasks.end(), [](Task const & a, Task const & b)
      { return std::pair(a.m_atUtc, a.m_order) < std::pair(b.m_atUtc, b.m_order); });
      if (next == m_tasks.end() || next->m_atUtc > target)
        break;
      auto const task = std::move(*next);
      m_tasks.erase(next);
      m_nowUtc = task.m_atUtc;
      task.m_task();
      Settle();
    }
    m_nowUtc = target;
  }

  int Gets(std::string const & url = kUrl)
  {
    std::lock_guard lock(m_fetcher.m_mutex);
    return m_fetcher.m_gets[url];
  }

  timetable::RealtimeKey SentKey(std::string const & url)
  {
    std::lock_guard lock(m_fetcher.m_mutex);
    return m_fetcher.m_keys[url];
  }

  void Serve(std::string const & url, int status, std::string body)
  {
    std::lock_guard lock(m_fetcher.m_mutex);
    m_fetcher.m_remotes[url] = {status, std::move(body)};
  }

  size_t PendingTasks() const { return m_tasks.size(); }

  int64_t NextTaskInSec() const
  {
    TEST(!m_tasks.empty(), ());
    int64_t next = m_tasks.front().m_atUtc;
    for (auto const & task : m_tasks)
      next = std::min(next, task.m_atUtc);
    return next - m_nowUtc;
  }

  std::string const m_dir;
  FakeRealtimeFetcher m_fetcher;
  Connection m_connection = Connection::Wifi;
  int64_t m_nowUtc = kStartUtc;
  int m_changes = 0;

private:
  struct Task
  {
    int64_t m_atUtc;
    uint64_t m_order;
    std::function<void()> m_task;
  };

  Platform::ThreadRunner m_runner;
  std::vector<Task> m_tasks;
  uint64_t m_nextOrder = 0;
  bool m_waiting = false;
  std::unique_ptr<TransitRealtime> m_rt;
};

Watched const kLight = {"tisseo", {Feed(kUrl)}};
Watched const kHeavy = {"sncf", {Feed(kUrl, kHeavySize)}};

UNIT_TEST(TransitRealtime_NothingWithoutWatch)
{
  Fixture f;
  f.Serve(kUrl, 200, DelayFeed());

  f.Rt().Tick();
  f.Settle();
  TEST_EQUAL(f.Gets(), 0, ());
  TEST_EQUAL(f.PendingTasks(), 0, ());

  f.Watch({kLight});
  TEST_EQUAL(f.Gets(), 1, ());

  f.Watch({});
  f.Rt().Tick();
  f.Settle();
  f.Advance(600);
  TEST_EQUAL(f.Gets(), 1, ());
}

UNIT_TEST(TransitRealtime_DisabledDownloadsNothing)
{
  Fixture f;
  f.Serve(kUrl, 200, HeavyFeed());
  f.Rt().SetPolicy({false /* enabled */, true /* saveData */});

  f.Watch({kHeavy});
  f.Rt().RefreshNow();
  f.Settle();
  f.Advance(600);
  TEST_EQUAL(f.Gets(), 0, ());
  auto const state = f.Rt().Get(kHeavy);
  TEST(state.m_fresh.empty(), ());
  TEST(!state.m_manual, ("nothing to refresh by hand either"));

  f.Rt().SetPolicy({true, true});
  f.Settle();
  TEST_EQUAL(f.Gets(), 1, ());
}

UNIT_TEST(TransitRealtime_LightFeedEvery30s)
{
  Fixture f;
  f.Serve(kUrl, 200, DelayFeed());

  f.Watch({kLight});
  TEST_EQUAL(f.Gets(), 1, ());
  TEST(!f.Rt().Get(kLight).m_manual, ());
  f.Advance(29);
  TEST_EQUAL(f.Gets(), 1, ());
  f.Advance(1);
  TEST_EQUAL(f.Gets(), 2, ());
  f.Advance(30);
  TEST_EQUAL(f.Gets(), 3, ());
}

UNIT_TEST(TransitRealtime_HeavyFeedOnWifiEvery2Min)
{
  Fixture f;
  f.Serve(kUrl, 200, HeavyFeed());

  f.Watch({kHeavy});
  TEST_EQUAL(f.Gets(), 1, ());
  f.Advance(119);
  TEST_EQUAL(f.Gets(), 1, ());
  f.Advance(1);
  TEST_EQUAL(f.Gets(), 2, ());
}

UNIT_TEST(TransitRealtime_HeavyFeedOnMobileIsManual)
{
  Fixture f;
  f.Serve(kUrl, 200, HeavyFeed());
  f.m_connection = Connection::Mobile;

  f.Watch({kHeavy});
  f.Advance(300);
  TEST_EQUAL(f.Gets(), 0, ());
  TEST(f.Rt().Get(kHeavy).m_manual, ());
  TEST_EQUAL(f.Rt().Get(kHeavy).m_manualAtUtc, 0, ());

  f.Rt().RefreshNow();
  f.Settle();
  TEST_EQUAL(f.Gets(), 1, ());
  TEST(f.Rt().Get(kHeavy).m_manual, ());
  TEST_EQUAL(f.Rt().Get(kHeavy).m_manualAtUtc, f.m_nowUtc, ());
  TEST_EQUAL(f.Rt().Get(kHeavy).m_fresh.size(), 1, ());
  f.Advance(300);
  TEST_EQUAL(f.Gets(), 1, ());

  f.Rt().SetPolicy({true /* enabled */, false /* saveData */});
  f.Settle();
  TEST_EQUAL(f.Gets(), 2, ("the 30 s of the new interval are long past"));
  TEST(!f.Rt().Get(kHeavy).m_manual, ());
  f.Advance(29);
  TEST_EQUAL(f.Gets(), 2, ());
  f.Advance(1);
  TEST_EQUAL(f.Gets(), 3, ());
}

UNIT_TEST(TransitRealtime_MediumFeedOnMobileEvery2Min)
{
  Fixture f;
  f.Serve(kUrl, 200, DelayFeed(0 /* timestampUtc */, 400 * 1024));
  f.m_connection = Connection::Mobile;

  f.Watch({kLight});
  TEST_EQUAL(f.Gets(), 1, ("nothing says its size yet"));
  f.Advance(119);
  TEST_EQUAL(f.Gets(), 1, ());
  TEST(!f.Rt().Get(kLight).m_manual, ());
  TEST_EQUAL(f.Rt().Get(kLight).m_fresh.size(), 1, ());
  f.Advance(1);
  TEST_EQUAL(f.Gets(), 2, ());

  // The estimates must not grow too old meanwhile.
  f.Serve(kUrl, 500, {});
  f.Advance(120);
  TEST_EQUAL(f.Gets(), 3, ());
  f.Serve(kUrl, 200, DelayFeed(0 /* timestampUtc */, 400 * 1024));
  f.Advance(30);
  TEST_EQUAL(f.Gets(), 4, ());
  f.Advance(119);
  TEST_EQUAL(f.Gets(), 4, ());

  f.m_connection = Connection::Wifi;
  f.Advance(30);
  TEST_EQUAL(f.Gets(), 5, ());
  f.Advance(30);
  TEST_EQUAL(f.Gets(), 6, ());
}

UNIT_TEST(TransitRealtime_SizeLearnedFromTheAnswer)
{
  Fixture f;
  f.Serve(kUrl, 200, HeavyFeed());

  f.Watch({kLight});
  TEST_EQUAL(f.Gets(), 1, ("light as long as nothing says otherwise"));
  TEST_EQUAL(f.Rt().Get(kLight).m_fresh.size(), 1, ());
  f.Advance(119);
  TEST_EQUAL(f.Gets(), 1, ("heavy since the answer"));
  f.Advance(1);
  TEST_EQUAL(f.Gets(), 2, ());

  f.Create();
  f.m_connection = Connection::Mobile;
  f.Watch({kLight});
  TEST_EQUAL(f.Gets(), 2, ());
  TEST(f.Rt().Get(kLight).m_manual, ());
}

UNIT_TEST(TransitRealtime_ConnectionChangeWhileWatching)
{
  Fixture f;
  f.Serve(kUrl, 200, HeavyFeed());

  f.Watch({kHeavy});
  TEST_EQUAL(f.Gets(), 1, ());
  TEST(!f.Rt().Get(kHeavy).m_manual, ());

  f.m_connection = Connection::Mobile;
  int changes = f.m_changes;
  f.Advance(120);
  TEST_GREATER(f.m_changes, changes, ("the card must learn that the refresh became manual"));
  f.Advance(120);
  TEST_EQUAL(f.Gets(), 1, ());
  TEST(f.Rt().Get(kHeavy).m_manual, ());

  f.m_connection = Connection::Wifi;
  changes = f.m_changes;
  f.Advance(30);
  TEST_EQUAL(f.Gets(), 2, ());
  TEST_GREATER(f.m_changes, changes, ());
  TEST(!f.Rt().Get(kHeavy).m_manual, ());
  f.Advance(119);
  TEST_EQUAL(f.Gets(), 2, ());
  f.Advance(1);
  TEST_EQUAL(f.Gets(), 3, ());
}

UNIT_TEST(TransitRealtime_TimerBeatsWithOnlyManualFeeds)
{
  Fixture f;
  f.Serve(kUrl, 200, HeavyFeed());
  f.m_connection = Connection::Mobile;

  f.Watch({kHeavy});
  TEST_EQUAL(f.Gets(), 0, ());
  TEST_GREATER(f.PendingTasks(), 0, ());
  TEST_LESS_OR_EQUAL(f.NextTaskInSec(), 30, ());

  f.m_connection = Connection::Wifi;
  f.Advance(30);
  TEST_EQUAL(f.Gets(), 1, ());

  f.Watch({});
  f.Advance(600);
  TEST_EQUAL(f.Gets(), 1, ());
  TEST_EQUAL(f.PendingTasks(), 0, ());
}

UNIT_TEST(TransitRealtime_SettersTickThemselves)
{
  Fixture f;
  f.Serve(kUrl, 200, HeavyFeed());
  f.Serve(kOtherUrl, 200, DelayFeed());
  f.m_connection = Connection::Mobile;
  Watched const closed = {"cts", {Feed(kOtherUrl, 0, Access::Basic)}};

  f.Watch({kHeavy, closed});
  TEST_EQUAL(f.Gets(), 0, ());
  TEST_EQUAL(f.Gets(kOtherUrl), 0, ());

  f.Rt().SetPolicy({true /* enabled */, false /* saveData */});
  f.Settle();
  TEST_EQUAL(f.Gets(), 1, ());
  TEST_EQUAL(f.Gets(kOtherUrl), 0, ());

  f.Rt().SetKey("cts", Access::Basic, {"user", "secret"});
  f.Settle();
  TEST_EQUAL(f.Gets(kOtherUrl), 1, ());
  TEST_EQUAL(f.SentKey(kOtherUrl).m_secret, "secret", ());

  f.Rt().SetPolicy({false /* enabled */, false /* saveData */});
  f.Advance(600);
  TEST_EQUAL(f.Gets(), 1, ());
  TEST_EQUAL(f.Gets(kOtherUrl), 1, ());
  TEST_EQUAL(f.PendingTasks(), 0, ());
  TEST(f.Rt().Get(kHeavy).m_fresh.empty(), ("turning real time off forgets what was downloaded"));
}

UNIT_TEST(TransitRealtime_SharedFeedDownloadedOnce)
{
  Fixture f;
  f.Serve(kUrl, 200, DelayFeed());
  Watched const a = {"a", {Feed(kUrl)}};
  Watched const b = {"b", {Feed(kUrl)}};

  f.Watch({a, b});
  TEST_EQUAL(f.Gets(), 1, ());
  auto const freshA = f.Rt().Get(a).m_fresh;
  auto const freshB = f.Rt().Get(b).m_fresh;
  TEST_EQUAL(freshA.size(), 1, ());
  TEST_EQUAL(freshB.size(), 1, ());
  TEST(freshA[0] == freshB[0], ());
}

UNIT_TEST(TransitRealtime_ReopeningDoesNotRedownload)
{
  Fixture f;
  f.Serve(kUrl, 200, DelayFeed());

  f.Watch({kLight});
  f.Watch({});
  f.Advance(10);
  f.Watch({kLight});
  TEST_EQUAL(f.Gets(), 1, ());
  TEST_EQUAL(f.Rt().Get(kLight).m_fresh.size(), 1, ());

  f.Advance(20);
  TEST_EQUAL(f.Gets(), 2, ("still counted from the end of the first download"));
}

UNIT_TEST(TransitRealtime_FailureBacksOff)
{
  Fixture f;
  f.Serve(kUrl, 500, {});

  f.Watch({kLight});
  TEST_EQUAL(f.Gets(), 1, ());
  int gets = 1;
  for (int const wait : {30, 60, 120, 240, 300, 300})
  {
    f.Advance(wait - 1);
    TEST_EQUAL(f.Gets(), gets, (wait));
    f.Advance(1);
    TEST_EQUAL(f.Gets(), ++gets, (wait));
  }

  f.Serve(kUrl, 200, DelayFeed());
  f.Advance(300);
  TEST_EQUAL(f.Gets(), ++gets, ());
  TEST_EQUAL(f.Rt().Get(kLight).m_fresh.size(), 1, ());
  f.Advance(29);
  TEST_EQUAL(f.Gets(), gets, ());
  f.Advance(1);
  TEST_EQUAL(f.Gets(), gets + 1, ());
}

UNIT_TEST(TransitRealtime_FailureKeepsThePreviousIndex)
{
  for (auto const & [status, body] :
       {std::pair(200, kHtml), std::pair(200, std::string()), std::pair(500, std::string())})
  {
    Fixture f;
    f.Serve(kUrl, 200, DelayFeed(kStartUtc));
    f.Watch({kLight});
    auto const first = f.Rt().Get(kLight).m_fresh;
    TEST_EQUAL(first.size(), 1, (status));

    f.Serve(kUrl, status, body);
    f.Advance(30);
    TEST_EQUAL(f.Gets(), 2, (status));
    auto const kept = f.Rt().Get(kLight).m_fresh;
    TEST_EQUAL(kept.size(), 1, (status));
    TEST(kept[0] == first[0], (status));

    f.Advance(270);
    TEST_EQUAL(f.Rt().Get(kLight).m_fresh.size(), 1, (status, "300 s after its timestamp"));
    f.Advance(1);
    TEST(f.Rt().Get(kLight).m_fresh.empty(), (status));
  }
}

// The clock of the phone may be late, or that of the operator early: the feed is used, but not for longer than another.
UNIT_TEST(TransitRealtime_FeedFromTheFutureExpires)
{
  Fixture f;
  f.Serve(kUrl, 200, DelayFeed(kStartUtc + 3600));
  f.Watch({kLight});
  TEST_EQUAL(f.Rt().Get(kLight).m_fresh.size(), 1, ());

  f.Serve(kUrl, 500, std::string());
  f.Advance(300);
  TEST_EQUAL(f.Rt().Get(kLight).m_fresh.size(), 1, ());
  f.Advance(1);
  TEST(f.Rt().Get(kLight).m_fresh.empty(), ());
}

UNIT_TEST(TransitRealtime_UnreadableFeedIsAbsent)
{
  Fixture f;
  f.Serve(kUrl, 200, kHtml);
  f.Serve(kOtherUrl, 200, DelayFeed());
  Watched const a = {"a", {Feed(kUrl)}};
  Watched const b = {"b", {Feed(kOtherUrl)}};

  f.Watch({a, b});
  TEST_EQUAL(f.Gets(), 1, ());
  TEST_EQUAL(f.Gets(kOtherUrl), 1, ());
  TEST(f.Rt().Get(a).m_fresh.empty(), ());
  TEST_EQUAL(f.Rt().Get(b).m_fresh.size(), 1, ());
}

UNIT_TEST(TransitRealtime_StaleFeedIsNotFresh)
{
  {
    Fixture f;
    f.Serve(kUrl, 200, DelayFeed(kStartUtc - 301));
    f.Serve(kOtherUrl, 200, DelayFeed(kStartUtc - 300));
    Watched const justFresh = {"b", {Feed(kOtherUrl)}};
    f.Watch({kLight, justFresh});
    TEST_EQUAL(f.Gets(), 1, ());
    TEST(f.Rt().Get(kLight).m_fresh.empty(), ());
    TEST_EQUAL(f.Rt().Get(justFresh).m_fresh.size(), 1, ());
  }
  {
    Fixture f;
    f.Serve(kUrl, 200, DelayFeed());
    f.Watch({kLight});
    // Closed, so that nothing refreshes the feed while the time passes.
    f.Watch({});
    f.Advance(300);
    TEST_EQUAL(f.Rt().Get(kLight).m_fresh.size(), 1, ());
    f.Advance(1);
    TEST(f.Rt().Get(kLight).m_fresh.empty(), ());
    TEST_EQUAL(f.Gets(), 1, ());
  }
}

UNIT_TEST(TransitRealtime_KeyStates)
{
  Fixture f;
  f.Serve(kUrl, 401, {});
  f.Serve(kOtherUrl, 200, DelayFeed());
  Watched const cts = {"cts", {Feed(kUrl, 0, Access::Basic)}};
  Watched const other = {"other", {Feed(kOtherUrl, 0, Access::Basic)}};

  f.Watch({cts, other});
  f.Advance(60);
  TEST_EQUAL(f.Rt().GetKeyState("cts", Access::Basic), KeyState::Required, ());
  TEST_EQUAL(f.Gets(), 0, ("a closed feed is not asked for without its key"));
  TEST(!f.Rt().Get(cts).m_manual, ());

  f.Rt().SetKey("cts", Access::Basic, {"user", "wrong"});
  TEST_EQUAL(f.Rt().GetKeyState("cts", Access::Basic), KeyState::Saved, ());
  TEST_EQUAL(f.Rt().GetKeyState("cts", Access::Header), KeyState::Required, ());
  f.Settle();
  TEST_EQUAL(f.Gets(), 1, ());
  TEST_EQUAL(f.SentKey(kUrl).m_user, "user", ());
  TEST_EQUAL(f.SentKey(kUrl).m_secret, "wrong", ());
  TEST_EQUAL(f.Rt().GetKeyState("cts", Access::Basic), KeyState::Refused, ());

  f.Serve(kUrl, 200, DelayFeed());
  f.Rt().SetKey("cts", Access::Basic, {"user", "right"});
  TEST_EQUAL(f.Rt().GetKeyState("cts", Access::Basic), KeyState::Saved, ());
  f.Settle();
  TEST_EQUAL(f.Gets(), 2, ("a new key is tried at once"));
  TEST_EQUAL(f.SentKey(kUrl).m_secret, "right", ());
  TEST_EQUAL(f.Rt().GetKeyState("cts", Access::Basic), KeyState::Saved, ());
  TEST_EQUAL(f.Rt().Get(cts).m_fresh.size(), 1, ());

  TEST_EQUAL(f.Rt().GetKeyState("other", Access::Basic), KeyState::Required, ());
  TEST_EQUAL(f.Gets(kOtherUrl), 0, ("the key of a network is not used for another"));

  f.Rt().SetKey("cts", Access::Basic, {"user", ""});
  TEST_EQUAL(f.Rt().GetKeyState("cts", Access::Basic), KeyState::Required, ());
  f.Advance(60);
  TEST_EQUAL(f.Gets(), 2, ());
}

UNIT_TEST(TransitRealtime_RefusalOnAnOpenFeedIsAPlainFailure)
{
  Fixture f;
  f.Serve(kUrl, 401, {});
  f.Watch({kLight});
  TEST_EQUAL(f.Gets(), 1, ());
  TEST_EQUAL(f.Rt().GetKeyState("tisseo", Access::Open), KeyState::Required, ());
  f.Advance(30);
  TEST_EQUAL(f.Gets(), 2, ());
}

UNIT_TEST(TransitRealtime_NoOverlap)
{
  Fixture f;
  f.Serve(kUrl, 200, DelayFeed());
  f.m_fetcher.m_delayMs = 200;

  f.Rt().Watch({kLight});
  f.Rt().Tick();
  f.Rt().Tick();
  f.Settle();
  TEST_EQUAL(f.Gets(), 1, ());
}

UNIT_TEST(TransitRealtime_HeavyFeedDoesNotDelayALightOne)
{
  Watched const light = {"tisseo", {Feed(kOtherUrl, 1000)}};
  // The size of the second one is not known yet.
  for (Watched const & heavy : {kHeavy, kLight})
  {
    Fixture f;
    f.Serve(kUrl, 200, HeavyFeed());
    f.Serve(kOtherUrl, 200, DelayFeed());
    f.m_fetcher.Hold(kUrl, true);

    f.Rt().Watch({heavy, light});
    while (f.Gets() == 0)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    f.WaitUntil([&] { return !f.Rt().Get(light).m_fresh.empty(); });
    TEST(f.Rt().Get(heavy).m_fresh.empty(), ("still being read"));
    TEST(!f.Rt().IsIdleForTesting(), ());

    f.m_nowUtc += 60;
    f.Rt().Tick();
    f.WaitUntil([&] { return f.Gets(kOtherUrl) == 2 && f.Rt().Get(light).m_nextLightReadUtc == f.m_nowUtc + 30; });
    TEST_EQUAL(f.Gets(), 1, ("never twice at the same time"));

    f.m_fetcher.Hold(kUrl, false);
    f.Settle();
    TEST_EQUAL(f.Rt().Get(heavy).m_fresh.size(), 1, ());
    TEST_EQUAL(f.Gets(), 1, ());
  }
}

UNIT_TEST(TransitRealtime_DestroyedWhileFeedsWait)
{
  std::string const third = "https://rt.example.org/third.pb";
  Fixture f;
  f.m_fetcher.Hold(kUrl, true);
  f.m_fetcher.Hold(kOtherUrl, true);
  f.Rt().Watch({{"sncf", {Feed(kUrl, kHeavySize)}}, {"tisseo", {Feed(kOtherUrl, 1000), Feed(third, 1000)}}});
  while (f.Gets() == 0 || f.Gets(kOtherUrl) == 0)
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  // The light one is over long before the heavy one, on which the destructor waits.
  std::thread release([&]
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    f.m_fetcher.Hold(kOtherUrl, false);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    f.m_fetcher.Hold(kUrl, false);
  });
  f.Create();
  release.join();
  TEST_EQUAL(f.Gets(third), 0, ("nothing starts any more"));
}

UNIT_TEST(TransitRealtime_NextLightRead)
{
  Fixture f;
  f.Serve(kUrl, 200, DelayFeed());
  f.Serve(kOtherUrl, 500, {});
  Watched const first = {"a", {Feed(kUrl, 1000)}}, both = {"b", {Feed(kUrl, 1000), Feed(kOtherUrl, 1000)}};
  TEST(!f.Rt().Get(first).m_nextLightReadUtc, ("nobody looks at it"));

  f.m_fetcher.Hold(kUrl, true);
  f.Rt().Watch({both});
  TEST_EQUAL(f.Rt().Get(first).m_nextLightReadUtc, f.m_nowUtc, ("being read"));
  f.m_fetcher.Hold(kUrl, false);
  f.Settle();
  TEST_EQUAL(f.Rt().Get(first).m_nextLightReadUtc, f.m_nowUtc + 30, ());
  f.Advance(30);
  TEST_EQUAL(f.Rt().Get(both).m_nextLightReadUtc, f.m_nowUtc + 30, ("the first of them"));
  f.Serve(kUrl, 500, {});
  f.Advance(30);
  TEST_EQUAL(f.Rt().Get({"c", {Feed(kOtherUrl, 1000)}}).m_nextLightReadUtc, f.m_nowUtc + 30, ("it fails"));

  Watched const heavy = {"sncf", {Feed("https://rt.example.org/heavy.pb", kHeavySize)}};
  f.Watch({heavy});
  TEST(!f.Rt().Get(heavy).m_nextLightReadUtc, ());
}
}  // namespace transit_realtime_tests
