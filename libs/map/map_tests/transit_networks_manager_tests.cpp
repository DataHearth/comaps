#include "testing/testing.hpp"

#include "map/transit_feature_modes.hpp"
#include "map/transit_networks_manager.hpp"

#include "timetable/date.hpp"
#include "timetable/network_directory.hpp"
#include "timetable/network_store.hpp"
#include "timetable/timetable_tests_support/fake_fetcher.hpp"
#include "timetable/timetable_tests_support/gtfs_feed.hpp"
#include "timetable/transit_mode.hpp"

#include "indexer/classificator.hpp"
#include "indexer/classificator_loader.hpp"
#include "indexer/feature_data.hpp"

#include "platform/platform.hpp"

#include "base/file_name_utils.hpp"
#include "base/timer.hpp"

#include <cstdio>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace transit_networks_manager_tests
{
using timetable::Date;
using timetable::InstallStatus;
using timetable::tests_support::FakeFetcher;
using State = TransitNetworksManager::State;
using Item = TransitNetworksManager::Item;
using Maps = std::vector<std::string>;

std::string const kTisseoUrl = "https://example.org/tisseo.zip";
std::string const kLioUrl = "https://example.org/lio.zip";
uint64_t constexpr kDaySec = 24 * 60 * 60;

char const * const kDirectoryJson = R"({
  "version": 2,
  "networks": [
    {"id": "tisseo", "name": "Tisséo", "format": "gtfs", "url": "https://example.org/tisseo.zip",
     "realtime": [], "license": "ODbL-1.0", "license_url": "", "maps": ["HG"]},
    {"id": "lio", "name": "liO", "format": "gtfs", "url": "https://example.org/lio.zip",
     "realtime": [], "license": "etalab-2.0", "license_url": "", "maps": ["HG", "Tarn"]}
  ]
})";

Date Today()
{
  return Date::FromDays(static_cast<int32_t>(base::SecondsSinceEpoch() / kDaySec));
}

std::string GtfsDate(Date date)
{
  char text[16];
  std::snprintf(text, sizeof(text), "%04u%02u%02u", unsigned(date.m_year), unsigned(date.m_month),
                unsigned(date.m_day));
  return text;
}

class Workspace
{
public:
  Workspace() : m_root(GetPlatform().TmpPathForFile("transit_networks_manager_tests/"))
  {
    std::filesystem::remove_all(m_root);
    TEST(Platform::MkDirRecursively(m_root), (m_root));
    m_store = base::JoinPath(m_root, "store");
  }

  ~Workspace() { std::filesystem::remove_all(m_root); }

  std::string const & StoreDir() const { return m_store; }

  std::string Feed(std::string const & name, Date validTo) const
  {
    return timetable::tests_support::ZipFeed(m_root, name, timetable::tests_support::MiniFeed(GtfsDate(validTo)));
  }

  std::string Zip(std::string const & name, timetable::tests_support::GtfsFiles const & files) const
  {
    return timetable::tests_support::ZipFeed(m_root, name, files);
  }

  // The trip of Feed leaves A at 09:00 instead of 08:00.
  std::string LaterFeed(std::string const & name, Date validTo) const
  {
    auto files = timetable::tests_support::MiniFeed(GtfsDate(validTo));
    files["stop_times.txt"] =
        "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
        "T1,09:00:00,09:00:00,A,1\nT1,09:05:00,09:05:00,B,2\n";
    return timetable::tests_support::ZipFeed(m_root, name, files);
  }

private:
  std::string m_root, m_store;
};

Item const * FindItem(std::vector<Item> const & items, std::string const & id)
{
  for (auto const & item : items)
    if (item.m_info.m_id == id)
      return &item;
  return nullptr;
}

bool IsBusy(State state)
{
  return state == State::Queued || state == State::Working;
}

// Runs the gui loop until |done| holds after a change.
void WaitUntil(TransitNetworksManager & manager, std::function<bool(std::vector<Item> const &)> const & done)
{
  manager.SetListener([&manager, &done]
  {
    if (done(manager.GetItems()))
      testing::StopEventLoop();
  });
  testing::RunEventLoop();
  manager.SetListener({});
}

void WaitForIdle(TransitNetworksManager & manager, std::string const & id)
{
  WaitUntil(manager, [&id](std::vector<Item> const & items)
  {
    auto const * item = FindItem(items, id);
    return item && !IsBusy(item->m_state);
  });
}

UNIT_TEST(TransitNetworksManager_ListsSuggestionsForLocalMaps)
{
  Workspace ws;
  FakeFetcher fetcher;
  Maps maps = {"HG"};
  Platform::ThreadRunner runner;
  TransitNetworksManager manager(ws.StoreDir(), kDirectoryJson, fetcher, [&maps] { return maps; });

  auto const items = manager.GetItems();
  TEST_EQUAL(items.size(), 2, ());
  TEST_EQUAL(items[0].m_info.m_id, "lio", ());
  TEST_EQUAL(items[1].m_info.m_id, "tisseo", ());
  for (auto const & item : items)
  {
    TEST(item.m_suggested, (item.m_info.m_id));
    TEST(!item.m_custom, (item.m_info.m_id));
    TEST_EQUAL(item.m_state, State::NotInstalled, (item.m_info.m_id));
    TEST_EQUAL(item.m_validTo, Date{}, (item.m_info.m_id));
    TEST_EQUAL(item.m_localMaps, Maps{"HG"}, (item.m_info.m_id));
  }

  maps = {"HG", "Tarn"};
  TEST_EQUAL(manager.GetItems()[0].m_localMaps, Maps({"HG", "Tarn"}), ());
  TEST_EQUAL(manager.GetItems()[1].m_localMaps, Maps{"HG"}, ());

  maps = {};
  TEST(manager.GetItems().empty(), ());
  TEST(manager.HasSuggestionsFor("HG"), ());
  TEST(manager.HasSuggestionsFor("Tarn"), ());
  TEST(!manager.HasSuggestionsFor("Ailleurs"), ());
}

UNIT_TEST(TransitNetworksManager_InstallReportsStates)
{
  Workspace ws;
  FakeFetcher fetcher;
  Date const validTo = Date::FromDays(Today().ToDays() + 60);
  fetcher.m_remotes[kTisseoUrl] = {ws.Feed("tisseo", validTo), "etag:1"};
  Maps maps = {"HG"};
  std::vector<State> seen;
  std::vector<std::thread::id> listenerThreads;
  Platform::ThreadRunner runner;
  TransitNetworksManager manager(ws.StoreDir(), kDirectoryJson, fetcher, [&maps] { return maps; });

  manager.SetListener([&]
  {
    listenerThreads.push_back(std::this_thread::get_id());
    auto const items = manager.GetItems();
    auto const * item = FindItem(items, "tisseo");
    TEST(item, ());
    seen.push_back(item->m_state);
    if (!IsBusy(item->m_state))
      testing::StopEventLoop();
  });
  manager.Install("tisseo");
  manager.Install("tisseo");
  manager.Update("tisseo");
  manager.Remove("tisseo");
  testing::RunEventLoop();
  manager.SetListener({});

  TEST_GREATER_OR_EQUAL(seen.size(), 2, (seen));
  TEST(IsBusy(seen.front()), (seen));
  TEST_EQUAL(seen.back(), State::Installed, (seen));
  for (auto const & id : listenerThreads)
    TEST_EQUAL(id, std::this_thread::get_id(), ());
  TEST_EQUAL(fetcher.m_downloads, 1, ());
  TEST_EQUAL(fetcher.m_probes, 0, ());

  auto const items = manager.GetItems();
  TEST_EQUAL(items.size(), 2, ());
  TEST_EQUAL(items[0].m_info.m_id, "tisseo", ());
  TEST_EQUAL(items[0].m_state, State::Installed, ());
  TEST_EQUAL(items[0].m_lastStatus, InstallStatus::Ok, ());
  TEST_EQUAL(items[0].m_validTo, validTo, ());
  TEST(!(items[0].m_validFrom == Date{}), ());
  TEST(!items[0].m_expired, ());
  TEST(items[0].m_suggested, ());
  TEST_EQUAL(items[1].m_info.m_id, "lio", ());
  TEST_EQUAL(items[1].m_state, State::NotInstalled, ());
}

UNIT_TEST(TransitNetworksManager_FailureKeepsItemAndStatus)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kTisseoUrl] = {ws.Feed("tisseo", Date::FromDays(Today().ToDays() + 60)), "etag:1"};
  fetcher.m_downloadFails = true;
  Maps maps = {"HG"};
  Platform::ThreadRunner runner;
  TransitNetworksManager manager(ws.StoreDir(), kDirectoryJson, fetcher, [&maps] { return maps; });

  manager.Install("tisseo");
  WaitForIdle(manager, "tisseo");
  {
    auto const items = manager.GetItems();
    TEST_EQUAL(items.size(), 2, ());
    auto const * item = FindItem(items, "tisseo");
    TEST(item, ());
    TEST_EQUAL(item->m_state, State::Failed, ());
    TEST_EQUAL(item->m_lastStatus, InstallStatus::DownloadFailed, ());
    TEST(item->m_suggested, ());
    TEST_EQUAL(item->m_validTo, Date{}, ());
  }

  fetcher.m_downloadFails = false;
  manager.Install("tisseo");
  WaitForIdle(manager, "tisseo");
  auto const * item = FindItem(manager.GetItems(), "tisseo");
  TEST(item, ());
  TEST_EQUAL(item->m_state, State::Installed, ());
  TEST_EQUAL(item->m_lastStatus, InstallStatus::Ok, ());
  TEST_EQUAL(fetcher.m_downloads, 2, ());
}

UNIT_TEST(TransitNetworksManager_Rename)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kTisseoUrl] = {ws.Feed("tisseo", Date::FromDays(Today().ToDays() + 60)), "etag:1"};
  Maps maps = {"HG"};
  Platform::ThreadRunner runner;
  {
    TransitNetworksManager manager(ws.StoreDir(), kDirectoryJson, fetcher, [&maps] { return maps; });
    // Not installed: nothing to rename.
    manager.Rename("tisseo", "Métro");
    TEST_EQUAL(FindItem(manager.GetItems(), "tisseo")->m_state, State::NotInstalled, ());

    manager.Install("tisseo");
    WaitForIdle(manager, "tisseo");
    manager.Rename("tisseo", "Métro");
    WaitForIdle(manager, "tisseo");
    auto const * item = FindItem(manager.GetItems(), "tisseo");
    TEST_EQUAL(item->m_info.m_name, "Métro", ());
    TEST_EQUAL(item->m_state, State::Installed, ());
  }
  TransitNetworksManager reloaded(ws.StoreDir(), kDirectoryJson, fetcher, [&maps] { return maps; });
  TEST_EQUAL(FindItem(reloaded.GetItems(), "tisseo")->m_info.m_name, "Métro", ());
  reloaded.Rename("tisseo", "");
  WaitForIdle(reloaded, "tisseo");
  TEST_EQUAL(FindItem(reloaded.GetItems(), "tisseo")->m_info.m_name, "Tisséo", ());
}

UNIT_TEST(TransitNetworksManager_FailedUpdateKeepsInstalledNetwork)
{
  Workspace ws;
  FakeFetcher fetcher;
  Date const validTo = Date::FromDays(Today().ToDays() + 60);
  fetcher.m_remotes[kTisseoUrl] = {ws.Feed("tisseo", validTo), "etag:1"};
  Maps maps = {"HG"};
  Platform::ThreadRunner runner;
  TransitNetworksManager manager(ws.StoreDir(), kDirectoryJson, fetcher, [&maps] { return maps; });

  {
    auto const * item = FindItem(manager.GetItems(), "tisseo");
    TEST(item, ());
    TEST(!item->m_installed, ());
  }

  manager.Install("tisseo");
  WaitForIdle(manager, "tisseo");

  fetcher.m_probeFails = true;
  std::vector<State> seen;
  manager.SetListener([&]
  {
    auto const items = manager.GetItems();
    auto const * item = FindItem(items, "tisseo");
    TEST(item, ());
    seen.push_back(item->m_state);
    TEST(item->m_installed, (item->m_state));
    TEST_EQUAL(item->m_validTo, validTo, (item->m_state));
    if (!IsBusy(item->m_state))
      testing::StopEventLoop();
  });
  manager.Update("tisseo");
  testing::RunEventLoop();
  manager.SetListener({});

  TEST(IsBusy(seen.front()), (seen));
  TEST_EQUAL(seen.back(), State::Failed, (seen));
  auto const items = manager.GetItems();
  TEST_EQUAL(items[0].m_info.m_id, "tisseo", ());
  TEST(items[0].m_installed, ());
  TEST_EQUAL(items[0].m_lastStatus, InstallStatus::DownloadFailed, ());
}

UNIT_TEST(TransitNetworksManager_InstalledNetworkStaysWhenMapIsGone)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kTisseoUrl] = {ws.Feed("tisseo", Date::FromDays(Today().ToDays() + 60)), "etag:1"};
  Maps maps = {"HG"};
  Platform::ThreadRunner runner;
  TransitNetworksManager manager(ws.StoreDir(), kDirectoryJson, fetcher, [&maps] { return maps; });

  manager.Install("tisseo");
  WaitForIdle(manager, "tisseo");

  maps = {};
  {
    auto const items = manager.GetItems();
    TEST_EQUAL(items.size(), 1, ());
    TEST_EQUAL(items[0].m_info.m_id, "tisseo", ());
    TEST_EQUAL(items[0].m_state, State::Installed, ());
    TEST(!items[0].m_suggested, ());
  }
  TEST(!manager.HasSuggestionsFor("Ailleurs"), ());

  manager.Remove("tisseo");
  WaitUntil(manager, [](std::vector<Item> const & items) { return items.empty(); });
  TEST(!Platform::IsFileExistsByFullPath(base::JoinPath(ws.StoreDir(), "tisseo.cmtt")), ());
}

UNIT_TEST(TransitNetworksManager_CheckUpdatesSync)
{
  Workspace ws;
  FakeFetcher fetcher;
  Date const validTo = Date::FromDays(Today().ToDays() + 60);
  fetcher.m_remotes[kTisseoUrl] = {ws.Feed("tisseo", validTo), "etag:1"};
  fetcher.m_remotes[kLioUrl] = {ws.Feed("lio", validTo), "etag:1"};

  uint64_t const now = base::SecondsSinceEpoch();
  {
    timetable::NetworkDirectory directory;
    TEST(directory.Load(kDirectoryJson), ());
    timetable::NetworkStore store(ws.StoreDir(), fetcher);
    TEST_EQUAL(store.Install(*directory.Find("tisseo"), now - 8 * kDaySec).m_status, InstallStatus::Ok, ());
    TEST_EQUAL(store.Install(*directory.Find("lio"), now - kDaySec / 2).m_status, InstallStatus::Ok, ());
  }
  fetcher.m_remotes[kTisseoUrl].m_signature = "etag:2";
  fetcher.m_remotes[kLioUrl].m_signature = "etag:2";
  int const downloadsBefore = fetcher.m_downloads;

  Maps maps = {"HG"};
  Platform::ThreadRunner runner;
  TransitNetworksManager manager(ws.StoreDir(), kDirectoryJson, fetcher, [&maps] { return maps; });

  size_t updated = 0;
  std::thread([&] { updated = manager.CheckUpdatesSync(); }).join();
  TEST_EQUAL(updated, 1, ());
  TEST_EQUAL(fetcher.m_downloads - downloadsBefore, 1, ());

  WaitUntil(manager, [](std::vector<Item> const & items)
  {
    auto const * item = FindItem(items, "tisseo");
    return item && item->m_state == State::Installed;
  });
  TEST_EQUAL(manager.GetItems().size(), 2, ());
  TEST(!manager.HasSuggestionsFor("HG"), ("Every network of the map is installed"));

  std::thread([&] { updated = manager.CheckUpdatesSync(); }).join();
  TEST_EQUAL(updated, 0, ());
  TEST_EQUAL(fetcher.m_downloads - downloadsBefore, 1, ());
}

UNIT_TEST(TransitNetworksManager_AddCustom)
{
  Workspace ws;
  FakeFetcher fetcher;
  std::string const customUrl = "https://example.org/custom.zip";
  fetcher.m_remotes[customUrl] = {ws.Feed("custom", Date{2026, 12, 15}), "etag:1"};
  Maps maps;
  Platform::ThreadRunner runner;
  TransitNetworksManager manager(ws.StoreDir(), kDirectoryJson, fetcher, [&maps] { return maps; });

  std::string const badId = timetable::CustomNetworkId("ftp://x");
  manager.AddCustom("ftp://x");
  WaitForIdle(manager, badId);
  {
    auto const items = manager.GetItems();
    TEST_EQUAL(items.size(), 1, ());
    TEST_EQUAL(items[0].m_state, State::Failed, ());
    TEST_EQUAL(items[0].m_lastStatus, InstallStatus::InvalidUrl, ());
    TEST(items[0].m_custom, ());
  }
  manager.Remove(badId);
  TEST(manager.GetItems().empty(), ());

  std::string const id = timetable::CustomNetworkId(customUrl);
  manager.AddCustom(customUrl);
  WaitForIdle(manager, id);
  auto const items = manager.GetItems();
  TEST_EQUAL(items.size(), 1, ());
  TEST_EQUAL(items[0].m_info.m_id, id, ());
  TEST_EQUAL(items[0].m_info.m_name, "Mini", ());
  TEST_EQUAL(items[0].m_state, State::Installed, ());
  TEST(items[0].m_custom, ());
  TEST(!items[0].m_suggested, ());
  TEST(items[0].m_expired, ());
}

UNIT_TEST(TransitNetworksManager_MapDeletionRemovesItsNetworks)
{
  Workspace ws;
  FakeFetcher fetcher;
  std::string const customUrl = "https://example.org/custom.zip";
  auto const validTo = Date::FromDays(Today().ToDays() + 60);
  fetcher.m_remotes[kTisseoUrl] = {ws.Feed("tisseo", validTo), "etag:1"};
  fetcher.m_remotes[kLioUrl] = {ws.Feed("lio", validTo), "etag:1"};
  fetcher.m_remotes[customUrl] = {ws.Feed("custom", validTo), "etag:1"};
  Maps maps = {"HG", "Tarn"};
  Platform::ThreadRunner runner;
  TransitNetworksManager manager(ws.StoreDir(), kDirectoryJson, fetcher, [&maps] { return maps; });

  std::string const customId = timetable::CustomNetworkId(customUrl);
  manager.Install("tisseo");
  WaitForIdle(manager, "tisseo");
  manager.Install("lio");
  WaitForIdle(manager, "lio");
  manager.AddCustom(customUrl);
  WaitForIdle(manager, customId);
  manager.Rename("tisseo", "Métro");
  WaitUntil(manager,
            [](std::vector<Item> const & items) { return FindItem(items, "tisseo")->m_info.m_name == "Métro"; });

  auto const installed = [&manager](std::string const & id)
  {
    auto const items = manager.GetItems();
    auto const * item = FindItem(items, id);
    return item && item->m_installed;
  };
  TEST(manager.TakeRemovedWithMaps().empty(), ());

  // The storage reports the deletion while the map is still listed.
  manager.OnMapDeleted("HG");
  TEST_EQUAL(manager.TakeRemovedWithMaps(), std::vector<std::string>{"Métro"}, ());
  TEST(manager.TakeRemovedWithMaps().empty(), ());
  WaitUntil(manager, [](std::vector<Item> const & items) { return !FindItem(items, "tisseo")->m_installed; });
  TEST(!Platform::IsFileExistsByFullPath(base::JoinPath(ws.StoreDir(), "tisseo.cmtt")), ());
  TEST(installed("lio"), ());
  TEST(installed(customId), ());

  maps = {"Tarn"};
  manager.OnMapDeleted("Ailleurs");
  TEST(manager.TakeRemovedWithMaps().empty(), ());

  manager.OnMapDeleted("Tarn");
  TEST_EQUAL(manager.TakeRemovedWithMaps().size(), 1, ());
  WaitUntil(manager, [](std::vector<Item> const & items)
  {
    auto const * item = FindItem(items, "lio");
    return !item || !item->m_installed;
  });
  TEST(installed(customId), ());
}

using Board = TransitNetworksManager::Board;
using MapStop = TransitNetworksManager::MapStop;
using BoardStatus = timetable::StopBoard::Status;

MapStop const kStopA = {{43.6001, 1.4401}, "A", false /* station */, "HG"};

int32_t FixedOffset(std::string const &, int64_t)
{
  return 3600;
}

int64_t TodayAt(int64_t utcSecOfDay)
{
  return static_cast<int64_t>(Today().ToDays()) * kDaySec + utcSecOfDay;
}

Board BoardAtA(TransitNetworksManager const & manager)
{
  return manager.GetBoard(kStopA, TodayAt(6 * 3600), FixedOffset);
}

// Runs the gui loop until |done| holds after a change.
void WaitForBoard(TransitNetworksManager & manager, std::function<bool(Board const &)> const & done)
{
  manager.SetListener([&manager, &done]
  {
    if (done(BoardAtA(manager)))
      testing::StopEventLoop();
  });
  testing::RunEventLoop();
  manager.SetListener({});
}

UNIT_TEST(TransitNetworksManager_BoardAtMapStop)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kTisseoUrl] = {ws.Feed("tisseo", Date::FromDays(Today().ToDays() + 60)), "etag:1"};
  Maps maps = {"HG"};
  Platform::ThreadRunner runner;
  TransitNetworksManager manager(ws.StoreDir(), kDirectoryJson, fetcher, [&maps] { return maps; });

  manager.Install("tisseo");
  WaitForBoard(manager, [](Board const & board) { return board.m_board.m_status != BoardStatus::NoNetwork; });

  auto const board = BoardAtA(manager);
  TEST_EQUAL(board.m_board.m_status, BoardStatus::Ok, ());
  TEST(!board.m_suggestInstall, ());
  TEST_EQUAL(board.m_board.m_rows.size(), 1, ());
  auto const & row = board.m_board.m_rows[0];
  TEST_EQUAL(row.m_networkId, "tisseo", ());
  TEST_EQUAL(row.m_route.m_shortName, "1", ());
  TEST(!row.m_departures.empty(), ());
  TEST_EQUAL(row.m_departures[0].m_timeUtc, TodayAt(7 * 3600), ());

  auto const far =
      manager.GetBoard({{43.6181, 1.4401}, "A", false /* station */, "HG"}, TodayAt(6 * 3600), FixedOffset);
  TEST_EQUAL(far.m_board.m_status, BoardStatus::NoNetwork, ());
  TEST(far.m_suggestInstall, ("lio is listed for HG and not installed"));
}

// A metro platform and a bus stop of the same name, 65 m apart, like Borderouge in Toulouse.
UNIT_TEST(TransitNetworksManager_BoardShowsTheModesOfTheMapObject)
{
  using timetable::Mode;
  using timetable::ModeBit;

  Workspace ws;
  auto files = timetable::tests_support::MiniFeed(GtfsDate(Date::FromDays(Today().ToDays() + 60)));
  files["stops.txt"] =
      "stop_id,stop_name,stop_lat,stop_lon\n"
      "M,Borderouge,43.6400,1.4520\nB,Borderouge,43.6405,1.4525\nZ,Terminus,43.6600,1.4700\n";
  files["routes.txt"] = "route_id,route_short_name,route_long_name,route_type\nRM,B,Metro B,1\nRB,36,Bus 36,3\n";
  files["trips.txt"] = "route_id,service_id,trip_id,trip_headsign\nRM,WK,TM,\nRB,WK,TB,\n";
  files["stop_times.txt"] =
      "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
      "TM,07:00:00,07:00:00,M,1\nTM,07:10:00,07:10:00,Z,2\n"
      "TB,07:05:00,07:05:00,B,1\nTB,07:20:00,07:20:00,Z,2\n";
  FakeFetcher fetcher;
  fetcher.m_remotes[kTisseoUrl] = {ws.Zip("modes", files), "etag:1"};
  Maps maps = {"HG"};
  Platform::ThreadRunner runner;
  TransitNetworksManager manager(ws.StoreDir(), kDirectoryJson, fetcher, [&maps] { return maps; });
  manager.Install("tisseo");

  auto const routesAt = [&](ms::LatLon pos, bool station, timetable::Modes modes)
  {
    auto const board = manager.GetBoard({pos, "Borderouge", station, "HG", modes}, TodayAt(6 * 3600), FixedOffset);
    std::vector<std::string> routes;
    for (auto const & row : board.m_board.m_rows)
      routes.push_back(row.m_route.m_shortName);
    return routes;
  };
  WaitForBoard(manager,
               [&](Board const &) { return !routesAt({43.6400, 1.4520}, true, timetable::kAllModes).empty(); });

  using Routes = std::vector<std::string>;
  TEST_EQUAL(routesAt({43.6400, 1.4520}, true, timetable::kAllModes), (Routes{"B", "36"}), ());
  TEST_EQUAL(routesAt({43.6400, 1.4520}, true, ModeBit(Mode::Metro)), (Routes{"B"}), ());
  TEST_EQUAL(routesAt({43.6405, 1.4525}, false, ModeBit(Mode::Bus)), (Routes{"36"}), ());

  auto const busStopNearMetroOnly = manager.GetBoard(
      {{43.6400, 1.4520}, "Borderouge", false, "HG", ModeBit(Mode::Tram)}, TodayAt(6 * 3600), FixedOffset);
  TEST_EQUAL(busStopNearMetroOnly.m_board.m_status, BoardStatus::NoNetwork, ("no stop of a wanted mode"));
}

// Paris Gare de Lyon: the SNCF stop lies 170 m from the station node of the map.
UNIT_TEST(TransitNetworksManager_StationFindsItsNamesakeFurtherAway)
{
  Workspace ws;
  auto files = timetable::tests_support::MiniFeed(GtfsDate(Date::FromDays(Today().ToDays() + 60)));
  files["stops.txt"] =
      "stop_id,stop_name,stop_lat,stop_lon\n"
      "L,Paris Gare de Lyon Hall 1 - 2,43.64153,1.4520\nO,Bercy,43.64153,1.4521\n"
      "F,Paris Gare de Lyon,43.6441,1.4520\nZ,Terminus,43.6600,1.4700\n";
  files["routes.txt"] = "route_id,route_short_name,route_long_name,route_type\nRL,L,,2\nRO,O,,2\nRF,F,,2\n";
  files["trips.txt"] = "route_id,service_id,trip_id,trip_headsign\nRL,WK,TL,\nRO,WK,TO,\nRF,WK,TF,\n";
  files["stop_times.txt"] =
      "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
      "TL,07:00:00,07:00:00,L,1\nTL,07:10:00,07:10:00,Z,2\n"
      "TO,07:00:00,07:00:00,O,1\nTO,07:10:00,07:10:00,Z,2\n"
      "TF,07:00:00,07:00:00,F,1\nTF,07:10:00,07:10:00,Z,2\n";
  FakeFetcher fetcher;
  fetcher.m_remotes[kTisseoUrl] = {ws.Zip("namesake", files), "etag:1"};
  Maps maps = {"HG"};
  Platform::ThreadRunner runner;
  TransitNetworksManager manager(ws.StoreDir(), kDirectoryJson, fetcher, [&maps] { return maps; });
  manager.Install("tisseo");

  auto const routesAtStation = [&]
  {
    auto const board =
        manager.GetBoard({{43.6400, 1.4520}, "Gare de Lyon", true /* station */, "HG"}, TodayAt(6 * 3600), FixedOffset);
    std::vector<std::string> routes;
    for (auto const & row : board.m_board.m_rows)
      routes.push_back(row.m_route.m_shortName);
    return routes;
  };
  WaitForBoard(manager, [&](Board const &)
  {
    return manager.GetBoard({{43.64153, 1.4520}, "", true /* station */, "HG"}, TodayAt(6 * 3600), FixedOffset)
               .m_board.m_status != BoardStatus::NoNetwork;
  });

  TEST_EQUAL(routesAtStation(), (std::vector<std::string>{"L"}),
             ("namesake at 170 m kept; other name at 170 m and namesake at 455 m left out"));
}

UNIT_TEST(TransitFeatureModes_FromOsmTypes)
{
  using timetable::Mode;
  using timetable::ModeBit;
  classificator::Load();
  auto const modesOf = [](std::vector<std::vector<std::string_view>> const & paths)
  {
    feature::TypesHolder types;
    for (auto const & path : paths)
      types.Add(classif().GetTypeByPath(path));
    return TransitModesOf(types);
  };

  TEST_EQUAL(modesOf({{"railway", "station", "subway"}}), ModeBit(Mode::Metro), ());
  TEST_EQUAL(modesOf({{"railway", "station", "subway", "paris"}}), ModeBit(Mode::Metro), ());
  TEST_EQUAL(modesOf({{"highway", "bus_stop"}}), ModeBit(Mode::Bus), ());
  TEST_EQUAL(modesOf({{"amenity", "bus_station"}}), ModeBit(Mode::Bus), ());
  TEST_EQUAL(modesOf({{"railway", "tram_stop"}}), ModeBit(Mode::Tram), ());
  auto const station = modesOf({{"railway", "station"}});
  TEST(timetable::Has(station, Mode::Rail) && timetable::Has(station, Mode::Metro), ());
  TEST(!timetable::Has(station, Mode::Bus), ());
  TEST_EQUAL(modesOf({{"railway", "station", "subway"}, {"amenity", "bus_station"}}),
             ModeBit(Mode::Metro) | ModeBit(Mode::Bus), ());
  TEST_EQUAL(modesOf({{"amenity", "cafe"}}), timetable::kAllModes, ());
  TEST_EQUAL(modesOf({{"aerialway", "station"}}), ModeBit(Mode::AerialLift), ());
  TEST_EQUAL(modesOf({{"railway", "subway_entrance"}}), ModeBit(Mode::Metro), ());
  TEST_EQUAL(modesOf({{"railway", "subway_entrance", "paris"}}), ModeBit(Mode::Metro), ());
}

UNIT_TEST(TransitFeatureModes_TransitPlace)
{
  classificator::Load();
  auto const placeOf = [](std::vector<std::string_view> const & path)
  {
    feature::TypesHolder types;
    types.Add(classif().GetTypeByPath(path));
    return TransitPlaceOf(types);
  };

  TEST_EQUAL(placeOf({"railway", "station", "subway"}), TransitPlace::Station, ());
  TEST_EQUAL(placeOf({"building", "train_station"}), TransitPlace::Station, ());
  TEST_EQUAL(placeOf({"aerialway", "station"}), TransitPlace::Station, ());
  TEST_EQUAL(placeOf({"railway", "subway_entrance"}), TransitPlace::Station, ());
  TEST_EQUAL(placeOf({"railway", "subway_entrance", "paris"}), TransitPlace::Station, ());
  TEST_EQUAL(placeOf({"highway", "bus_stop"}), TransitPlace::Stop, ());
  TEST_EQUAL(placeOf({"railway", "tram_stop"}), TransitPlace::Stop, ());
  TEST_EQUAL(placeOf({"amenity", "cafe"}), TransitPlace::None, ());
}

UNIT_TEST(TransitNetworksManager_BoardFollowsInstalledNetworks)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kTisseoUrl] = {ws.Feed("tisseo", Date::FromDays(Today().ToDays() + 60)), "etag:1"};
  Maps maps = {"HG"};
  Platform::ThreadRunner runner;
  TransitNetworksManager manager(ws.StoreDir(), kDirectoryJson, fetcher, [&maps] { return maps; });

  auto const firstDeparture = [](Board const & board)
  { return board.m_board.m_rows.empty() ? 0 : board.m_board.m_rows[0].m_departures[0].m_timeUtc; };

  manager.Install("tisseo");
  WaitForBoard(manager, [](Board const & board) { return board.m_board.m_status == BoardStatus::Ok; });
  TEST_EQUAL(firstDeparture(BoardAtA(manager)), TodayAt(7 * 3600), ());

  // Usually within the second of the install, which m_installedAtSec cannot tell apart.
  fetcher.m_remotes[kTisseoUrl] = {ws.LaterFeed("tisseo-later", Date::FromDays(Today().ToDays() + 60)), "etag:2"};
  manager.Update("tisseo");
  WaitForBoard(manager, [&](Board const & board) { return firstDeparture(board) == TodayAt(8 * 3600); });

  // The gui thread keeps reading its snapshot while |m_thread| deletes the file and drops its own reference to the
  // timetable; the new snapshot only arrives with the event loop.
  manager.Remove("tisseo");
  TEST_EQUAL(firstDeparture(BoardAtA(manager)), TodayAt(8 * 3600), ());
  WaitForBoard(manager, [](Board const & board) { return board.m_board.m_status == BoardStatus::NoNetwork; });
  TEST(BoardAtA(manager).m_board.m_rows.empty(), ());
}
}  // namespace transit_networks_manager_tests
