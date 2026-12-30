#include "testing/testing.hpp"

#include "map/framework.hpp"
#include "map/routing_manager.hpp"
#include "map/routing_mark.hpp"
#include "map/transit/transit_display.hpp"
#include "map/transit_journeys.hpp"
#include "map/transit_networks_manager.hpp"
#include "map/user_mark.hpp"

#include "timetable/date.hpp"
#include "timetable/realtime_policy.hpp"
#include "timetable/timetable_tests_support/fake_fetcher.hpp"
#include "timetable/timetable_tests_support/fake_realtime_fetcher.hpp"
#include "timetable/timetable_tests_support/fake_walk_router.hpp"
#include "timetable/timetable_tests_support/gtfs_feed.hpp"
#include "timetable/timetable_tests_support/realtime_bytes.hpp"

#include "drape_frontend/visual_params.hpp"

#include "kml/type_utils.hpp"

#include "routing/route.hpp"
#include "routing/router.hpp"
#include "routing/router_delegate.hpp"
#include "routing/routing_callbacks.hpp"
#include "routing/ruler_router.hpp"

#include "storage/storage_defines.hpp"

#include "platform/platform.hpp"
#include "platform/settings.hpp"

#include "coding/file_writer.hpp"

#include "geometry/latlon.hpp"
#include "geometry/mercator.hpp"
#include "geometry/point2d.hpp"

#include "base/cancellable.hpp"
#include "base/file_name_utils.hpp"
#include "base/scope_guard.hpp"
#include "base/stl_helpers.hpp"
#include "base/timer.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace transit_journeys_tests
{
using timetable::Date;
using timetable::JourneyBreak;
using timetable::JourneyTime;
using timetable::tests_support::FakeFetcher;
using timetable::tests_support::FakeRealtimeFetcher;
using timetable::tests_support::FakeWalkRouter;
using timetable::tests_support::Field;
using timetable::tests_support::GtfsFiles;
using Kind = JourneyTime::Kind;
using Scope = timetable::BoardAlert::Scope;
using Status = TransitJourneys::Status;
using View = TransitJourneys::View;

std::string const kTisseo = "tisseo";
std::string const kLio = "lio";
std::string const kTisseoRtUrl = "https://rt.example.org/tisseo.pb";
std::string const kLioRtUrl = "https://rt.example.org/lio.pb";
std::string const kSecondRtUrl = "https://rt.example.org/tisseo-2.pb";

char const * const kDirectoryJson = R"({
  "version": 2,
  "networks": [
    {"id": "tisseo", "name": "Tisséo", "format": "gtfs", "url": "https://example.org/tisseo.zip",
     "realtime": [{"url": "https://rt.example.org/tisseo.pb", "spec": "gtfs-rt", "access": "open", "size": 1000}],
     "license": "ODbL-1.0", "license_url": "", "maps": ["HG"]},
    {"id": "lio", "name": "liO", "format": "gtfs", "url": "https://example.org/lio.zip",
     "realtime": [{"url": "https://rt.example.org/lio.pb", "spec": "gtfs-rt", "access": "open", "size": 1000}],
     "license": "etalab-2.0", "license_url": "", "maps": ["HG", "Tarn"]}
  ]
})";

// As Tisséo has in the real directory.
std::string TwoFeedsDirectoryJson()
{
  std::string json = kDirectoryJson;
  std::string const first = R"(rt.example.org/tisseo.pb", "spec": "gtfs-rt", "access": "open", "size": 1000})";
  json.insert(json.find(first) + first.size(),
              R"(, {"url": "https://rt.example.org/tisseo-2.pb", "spec": "gtfs-rt", "access": "open", "size": 1000})");
  return json;
}

// Too far from one another to be walked in the time of a ride.
ms::LatLon constexpr kA(43.60, 1.44);
ms::LatLon constexpr kB(43.65, 1.44);
ms::LatLon constexpr kC(43.70, 1.44);
ms::LatLon constexpr kNowhere(42.00, 1.44);
// On another map, that starts right after C.
double constexpr kTarnLat = 43.7005;
ms::LatLon constexpr kNearC(43.701, 1.44);

// All of 2027-01-12, one hour ahead of UTC.
int64_t At(int64_t hour, int64_t minute, int64_t second = 0)
{
  return int64_t{Date{2027, 1, 12}.ToDays()} * 86400 + (hour - 1) * 3600 + minute * 60 + second;
}

std::string Clock(int64_t sec)
{
  char text[16];
  std::snprintf(text, sizeof(text), "%02d:%02d:00", static_cast<int>(sec / 3600), static_cast<int>(sec / 60 % 60));
  return text;
}

// Line 1 from A to B every ten minutes from 08:00, line 2 from B to C two minutes after line 1 arrives. The trips are
// named by line and time: "1-0800". Every ride takes ten minutes.
GtfsFiles TwoLines(int firstMinute = 8 * 60, int lastMinute = 12 * 60)
{
  auto files = timetable::tests_support::MiniFeed("20270331");
  files["stops.txt"] = "stop_id,stop_name,stop_lat,stop_lon\nA,A,43.60,1.44\nB,B,43.65,1.44\nC,C,43.70,1.44\n";
  files["routes.txt"] =
      "route_id,route_short_name,route_long_name,route_type\nR1,1,Line 1,3\nR2,2,Line 2,3\nR3,3,Line 3,3\n";
  auto & trips = files["trips.txt"] = "route_id,service_id,trip_id,trip_headsign\n";
  auto & times = files["stop_times.txt"] = "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n";
  auto const add = [&](std::string const & line, int minute, char from, char to)
  {
    char id[16];
    std::snprintf(id, sizeof(id), "%s-%02d%02d", line.c_str(), minute / 60, minute % 60);
    trips += "R" + line + ",WK," + id + ",\n";
    auto const departure = Clock(minute * 60), arrival = Clock((minute + 10) * 60);
    times += std::string(id) + "," + departure + "," + departure + "," + from + ",1\n";
    times += std::string(id) + "," + arrival + "," + arrival + "," + to + ",2\n";
  };
  for (int minute = firstMinute; minute <= lastMinute; minute += 10)
  {
    add("1", minute, 'A', 'B');
    add("2", minute + 12, 'B', 'C');
  }
  return files;
}

std::string RtFeed(int64_t timestampUtc, std::vector<std::string> const & entities)
{
  auto bytes = Field(1, Field(1, "2.0") + Field(3, static_cast<uint64_t>(timestampUtc)));
  for (size_t i = 0; i < entities.size(); ++i)
    bytes += Field(2, Field(1, std::to_string(i)) + entities[i]);
  return bytes;
}

std::string Late(std::string const & trip, std::string const & stop, uint64_t sec)
{
  auto const event = Field(1, sec);
  return Field(3, Field(1, Field(1, trip)) + Field(2, Field(4, stop) + Field(2, event) + Field(3, event)));
}

std::string CancelledTrip(std::string const & trip)
{
  return Field(3, Field(1, Field(1, trip) + Field(4, uint64_t{3})));
}

// |entity| is 5 for a stop, 2 for a line.
std::string Alert(uint32_t entity, std::string const & id, std::string const & title)
{
  return Field(5, Field(5, Field(entity, id)) + Field(10, Field(1, Field(1, title))));
}

// Straight walks. Shared by the routers of all the searches, which can be held back.
struct Streets
{
  void Hold(bool hold)
  {
    std::lock_guard lock(m_mutex);
    m_isHeld = hold;
    m_changed.notify_all();
  }

  void WaitUntilHeld()
  {
    std::unique_lock lock(m_mutex);
    TEST(m_changed.wait_for(lock, std::chrono::seconds(30), [this] { return m_waiting > 0; }), ());
  }

  // Runs |restart|, which takes the place of the search that is held, until the new one is held too. How many routers
  // were made by then.
  int RestartHeld(std::function<void()> const & restart)
  {
    WaitUntilHeld();
    int const made = CountMade() + 1;
    restart();
    std::unique_lock lock(m_mutex);
    TEST(m_changed.wait_for(lock, std::chrono::seconds(30), [&] { return m_made == made && m_waiting > 0; }), ());
    return made;
  }

  // Until as many routers were made, and all are gone.
  void WaitUntilFreed(int made)
  {
    std::unique_lock lock(m_mutex);
    TEST(m_changed.wait_for(lock, std::chrono::seconds(30), [&] { return m_made == made && m_alive == 0; }), ());
  }

  int CountMade()
  {
    std::lock_guard lock(m_mutex);
    return m_made;
  }

  void Enter(base::Cancellable const & cancellable)
  {
    std::unique_lock lock(m_mutex);
    ++m_waiting;
    m_changed.notify_all();
    while (m_isHeld && !cancellable.IsCancelled())
      m_changed.wait_for(lock, std::chrono::milliseconds(5));
    --m_waiting;
  }

  std::mutex m_mutex;
  std::condition_variable m_changed;
  bool m_isHeld = false;
  int m_waiting = 0;
  // Routers made, and those that still exist.
  int m_made = 0, m_alive = 0;
  std::set<std::thread::id> m_threads;
};

class HeldWalkRouter : public FakeWalkRouter
{
public:
  explicit HeldWalkRouter(Streets & streets) : m_streets(streets)
  {
    std::lock_guard lock(m_streets.m_mutex);
    ++m_streets.m_made;
    ++m_streets.m_alive;
    m_streets.m_threads.insert(std::this_thread::get_id());
  }

  ~HeldWalkRouter() override
  {
    std::lock_guard lock(m_streets.m_mutex);
    --m_streets.m_alive;
    m_streets.m_changed.notify_all();
  }

  std::vector<std::optional<uint32_t>> WalkTimes(ms::LatLon const & point, std::vector<ms::LatLon> const & stops,
                                                 uint32_t maxSec, Direction direction,
                                                 base::Cancellable const & cancellable) override
  {
    m_streets.Enter(cancellable);
    return FakeWalkRouter::WalkTimes(point, stops, maxSec, direction, cancellable);
  }

private:
  Streets & m_streets;
};

class JourneysTest
{
public:
  JourneysTest() : m_dir(GetPlatform().TmpPathForFile("transit_journeys_tests/"))
  {
    std::filesystem::remove_all(m_dir);
    TEST(Platform::MkDirRecursively(m_dir), (m_dir));
    Publish(kTisseo, TwoLines());
    Create();
  }

  ~JourneysTest()
  {
    m_streets.Hold(false);
    m_journeys.reset();
    m_manager.reset();
    std::filesystem::remove_all(m_dir);
  }

protected:
  void Create()
  {
    m_journeys.reset();
    m_manager.reset();
    m_tasks.clear();
    TransitRealtime::Env rtEnv;
    rtEnv.m_nowUtc = [this] { return m_nowUtc; };
    rtEnv.m_connection = [this] { return m_connection; };
    rtEnv.m_runLater = RunLater();
    m_manager = std::make_unique<TransitNetworksManager>(base::JoinPath(m_dir, "store"), m_directory, m_fetcher, []
    { return std::vector<std::string>{"HG"}; }, m_rtFetcher, std::move(rtEnv));

    m_journeys = std::make_unique<TransitJourneys>(*m_manager, MakeEnv());
    m_journeys->SetListener([this]
    {
      m_seen.push_back(m_journeys->Get());
      if (m_isDone && m_isDone())
        testing::StopEventLoop();
    });
  }

  std::function<void(uint32_t, std::function<void()>)> RunLater()
  {
    return [this](uint32_t delaySec, std::function<void()> task)
    { m_tasks.push_back({m_nowUtc + delaySec, m_nextOrder++, std::move(task)}); };
  }

  TransitJourneys::Env MakeEnv()
  {
    TransitJourneys::Env env;
    env.m_nowUtc = [this]
    {
      ++m_envCalls;
      return m_nowUtc;
    };
    env.m_runLater = RunLater();
    env.m_offset = [](std::string const &, int64_t) { return 3600; };
    env.m_makeWalkRouter = [this] { return std::make_unique<HeldWalkRouter>(m_streets); };
    env.m_mapAt = [this](ms::LatLon const & p) -> std::string
    {
      ++m_envCalls;
      return p.m_lat < 43.0 ? "" : p.m_lat > kTarnLat ? "Tarn" : "HG";
    };
    env.m_hasMap = [this](std::string const & map) { return m_maps.contains(map); };
    return env;
  }

  // What the server gives for |network|.
  void Publish(std::string const & network, GtfsFiles const & files)
  {
    auto const n = std::to_string(m_nextArchive++);
    m_fetcher.m_remotes["https://example.org/" + network + ".zip"] = {
        timetable::tests_support::ZipFeed(m_dir, network + n, files), "etag:" + n};
  }

  void SetFeed(std::string const & url, std::vector<std::string> const & entities)
  {
    std::lock_guard lock(m_rtFetcher.m_mutex);
    m_rtFetcher.m_remotes[url] = {200, RtFeed(m_nowUtc, entities)};
  }

  int Gets(std::string const & url)
  {
    std::lock_guard lock(m_rtFetcher.m_mutex);
    return m_rtFetcher.m_gets[url];
  }

  // Runs the gui loop until |isDone| holds, looked at after every change of the networks or of the journeys.
  void WaitUntil(std::function<bool()> const & isDone)
  {
    if (isDone())
      return;
    m_isDone = isDone;
    m_manager->SetListener([this]
    {
      if (m_isDone())
        testing::StopEventLoop();
    });
    testing::RunEventLoop();
    m_isDone = nullptr;
    m_manager->SetListener({});
  }

  // Changes the installed networks and waits until their timetables are loaded again.
  void Change(std::function<void()> const & change)
  {
    auto const loaded = [this]
    {
      std::vector<std::shared_ptr<TransitNetworksManager::LoadedTimetable const>> timetables;
      for (auto const & network : m_manager->GetJourneyNetworks(m_nowUtc))
        timetables.push_back(network.m_timetable);
      return timetables;
    };
    auto const before = loaded();
    change();
    WaitUntil([&] { return loaded() != before; });
  }

  void Install(std::string const & network)
  {
    Change([&] { m_manager->Install(network); });
  }

  void WaitForStatus(Status status)
  {
    WaitUntil([this, status] { return Get().m_status == status; });
  }

  void StartAndWait(std::vector<ms::LatLon> points, Status status = Status::Ready)
  {
    m_journeys->Start(std::move(points));
    TEST_EQUAL(Get().m_status, Status::Searching, ());
    WaitForStatus(status);
  }

  // Waits for the end of the search that |start| begins, and of the one that a minute gone by in between makes due.
  void WaitForSearch(std::function<void()> const & start)
  {
    auto const seen = m_seen.size();
    start();
    WaitUntil([this, seen]
    {
      return Get().m_status != Status::Searching && m_seen.size() > seen &&
             (!Get().m_now || Get().m_time.m_utc == m_nowUtc);
    });
  }

  // Moves the clock, and runs the delayed tasks that come due.
  void Advance(int64_t sec)
  {
    int64_t const target = m_nowUtc + sec;
    for (;;)
    {
      auto const next =
          std::ranges::min_element(m_tasks, {}, [](Task const & t) { return std::pair(t.m_atUtc, t.m_order); });
      if (next == m_tasks.end() || next->m_atUtc > target)
        break;
      auto const task = std::move(*next);
      m_tasks.erase(next);
      m_nowUtc = task.m_atUtc;
      task.m_task();
    }
    m_nowUtc = target;
  }

  void MoveTo(int64_t utc) { Advance(utc - m_nowUtc); }

  void AdvanceAndSearch(int64_t utc)
  {
    WaitForSearch([&] { MoveTo(utc); });
  }

  // Everything already posted to the gui thread.
  static void RunPendingGuiTasks()
  {
    // From the gui thread itself, the task would run at once, before the loop.
    std::thread([] { GetPlatform().RunTask(Platform::Thread::Gui, [] { testing::StopEventLoop(); }); }).join();
    testing::RunEventLoop();
  }

  View const & Get() const { return m_journeys->Get(); }

  // Scheduled departures of the first rides.
  std::vector<int64_t> Departures() const { return DeparturesOf(Get()); }
  static std::vector<int64_t> DeparturesOf(View const & view)
  {
    std::vector<int64_t> departures;
    for (auto const & shown : view.m_journeys)
      departures.push_back(shown.m_journey.m_rides.front().m_scheduledDepartureUtc);
    return departures;
  }

  TransitJourneys::Shown const & Selected() const { return Get().m_journeys.at(Get().m_selected); }

  struct Task
  {
    int64_t m_atUtc;
    uint64_t m_order;
    std::function<void()> m_task;
  };

  std::string const m_dir;
  std::string m_directory = kDirectoryJson;
  std::optional<Platform::ThreadRunner> m_runner{std::in_place};
  int64_t m_nowUtc = At(7, 50);
  // Of m_nowUtc and m_mapAt.
  int m_envCalls = 0;
  std::vector<Task> m_tasks;
  uint64_t m_nextOrder = 0;
  int m_nextArchive = 0;
  FakeFetcher m_fetcher;
  FakeRealtimeFetcher m_rtFetcher;
  timetable::Connection m_connection = timetable::Connection::Wifi;
  std::set<std::string> m_maps = {"HG"};
  Streets m_streets;
  std::function<bool()> m_isDone;
  // The view at each change.
  std::vector<View> m_seen;
  std::unique_ptr<TransitNetworksManager> m_manager;
  std::unique_ptr<TransitJourneys> m_journeys;
};

using Times = std::vector<int64_t>;

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_Start)
{
  TEST_EQUAL(Get().m_status, Status::Idle, ());
  Install(kTisseo);
  m_journeys->Start({kA, kC});
  TEST_EQUAL(Get().m_status, Status::Searching, ());
  TEST_EQUAL(Get().m_found, Status::Idle, ());
  TEST(Get().m_journeys.empty(), ());
  WaitForStatus(Status::Ready);

  auto const & view = Get();
  TEST_EQUAL(view.m_found, Status::Ready, ());
  TEST(view.m_now, ());
  TEST_EQUAL(view.m_time.m_utc, m_nowUtc, ());
  TEST(view.m_time.m_kind == Kind::DepartAt, ());
  TEST_EQUAL(Departures(), Times({At(8, 0), At(8, 10), At(8, 20)}), ());
  TEST_EQUAL(view.m_selected, 0, ());
  auto const & journey = view.m_journeys[0].m_journey;
  TEST_EQUAL(journey.m_rides.size(), 2, ());
  TEST_EQUAL(journey.m_departureUtc, At(7, 59), ("one minute to board"));
  TEST_EQUAL(journey.m_arrivalUtc, At(8, 22), ());
  TEST_EQUAL(view.m_networks.size(), 1, ());
  TEST_EQUAL(view.m_networks[0].m_id, kTisseo, ());
  TEST(view.m_lastDay == (Date{2027, 3, 31}), ());
  TEST_EQUAL(view.m_mapsWithSuggestions, std::vector<std::string>{"HG"}, ("liO is not installed"));

  TEST_EQUAL(m_streets.m_made, 1, ());
  TEST_EQUAL(m_streets.m_alive, 0, ("the streets are freed at the end of the search"));
  TEST(!m_streets.m_threads.contains(std::this_thread::get_id()), ());
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_WaitForTheInstalledTimetables)
{
  Install(kTisseo);
  Create();
  TEST(m_manager->IsLoading(), ());
  m_seen.clear();
  StartAndWait({kA, kC});
  TEST(!m_manager->IsLoading(), ());
  for (auto const & view : m_seen)
    TEST(view.m_status == Status::Searching || view.m_status == Status::Ready, (view.m_status));
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_NoTimetable)
{
  StartAndWait({kA, kC}, Status::NoTimetable);
  TEST(Get().m_journeys.empty(), ());
  TEST(!Get().m_lastDay, ());
  TEST_EQUAL(m_streets.m_made, 0, ("nothing to walk to"));

  m_journeys->SetPanelOpen(true);
  m_journeys->Start({kA, kC});
  Install(kTisseo);
  WaitForStatus(Status::Ready);
  StartAndWait({kA, kNowhere}, Status::NoTimetable);
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_NoJourney)
{
  Install(kTisseo);
  StartAndWait({kC, kA}, Status::NoJourney);
  TEST(Get().m_journeys.empty(), ());
  m_journeys->ShowNext();
  m_journeys->Select(0);
  TEST_EQUAL(Get().m_status, Status::NoJourney, ());
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_MissingMaps)
{
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  StartAndWait({kA, kNearC}, Status::MissingMaps);
  TEST_EQUAL(Get().m_missingMaps, std::vector<std::string>{"Tarn"}, ());
  TEST(Get().m_journeys.empty(), ());

  StartAndWait({kA, kNearC, kB}, Status::MissingMaps);
  TEST_EQUAL(Get().m_missingMaps, std::vector<std::string>{"Tarn"}, ());
  TEST_EQUAL(m_streets.m_made, 0, ("no street is read for that"));

  // No stop there: the maps are not asked for, the other router does as before.
  StartAndWait({kNowhere, kNearC}, Status::NoTimetable);
  TEST(Get().m_missingMaps.empty(), ());

  // The next refresh sees the map.
  StartAndWait({kA, kNearC}, Status::MissingMaps);
  m_maps.insert("Tarn");
  Advance(60);
  WaitForStatus(Status::Ready);
  TEST(Get().m_missingMaps.empty(), ());
}

// It stays in the list, but does not hide what became of the others.
UNIT_CLASS_TEST(JourneysTest, TransitJourneys_OutcomeNextToASelectedJourney)
{
  m_maps.insert("Tarn");
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  StartAndWait({kA, kNearC});
  m_journeys->Select(1);
  m_maps.erase("Tarn");
  AdvanceAndSearch(At(7, 51));
  TEST_EQUAL(Get().m_status, Status::Ready, ());
  TEST_EQUAL(Get().m_found, Status::MissingMaps, ());
  TEST_EQUAL(Get().m_missingMaps, std::vector<std::string>{"Tarn"}, ());
  TEST_EQUAL(Departures(), Times{At(8, 10)}, ());

  // The day after the last one.
  m_maps.insert("Tarn");
  AdvanceAndSearch(At(7, 52));
  m_streets.Hold(true);
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(20, 0) + 78 * 86400});
  m_journeys->Select(1);
  WaitForSearch([this] { m_streets.Hold(false); });
  TEST_EQUAL(Get().m_status, Status::Ready, ());
  TEST_EQUAL(Get().m_found, Status::NoJourney, ());
  TEST(Get().m_missingMaps.empty(), ());
  TEST_EQUAL(Departures(), Times{At(8, 10)}, ());
  m_journeys->ShowNext();
  TEST_EQUAL(Get().m_status, Status::Ready, ("nothing to start from"));

  m_streets.Hold(true);
  m_journeys->SetTime({});
  TEST_EQUAL(Get().m_status, Status::Searching, ());
  TEST_EQUAL(Get().m_found, Status::NoJourney, ("until the next answer"));
}

// Neither the minutes nor the networks start a search while nobody looks.
UNIT_CLASS_TEST(JourneysTest, TransitJourneys_QuietWhileThePanelIsClosed)
{
  Publish(kLio, TwoLines(20 * 60, 21 * 60));
  Install(kTisseo);
  StartAndWait({kA, kC});
  m_journeys->Select(1);
  auto const isQuiet = [this](int made)
  {
    // Enough for a search that was started, right or wrong.
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    RunPendingGuiTasks();
    TEST_EQUAL(m_streets.m_made, made, ());
    TEST(Get().m_status != Status::Searching, ());
  };
  Advance(300);
  isQuiet(1);
  TEST(m_tasks.empty(), ("not even a timer"));

  // Too old an answer.
  WaitForSearch([this] { m_journeys->SetPanelOpen(true); });
  isQuiet(2);
  TEST_EQUAL(Get().m_time.m_utc, At(7, 55), ());

  // A recent one lasts until its minute is over.
  m_journeys->SetPanelOpen(false);
  Advance(40);
  m_journeys->SetPanelOpen(true);
  isQuiet(2);
  Advance(19);
  isQuiet(2);
  WaitForSearch([this] { Advance(1); });
  isQuiet(3);
  AdvanceAndSearch(At(7, 57));
  isQuiet(4);

  // Something new.
  m_journeys->SetPanelOpen(false);
  Install(kLio);
  Change([this] { m_manager->Remove(kLio); });
  Install(kLio);
  isQuiet(4);
  TEST_EQUAL(Get().m_networks.size(), 1, ());
  m_journeys->SetPanelOpen(true);
  WaitUntil([this] { return Get().m_networks.size() == 2; });
  isQuiet(5);
  m_journeys->SetPanelOpen(false);
  m_journeys->SetPanelOpen(true);
  isQuiet(5);

  // The journey that was selected is checked again, and forgotten once it has arrived.
  m_journeys->SetPanelOpen(false);
  SetFeed(kTisseoRtUrl, {CancelledTrip("1-0810")});
  Advance(120);
  TEST_EQUAL(Selected().m_break, JourneyBreak::None, ());
  m_journeys->SetPanelOpen(true);
  WaitUntil([this] { return Selected().m_break == JourneyBreak::Cancelled; });
  m_journeys->SetPanelOpen(false);
  WaitForSearch([this]
  {
    m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(9, 0)});
    m_journeys->Select(0);
  });
  MoveTo(At(8, 40));
  TEST_EQUAL(Departures()[0], At(8, 0), ());
  WaitForSearch([this] { m_journeys->SetPanelOpen(true); });
  TEST_EQUAL(Departures()[0], At(9, 10), ());
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_PanelOpenedDuringTheFirstSearch)
{
  Install(kTisseo);
  m_streets.Hold(true);
  m_journeys->Start({kA, kC});
  m_streets.WaitUntilHeld();
  m_journeys->SetPanelOpen(true);
  m_streets.Hold(false);
  WaitForStatus(Status::Ready);
  TEST_EQUAL(m_streets.m_made, 1, ());
  WaitForSearch([this] { Advance(60); });
  TEST_EQUAL(m_streets.m_made, 2, ());
}

// Each feed would need a search, and comes before the end of the one before.
UNIT_CLASS_TEST(JourneysTest, TransitJourneys_FeedsFasterThanTheSearches)
{
  Install(kTisseo);
  SetFeed(kTisseoRtUrl, {});
  m_journeys->SetPanelOpen(true);
  StartAndWait({kA, kB});
  auto const feeds = [this] { return m_manager->GetJourneyNetworks(m_nowUtc)[0].m_feeds; };
  auto const nextFeed = [&](uint64_t delaySec)
  {
    auto const before = feeds();
    SetFeed(kTisseoRtUrl, {Late("1-0810", "B", delaySec)});
    Advance(30);
    WaitUntil([&] { return feeds() != before; });
  };
  auto const arrivalOf = [](View const & view) { return view.m_journeys.at(1).m_journey.m_rides[0].m_arrivalUtc; };
  WaitUntil([this] { return !Get().m_networks[0].m_feeds.empty(); });

  auto const made = m_streets.m_made;
  m_streets.Hold(true);
  nextFeed(60);
  m_streets.WaitUntilHeld();
  for (uint64_t const delaySec : {120, 180, 240, 300})
    nextFeed(delaySec);
  RunPendingGuiTasks();
  TEST_EQUAL(m_streets.m_made, made + 1, ("the search goes on"));

  m_seen.clear();
  m_streets.Hold(false);
  WaitUntil([&] { return arrivalOf(Get()) == At(8, 25); });
  TEST_EQUAL(arrivalOf(m_seen.front()), At(8, 21), ("its answer shows"));
  RunPendingGuiTasks();
  TEST_EQUAL(m_streets.m_made, made + 2, ("one more for all the others"));
}

class TwoFeedsTest : public JourneysTest
{
public:
  TwoFeedsTest()
  {
    m_directory = TwoFeedsDirectoryJson();
    Create();
    Install(kTisseo);
    SetFeed(kTisseoRtUrl, {});
    SetFeed(kSecondRtUrl, {});
    StartAndWait({kA, kC});
    m_journeys->SetPanelOpen(true);
    WaitUntil([this] { return Shown().size() == 2; });
    // One more for a feed that came before the other one was asked for.
    Settle();
    m_made = m_streets.CountMade();
  }

  ~TwoFeedsTest() { m_rtFetcher.Hold(kSecondRtUrl, false); }

protected:
  using Feeds = std::vector<std::shared_ptr<timetable::RealtimeIndex const>>;

  // Those that the journeys on the screen know.
  Feeds Shown(std::string const & id = kTisseo) const { return FeedsOf(Get().m_networks, id); }
  Feeds Read(std::string const & id = kTisseo) const { return FeedsOf(m_manager->GetJourneyNetworks(m_nowUtc), id); }
  static Feeds FeedsOf(std::vector<TransitNetworksManager::JourneyNetwork> const & networks, std::string const & id)
  {
    auto const it = std::ranges::find(networks, id, &TransitNetworksManager::JourneyNetwork::m_id);
    return it == networks.end() ? Feeds() : it->m_feeds;
  }

  // Enough for a search that was started, right or wrong.
  void Settle()
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    RunPendingGuiTasks();
    RunPendingGuiTasks();
  }

  // Runs |start| until the first of the two feeds has answered, with a delay for the trip of 08:10. The second one
  // does not answer yet.
  void ReadTheFirst(std::function<void()> const & start)
  {
    auto const before = Read();
    SetFeed(kTisseoRtUrl, {Late("1-0810", "B", 60)});
    SetFeed(kSecondRtUrl, {Late("2-0822", "C", 120)});
    m_rtFetcher.Hold(kSecondRtUrl, true);
    start();
    WaitUntil([&] { return Read() != before; });
  }

  // |expected| only says how many to wait for.
  int Searches(int expected = 0)
  {
    base::Timer timer;
    do
      Settle();
    while (m_streets.CountMade() - m_made < expected && timer.ElapsedSeconds() < 5);
    return m_streets.CountMade() - m_made;
  }

  int64_t ArrivalOf0810() const { return Get().m_journeys.at(1).m_journey.m_arrivalUtc; }

  int m_made = 0;
};

UNIT_CLASS_TEST(TwoFeedsTest, TransitJourneys_OneSearchForFeedsReadTogether)
{
  ReadTheFirst([this] { Advance(30); });
  TEST_EQUAL(Searches(), 0, ("the second one is being read"));
  m_rtFetcher.Hold(kSecondRtUrl, false);
  WaitUntil([this] { return Shown() == Read() && ArrivalOf0810() == At(8, 34); });
  TEST_EQUAL(Searches(1), 1, ());
  Advance(5);
  TEST_EQUAL(Searches(1), 1, ("nothing is left of the wait"));
}

UNIT_CLASS_TEST(TwoFeedsTest, TransitJourneys_FeedThatDoesNotAnswer)
{
  ReadTheFirst([this] { Advance(30); });
  Advance(2);
  TEST_EQUAL(Searches(), 0, ());
  Advance(1);
  TEST_EQUAL(Searches(1), 1, ("three seconds after the first one"));
  TEST(Get().m_journeys.at(1).m_journey.m_rides[0].m_realtimeArrival, ());
  m_rtFetcher.Hold(kSecondRtUrl, false);
  WaitUntil([this] { return ArrivalOf0810() == At(8, 34); });
  TEST_EQUAL(Searches(2), 2, ());
}

UNIT_CLASS_TEST(TwoFeedsTest, TransitJourneys_AnotherChangeDoesNotMakeTheWaitLonger)
{
  Publish(kLio, TwoLines(20 * 60, 21 * 60));
  ReadTheFirst([this] { Advance(30); });
  Advance(2);
  Install(kLio);
  TEST_EQUAL(Searches(), 0, ());
  Advance(1);
  TEST_EQUAL(Searches(1), 1, ());
}

UNIT_CLASS_TEST(TwoFeedsTest, TransitJourneys_FeedThatFails)
{
  ReadTheFirst([this]
  {
    {
      std::lock_guard lock(m_rtFetcher.m_mutex);
      m_rtFetcher.m_remotes[kSecondRtUrl] = {500, {}};
    }
    Advance(30);
  });
  TEST_EQUAL(Searches(), 0, ());
  m_rtFetcher.Hold(kSecondRtUrl, false);
  WaitUntil([this] { return Shown() == Read(); });
  TEST_EQUAL(Searches(1), 1, ("its failure ends the wait"));

  // It is asked again after the first one.
  Advance(30);
  WaitUntil([this] { return Shown() == Read(); });
  TEST_EQUAL(Searches(2), 2, ());
}

// The second one ends a second later each time, and so starts a second later.
UNIT_CLASS_TEST(TwoFeedsTest, TransitJourneys_FeedsReadOneAfterTheOther)
{
  ReadTheFirst([this] { Advance(30); });
  Advance(1);
  m_rtFetcher.Hold(kSecondRtUrl, false);
  WaitUntil([this] { return Shown() == Read(); });
  TEST_EQUAL(Searches(1), 1, ());

  auto const gets = Gets(kSecondRtUrl);
  auto const before = Read();
  Advance(29);
  WaitUntil([&] { return Read() != before; });
  TEST_EQUAL(Searches(1), 1, ());
  TEST_EQUAL(Gets(kSecondRtUrl), gets, ("in a second"));
  auto const first = Read();
  Advance(1);
  WaitUntil([&] { return Read() != first; });
  WaitUntil([this] { return Shown() == Read(); });
  TEST_EQUAL(Searches(2), 2, ());
}

UNIT_CLASS_TEST(TwoFeedsTest, TransitJourneys_TheUserDoesNotWaitForFeeds)
{
  ReadTheFirst([this] { Advance(30); });
  WaitForSearch([this] { m_journeys->SetTime(JourneyTime{Kind::DepartAt, m_nowUtc}); });
  TEST_EQUAL(Searches(1), 1, ());
  TEST(Get().m_journeys.at(1).m_journey.m_rides[0].m_realtimeArrival, ());
  Advance(5);
  TEST_EQUAL(Searches(1), 1, ("it knows the first feed"));

  // Nor when the panel opens again.
  auto const before = Read();
  m_rtFetcher.Hold(kSecondRtUrl, false);
  WaitUntil([&] { return Read() != before && Shown() == Read(); });
  m_made += Searches();
  ReadTheFirst([this] { Advance(30); });
  TEST_EQUAL(Searches(), 0, ());
  m_journeys->SetPanelOpen(false);
  m_journeys->SetPanelOpen(true);
  WaitUntil([this] { return Shown() == Read(); });
  TEST_EQUAL(Searches(1), 1, ());
}

UNIT_CLASS_TEST(TwoFeedsTest, TransitJourneys_FeedsReadDuringASearch)
{
  m_streets.Hold(true);
  Advance(29);
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, m_nowUtc});
  m_streets.WaitUntilHeld();
  ReadTheFirst([this] { Advance(1); });
  WaitForSearch([this] { m_streets.Hold(false); });
  TEST_EQUAL(Searches(1), 1, ("the end of the search does not end the wait"));
  m_rtFetcher.Hold(kSecondRtUrl, false);
  WaitUntil([this] { return Shown() == Read(); });
  TEST_EQUAL(Searches(2), 2, ());
}

// The stop card has it read, but no journey takes it.
UNIT_CLASS_TEST(TwoFeedsTest, TransitJourneys_FeedOfAnotherNetwork)
{
  Publish(kLio, TwoLines(20 * 60, 21 * 60));
  Install(kLio);
  WaitUntil([this] { return Get().m_networks.size() == 2; });
  SetFeed(kLioRtUrl, {});
  m_manager->WatchStop(TransitNetworksManager::MapStop{kA, "A", false /* station */, "HG"});
  WaitUntil([this] { return Shown(kLio).size() == 1; });
  m_made += Searches();

  auto const before = Read();
  m_rtFetcher.Hold(kLioRtUrl, true);
  Advance(30);
  WaitUntil([&] { return Read().size() == 2 && Read()[0] != before[0] && Read()[1] != before[1]; });
  TEST_EQUAL(Searches(1), 1, ());
  m_rtFetcher.Hold(kLioRtUrl, false);
}

// Whatever the user changes during a search, its result never shows.
UNIT_CLASS_TEST(JourneysTest, TransitJourneys_ChangedDuringASearch)
{
  Install(kTisseo);
  m_seen.clear();
  m_streets.Hold(true);
  m_journeys->Start({kA, kB});
  m_streets.WaitUntilHeld();
  m_journeys->Start({kA, kC});
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(9, 0)});
  m_streets.Hold(false);
  WaitForStatus(Status::Ready);

  TEST_EQUAL(Departures(), Times({At(9, 10), At(9, 20), At(9, 30)}), ());
  for (auto const & view : m_seen)
    TEST(view.m_journeys.empty() || DeparturesOf(view) == Departures(), (view.m_status));
  TEST_EQUAL(Get().m_journeys[0].m_journey.m_rides.size(), 2, ());
  TEST(!Get().m_now, ());

  // Its answer is on its way to the gui thread.
  auto const made = m_streets.m_made;
  m_seen.clear();
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(10, 0)});
  while (true)
  {
    std::lock_guard lock(m_streets.m_mutex);
    if (m_streets.m_made > made && m_streets.m_alive == 0)
      break;
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(11, 0)});
  WaitForStatus(Status::Ready);
  RunPendingGuiTasks();
  for (auto const & view : m_seen)
    TEST(DeparturesOf(view) != Times({At(10, 10), At(10, 20), At(10, 30)}), ());
  TEST_EQUAL(Departures(), Times({At(11, 10), At(11, 20), At(11, 30)}), ());
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_ThePreviousListStaysDuringASearch)
{
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  StartAndWait({kA, kC});
  auto const before = Departures();

  m_streets.Hold(true);
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(9, 0)});
  TEST_EQUAL(Get().m_status, Status::Searching, ());
  TEST_EQUAL(Get().m_time.m_utc, At(9, 0), ());
  TEST_EQUAL(Departures(), before, ());

  m_journeys->Start({kA, kC});
  TEST_EQUAL(Departures(), before, ("same points"));
  m_journeys->Start({kA, kB});
  TEST(Get().m_journeys.empty(), ("those of other points would be wrong"));
  m_streets.Hold(false);
  WaitForStatus(Status::Ready);
  TEST_EQUAL(Get().m_time.m_utc, At(9, 0), ("another point does not change the time"));

  m_streets.Hold(true);
  m_journeys->SetTime(std::nullopt);
  WaitForSearch([this] { m_streets.Hold(false); });
  m_streets.Hold(true);
  Advance(60);
  TEST_EQUAL(Get().m_status, Status::Ready, ("nobody asked for anything"));
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_FollowTheClock)
{
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  StartAndWait({kA, kC});
  AdvanceAndSearch(At(7, 59));
  TEST_EQUAL(Departures(), Times({At(8, 0), At(8, 10), At(8, 20)}), ());
  AdvanceAndSearch(At(8, 0));
  TEST_EQUAL(Departures(), Times({At(8, 10), At(8, 20), At(8, 30)}), ("too late for the one of 08:00"));
  TEST_EQUAL(Get().m_selected, 0, ("never touched: it follows the list"));
  TEST_EQUAL(Get().m_time.m_utc, At(8, 0), ());

  // A time that was chosen does not move.
  WaitForSearch([this] { m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(8, 0)}); });
  auto const made = m_streets.m_made;
  Advance(300);
  RunPendingGuiTasks();
  TEST_EQUAL(m_streets.m_made, made, ());
  TEST_EQUAL(Get().m_time.m_utc, At(8, 0), ());
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_SelectedJourneyStaysUntilItArrives)
{
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  StartAndWait({kA, kC});
  m_journeys->Select(1);
  TEST_EQUAL(Get().m_selected, 1, ());
  TEST_EQUAL(Departures(), Times({At(8, 0), At(8, 10), At(8, 20)}), ());
  m_journeys->Select(0);
  TEST_EQUAL(Get().m_selected, 0, ());

  AdvanceAndSearch(At(8, 0));
  TEST_EQUAL(Departures(), Times({At(8, 0), At(8, 10), At(8, 20), At(8, 30)}), ());
  TEST_EQUAL(Get().m_selected, 0, ());
  AdvanceAndSearch(At(8, 21));
  TEST_EQUAL(Departures(), Times({At(8, 0), At(8, 30), At(8, 40), At(8, 50)}), ());
  TEST_EQUAL(Get().m_selected, 0, ());
  AdvanceAndSearch(At(8, 22));
  TEST_EQUAL(Departures(), Times({At(8, 30), At(8, 40), At(8, 50)}), ("arrived"));

  // Between the others.
  WaitForSearch([this] { m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(8, 20)}); });
  m_journeys->Select(2);
  TEST_EQUAL(Departures(), Times({At(8, 30), At(8, 40), At(8, 50)}), ("not twice"));
  TEST_EQUAL(Get().m_selected, 2, ());

  // Nobody searches when the time was chosen, but the journey goes away.
  MoveTo(At(9, 11));
  TEST_EQUAL(Get().m_selected, 2, ());
  MoveTo(At(9, 13));
  TEST_EQUAL(Get().m_selected, 0, ());
  TEST_EQUAL(Get().m_journeys.size(), 3, ());

  // One of the past can still be selected.
  m_journeys->Select(1);
  Advance(180);
  TEST_EQUAL(Get().m_selected, 1, ());

  // It has nothing to do with other points.
  StartAndWait({kA, kB});
  TEST_EQUAL(Get().m_selected, 0, ());
  TEST_EQUAL(Get().m_journeys.size(), 3, ());
}

// It answered the previous question.
UNIT_CLASS_TEST(JourneysTest, TransitJourneys_AnotherTimeReleasesTheSelectedJourney)
{
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  StartAndWait({kA, kC});
  TEST(!Get().m_isSelectedByUser, ());
  m_journeys->Select(1);
  TEST(Get().m_isSelectedByUser, ());
  WaitForSearch([this] { m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(9, 0)}); });
  TEST_EQUAL(Departures(), Times({At(9, 10), At(9, 20), At(9, 30)}), ());
  TEST_EQUAL(Get().m_selected, 0, ());
  TEST(!Get().m_isSelectedByUser, ());

  // It would arrive after the limit.
  m_journeys->Select(2);
  WaitForSearch([this] { m_journeys->SetTime(JourneyTime{Kind::ArriveBy, At(9, 0)}); });
  TEST_EQUAL(Get().m_journeys.size(), 3, ());
  for (auto const & shown : Get().m_journeys)
    TEST_LESS_OR_EQUAL(shown.m_journey.m_arrivalUtc, At(9, 0), ());
  TEST_EQUAL(Get().m_selected, 0, ());

  m_journeys->Select(2);
  WaitForSearch([this] { m_journeys->SetTime({}); });
  TEST_EQUAL(Departures(), Times({At(8, 0), At(8, 10), At(8, 20)}), ());
  TEST_EQUAL(Get().m_selected, 0, ());

  // The previous list is still there during the search: what is touched then stays.
  m_streets.Hold(true);
  m_journeys->Select(2);
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(9, 0)});
  TEST_EQUAL(Get().m_status, Status::Searching, ());
  TEST_EQUAL(Get().m_journeys.size(), 3, ());
  TEST_EQUAL(Get().m_selected, 0, ());
  TEST(!Get().m_isSelectedByUser, ());
  m_journeys->Select(1);
  WaitForSearch([this] { m_streets.Hold(false); });
  TEST_EQUAL(Departures(), Times({At(8, 10), At(9, 10), At(9, 20), At(9, 30)}), ());
  TEST_EQUAL(Get().m_selected, 0, ());
  TEST(Get().m_isSelectedByUser, ());

  // The same one again: it was not touched since.
  WaitForSearch([this] { m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(8, 5)}); });
  TEST_EQUAL(Departures()[0], At(8, 10), ());
  TEST(!Get().m_isSelectedByUser, ());
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_SelectedAgain)
{
  Install(kTisseo);
  StartAndWait({kA, kC});
  m_journeys->Select(1);

  m_streets.Hold(true);
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(9, 0)});
  int const made = m_streets.RestartHeld([this] { m_journeys->Select(1); });
  auto const seen = m_seen.size();
  m_journeys->Select(Get().m_selected);
  TEST_EQUAL(m_seen.size(), seen, ("nothing changed"));
  WaitForSearch([this] { m_streets.Hold(false); });
  TEST_EQUAL(m_streets.m_made, made, ("the search went on"));
  TEST_EQUAL(Departures(), Times({At(8, 10), At(9, 10), At(9, 20), At(9, 30)}), ());
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_SelectedDuringASearch)
{
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  StartAndWait({kA, kC});
  m_streets.Hold(true);
  Advance(60);
  m_streets.WaitUntilHeld();
  m_journeys->Select(0);
  MoveTo(At(8, 0));
  WaitForSearch([this] { m_streets.Hold(false); });
  TEST_EQUAL(Departures(), Times({At(8, 0), At(8, 10), At(8, 20), At(8, 30)}), ());
  TEST_EQUAL(Get().m_selected, 0, ());
}

// The search that a feed has started must check it too, not only the one of the next minute.
UNIT_CLASS_TEST(JourneysTest, TransitJourneys_SelectedWhileADelayIsTakenIn)
{
  Install(kTisseo);
  StartAndWait({kA, kC});
  SetFeed(kTisseoRtUrl, {Late("1-0800", "B", 60)});
  m_streets.Hold(true);
  m_journeys->SetPanelOpen(true);
  WaitUntil([this] { return !m_manager->GetJourneyNetworks(m_nowUtc)[0].m_feeds.empty(); });
  m_streets.WaitUntilHeld();
  m_journeys->Select(0);
  TEST(!Selected().m_journey.m_rides[0].m_realtimeArrival, ());
  m_streets.Hold(false);
  WaitUntil([this] { return Selected().m_journey.m_rides[0].m_realtimeArrival; });
  TEST_EQUAL(Get().m_selected, 0, ());
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_DelayOfATripThatLeftTheFeed)
{
  Install(kTisseo);
  m_nowUtc = At(7, 58);
  SetFeed(kTisseoRtUrl, {Late("1-0800", "A", 60)});
  StartAndWait({kA, kC});
  m_journeys->Select(0);
  m_journeys->SetPanelOpen(true);
  auto const ride = [this]() -> timetable::JourneyRide const & { return Selected().m_journey.m_rides[0]; };
  WaitUntil([&] { return ride().m_realtimeDeparture; });

  AdvanceAndSearch(At(8, 0));
  SetFeed(kTisseoRtUrl, {});
  AdvanceAndSearch(At(8, 2));
  AdvanceAndSearch(At(8, 9));
  TEST(!ride().m_realtimeArrival, ("the feed was read again"));
  TEST(ride().m_realtimeDeparture, ());
  TEST_EQUAL(ride().m_departureUtc, At(8, 1), ());
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_Realtime)
{
  Install(kTisseo);
  SetFeed(kTisseoRtUrl, {Late("1-0800", "B", 60), Alert(2, "R2", "Works"), Alert(5, "B", "Works"),
                         Alert(2, "R1", "Strike"), Alert(5, "A", "Closed"), Alert(2, "R3", "Elsewhere")});
  StartAndWait({kA, kC});
  m_journeys->Select(0);
  TEST(!Selected().m_journey.m_rides[0].m_realtimeArrival, ("the timetable shows first"));
  TEST(Selected().m_alerts.empty(), ());

  m_journeys->SetPanelOpen(true);
  WaitUntil([this] { return Selected().m_journey.m_rides[0].m_realtimeArrival; });
  TEST_EQUAL(Selected().m_break, JourneyBreak::None, ());
  TEST_EQUAL(Selected().m_journey.m_rides[0].m_arrivalUtc, At(8, 11), ());
  TEST_EQUAL(Selected().m_journey.m_rides[0].m_scheduledArrivalUtc, At(8, 10), ());

  // As on a stop card: the stops first, and each text once.
  auto const & alerts = Selected().m_alerts;
  TEST_EQUAL(alerts.size(), 3, ());
  TEST_EQUAL(alerts[0].m_title, "Works", ());
  TEST_EQUAL(alerts[0].m_scope, Scope::Stop, ());
  TEST_EQUAL(alerts[1].m_title, "Closed", ());
  TEST_EQUAL(alerts[2].m_title, "Strike", ());
  TEST_EQUAL(alerts[2].m_scope, Scope::Line, ());
  TEST_EQUAL(alerts[0].m_networkId, kTisseo, ());

  SetFeed(kTisseoRtUrl, {Late("1-0800", "B", 300)});
  Advance(30);
  WaitUntil([this] { return Selected().m_break != JourneyBreak::None; });
  TEST_EQUAL(Selected().m_break, JourneyBreak::MissedConnection, ());
  TEST_EQUAL(Selected().m_journey.m_rides[0].m_arrivalUtc, At(8, 15), ());
  TEST_EQUAL(Get().m_selected, 0, ());
  TEST_GREATER(Get().m_journeys.size(), 1, ("next to the new ones"));
  for (size_t i = 1; i < Get().m_journeys.size(); ++i)
    TEST_EQUAL(Get().m_journeys[i].m_break, JourneyBreak::None, (i));

  SetFeed(kTisseoRtUrl, {CancelledTrip("1-0800")});
  Advance(30);
  WaitUntil([this] { return Selected().m_break != JourneyBreak::MissedConnection; });
  TEST_EQUAL(Selected().m_break, JourneyBreak::Cancelled, ());
  TEST_EQUAL(Departures()[1], At(8, 10), ());

  SetFeed(kTisseoRtUrl, {});
  Advance(30);
  WaitUntil([this] { return Selected().m_break == JourneyBreak::None; });
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_FeedsFollowedWhileThePanelIsOpen)
{
  Publish(kLio, TwoLines(20 * 60, 21 * 60));
  Install(kTisseo);
  Install(kLio);
  SetFeed(kTisseoRtUrl, {});
  SetFeed(kLioRtUrl, {});
  StartAndWait({kA, kC});
  auto const run = [this](int64_t sec)
  {
    for (int64_t i = 0; i < sec; i += 30)
    {
      auto const asked = Gets(kTisseoRtUrl) + Gets(kLioRtUrl);
      Advance(30);
      // Enough for a download that was started, right or wrong.
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      RunPendingGuiTasks();
      if (Gets(kTisseoRtUrl) + Gets(kLioRtUrl) == asked)
        RunPendingGuiTasks();
    }
  };
  run(120);
  TEST_EQUAL(Gets(kTisseoRtUrl), 0, ("the panel is closed"));

  m_journeys->SetPanelOpen(true);
  WaitUntil([this]
  {
    return !m_manager->GetJourneyNetworks(m_nowUtc)[0].m_feeds.empty() ||
           !m_manager->GetJourneyNetworks(m_nowUtc)[1].m_feeds.empty();
  });
  run(60);
  TEST_GREATER(Gets(kTisseoRtUrl), 1, ());
  TEST_EQUAL(Gets(kLioRtUrl), 0, ("no journey takes it"));

  // The stop card adds its own, and goes on alone.
  m_manager->WatchStop(TransitNetworksManager::MapStop{kA, "A", false /* station */, "HG"});
  run(30);
  TEST_GREATER(Gets(kLioRtUrl), 0, ());
  m_journeys->SetPanelOpen(false);
  run(30);
  auto const tisseo = Gets(kTisseoRtUrl), lio = Gets(kLioRtUrl);
  run(60);
  TEST_GREATER(Gets(kTisseoRtUrl), tisseo, ());
  TEST_GREATER(Gets(kLioRtUrl), lio, ());

  m_manager->WatchStop(std::nullopt);
  run(30);
  auto const last = Gets(kTisseoRtUrl);
  run(120);
  TEST_EQUAL(Gets(kTisseoRtUrl), last, ());
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_ManualRefresh)
{
  m_connection = timetable::Connection::Mobile;
  Install(kTisseo);
  {
    std::lock_guard lock(m_rtFetcher.m_mutex);
    m_rtFetcher.m_remotes[kTisseoRtUrl] = {200, RtFeed(m_nowUtc, {}) + Field(99, std::string(3 << 20, 'x'))};
  }
  StartAndWait({kA, kC});
  TEST(!Get().m_manualRefresh, ("its size is not known yet"));
  m_journeys->SetPanelOpen(true);
  WaitUntil([this] { return Get().m_manualRefresh && !Get().m_networks[0].m_feeds.empty(); });
  TEST_EQUAL(Get().m_realtimeAtUtc, m_nowUtc, ());

  // Without any new search.
  auto const made = m_streets.m_made;
  m_manager->SetRealtimePolicy(true /* enabled */, false /* saveData */);
  TEST(!Get().m_manualRefresh, ());
  TEST_EQUAL(m_streets.m_made, made, ());
}

// Nothing tells that a feed is too old, and at a time that was chosen no search comes with the minutes.
UNIT_CLASS_TEST(JourneysTest, TransitJourneys_OldEstimatesAtAChosenTime)
{
  // The feed is only read when the user asks for it.
  m_connection = timetable::Connection::Mobile;
  auto const publish = [this]
  {
    std::lock_guard lock(m_rtFetcher.m_mutex);
    m_rtFetcher.m_remotes[kTisseoRtUrl] = {
        200, RtFeed(m_nowUtc, {Late("1-0910", "B", 300)}) + Field(99, std::string(3 << 20, 'x'))};
  };
  // Enough for a search that was started, right or wrong.
  auto const settle = [this]
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    RunPendingGuiTasks();
    RunPendingGuiTasks();
  };
  auto const minute = [&]
  {
    Advance(60);
    settle();
  };
  auto const isRealtime = [this] { return Selected().m_journey.m_rides[0].m_realtimeArrival; };
  auto const waitForTheTimetable = [&]
  {
    base::Timer const timer;
    while (isRealtime() && timer.ElapsedSeconds() < 5)
      settle();
    TEST(!isRealtime(), ());
  };

  Install(kTisseo);
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(9, 0)});
  StartAndWait({kA, kC});
  m_journeys->Select(0);
  TEST_EQUAL(Departures()[0], At(9, 10), ());
  publish();
  m_journeys->SetPanelOpen(true);
  WaitUntil(isRealtime);
  TEST_EQUAL(Selected().m_break, JourneyBreak::MissedConnection, ());
  TEST(Get().m_manualRefresh, ());

  auto const made = m_streets.CountMade();
  for (int i = 0; i < 5; ++i)
    minute();
  TEST(isRealtime(), ());
  TEST_EQUAL(m_streets.CountMade(), made, ("the feed is still fresh"));
  Advance(60);
  waitForTheTimetable();
  TEST_EQUAL(Selected().m_break, JourneyBreak::None, ());
  TEST_EQUAL(Get().m_time.m_utc, At(9, 0), ());
  for (int i = 0; i < 5; ++i)
    minute();
  TEST_EQUAL(m_streets.CountMade(), made + 1, ("one search for one change"));

  publish();
  m_manager->RefreshRealtime();
  WaitUntil(isRealtime);
  TEST_EQUAL(m_streets.CountMade(), made + 2, ());
  m_journeys->SetPanelOpen(false);
  for (int i = 0; i < 10; ++i)
    minute();
  TEST(isRealtime(), ());
  TEST_EQUAL(m_streets.CountMade(), made + 2, ("the panel is closed"));
  m_journeys->SetPanelOpen(true);
  waitForTheTimetable();
  TEST_EQUAL(m_streets.CountMade(), made + 3, ());
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_NetworkRemoved)
{
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  StartAndWait({kA, kC});
  m_journeys->Select(1);
  Change([this] { m_manager->Remove(kTisseo); });
  TEST_EQUAL(Get().m_journeys.size(), 3, ("until the search ends"));
  WaitUntil([this] { return Get().m_journeys.size() == 1; });

  TEST_EQUAL(Get().m_status, Status::Ready, ());
  TEST_EQUAL(Get().m_found, Status::NoTimetable, ());
  TEST_EQUAL(Departures(), Times{At(8, 10)}, ());
  TEST_EQUAL(Selected().m_break, JourneyBreak::None, ());
  // Its lines can still be read.
  auto const & ride = Selected().m_journey.m_rides[0];
  auto const & tt = Get().m_networks.at(ride.m_network).m_timetable->m_timetable;
  TEST_EQUAL(tt.Routes()[tt.TripsOf(ride.m_pattern)[ride.m_tripInPattern].m_route].m_shortName, "1", ());

  AdvanceAndSearch(At(8, 32));
  TEST_EQUAL(Get().m_status, Status::NoTimetable, ());
  TEST(Get().m_journeys.empty(), ());
}

// The rides of a journey name other trips in another version of the timetable, or none.
UNIT_CLASS_TEST(JourneysTest, TransitJourneys_NetworkUpdated)
{
  Install(kTisseo);
  SetFeed(kTisseoRtUrl, {Late("1-0810", "B", 60)});
  m_journeys->SetPanelOpen(true);
  StartAndWait({kA, kC});
  m_journeys->Select(1);
  WaitUntil([this] { return Selected().m_journey.m_rides[0].m_realtimeArrival; });

  // Only the trip of 09:00 is left.
  Publish(kTisseo, TwoLines(9 * 60, 9 * 60));
  Change([this] { m_manager->Update(kTisseo); });
  WaitUntil([this] { return Get().m_journeys.size() == 2; });
  TEST_EQUAL(Departures(), Times({At(8, 10), At(9, 0)}), ());
  TEST_EQUAL(Get().m_selected, 0, ());
  TEST_EQUAL(Get().m_networks.size(), 2, ());

  SetFeed(kTisseoRtUrl, {Late("1-0810", "B", 600), Late("1-0900", "B", 60)});
  Advance(30);
  WaitUntil([this] { return Get().m_journeys[1].m_journey.m_rides[0].m_realtimeArrival; });
  TEST_EQUAL(Selected().m_break, JourneyBreak::None, ());
  TEST(Selected().m_journey.m_rides[0].m_realtimeArrival, ());
  TEST_EQUAL(Selected().m_journey.m_rides[0].m_arrivalUtc, At(8, 21), ("the time it had"));
}

// The new version has the same trips.
UNIT_CLASS_TEST(JourneysTest, TransitJourneys_NetworkImportedAgain)
{
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  StartAndWait({kA, kC});
  m_journeys->Select(1);
  auto const old = Get().m_networks[0].m_timetable;
  Publish(kTisseo, TwoLines());
  Change([this] { m_manager->Update(kTisseo); });
  WaitUntil([&] { return Get().m_networks[0].m_timetable != old; });
  TEST_EQUAL(Get().m_networks.size(), 2, ());
  TEST_EQUAL(Departures(), Times({At(8, 0), At(8, 10), At(8, 20)}), ("not twice"));
  TEST_EQUAL(Get().m_selected, 1, ());

  // Of the same line, but not the same journey.
  WaitForSearch([this] { m_journeys->Start({kA, kB}); });
  m_journeys->Select(1);
  auto const other = Get().m_networks[0].m_timetable;
  Publish(kTisseo, TwoLines(8 * 60 + 5));
  Change([this] { m_manager->Update(kTisseo); });
  WaitUntil([&] { return Get().m_networks[0].m_timetable != other; });
  TEST_EQUAL(Departures(), Times({At(8, 5), At(8, 10), At(8, 15), At(8, 25)}), ());
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_ShowNext)
{
  Install(kTisseo);
  StartAndWait({kA, kC});
  m_journeys->ShowNext();
  TEST(!Get().m_now, ());
  TEST_EQUAL(Get().m_time.m_utc, At(8, 19, 1), ("the last one leaves at 08:19"));
  m_journeys->ShowNext();
  TEST_EQUAL(Get().m_time.m_utc, At(8, 19, 1), ("the next ones are not there yet"));
  WaitForStatus(Status::Ready);
  TEST_EQUAL(Departures(), Times({At(8, 30), At(8, 40), At(8, 50), At(9, 0), At(9, 10), At(9, 20)}), ());

  // A journey that was selected stays in the list, but does not count.
  WaitForSearch([this] { m_journeys->SetTime(JourneyTime{Kind::ArriveBy, At(12, 0)}); });
  TEST_EQUAL(Departures(), Times({At(11, 10), At(11, 20), At(11, 30)}), ());
  m_journeys->Select(0);
  WaitForSearch([this] { m_journeys->ShowNext(); });
  TEST_EQUAL(Get().m_time.m_utc, At(11, 31, 59), ("the first one arrives at 11:32"));
  TEST(Get().m_time.m_kind == Kind::ArriveBy, ());
  TEST_EQUAL(Departures(), Times({At(10, 10), At(10, 20), At(10, 30), At(10, 40), At(10, 50), At(11, 0), At(11, 10)}),
             ());
  TEST_EQUAL(Get().m_selected, 6, ());
  WaitForSearch([this] { m_journeys->ShowNext(); });
  TEST_EQUAL(Get().m_time.m_utc, At(10, 31, 59), ());

  // From the list on the screen, whatever is searched.
  m_streets.Hold(true);
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(11, 0)});
  int const made = m_streets.RestartHeld([this] { m_journeys->ShowNext(); });
  TEST(Get().m_time.m_kind == Kind::ArriveBy, ());
  TEST_EQUAL(Get().m_time.m_utc, At(9, 31, 59), ());
  // Again: it is what is searched already.
  m_journeys->ShowNext();
  WaitForSearch([this] { m_streets.Hold(false); });
  TEST_EQUAL(Get().m_time.m_utc, At(9, 31, 59), ());
  TEST_EQUAL(m_streets.m_made, made, ());
}

// Line 3 is shown for a change from line 1: the trips of line 1 before it come next. Those of 08:40:30
// and 09:19:30 leave half a minute after the last journey of a list, or arrive half a minute before it.
UNIT_CLASS_TEST(JourneysTest, TransitJourneys_ShowNextSkipsNothing)
{
  auto files = TwoLines(8 * 60, 10 * 60);
  files["trips.txt"] += "R3,WK,3-0825,\nR3,WK,3-0935,\nR1,WK,1-0840b,\nR1,WK,1-0919,\n";
  files["stop_times.txt"] +=
      "3-0825,08:25:00,08:25:00,A,1\n3-0825,08:35:00,08:35:00,B,2\n"
      "3-0935,09:35:00,09:35:00,A,1\n3-0935,09:45:00,09:45:00,B,2\n"
      "1-0840b,08:40:30,08:40:30,A,1\n1-0840b,08:50:30,08:50:30,B,2\n"
      "1-0919,09:19:30,09:19:30,A,1\n1-0919,09:29:30,09:29:30,B,2\n";
  Publish(kTisseo, files);
  Install(kTisseo);
  auto const showAll = [this](int64_t lastUtc)
  {
    std::set<int64_t> departures;
    bool const isLater = Get().m_time.m_kind == Kind::DepartAt;
    while (true)
    {
      auto const shown = Departures();
      departures.insert(shown.begin(), shown.end());
      if (base::IsExist(shown, lastUtc))
        return departures;
      auto const before = Get().m_time.m_utc;
      WaitForSearch([this] { m_journeys->ShowNext(); });
      TEST(isLater ? Get().m_time.m_utc > before : Get().m_time.m_utc < before, ());
    }
  };
  std::set<int64_t> all{At(8, 25), At(9, 35), At(8, 40, 30), At(9, 19, 30)};
  for (int minute = 0; minute <= 120; minute += 10)
    all.insert(At(8, minute));

  StartAndWait({kA, kB});
  TEST_EQUAL(Departures(), Times({At(8, 0), At(8, 10), At(8, 25)}), ());
  auto seen = showAll(At(10, 0));
  TEST(std::ranges::includes(seen, all), (seen));

  WaitForSearch([this] { m_journeys->SetTime(JourneyTime{Kind::ArriveBy, At(10, 10)}); });
  TEST_EQUAL(Departures(), Times({At(9, 35), At(9, 50), At(10, 0)}), ());
  seen = showAll(At(8, 0));
  TEST(std::ranges::includes(seen, all), (seen));
}

// Lines 2 and 3 only run once from A to B: the first answer to a question shows them for a change from line 1, the
// following ones do not.
UNIT_CLASS_TEST(JourneysTest, TransitJourneys_ShowNextInOrder)
{
  auto files = TwoLines(8 * 60, 10 * 60);
  files["trips.txt"] += "R2,WK,2-0815,\nR3,WK,3-0825,\n";
  files["stop_times.txt"] +=
      "2-0815,08:15:00,08:15:00,A,1\n2-0815,08:25:00,08:25:00,B,2\n"
      "3-0825,08:25:00,08:25:00,A,1\n3-0825,08:35:00,08:35:00,B,2\n";
  Publish(kTisseo, files);
  Publish(kLio, TwoLines(20 * 60, 21 * 60));
  Install(kTisseo);
  SetFeed(kTisseoRtUrl, {});
  m_journeys->SetPanelOpen(true);
  StartAndWait({kA, kB});
  Times const different{At(8, 0), At(8, 15), At(8, 25)},
      next{At(8, 10), At(8, 15), At(8, 20), At(8, 25), At(8, 30), At(8, 40)},
      afterNext{At(8, 50), At(9, 0), At(9, 10), At(9, 20), At(9, 30), At(9, 40)};
  TEST_EQUAL(Departures(), different, ());
  WaitUntil([this] { return !Get().m_networks[0].m_feeds.empty(); });
  WaitForSearch([this] { m_journeys->ShowNext(); });
  TEST_EQUAL(Departures(), next, ());

  // Neither a feed, nor a network, nor the panel that opens again asks another question.
  auto const isLate = [this](int64_t arrivalUtc)
  { return Get().m_journeys.at(0).m_journey.m_rides[0].m_arrivalUtc == arrivalUtc; };
  SetFeed(kTisseoRtUrl, {Late("1-0810", "B", 60)});
  Advance(30);
  WaitUntil([&] { return isLate(At(8, 21)); });
  TEST_EQUAL(Departures(), next, ("a feed"));
  Install(kLio);
  WaitUntil([this] { return Get().m_networks.size() == 2; });
  TEST_EQUAL(Departures(), next, ("a network"));
  m_journeys->SetPanelOpen(false);
  Advance(120);
  WaitForSearch([this] { m_journeys->SetPanelOpen(true); });
  TEST_EQUAL(Departures(), next, ("the panel"));
  StartAndWait({kA, kB});
  TEST_EQUAL(Departures(), next, ("the same ends"));
  WaitForSearch([this] { m_journeys->ShowNext(); });
  TEST_EQUAL(Departures(), afterNext, ());

  JourneyTime const early{Kind::DepartAt, At(7, 55)};
  WaitForSearch([&] { m_journeys->SetTime(early); });
  TEST_EQUAL(Departures(), different, ("another time"));
  WaitForSearch([this] { m_journeys->ShowNext(); });
  TEST_EQUAL(Departures(), next, ());
  WaitForSearch([this] { m_journeys->SetTime({}); });
  TEST_EQUAL(Departures(), different, ("now"));

  // The time stays, the question is another one.
  WaitForSearch([this] { m_journeys->ShowNext(); });
  StartAndWait({kA, {43.6499, 1.44}});
  TEST_EQUAL(Departures(), Times({At(8, 10), At(8, 15), At(8, 25)}), ("other ends"));
  WaitForSearch([this] { m_journeys->ShowNext(); });
  m_journeys->Stop();
  WaitForSearch([&]
  {
    m_journeys->SetTime(early);
    m_journeys->Start({kA, kB});
  });
  TEST_EQUAL(Departures(), different, ("started again"));

  // The time that the next ones would be asked at is chosen by hand, and is another question until they are asked for.
  m_streets.Hold(true);
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(8, 9)});
  m_journeys->ShowNext();
  WaitForSearch([this] { m_streets.Hold(false); });
  TEST_EQUAL(Departures(), next, ());
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_NothingNextToAWalk)
{
  // 25 minutes on foot, or a ride of ten minutes.
  ms::LatLon constexpr kNearA(43.6187, 1.44);
  auto files = TwoLines();
  files["stops.txt"] = "stop_id,stop_name,stop_lat,stop_lon\nA,A,43.60,1.44\nB,B,43.6187,1.44\nC,C,43.70,1.44\n";
  Publish(kTisseo, files);
  Install(kTisseo);
  TEST(!Get().m_hasNext, ());
  m_journeys->Start({kA, kNearA});
  TEST(!Get().m_hasNext, ("no answer yet"));
  WaitForStatus(Status::Ready);
  TEST(!Get().m_journeys.empty() && Get().m_walkOnly, ());
  TEST(Get().m_hasNext, ());

  // The selected journey is no reason for later ones, but those of the last answer are until the next one.
  JourneyTime const afterTheLastDay{Kind::DepartAt, At(20, 0) + 78 * 86400};
  m_journeys->SetTime(afterTheLastDay);
  m_journeys->Select(0);
  TEST_EQUAL(Get().m_status, Status::Searching, ());
  TEST(Get().m_hasNext, ());
  WaitForStatus(Status::Ready);
  TEST_EQUAL(Get().m_found, Status::Ready, ());
  TEST_EQUAL(Get().m_journeys.size(), 1, ());
  TEST(Get().m_walkOnly, ());
  TEST(!Get().m_hasNext, ());
  m_journeys->ShowNext();
  TEST_EQUAL(Get().m_time.m_utc, afterTheLastDay.m_utc, ());

  // Two steps away.
  WaitForSearch([this] { m_journeys->SetTime({}); });
  TEST(Get().m_hasNext, ());
  StartAndWait({kA, {43.602, 1.442}});
  TEST_EQUAL(Get().m_found, Status::Ready, ());
  TEST(Get().m_journeys.empty() && Get().m_walkOnly, ());
  TEST(!Get().m_hasNext, ());
  m_journeys->ShowNext();
  TEST(Get().m_now, ());

  StartAndWait({kC, kA}, Status::NoJourney);
  TEST(!Get().m_hasNext, ());
  m_journeys->Stop();
  TEST(!Get().m_hasNext, ());
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_Stop)
{
  Install(kTisseo);
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(9, 0)});
  StartAndWait({kA, kC});
  m_journeys->Select(1);
  m_streets.Hold(true);
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(10, 0)});
  m_streets.WaitUntilHeld();
  m_journeys->Stop();
  TEST_EQUAL(Get().m_status, Status::Idle, ());
  TEST(Get().m_journeys.empty(), ());
  TEST(Get().m_networks.empty(), ());
  m_seen.clear();
  m_streets.Hold(false);
  Advance(120);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  RunPendingGuiTasks();
  TEST(m_seen.empty(), ());

  StartAndWait({kA, kC});
  TEST(Get().m_now, ());
  TEST_EQUAL(Departures()[0], At(8, 0), ());
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_DestroyedDuringASearch)
{
  Install(kTisseo);
  m_streets.Hold(true);
  m_journeys->SetPanelOpen(true);
  m_journeys->Start({kA, kC});
  m_streets.WaitUntilHeld();
  m_seen.clear();
  base::Timer const timer;
  m_journeys.reset();
  TEST_LESS(timer.ElapsedSeconds(), 5, ());
  // The answer of the interrupted search is there already.
  RunPendingGuiTasks();
  Advance(120);
  Publish(kLio, TwoLines());
  Install(kLio);
  RunPendingGuiTasks();
  TEST(m_seen.empty(), ());
}

// What is still queued for the gui thread when the object goes away finds its memory as it was, and must not use it.
UNIT_CLASS_TEST(JourneysTest, TransitJourneys_LateTasksAfterTheDestruction)
{
  Install(kTisseo);
  m_journeys.reset();
  int made = 0;
  for (bool const isAnswered : {false, true})
  {
    std::allocator<TransitJourneys> memory;
    auto * journeys = memory.allocate(1);
    SCOPE_GUARD(free, [&] { memory.deallocate(journeys, 1); });
    std::construct_at(journeys, *m_manager, MakeEnv());
    m_tasks.clear();
    journeys->SetPanelOpen(true);
    journeys->Start({kA, kC});
    m_streets.WaitUntilFreed(++made);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    if (isAnswered)
      RunPendingGuiTasks();
    TEST_EQUAL(journeys->Get().m_status, isAnswered ? Status::Ready : Status::Searching, ());
    std::destroy_at(journeys);

    m_envCalls = 0;
    RunPendingGuiTasks();
    TEST_EQUAL(m_envCalls, 0, ("the answer"));
    TEST(!m_tasks.empty(), ("the timer"));
    Advance(120);
    TEST_EQUAL(m_envCalls, 0, ("the timer", isAnswered));
  }
}

UNIT_CLASS_TEST(JourneysTest, TransitJourneys_TransfersAreWorkedOutOncePerSetOfTimetables)
{
  Publish(kLio, TwoLines());
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  StartAndWait({kA, kC});
  AdvanceAndSearch(At(7, 51));
  StartAndWait({kA, kB});
  TEST_EQUAL(m_journeys->LinksBuiltForTesting(), 1, ());

  Install(kLio);
  WaitUntil([this] { return Get().m_networks.size() == 2; });
  TEST_EQUAL(m_journeys->LinksBuiltForTesting(), 2, ());

  Publish(kLio, TwoLines(9 * 60));
  auto const old = Get().m_networks;
  Change([this] { m_manager->Update(kLio); });
  WaitUntil([&]
  {
    return Get().m_networks[0].m_timetable != old[0].m_timetable ||
           Get().m_networks[1].m_timetable != old[1].m_timetable;
  });
  TEST_EQUAL(m_journeys->LinksBuiltForTesting(), 3, ());
}

UNIT_TEST(TransitJourneys_ResultOf)
{
  using routing::RouterResultCode;
  TEST(ResultOf(Status::Ready) == RouterResultCode::NoError, ());
  TEST(ResultOf(Status::NoJourney) == RouterResultCode::NoError, ());
  TEST(ResultOf(Status::MissingMaps) == RouterResultCode::NeedMoreMaps, ());
  TEST(!ResultOf(Status::Idle), ());
  TEST(!ResultOf(Status::Searching), ());
  TEST(!ResultOf(Status::NoTimetable), ());
}

class EndlessRouter : public routing::IRouter
{
public:
  std::string GetName() const override { return "endless"; }
  void SetGuides(routing::GuidesTracks &&) override {}
  routing::RouterResultCode CalculateRoute(routing::Checkpoints const &, m2::PointD const &, bool,
                                           routing::RouterDelegate const & delegate, routing::Route &) override
  {
    while (!delegate.IsCancelled())
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    return routing::RouterResultCode::Cancelled;
  }
  bool FindClosestProjectionToRoad(m2::PointD const &, m2::PointD const &, double, routing::EdgeProj &) override
  {
    return false;
  }
};

// Finds a route without any map, once |isHeld| is false.
class HeldRouter : public EndlessRouter
{
public:
  explicit HeldRouter(std::atomic<bool> const & isHeld) : m_isHeld(isHeld) {}
  std::string GetName() const override { return "held"; }
  routing::RouterResultCode CalculateRoute(routing::Checkpoints const & checkpoints, m2::PointD const & direction,
                                           bool adjustToPrevRoute, routing::RouterDelegate const & delegate,
                                           routing::Route & route) override
  {
    while (m_isHeld && !delegate.IsCancelled())
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    return m_router->CalculateRoute(checkpoints, direction, adjustToPrevRoute, delegate, route);
  }

private:
  std::atomic<bool> const & m_isHeld;
  std::unique_ptr<routing::IRouter> const m_router = std::make_unique<routing::RulerRouter>();
};

// The routing manager of a framework that has no map: the calculation without timetables always asks for the real one.
class JourneysRoutingTest : public JourneysTest
{
public:
  JourneysRoutingTest() : m_lastUsedRouter(routing::GetLastUsedRouter())
  {
    // The framework runs the threads of the platform itself. The manager still posts to them while it loads.
    WaitUntil([this] { return !m_manager->IsLoading(); });
    m_runner.reset();
    CreateFramework();
    Routing().SetTransitJourneys(m_journeys.get());
  }

  ~JourneysRoutingTest()
  {
    Routing().SetTransitJourneys(nullptr);
    Routing().SetLastUsedRouter(m_lastUsedRouter);
  }

protected:
  using Code = routing::RouterResultCode;
  using Answer = std::pair<Code, storage::CountriesSet>;

  void CreateFramework()
  {
    m_framework.reset();
    m_framework = std::make_unique<Framework>(FrameworkParams(false /* m_enableDiffs */));
    Routing().SetRouteBuildingListener([this](Code code, storage::CountriesSet const & maps)
    {
      m_answers.push_back({code, maps});
      if (m_isDone && m_isDone())
        testing::StopEventLoop();
    });
    CountSessionAnswers();
    Routing().SetRouter(routing::RouterType::Transit);
  }

  // The listener does not hear of every answer of the session.
  void CountSessionAnswers()
  {
    auto const counted = [this](auto handler)
    {
      return [this, handler](auto const &... args)
      {
        (Routing().*handler)(args...);
        ++m_sessionAnswers;
        if (m_isDone && m_isDone())
          testing::StopEventLoop();
      };
    };
    Routing().RoutingSession().SetRoutingCallbacks(
        counted(&RoutingManager::OnBuildRouteReady), counted(&RoutingManager::OnRebuildRouteReady),
        counted(&RoutingManager::OnNeedMoreMaps), counted(&RoutingManager::OnRemoveRoute));
  }

  RoutingManager & Routing() { return m_framework->GetRoutingManager(); }

  void AddPoint(RouteMarkType type, ms::LatLon const & pos)
  {
    RouteMarkData point;
    point.m_pointType = type;
    point.m_position = mercator::FromLatLon(pos);
    Routing().AddRoutePoint(std::move(point));
  }

  void Build(ms::LatLon const & from, ms::LatLon const & to)
  {
    AddPoint(RouteMarkType::Start, from);
    AddPoint(RouteMarkType::Finish, to);
    Routing().BuildRoute();
  }

  void WaitForAnswers(size_t count)
  {
    WaitUntil([this, count] { return m_answers.size() >= count; });
    TEST_EQUAL(m_answers.size(), count, ());
  }

  // Until the session has ended as many searches, those that were cancelled left out.
  void WaitForSessionAnswers(size_t count)
  {
    WaitUntil([this, count] { return m_sessionAnswers >= count; });
    TEST_EQUAL(m_sessionAnswers, count, ());
  }

  // The answers that are late by now, if any.
  void ReleaseLateAnswers()
  {
    m_streets.Hold(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    RunPendingGuiTasks();
  }

  // Of the networks.
  JourneyTime const kAfterTheLastDay{Kind::DepartAt, At(9, 0) + 365 * 86400};
  Answer const kJourneys = {Code::NoError, {}};
  Answer const kWithoutTimetables = {Code::NeedMoreMaps, {"France_Midi-Pyrenees_Haute-Garonne"}};

  routing::RouterType const m_lastUsedRouter;
  std::unique_ptr<Framework> m_framework;
  std::vector<Answer> m_answers;
  size_t m_sessionAnswers = 0;
};

UNIT_CLASS_TEST(JourneysRoutingTest, TransitJourneys_RouteAnsweredByJourneys)
{
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  TEST(!Routing().AreJourneysShown(), ());
  Build(kA, kC);
  TEST(Routing().AreJourneysShown(), ("as soon as they are searched"));
  TEST(Routing().CouldAddIntermediatePoint(), ());
  WaitForAnswers(1);
  TEST(m_answers[0] == kJourneys, ());
  TEST_EQUAL(Get().m_status, Status::Ready, ());
  TEST(Routing().AreJourneysShown(), ());
  TEST(Routing().CouldAddIntermediatePoint(), ());
  TEST(!Routing().IsRoutingActive(), ());

  // Neither the refresh of every minute nor another time is another answer.
  AdvanceAndSearch(At(7, 51));
  WaitForSearch([this] { m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(9, 0)}); });
  TEST_EQUAL(m_answers.size(), 1, ());

  Build(kC, kA);
  WaitForAnswers(2);
  TEST(m_answers[1] == kJourneys, ());
  TEST_EQUAL(Get().m_status, Status::NoJourney, ());
  TEST(Routing().AreJourneysShown(), ());

  Routing().CloseRouting(true /* removeRoutePoints */);
  TEST(!Routing().AreJourneysShown(), ());
  TEST(!Routing().CouldAddIntermediatePoint(), ());
  TEST_EQUAL(Get().m_status, Status::Idle, ());
}

UNIT_CLASS_TEST(JourneysRoutingTest, TransitJourneys_RouteWithoutTimetables)
{
  m_journeys->SetPanelOpen(true);
  Build(kA, kC);
  WaitForAnswers(1);
  TEST(m_answers[0] == kWithoutTimetables, (m_answers));
  TEST(!Routing().AreJourneysShown(), ());
  TEST(Routing().IsRoutingActive(), ());
  // Not calculated again by the refresh.
  AdvanceAndSearch(At(7, 51));
  ReleaseLateAnswers();
  TEST_EQUAL(m_answers.size(), 1, ());

  Install(kTisseo);
  WaitForAnswers(2);
  TEST(m_answers[1] == kJourneys, ("the network that was just installed is used"));
  TEST(Routing().AreJourneysShown(), ());
  TEST(!Routing().IsRoutingActive(), ());

  // The route without timetables is tried again, but nobody asked for its maps.
  Change([this] { m_manager->Remove(kTisseo); });
  WaitForStatus(Status::NoTimetable);
  TEST(!Routing().AreJourneysShown(), ());
  TEST(Routing().IsRoutingActive(), ());
  WaitForSessionAnswers(2);
  TEST_EQUAL(m_answers.size(), 2, (m_answers));

  Install(kTisseo);
  WaitForAnswers(3);
  TEST(m_answers[2] == kJourneys, (m_answers));

  // The user asks.
  Change([this] { m_manager->Remove(kTisseo); });
  WaitForSessionAnswers(3);
  Routing().BuildRoute();
  WaitForAnswers(4);
  TEST(m_answers[3] == kWithoutTimetables, (m_answers));
}

UNIT_CLASS_TEST(JourneysRoutingTest, TransitJourneys_RouteNeedsMaps)
{
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  Build(kA, kNearC);
  WaitForAnswers(1);
  TEST(m_answers[0] == Answer(Code::NeedMoreMaps, {"Tarn"}), (m_answers));
  TEST(Routing().CouldAddIntermediatePoint(), ());

  m_maps.insert("Tarn");
  Advance(60);
  WaitForAnswers(2);
  TEST(m_answers[1] == kJourneys, (m_answers));

  // The user deletes the map.
  m_maps.erase("Tarn");
  Advance(60);
  WaitForStatus(Status::MissingMaps);
  TEST_EQUAL(Get().m_missingMaps, std::vector<std::string>{"Tarn"}, ());
  TEST_EQUAL(m_answers.size(), 2, (m_answers));
  TEST(Routing().AreJourneysShown(), ());

  Routing().BuildRoute();
  WaitForAnswers(3);
  TEST(m_answers[2] == Answer(Code::NeedMoreMaps, {"Tarn"}), (m_answers));
}

// It is still offered, but the user who asks for the route again wants the others.
UNIT_CLASS_TEST(JourneysRoutingTest, TransitJourneys_RouteNeedsMapsNextToASelectedJourney)
{
  m_maps.insert("Tarn");
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  Build(kA, kNearC);
  WaitForAnswers(1);
  m_journeys->Select(1);
  m_maps.erase("Tarn");
  AdvanceAndSearch(At(7, 51));
  TEST_EQUAL(Get().m_found, Status::MissingMaps, ());
  TEST_EQUAL(m_answers.size(), 1, ("nobody asked"));

  Routing().BuildRoute();
  WaitForAnswers(2);
  TEST(m_answers[1] == Answer(Code::NeedMoreMaps, {"Tarn"}), (m_answers));
  TEST_EQUAL(Get().m_status, Status::Ready, ());
  TEST(Routing().AreJourneysShown(), ());

  // It is not told again by the refresh.
  AdvanceAndSearch(At(7, 52));
  TEST_EQUAL(m_answers.size(), 2, (m_answers));
}

// While the route without timetables is searched: whichever comes first, the user hears of one error.
UNIT_CLASS_TEST(JourneysRoutingTest, TransitJourneys_RouteNeedsMapsDuringTheOtherSearch)
{
  Install(kTisseo);
  m_journeys->SetTime(kAfterTheLastDay);
  Build(kA, kNearC);
  WaitForSessionAnswers(1);
  TEST_EQUAL(m_answers.size(), 1, (m_answers));
  TEST_EQUAL(m_answers[0].first, Code::NeedMoreMaps, ());
  m_journeys->SetTime({});
  WaitForStatus(Status::MissingMaps);
  TEST_EQUAL(m_answers.size(), 1, (m_answers));

  Routing().CloseRouting(true /* removeRoutePoints */);
  Routing().RoutingSession().SetRouter(std::make_unique<EndlessRouter>(), nullptr);
  m_journeys->SetTime(kAfterTheLastDay);
  Build(kA, kNearC);
  WaitForStatus(Status::NoTimetable);
  m_journeys->SetTime({});
  WaitForAnswers(2);
  TEST(m_answers[1] == Answer(Code::NeedMoreMaps, {"Tarn"}), (m_answers));
  TEST_EQUAL(m_sessionAnswers, 1, ());
}

UNIT_CLASS_TEST(JourneysRoutingTest, TransitJourneys_RouteOfTheSession)
{
  // It needs no map.
  Routing().RoutingSession().SetRouter(std::make_unique<routing::RulerRouter>(), nullptr);
  Install(kTisseo);
  m_journeys->SetTime(kAfterTheLastDay);
  Build(kA, kNearC);
  WaitForAnswers(1);
  TEST(m_answers[0] == Answer(Code::NoError, {}), (m_answers));
  TEST_EQUAL(m_sessionAnswers, 1, ());
  TEST(Routing().IsRoutingActive(), ());

  // The user has a route: that the maps for a better one are missing is not told.
  m_journeys->SetTime({});
  WaitForStatus(Status::MissingMaps);
  TEST_EQUAL(m_answers.size(), 1, (m_answers));

  // Another route is.
  WaitForSearch([this] { m_journeys->SetTime(kAfterTheLastDay); });
  WaitForAnswers(2);
  TEST(m_answers[1] == Answer(Code::NoError, {}), (m_answers));
}

// The session has other errors than the missing maps: here, that the points are on none.
UNIT_CLASS_TEST(JourneysRoutingTest, TransitJourneys_RouteAtSea)
{
  auto files = TwoLines();
  files["stops.txt"] = "stop_id,stop_name,stop_lat,stop_lon\nA,A,30.00,-40.00\nB,B,30.05,-40.00\nC,C,30.10,-40.00\n";
  Publish(kTisseo, files);
  m_journeys->SetPanelOpen(true);
  Build({30.00, -40.00}, {30.10, -40.00});
  WaitForAnswers(1);
  TEST(m_answers[0] == Answer(Code::InternalError, {}), (m_answers));

  Install(kTisseo);
  WaitForAnswers(2);
  TEST(m_answers[1] == kJourneys, (m_answers));
  Change([this] { m_manager->Remove(kTisseo); });
  WaitForStatus(Status::NoTimetable);
  TEST_EQUAL(Get().m_untoldResult, Status::Idle, ("not known yet"));
  WaitForSessionAnswers(2);
  TEST_EQUAL(m_answers.size(), 2, (m_answers));
  TEST_EQUAL(Get().m_untoldResult, Status::NoJourney, ());
  TEST_EQUAL(m_seen.back().m_untoldResult, Status::NoJourney, ("the panel is told"));
  AdvanceAndSearch(At(7, 52));
  TEST_EQUAL(Get().m_untoldResult, Status::NoJourney, ("the session does not search again"));

  Install(kTisseo);
  WaitForStatus(Status::Ready);
  TEST_EQUAL(Get().m_untoldResult, Status::Idle, ());
}

UNIT_CLASS_TEST(JourneysRoutingTest, TransitJourneys_OtherRouteNeedsMapsAfterARefresh)
{
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  Build(kA, kC);
  WaitForAnswers(1);
  Change([this] { m_manager->Remove(kTisseo); });
  WaitForSessionAnswers(1);
  TEST(m_answers == std::vector<Answer>({kJourneys}), (m_answers));
  TEST_EQUAL(Get().m_status, Status::NoTimetable, ());
  TEST_EQUAL(Get().m_untoldResult, Status::MissingMaps, ());

  // What the user asks for is told.
  Routing().BuildRoute();
  TEST_EQUAL(Get().m_untoldResult, Status::Idle, ());
  WaitForAnswers(2);
  TEST(m_answers[1] == kWithoutTimetables, (m_answers));
  TEST_EQUAL(Get().m_untoldResult, Status::Idle, ());

  Routing().CloseRouting(true /* removeRoutePoints */);
  TEST_EQUAL(Get().m_untoldResult, Status::Idle, ());
}

UNIT_CLASS_TEST(JourneysRoutingTest, TransitJourneys_LateAnswerOfAClosedRoute)
{
  Install(kTisseo);
  m_streets.Hold(true);
  Build(kA, kC);
  m_streets.WaitUntilHeld();
  Routing().CloseRouting(true /* removeRoutePoints */);
  ReleaseLateAnswers();
  TEST(m_answers.empty(), (m_answers));
  TEST(!Routing().AreJourneysShown(), ());

  // The search is over, but the gui thread has not taken its answer yet.
  Build(kA, kC);
  m_streets.WaitUntilFreed(2);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  Routing().CloseRouting(true /* removeRoutePoints */);
  ReleaseLateAnswers();
  TEST(m_answers.empty(), (m_answers));

  // A start that can no longer be placed.
  m_streets.Hold(true);
  Build(kA, kC);
  m_streets.WaitUntilHeld();
  RouteMarkData me;
  me.m_pointType = RouteMarkType::Start;
  me.m_isMyPosition = true;
  Routing().AddRoutePoint(std::move(me));
  Routing().BuildRoute();
  ReleaseLateAnswers();
  TEST(m_answers == std::vector<Answer>({{Code::NoCurrentPosition, {}}}), (m_answers));
  TEST(!Routing().AreJourneysShown(), ());
}

UNIT_CLASS_TEST(JourneysRoutingTest, TransitJourneys_LateAnswerOfAnotherMode)
{
  Install(kTisseo);
  m_streets.Hold(true);
  Build(kA, kC);
  m_streets.WaitUntilHeld();
  Routing().SetRouter(routing::RouterType::Pedestrian);
  TEST(!Routing().AreJourneysShown(), ());
  Routing().BuildRoute();
  WaitForAnswers(1);
  ReleaseLateAnswers();
  TEST(m_answers == std::vector<Answer>({kWithoutTimetables}), (m_answers));
  TEST(Routing().IsRoutingActive(), ());
  TEST(!Routing().AreJourneysShown(), ());
  TEST_EQUAL(Get().m_status, Status::Idle, ());

  // And the other way round.
  Routing().SetRouter(routing::RouterType::Transit);
  Routing().BuildRoute();
  WaitForAnswers(2);
  TEST(m_answers[1] == kJourneys, (m_answers));
  TEST(!Routing().IsRoutingActive(), ());
}

UNIT_CLASS_TEST(JourneysRoutingTest, TransitJourneys_IntermediatePoints)
{
  Install(kTisseo);
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(9, 0)});
  Build(kA, kC);
  WaitForAnswers(1);
  TEST_EQUAL(Departures()[0], At(9, 10), ());

  // Each one goes to its place on the way.
  ms::LatLon constexpr kSouth(43.62, 1.44);
  ms::LatLon constexpr kNorth(43.68, 1.44);
  auto const areInOrder = [this](ms::LatLon const & first, ms::LatLon const & second)
  {
    auto const points = Routing().GetRoutePoints();
    TEST_EQUAL(points.size(), 4, ());
    return AlmostEqualAbs(points[1].m_position, mercator::FromLatLon(first), 1e-6) &&
           AlmostEqualAbs(points[2].m_position, mercator::FromLatLon(second), 1e-6);
  };
  AddPoint(RouteMarkType::Intermediate, kSouth);
  AddPoint(RouteMarkType::Intermediate, kNorth);
  TEST(areInOrder(kSouth, kNorth), ());

  Routing().RemoveIntermediateRoutePoints();
  Build(kC, kA);
  WaitForAnswers(2);
  AddPoint(RouteMarkType::Intermediate, kSouth);
  AddPoint(RouteMarkType::Intermediate, kNorth);
  TEST(areInOrder(kNorth, kSouth), ());

  // Where only the start tells the order, then only the finish.
  Routing().RemoveIntermediateRoutePoints();
  Build(kC, kB);
  WaitForAnswers(3);
  AddPoint(RouteMarkType::Intermediate, kSouth);
  AddPoint(RouteMarkType::Intermediate, kNorth);
  TEST(areInOrder(kNorth, kSouth), ());

  Routing().RemoveIntermediateRoutePoints();
  Build(kB, kC);
  WaitForAnswers(4);
  AddPoint(RouteMarkType::Intermediate, kSouth);
  AddPoint(RouteMarkType::Intermediate, kNorth);
  TEST(areInOrder(kSouth, kNorth), ());

  Routing().RemoveIntermediateRoutePoints();
  Build(kA, kC);
  WaitForAnswers(5);
  AddPoint(RouteMarkType::Intermediate, kB);
  Routing().BuildRoute();
  WaitForAnswers(6);
  TEST_EQUAL(Get().m_status, Status::Ready, ());
  TEST(!Get().m_now, ("another point does not change the time chosen"));
  TEST_EQUAL(Get().m_time.m_utc, At(9, 0), ());

  Routing().CloseRouting(true /* removeRoutePoints */);
  Build(kA, kC);
  WaitForAnswers(7);
  TEST(Get().m_now, ());
}

// Without a drawing engine: only the marks of the stops tell what is drawn.
class JourneysDrawingTest : public JourneysRoutingTest
{
public:
  JourneysDrawingTest()
  {
    df::VisualParams::Init(1.0, 1024);
    // Line 3 goes from A to C without a transfer.
    auto files = TwoLines();
    files["trips.txt"] += "R3,WK,3-0805,\n";
    files["stop_times.txt"] += "3-0805,08:05:00,08:05:00,A,1\n3-0805,08:28:00,08:28:00,C,2\n";
    Publish(kTisseo, files);
  }

protected:
  static size_t constexpr kTransferMarks = 3;
  static size_t constexpr kDirectMarks = 2;

  void MakeEngine()
  {
    std::map<std::string, m2::PointF> sizes;
    for (auto const & [type, symbol] : kTransitSymbols)
      sizes[symbol + "-s"] = sizes[symbol + "-m"] = {16.0f, 16.0f};
    Routing().SetTransitSymbolSizesForTesting(std::move(sizes));
  }

  // Others when the journey is drawn again.
  kml::MarkIdSet const & Marks()
  {
    RunPendingGuiTasks();
    return m_framework->GetBookmarkManager().GetUserMarkIds(UserMark::Type::TRANSIT);
  }

  // Whether the map moved since the last call.
  bool IsFramed() { return Routing().TakeRectToShowForTesting().has_value(); }

  void SelectLine(std::string const & route)
  {
    auto const & journeys = Get().m_journeys;
    for (size_t i = 0; i < journeys.size(); ++i)
    {
      auto const & ride = journeys[i].m_journey.m_rides.front();
      auto const & tt = Get().m_networks.at(ride.m_network).m_timetable->m_timetable;
      if (tt.Routes()[tt.TripsOf(ride.m_pattern)[ride.m_tripInPattern].m_route].m_shortName != route)
        continue;
      m_journeys->Select(i);
      return;
    }
    TEST(false, ("No journey starts with line", route));
  }
};

// The place page names every stop, though the map only shows the names of those where the user boards or alights.
UNIT_CLASS_TEST(JourneysDrawingTest, TransitJourneys_NamesOfTheStops)
{
  std::vector<TransitMarkInfo> marks(3);
  marks[0].m_type = TransitMarkInfo::Type::KeyStop;
  marks[0].m_titles = {{"Capitole", df::ColorConstant()}};
  marks[1].m_undrawnName = "Jean Jaurès";
  for (size_t i = 0; i < marks.size(); ++i)
    marks[i].m_point = mercator::FromLatLon(43.60 + 0.01 * i, 1.44);
  auto & bookmarks = m_framework->GetBookmarkManager();
  CreateTransitMarks(marks, bookmarks, {}, 10.0f /* maxSubrouteWidth */);

  std::map<double, std::pair<std::string, bool>> names;
  for (auto const id : Marks())
  {
    place_page::BuildInfo info;
    info.m_userMarkId = id;
    m_framework->BuildAndSetPlacePageInfo(info);
    auto const * mark = static_cast<TransitMark const *>(bookmarks.GetUserMark(id));
    names[mark->GetPivot().y] = {m_framework->GetCurrentPlacePageInfo().GetTitle(), !mark->GetTitleDecl()->empty()};
  }
  std::vector<std::pair<std::string, bool>> inOrder;
  for (auto const & [y, name] : names)
    inOrder.push_back(name);
  TEST_EQUAL(inOrder[0], std::pair(std::string("Capitole"), true), ());
  TEST_EQUAL(inOrder[1], std::pair(std::string("Jean Jaurès"), false), ());
  TEST(!inOrder[2].first.empty() && !inOrder[2].second, ("a point of the map"));
}

UNIT_CLASS_TEST(JourneysDrawingTest, TransitJourneys_DrawnOnlyWhenTheyChange)
{
  MakeEngine();
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  Build(kA, kC);
  TEST(!IsFramed(), ("nothing to show yet"));
  WaitForAnswers(1);
  auto const first = Marks();
  TEST_EQUAL(first.size(), kTransferMarks, ());
  TEST(IsFramed(), ());

  AdvanceAndSearch(At(7, 51));
  TEST(Marks() == first, ("no blinking"));

  SelectLine("3");
  auto const direct = Marks();
  TEST_EQUAL(direct.size(), kDirectMarks, ());
  SelectLine("1");
  auto const transfer = Marks();
  TEST_EQUAL(transfer.size(), kTransferMarks, ());
  TEST(transfer != first, ());

  // The new times are of the same line, and the old ones stay until they are known.
  m_streets.Hold(true);
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(9, 0)});
  TEST_EQUAL(Get().m_status, Status::Searching, ());
  TEST(Marks() == transfer, ());
  WaitForSearch([this] { m_streets.Hold(false); });
  TEST(Marks() == transfer, ());
  TEST(!IsFramed(), ("the user looks at the map"));

  Routing().CloseRouting(true /* removeRoutePoints */);
  TEST(Marks().empty(), ());
}

// The stops of a timetable are not features of the map.
UNIT_CLASS_TEST(JourneysDrawingTest, TransitJourneys_StopOfAJourneyIsTapped)
{
  MakeEngine();
  Install(kTisseo);
  Build(kA, kC);
  WaitForAnswers(1);

  place_page::BuildInfo tap;
  tap.m_mercator = mercator::FromLatLon(kB);
  for (auto const id : Marks())
    if (m_framework->GetBookmarkManager().GetUserMark(id)->GetPivot().EqualDxDy(tap.m_mercator, 1e-6))
      tap.m_userMarkId = id;
  TEST_NOT_EQUAL(tap.m_userMarkId, kml::kInvalidMarkId, ());
  m_framework->BuildAndSetPlacePageInfo(tap);
  auto const & info = m_framework->GetCurrentPlacePageInfo();
  TEST_EQUAL(info.GetTitle(), "B", ());
  TEST(AlmostEqualAbs(info.GetMercator(), tap.m_mercator, 1e-6), ());
}

UNIT_CLASS_TEST(JourneysDrawingTest, TransitJourneys_FramedOncePerRoute)
{
  MakeEngine();
  Install(kTisseo);
  Build(kA, kC);
  WaitForAnswers(1);
  auto const rect = Routing().TakeRectToShowForTesting();
  TEST(rect, ());
  TEST(rect->IsPointInside(mercator::FromLatLon(kA)) && rect->IsPointInside(mercator::FromLatLon(kC)), (*rect));

  Routing().BuildRoute();
  WaitForAnswers(2);
  TEST(IsFramed(), ());

  // As for a route with stops.
  AddPoint(RouteMarkType::Intermediate, kB);
  Routing().BuildRoute();
  WaitForAnswers(3);
  TEST(!Marks().empty(), ());
  TEST(!IsFramed(), ());

  // Only a walk.
  Routing().RemoveIntermediateRoutePoints();
  Build(kA, {43.602, 1.442});
  WaitForAnswers(4);
  TEST(Get().m_journeys.empty() && Get().m_walkOnly, ());
  TEST(Marks().empty(), ());
  TEST(IsFramed(), ());

  // The first question, of long after the last day of the network, brings nothing to show.
  m_journeys->SetTime(kAfterTheLastDay);
  Build(kA, kC);
  WaitForAnswers(5);
  TEST(!IsFramed(), ());
  WaitForSearch([this] { m_journeys->SetTime({}); });
  TEST_EQUAL(Get().m_status, Status::Ready, ());
  TEST(IsFramed(), ());

  // Nor does this one, of after the last trip of the last day.
  Routing().CloseRouting(true /* removeRoutePoints */);
  m_journeys->SetPanelOpen(true);
  JourneyTime const kAfterTheLastTrip{Kind::DepartAt, At(14, 0) + 78 * 86400};
  m_journeys->SetTime(kAfterTheLastTrip);
  Build(kA, kC);
  WaitForAnswers(7);
  TEST_EQUAL(Get().m_status, Status::NoJourney, ());
  TEST(!IsFramed(), ());
  WaitForSearch([this] { m_journeys->SetTime({}); });
  TEST_EQUAL(m_answers.size(), 7, ("a journey is the same answer as none"));
  TEST(IsFramed(), ());
  AdvanceAndSearch(At(7, 51));
  TEST(!IsFramed(), ("nobody asked"));

  // The question changes nothing: neither the journeys nor the session have a route.
  Routing().CloseRouting(true /* removeRoutePoints */);
  m_journeys->SetPanelOpen(true);
  Change([this] { m_manager->Remove(kTisseo); });
  m_sessionAnswers = 0;
  Build(kA, kC);
  WaitForSessionAnswers(1);
  TEST_EQUAL(Get().m_status, Status::NoTimetable, ());
  WaitForSearch([this] { m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(9, 0)}); });
  TEST_EQUAL(Get().m_status, Status::NoTimetable, ());
  Install(kTisseo);
  WaitForStatus(Status::Ready);
  TEST(!Marks().empty(), ());
  TEST(!IsFramed(), ("the network came later"));

  // The same when the listener does not hear of the error of the session.
  Routing().CloseRouting(true /* removeRoutePoints */);
  m_journeys->SetPanelOpen(true);
  m_journeys->SetTime(kAfterTheLastTrip);
  m_answers.clear();
  m_sessionAnswers = 0;
  Build(kA, kC);
  WaitForStatus(Status::NoJourney);
  Change([this] { m_manager->Remove(kTisseo); });
  WaitForSessionAnswers(1);
  TEST_EQUAL(m_answers.size(), 1, (m_answers));
  WaitForSearch([this] { m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(9, 0)}); });
  TEST_EQUAL(Get().m_status, Status::NoTimetable, ());
  Install(kTisseo);
  WaitForStatus(Status::Ready);
  TEST(!IsFramed(), ("the network came later"));

  // Unless the session still searches: the user has seen nothing since BuildRoute().
  Routing().CloseRouting(true /* removeRoutePoints */);
  m_journeys->SetPanelOpen(true);
  Change([this] { m_manager->Remove(kTisseo); });
  Routing().RoutingSession().SetRouter(std::make_unique<EndlessRouter>(), nullptr);
  Build(kA, kC);
  WaitForStatus(Status::NoTimetable);
  WaitForSearch([this] { m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(9, 0)}); });
  TEST_EQUAL(Get().m_status, Status::NoTimetable, ());
  Install(kTisseo);
  WaitForStatus(Status::Ready);
  TEST(IsFramed(), ());

  // Even if the user was told that there is no journey, and asks again before the session has its route.
  Routing().CloseRouting(true /* removeRoutePoints */);
  std::atomic<bool> isHeld = true;
  SCOPE_GUARD(stopRouter, [this] { Routing().CloseRouting(true /* removeRoutePoints */); });
  Routing().RoutingSession().SetRouter(std::make_unique<HeldRouter>(isHeld), nullptr);
  m_journeys->SetTime(kAfterTheLastTrip);
  m_answers.clear();
  Build(kA, kC);
  WaitForAnswers(1);
  TEST_EQUAL(Get().m_status, Status::NoJourney, ());
  for (int64_t const days : {0, 1})
  {
    auto time = kAfterTheLastDay;
    time.m_utc += days * 86400;
    WaitForSearch([&] { m_journeys->SetTime(time); });
    TEST_EQUAL(Get().m_status, Status::NoTimetable, ());
  }
  TEST_EQUAL(m_answers.size(), 1, (m_answers));
  isHeld = false;
  WaitForAnswers(2);
  TEST(m_answers[1] == kJourneys, (m_answers));
  TEST(Routing().IsRoutingActive(), ());
  // The engine alone knows that the map moved to the route of the session. What it leaves: the journeys that the user
  // asks for next do not move it again.
  WaitForSearch([this] { m_journeys->SetTime({}); });
  TEST_EQUAL(Get().m_status, Status::Ready, ());
  TEST(!Marks().empty(), ());
  TEST(!IsFramed(), ("the route of the session was framed"));
}

// The panel was not laid out yet, or the engine was not there.
UNIT_CLASS_TEST(JourneysDrawingTest, TransitJourneys_GoneBeforeTheyAreFramed)
{
  MakeEngine();
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  Build(kA, kC);
  WaitForAnswers(1);

  // The session searches in their place, and they come back before it has a route.
  Routing().RoutingSession().SetRouter(std::make_unique<EndlessRouter>(), nullptr);
  Change([this] { m_manager->Remove(kTisseo); });
  WaitForStatus(Status::NoTimetable);
  TEST(!IsFramed(), ("nothing to show"));
  Install(kTisseo);
  WaitForStatus(Status::Ready);
  TEST(IsFramed(), ());
  AdvanceAndSearch(Get().m_time.m_utc + 60);
  TEST(!IsFramed(), ("once"));

  // The session has a route: it is framed instead.
  Routing().BuildRoute();
  WaitForStatus(Status::Ready);
  std::atomic<bool> isHeld = false;
  SCOPE_GUARD(stopRouter, [this] { Routing().CloseRouting(true /* removeRoutePoints */); });
  Routing().RoutingSession().SetRouter(std::make_unique<HeldRouter>(isHeld), nullptr);
  m_sessionAnswers = 0;
  Change([this] { m_manager->Remove(kTisseo); });
  WaitForSessionAnswers(1);
  TEST(Routing().IsRoutingActive(), ());
  Install(kTisseo);
  WaitForStatus(Status::Ready);
  TEST(!Marks().empty(), ());
  TEST(!IsFramed(), ("the route of the session was framed"));

  // No journey is left, but the network is still there.
  Routing().CloseRouting(true /* removeRoutePoints */);
  Build(kA, kC);
  WaitForStatus(Status::Ready);
  m_journeys->SetPanelOpen(false);
  Advance(At(14, 0) + 78 * 86400 - m_nowUtc);
  WaitForSearch([this] { m_journeys->SetPanelOpen(true); });
  TEST_EQUAL(Get().m_status, Status::NoJourney, ());
  TEST(!IsFramed(), ("nothing to show"));
}

UNIT_CLASS_TEST(JourneysDrawingTest, TransitJourneys_NotFramedWhenTheyComeLater)
{
  MakeEngine();
  m_journeys->SetPanelOpen(true);
  Build(kA, kC);
  WaitForSessionAnswers(1);
  TEST(m_answers == std::vector<Answer>({kWithoutTimetables}), (m_answers));
  Install(kTisseo);
  WaitForStatus(Status::Ready);
  TEST(!Marks().empty(), ());
  TEST(!IsFramed(), ("the user was told that there is no route"));
}

// The second answer is the same as the first one, and is not told: it is an answer all the same.
UNIT_CLASS_TEST(JourneysDrawingTest, TransitJourneys_NotFramedAfterTwoQuestionsWithoutAJourney)
{
  MakeEngine();
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  int64_t const lastDay = 78 * 86400;
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(14, 0) + lastDay});
  Build(kA, kC);
  WaitForAnswers(1);
  TEST_EQUAL(Get().m_status, Status::NoJourney, ());
  WaitForSearch([&] { m_journeys->SetTime(JourneyTime{Kind::DepartAt, At(15, 0) + lastDay}); });
  TEST_EQUAL(Get().m_status, Status::NoJourney, ());
  TEST_EQUAL(m_answers.size(), 1, (m_answers));

  Publish(kTisseo, TwoLines(8 * 60, 18 * 60));
  Change([this] { m_manager->Update(kTisseo); });
  WaitForStatus(Status::Ready);
  TEST(!Marks().empty(), ());
  TEST(!IsFramed(), ("nobody asked"));

  // The same when the network went away in between.
  Routing().CloseRouting(true /* removeRoutePoints */);
  m_journeys->SetPanelOpen(true);
  int64_t const newLastTrip = At(19, 0) + lastDay;
  m_journeys->SetTime(JourneyTime{Kind::DepartAt, newLastTrip});
  Build(kA, kC);
  WaitForStatus(Status::NoJourney);
  WaitForSearch([&] { m_journeys->SetTime(JourneyTime{Kind::DepartAt, newLastTrip + 3600}); });
  TEST_EQUAL(Get().m_status, Status::NoJourney, ());
  Change([this] { m_manager->Remove(kTisseo); });
  WaitForStatus(Status::NoTimetable);
  Publish(kTisseo, TwoLines(8 * 60, 22 * 60));
  Install(kTisseo);
  WaitForStatus(Status::Ready);
  TEST(!Marks().empty(), ());
  TEST(!IsFramed(), ("nobody asked"));
}

// The map moves to the journeys that are there when the panel is laid out.
UNIT_CLASS_TEST(JourneysDrawingTest, TransitJourneys_ReplacedBeforeTheyAreFramed)
{
  MakeEngine();
  auto files = TwoLines();
  // Line 3 goes far to the west on its way to C.
  files["stops.txt"] += "W,W,43.65,1.20\n";
  files["trips.txt"] += "R3,WK,3-0812,\n";
  files["stop_times.txt"] +=
      "3-0812,08:12:00,08:12:00,A,1\n3-0812,08:20:00,08:20:00,W,2\n3-0812,08:25:00,08:25:00,C,3\n";
  Publish(kTisseo, files);
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  Build(kA, kC);
  WaitForAnswers(1);
  SelectLine("3");
  auto const rect = Routing().TakeRectToShowForTesting();
  TEST(rect && rect->IsPointInside(mercator::FromLatLon({43.65, 1.20})), (rect));
}

UNIT_CLASS_TEST(JourneysDrawingTest, TransitJourneys_NothingStaysOfTheOtherDrawing)
{
  MakeEngine();
  Install(kTisseo);
  m_journeys->SetPanelOpen(true);
  Build(kA, kC);
  WaitForAnswers(1);
  TEST(IsFramed(), ());

  // The refresh finds no timetable any more.
  Change([this] { m_manager->Remove(kTisseo); });
  WaitForStatus(Status::NoTimetable);
  TEST(Marks().empty(), ());
  WaitForSessionAnswers(1);

  Install(kTisseo);
  WaitForAnswers(2);
  TEST_EQUAL(Marks().size(), kTransferMarks, ());
  TEST(!IsFramed(), ("nobody asked"));

  Routing().SetRouter(routing::RouterType::Pedestrian);
  TEST(Marks().empty(), ());

  Routing().SetRouter(routing::RouterType::Transit);
  Routing().BuildRoute();
  WaitForAnswers(3);
  TEST(!Marks().empty(), ());
  RouteMarkData me;
  me.m_pointType = RouteMarkType::Start;
  me.m_isMyPosition = true;
  Routing().AddRoutePoint(std::move(me));
  Routing().BuildRoute();
  TEST(m_answers.back() == Answer(Code::NoCurrentPosition, {}), (m_answers));
  TEST(Marks().empty(), ());
}

UNIT_CLASS_TEST(JourneysDrawingTest, TransitJourneys_DrawnByEachEngine)
{
  Install(kTisseo);
  Build(kA, kC);
  WaitForAnswers(1);
  TEST(Marks().empty(), ("no engine yet"));

  MakeEngine();
  auto const first = Marks();
  TEST_EQUAL(first.size(), kTransferMarks, ());
  TEST(IsFramed(), ());

  MakeEngine();
  TEST_EQUAL(Marks().size(), kTransferMarks, ());
  TEST(Marks() != first, ());
  TEST(!IsFramed(), ());

  Routing().CloseRouting(true /* removeRoutePoints */);
  MakeEngine();
  TEST(Marks().empty(), ());
}

// The route comes back after the system has closed the application.
class SavedRouteTest : public JourneysRoutingTest
{
public:
  SavedRouteTest() : m_settingsDir(GetPlatform().SettingsDir())
  {
    // Not the route of the user of this computer.
    GetPlatform().SetSettingsDir(m_dir);
    Install(kTisseo);
  }

  ~SavedRouteTest() { GetPlatform().SetSettingsDir(m_settingsDir); }

protected:
  void Save()
  {
    Routing().SaveRoutePoints();
    WaitForFileThread();
    TEST(Routing().HasSavedRoutePoints(), ());
  }

  // What starts again knows neither the points nor the time.
  void Load(bool isExpected = true)
  {
    Routing().CloseRouting(true /* removeRoutePoints */);
    Routing().SetRouter(routing::RouterType::Vehicle);
    std::optional<bool> isLoaded;
    Routing().LoadRoutePoints([&isLoaded](bool success)
    {
      isLoaded = success;
      testing::StopEventLoop();
    });
    testing::RunEventLoop();
    TEST_EQUAL(isLoaded, isExpected, ());
  }

  void BuildLoaded()
  {
    Routing().SetRouter(routing::RouterType::Transit);
    Routing().BuildRoute();
  }

  void WriteFile(std::string const & json)
  {
    FileWriter(GetPlatform().SettingsPathForFile("route_points.dat")).Write(json.data(), json.size());
  }

  static void WaitForFileThread()
  {
    GetPlatform().RunTask(Platform::Thread::File,
                          [] { GetPlatform().RunTask(Platform::Thread::Gui, [] { testing::StopEventLoop(); }); });
    testing::RunEventLoop();
  }

  void TestTime(std::optional<JourneyTime> const & expected)
  {
    TEST_EQUAL(Get().m_now, !expected, ());
    if (!expected)
      return;
    TEST(Get().m_time.m_kind == expected->m_kind, ());
    TEST_EQUAL(Get().m_time.m_utc, expected->m_utc, ());
  }

  std::string const m_settingsDir;
};

UNIT_CLASS_TEST(SavedRouteTest, TransitJourneys_TimeSavedWithTheRoute)
{
  Build(kA, kC);
  for (auto const & time : {std::optional(JourneyTime{Kind::ArriveBy, At(11, 0)}),
                            std::optional(JourneyTime{Kind::DepartAt, At(9, 30)}), std::optional<JourneyTime>()})
  {
    m_journeys->SetTime(time);
    Save();
    Load();
    BuildLoaded();
    TestTime(time);
    WaitForStatus(Status::Ready);
  }
}

UNIT_CLASS_TEST(SavedRouteTest, TransitJourneys_SavedTimeIsOver)
{
  Build(kA, kC);
  JourneyTime const time{Kind::DepartAt, At(9, 0)};
  m_journeys->SetTime(time);
  Save();
  m_nowUtc = At(9, 0);
  Load();
  BuildLoaded();
  TestTime(time);

  Save();
  m_nowUtc = At(9, 0, 1);
  Load();
  BuildLoaded();
  TestTime({});
}

UNIT_CLASS_TEST(SavedRouteTest, TransitJourneys_SavedTimeOfAnotherRoute)
{
  Build(kA, kC);
  JourneyTime const time{Kind::DepartAt, At(9, 0)};
  m_journeys->SetTime(time);
  Save();
  Load();
  // The user does not want it any more.
  Routing().CloseRouting(true /* removeRoutePoints */);
  Routing().SetRouter(routing::RouterType::Transit);
  Build(kA, kB);
  TestTime({});

  m_journeys->SetTime(time);
  Save();
  Load();
  // They go by car, then change their mind.
  Routing().BuildRoute();
  BuildLoaded();
  TestTime({});
}

UNIT_CLASS_TEST(SavedRouteTest, TransitJourneys_SavedByAnotherVersion)
{
  auto const point = [](int type, ms::LatLon const & pos)
  {
    auto const p = mercator::FromLatLon(pos);
    return R"({"type":)" + std::to_string(type) + R"(,"title":"","subtitle":"","x":)" + std::to_string(p.x) +
           R"(,"y":)" + std::to_string(p.y) + R"(,"replaceWithMyPosition":false})";
  };
  auto const points = "[" + point(static_cast<int>(RouteMarkType::Start), kA) + "," +
                      point(static_cast<int>(RouteMarkType::Finish), kC) + "]";
  WriteFile(points);
  Load();
  TEST_EQUAL(Routing().GetRoutePointsCount(), 2, ());
  BuildLoaded();
  TestTime({});

  WriteFile(R"({"points":)" + points + R"(,"journeyTime":"noon"})");
  Load();
  TEST_EQUAL(Routing().GetRoutePointsCount(), 2, ("a time that means nothing costs only the time"));
  BuildLoaded();
  TestTime({});

  for (std::string const broken : {"", "[]", "{}", R"({"points":7})", R"({"points":[]})", "nothing"})
  {
    WriteFile(broken);
    Load(false /* isExpected */);
  }
}

UNIT_CLASS_TEST(JourneysRoutingTest, TransitJourneys_NotTriedWhenNotSet)
{
  Install(kTisseo);
  Routing().SetTransitJourneys(nullptr);
  Build(kA, kC);
  TEST(Routing().IsRoutingActive(), ());
  WaitForAnswers(1);
  TEST(m_answers[0] == kWithoutTimetables, (m_answers));
  TEST_EQUAL(Get().m_status, Status::Idle, ());
}

// Not on every platform.
UNIT_CLASS_TEST(JourneysRoutingTest, TransitJourneys_OnlyWhereEnabled)
{
  for (bool const isEnabled : {false, true})
  {
    Routing().SetTransitJourneys(nullptr);
    CreateFramework();
    TEST(!m_framework->GetTransitJourneys(), ());
    if (isEnabled)
      m_framework->EnableTransitJourneys([](std::string const &, int64_t) { return 0; });
    TEST_EQUAL(m_framework->GetTransitJourneys() != nullptr, isEnabled, ());
    Build(kA, kC);
    TEST_EQUAL(Routing().AreJourneysShown(), isEnabled, ());
    TEST_EQUAL(Routing().IsRoutingActive(), !isEnabled, ());
    m_answers.clear();
    WaitForAnswers(1);
    TEST(m_answers[0] == kWithoutTimetables, (m_answers));
  }
}
}  // namespace transit_journeys_tests
