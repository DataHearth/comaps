#pragma once

#include "map/transit_realtime.hpp"

#include "timetable/date.hpp"
#include "timetable/local_time.hpp"
#include "timetable/network_directory.hpp"
#include "timetable/network_store.hpp"
#include "timetable/realtime_feed.hpp"
#include "timetable/realtime_fetcher.hpp"
#include "timetable/realtime_matcher.hpp"
#include "timetable/stop_board.hpp"
#include "timetable/stop_locator.hpp"
#include "timetable/timetable.hpp"
#include "timetable/transit_mode.hpp"

#include "storage/storage_defines.hpp"

#include "geometry/latlon.hpp"

#include "base/thread_checker.hpp"
#include "base/thread_pool_delayed.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// Installs, updates and removes transit networks without blocking the gui thread. Every public method except
// CheckUpdatesSync belongs to the thread that built the manager, which must be the gui thread. The store is only
// touched under |Worker::m_mutex|, from |m_thread| or from CheckUpdatesSync.
class TransitNetworksManager
{
public:
  enum class State : uint8_t
  {
    NotInstalled,
    Queued,
    Working,
    Installed,
    Failed
  };

  struct Item
  {
    timetable::NetworkInfo m_info;
    State m_state = State::NotInstalled;
    // Stays true while an installed network is Queued, Working or Failed, unlike m_state.
    bool m_installed = false;
    bool m_custom = false;
    // True when the directory lists it for a map on the device.
    bool m_suggested = false;
    // Unset until the network is installed.
    timetable::Date m_validFrom, m_validTo;
    bool m_expired = false;
    // Those of m_info.m_maps that are on the device, to group the list by map.
    std::vector<std::string> m_localMaps;
    // Status of the last operation, for the error message.
    timetable::InstallStatus m_lastStatus = timetable::InstallStatus::Ok;

    struct RealtimeKeyItem
    {
      timetable::RealtimeFeed::Access m_access;
      TransitRealtime::KeyState m_state;

      bool operator==(RealtimeKeyItem const &) const = default;
    };
    // One per closed access type of the network's real-time feeds.
    std::vector<RealtimeKeyItem> m_realtimeKeys;
  };

  struct MapStop
  {
    ms::LatLon m_pos;
    std::string m_name;
    bool m_station = false;
    storage::CountryId m_map;
    // Only the networks' stops and trips of these modes belong to the map object.
    timetable::Modes m_modes = timetable::kAllModes;
  };

  struct Board
  {
    timetable::StopBoard m_board;
    // No installed network serves the stop, and the directory lists a not installed one for m_map.
    bool m_suggestInstall = false;
    // A real-time feed of the stop is only downloaded when the user asks.
    bool m_manualRefresh = false;
    // Oldest last download among those feeds; 0 before the first.
    int64_t m_realtimeAtUtc = 0;
  };

  struct LoadedTimetable
  {
    explicit LoadedTimetable(timetable::Timetable && tt)
      : m_timetable(std::move(tt))
      , m_locator(m_timetable)
      , m_ids(m_timetable)
    {}

    timetable::Timetable m_timetable;
    // Refer to m_timetable: declared after it.
    timetable::StopLocator m_locator;
    timetable::TimetableIds m_ids;
  };

  // A network for the search of journeys, which may keep it after it is updated or removed.
  struct JourneyNetwork
  {
    std::string m_id, m_name;
    std::shared_ptr<LoadedTimetable const> m_timetable;
    // Those fresh enough to be used.
    std::vector<std::shared_ptr<timetable::RealtimeIndex const>> m_feeds;
    // As in Board.
    bool m_manualRefresh = false;
    int64_t m_realtimeAtUtc = 0;
    // As in TransitRealtime::NetworkState.
    std::optional<int64_t> m_nextLightReadUtc;
  };

  using Listener = std::function<void()>;
  using LocalMapsFn = std::function<std::vector<std::string>()>;

  // |fetcher| and |realtimeFetcher| must outlive the manager.
  TransitNetworksManager(std::string storeDir, std::string const & directoryJson, timetable::Fetcher & fetcher,
                         LocalMapsFn localMaps, timetable::RealtimeFetcher & realtimeFetcher, TransitRealtime::Env env);
  // Waits for the operation in progress, if any; the queued ones are dropped.
  ~TransitNetworksManager();

  TransitNetworksManager(TransitNetworksManager const &) = delete;
  TransitNetworksManager & operator=(TransitNetworksManager const &) = delete;

  // Installed first, then suggested, each sorted by name. Gui thread.
  std::vector<Item> GetItems() const;
  // True when the directory lists for |mapName| a network that is not installed yet.
  bool HasSuggestionsFor(std::string const & mapName) const;
  // Gui thread. Status NoNetwork while the installed timetables are still loading; the listener fires once they are.
  // Real time comes from what the feeds of the watched stop last answered; GetBoard downloads nothing.
  Board GetBoard(MapStop const & stop, int64_t nowUtc, timetable::UtcOffsetFn const & offset,
                 std::string_view lang = {}) const;

  // True from the start until the installed timetables can be used. The listeners fire then.
  bool IsLoading() const;
  // The loaded networks, always in the same order as long as they are the same.
  std::vector<JourneyNetwork> GetJourneyNetworks(int64_t nowUtc) const;

  void SetRealtimePolicy(bool enabled, bool saveData);
  // An empty |secret| erases the key.
  void SetRealtimeKey(std::string const & id, timetable::RealtimeFeed::Access access, std::string const & user,
                      std::string const & secret);
  // nullopt: no stop card is open.
  void WatchStop(std::optional<MapStop> const & stop);
  // Feeds followed on top of those of the open stop card. Empty: none.
  void WatchNetworks(std::vector<std::string> ids);
  // Downloads now the watched feeds that are not refreshed automatically.
  void RefreshRealtime();

  void Install(std::string const & id);
  void Update(std::string const & id);
  void Remove(std::string const & id);
  // For an installed network. An empty |name| gives it back the name of its feed.
  void Rename(std::string const & id, std::string const & name);
  // Removes the installed networks of the directory that are listed for |mapName| and for no other map on the
  // device. Networks added by address stay. |mapName| may still be on the device when this is called.
  void OnMapDeleted(std::string const & mapName);
  // Display names of the networks OnMapDeleted removed since the last call.
  std::vector<std::string> TakeRemovedWithMaps();
  // The address may be invalid: the network then shows as a failed custom item until it is removed.
  void AddCustom(std::string const & gtfsUrl);
  // Blocking, for the background job: updates every network whose check is due.
  // Returns the number of networks reinstalled. Callable from any thread; the manager must outlive the call.
  size_t CheckUpdatesSync();

  // Called on the gui thread after every state change.
  void SetListener(Listener listener);
  // The same, for TransitJourneys: SetListener belongs to the user interface.
  void SetJourneysListener(Listener listener);

private:
  // Immutable once built, so that a snapshot taken by the gui thread stays valid while |m_thread| builds the next.
  struct Loaded
  {
    struct Network
    {
      std::string m_id, m_name;
      uint64_t m_installedAtSec = 0;
      std::shared_ptr<LoadedTimetable const> m_timetable;
    };
    std::vector<Network> m_networks;
  };

  struct Worker
  {
    Worker(std::string dir, timetable::Fetcher & fetcher) : m_store(std::move(dir), fetcher) {}

    std::mutex m_mutex;
    timetable::NetworkStore m_store;
    // The last snapshot built, whose timetables the next one reuses.
    std::shared_ptr<Loaded const> m_loaded = std::make_shared<Loaded const>();
    // Networks whose timetable file was replaced since the last snapshot. m_installedAtSec alone misses an update
    // made within the second of the previous install.
    std::set<std::string, std::less<>> m_replaced;
    // Cleared by the destructor so that tasks still queued on either thread do nothing.
    std::atomic<bool> m_alive = true;
  };

  struct Status
  {
    State m_state = State::NotInstalled;
    timetable::InstallStatus m_lastStatus = timetable::InstallStatus::Ok;
  };

  using Operation = std::function<timetable::InstallResult(timetable::NetworkStore &, uint64_t nowSec)>;

  bool IsBusy(std::string const & id) const;
  timetable::InstalledNetwork const * FindInstalled(std::string const & id) const;
  // Those of the directory when it knows the network, else those written in the manifest at install time.
  std::vector<timetable::RealtimeFeed> const & RealtimeFeedsOf(timetable::NetworkInfo const & info) const;
  bool IsExpired(std::string const & id, int64_t nowUtc) const;
  // Empty for a network that was removed or has expired.
  TransitRealtime::NetworkState RealtimeOf(std::string const & id, int64_t nowUtc) const;
  struct StopSource
  {
    Loaded::Network const * m_network;
    std::vector<timetable::StopIdx> m_stops;
  };
  // The loaded networks that serve |stop|, with their stops there.
  std::vector<StopSource> SourcesAt(MapStop const & stop) const;
  void UpdateWatch();
  void Run(std::string const & id, bool replacesTimetable, Operation operation);
  void ScheduleLoad();
  // On |m_thread|, with |Worker::m_mutex| held.
  void LoadTimetables();
  // Called with |Worker::m_mutex| held, so that snapshots reach the gui thread in the order they were taken.
  void PostToGui(std::function<void()> task);
  void OnStarted(std::string const & id);
  void OnFinished(std::string const & id, timetable::InstallStatus status,
                  std::vector<timetable::InstalledNetwork> installed);
  void Notify() const;

  timetable::NetworkDirectory m_directory;
  LocalMapsFn m_localMaps;
  std::shared_ptr<Worker> m_worker;

  // Gui thread only.
  std::vector<timetable::InstalledNetwork> m_installed;
  std::map<std::string, Status, std::less<>> m_status;
  // Custom networks requested but not installed, by id.
  std::map<std::string, timetable::NetworkInfo, std::less<>> m_customRequests;
  std::vector<std::string> m_removedWithMaps;
  std::shared_ptr<Loaded const> m_loaded = std::make_shared<Loaded const>();
  bool m_isLoading = true;
  Listener m_listener, m_journeysListener;
  std::optional<MapStop> m_watchedStop;
  std::vector<std::string> m_watchedNetworks;
  std::function<int64_t()> m_nowUtc;

  ThreadChecker m_threadChecker;

  TransitRealtime m_realtime;

  // Not Platform::Thread::Background: that pool has one thread, shared with the GPS extrapolator, and a feed
  // download can last minutes. Last member, so that it is joined before anything a running task uses goes away.
  base::DelayedThreadPool m_thread;
};

std::string DebugPrint(TransitNetworksManager::State state);
