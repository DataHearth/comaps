#include "map/transit_networks_manager.hpp"

#include "timetable/timetable_serdes.hpp"

#include "platform/platform.hpp"

#include "base/assert.hpp"
#include "base/logging.hpp"
#include "base/stl_helpers.hpp"
#include "base/string_utils.hpp"
#include "base/timer.hpp"

#include <algorithm>
#include <utility>

namespace
{
uint64_t constexpr kTransitSecondsPerDay = 24 * 60 * 60;
size_t constexpr kBoardDeparturesPerRow = 3;
// Measured on Tisséo and liO with timetable_tool match.
double constexpr kStationRadiusM = 150.0;
// A main-line station spans several hundred metres, and a feed may place it at the far end of its platforms.
double constexpr kStationSameNameRadiusM = 400.0;
double constexpr kAnyNameRadiusM = 30.0;
double constexpr kSameNameRadiusM = 150.0;

bool IsSuccess(timetable::InstallStatus status)
{
  return status == timetable::InstallStatus::Ok || status == timetable::InstallStatus::UpToDate;
}

void SortByName(std::vector<TransitNetworksManager::Item> & items)
{
  std::stable_sort(items.begin(), items.end(), [](auto const & a, auto const & b)
  { return strings::MakeLowerCase(a.m_info.m_name) < strings::MakeLowerCase(b.m_info.m_name); });
}
}  // namespace

TransitNetworksManager::TransitNetworksManager(std::string storeDir, std::string const & directoryJson,
                                               timetable::Fetcher & fetcher, LocalMapsFn localMaps,
                                               timetable::RealtimeFetcher & realtimeFetcher, TransitRealtime::Env env)
  : m_localMaps(std::move(localMaps))
  , m_worker(std::make_shared<Worker>(storeDir, fetcher))
  , m_installed(m_worker->m_store.Installed())
  , m_nowUtc(env.m_nowUtc)
  , m_realtime(std::move(storeDir), realtimeFetcher, std::move(env), [this] { Notify(); })
{
  if (!m_directory.Load(directoryJson))
    LOG(LWARNING, ("Unusable transit network directory; only networks added by address will work"));
  ScheduleLoad();
}

TransitNetworksManager::~TransitNetworksManager()
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  // Cleared before taking the lock: a task that takes it afterwards sees the flag and returns.
  m_worker->m_alive = false;
  std::lock_guard lock(m_worker->m_mutex);
}

std::vector<TransitNetworksManager::Item> TransitNetworksManager::GetItems() const
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());

  auto const today = timetable::Date::FromDays(static_cast<int32_t>(base::SecondsSinceEpoch() / kTransitSecondsPerDay));
  auto const localMaps = m_localMaps();
  auto const suggestions = m_directory.ForMaps(localMaps);
  auto const setLocalMaps = [&localMaps](Item & item)
  {
    for (auto const & map : item.m_info.m_maps)
      if (std::find(localMaps.begin(), localMaps.end(), map) != localMaps.end())
        item.m_localMaps.push_back(map);
  };
  auto const isSuggested = [&suggestions](std::string const & id)
  {
    return std::any_of(suggestions.begin(), suggestions.end(), [&id](auto const * info) { return info->m_id == id; });
  };
  auto const applyStatus = [this](Item & item)
  {
    auto const it = m_status.find(item.m_info.m_id);
    if (it == m_status.end())
      return;
    item.m_state = it->second.m_state;
    item.m_lastStatus = it->second.m_lastStatus;
  };
  auto const setRealtimeKeys = [this](Item & item)
  {
    std::set<timetable::RealtimeFeed::Access> closed;
    for (auto const & feed : RealtimeFeedsOf(item.m_info))
      if (feed.m_access != timetable::RealtimeFeed::Access::Open)
        closed.insert(feed.m_access);
    for (auto const access : closed)
      item.m_realtimeKeys.push_back({access, m_realtime.GetKeyState(item.m_info.m_id, access)});
  };

  std::vector<Item> installed;
  for (auto const & network : m_installed)
  {
    Item item;
    item.m_info = network.m_info;
    item.m_info.m_name = network.DisplayName();
    item.m_state = State::Installed;
    item.m_installed = true;
    item.m_custom = network.m_custom;
    item.m_suggested = isSuggested(network.m_info.m_id);
    item.m_validFrom = network.m_validFrom;
    item.m_validTo = network.m_validTo;
    item.m_expired = network.m_validTo != timetable::Date{} && network.m_validTo < today;
    setLocalMaps(item);
    applyStatus(item);
    setRealtimeKeys(item);
    installed.push_back(std::move(item));
  }

  std::vector<Item> others;
  auto const addOther = [&](timetable::NetworkInfo const & info, bool custom, bool suggested)
  {
    if (FindInstalled(info.m_id))
      return;
    Item item;
    item.m_info = info;
    item.m_custom = custom;
    item.m_suggested = suggested;
    setLocalMaps(item);
    applyStatus(item);
    setRealtimeKeys(item);
    others.push_back(std::move(item));
  };
  for (auto const * info : suggestions)
    addOther(*info, false /* custom */, true /* suggested */);
  // A network the user acted on stays visible even when no present map suggests it.
  for (auto const & [id, status] : m_status)
    if (auto const * info = m_directory.Find(id); info && !isSuggested(id))
      addOther(*info, false /* custom */, false /* suggested */);
  for (auto const & [id, info] : m_customRequests)
    addOther(info, true /* custom */, false /* suggested */);

  SortByName(installed);
  SortByName(others);
  installed.insert(installed.end(), std::make_move_iterator(others.begin()), std::make_move_iterator(others.end()));
  return installed;
}

bool TransitNetworksManager::HasSuggestionsFor(std::string const & mapName) const
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  auto const suggestions = m_directory.ForMaps({mapName});
  return std::any_of(suggestions.begin(), suggestions.end(),
                     [this](auto const * info) { return !FindInstalled(info->m_id); });
}

TransitNetworksManager::Board TransitNetworksManager::GetBoard(MapStop const & stop, int64_t nowUtc,
                                                               timetable::UtcOffsetFn const & offset,
                                                               std::string_view lang) const
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  Board board;
  // The sources point to them.
  std::vector<std::unique_ptr<timetable::NetworkRealtime>> realtime;
  std::vector<timetable::BoardSource> sources;
  for (auto & [network, stops] : SourcesAt(stop))
  {
    timetable::BoardSource source{network->m_id, network->m_name, &network->m_timetable->m_timetable, std::move(stops),
                                  stop.m_modes};
    auto state = RealtimeOf(network->m_id, nowUtc);
    if (!state.m_fresh.empty())
    {
      realtime.push_back(std::make_unique<timetable::NetworkRealtime>(
          network->m_timetable->m_timetable, network->m_timetable->m_ids, std::move(state.m_fresh), nowUtc, offset));
      source.m_realtime = realtime.back().get();
      source.m_alertSource = realtime.back().get();
    }
    board.m_manualRefresh = board.m_manualRefresh || state.m_manual;
    if (state.m_manualAtUtc != 0 && (board.m_realtimeAtUtc == 0 || state.m_manualAtUtc < board.m_realtimeAtUtc))
      board.m_realtimeAtUtc = state.m_manualAtUtc;
    sources.push_back(std::move(source));
  }

  board.m_board = timetable::BuildStopBoard(sources, nowUtc, offset, kBoardDeparturesPerRow, lang);
  board.m_suggestInstall = sources.empty() && HasSuggestionsFor(stop.m_map);
  return board;
}

bool TransitNetworksManager::IsLoading() const
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  return m_isLoading;
}

std::vector<TransitNetworksManager::JourneyNetwork> TransitNetworksManager::GetJourneyNetworks(int64_t nowUtc) const
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  std::vector<JourneyNetwork> networks;
  for (auto const & network : m_loaded->m_networks)
  {
    auto state = RealtimeOf(network.m_id, nowUtc);
    networks.push_back({network.m_id, network.m_name, network.m_timetable, std::move(state.m_fresh), state.m_manual,
                        state.m_manualAtUtc, state.m_nextLightReadUtc});
  }
  return networks;
}

void TransitNetworksManager::SetRealtimePolicy(bool enabled, bool saveData)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  m_realtime.SetPolicy({enabled, saveData});
}

void TransitNetworksManager::SetRealtimeKey(std::string const & id, timetable::RealtimeFeed::Access access,
                                            std::string const & user, std::string const & secret)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  m_realtime.SetKey(id, access, {user, secret});
}

void TransitNetworksManager::WatchStop(std::optional<MapStop> const & stop)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  m_watchedStop = stop;
  UpdateWatch();
}

void TransitNetworksManager::WatchNetworks(std::vector<std::string> ids)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  m_watchedNetworks = std::move(ids);
  UpdateWatch();
}

void TransitNetworksManager::RefreshRealtime()
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  m_realtime.RefreshNow();
}

void TransitNetworksManager::Install(std::string const & id)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  if (IsBusy(id))
    return;

  auto const * installed = FindInstalled(id);
  if (auto const it = m_customRequests.find(id); it != m_customRequests.end())
    return AddCustom(it->second.m_url);
  if (installed && installed->m_custom)
    return AddCustom(installed->m_info.m_url);

  auto const * info = m_directory.Find(id);
  if (!info && installed)
    info = &installed->m_info;
  if (!info)
  {
    LOG(LWARNING, ("Unknown transit network", id));
    return;
  }

  Run(id, true /* replacesTimetable */,
      [info = *info](timetable::NetworkStore & store, uint64_t nowSec) { return store.Install(info, nowSec); });
}

void TransitNetworksManager::Update(std::string const & id)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  if (IsBusy(id))
    return;
  if (!FindInstalled(id))
  {
    LOG(LWARNING, ("Transit network", id, "is not installed"));
    return;
  }

  Run(id, true /* replacesTimetable */,
      [id](timetable::NetworkStore & store, uint64_t nowSec) { return store.Update(id, nowSec); });
}

void TransitNetworksManager::Remove(std::string const & id)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  if (IsBusy(id))
    return;

  if (!FindInstalled(id))
  {
    bool const erased = m_status.erase(id) + m_customRequests.erase(id) > 0;
    if (erased)
      Notify();
    return;
  }

  Run(id, false /* replacesTimetable */, [id](timetable::NetworkStore & store, uint64_t)
  {
    timetable::InstallResult result;
    result.m_id = id;
    if (store.Find(id) && !store.Remove(id))
      result.m_status = timetable::InstallStatus::SaveFailed;
    return result;
  });
}

void TransitNetworksManager::Rename(std::string const & id, std::string const & name)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  if (IsBusy(id) || !FindInstalled(id))
    return;

  Run(id, false /* replacesTimetable */, [id, name](timetable::NetworkStore & store, uint64_t)
  {
    timetable::InstallResult result;
    result.m_id = id;
    if (!store.Rename(id, name))
      result.m_status = timetable::InstallStatus::SaveFailed;
    return result;
  });
}

void TransitNetworksManager::OnMapDeleted(std::string const & mapName)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  auto remaining = m_localMaps();
  std::erase(remaining, mapName);
  auto const contains = [](std::vector<std::string> const & maps, std::string const & map)
  { return std::find(maps.begin(), maps.end(), map) != maps.end(); };

  std::vector<std::string> ids;
  for (auto const & network : m_installed)
  {
    auto const & id = network.m_info.m_id;
    if (network.m_custom || IsBusy(id))
      continue;
    // The directory may have attached the network to more maps since it was installed.
    auto const * info = m_directory.Find(id);
    auto const & maps = info ? info->m_maps : network.m_info.m_maps;
    if (!contains(maps, mapName))
      continue;
    if (std::any_of(maps.begin(), maps.end(), [&](auto const & map) { return contains(remaining, map); }))
      continue;
    ids.push_back(id);
    m_removedWithMaps.push_back(network.DisplayName());
  }

  for (auto const & id : ids)
    Remove(id);
}

std::vector<std::string> TransitNetworksManager::TakeRemovedWithMaps()
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  return std::exchange(m_removedWithMaps, {});
}

void TransitNetworksManager::AddCustom(std::string const & gtfsUrl)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  std::string url = gtfsUrl;
  strings::Trim(url);

  // The store turns an address that is already installed, from the directory or not, into an update of it.
  auto const sameUrl = std::find_if(m_installed.begin(), m_installed.end(),
                                    [&url](auto const & network) { return network.m_info.m_url == url; });
  bool const installed = sameUrl != m_installed.end();
  std::string const id = installed ? sameUrl->m_info.m_id : timetable::CustomNetworkId(url);
  if (IsBusy(id))
    return;

  if (!installed)
  {
    timetable::NetworkInfo info;
    info.m_id = id;
    info.m_name = url;
    info.m_url = url;
    m_customRequests[id] = std::move(info);
  }

  Run(id, true /* replacesTimetable */,
      [url](timetable::NetworkStore & store, uint64_t nowSec) { return store.AddCustom(url, nowSec); });
}

size_t TransitNetworksManager::CheckUpdatesSync()
{
  std::vector<std::string> due;
  {
    std::lock_guard lock(m_worker->m_mutex);
    auto const nowSec = base::SecondsSinceEpoch();
    for (auto const & network : m_worker->m_store.Installed())
      if (timetable::NetworkStore::IsCheckDue(network, nowSec))
        due.push_back(network.m_info.m_id);
  }

  size_t reinstalled = 0;
  for (auto const & id : due)
  {
    // One lock per network lets the operations requested meanwhile from the gui run between two updates.
    std::lock_guard lock(m_worker->m_mutex);
    auto const result = m_worker->m_store.Update(id, base::SecondsSinceEpoch());
    LOG(LINFO, ("Transit network", id, "checked:", result.m_status));
    if (result.m_status == timetable::InstallStatus::Ok)
    {
      ++reinstalled;
      m_worker->m_replaced.insert(id);
    }
    PostToGui([this, installed = m_worker->m_store.Installed()]() mutable
    {
      m_installed = std::move(installed);
      UpdateWatch();
      Notify();
    });
  }
  if (reinstalled > 0)
    ScheduleLoad();
  return reinstalled;
}

void TransitNetworksManager::SetListener(Listener listener)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  m_listener = std::move(listener);
}

void TransitNetworksManager::SetJourneysListener(Listener listener)
{
  ASSERT(m_threadChecker.CalledOnOriginalThread(), ());
  m_journeysListener = std::move(listener);
}

bool TransitNetworksManager::IsBusy(std::string const & id) const
{
  auto const it = m_status.find(id);
  return it != m_status.end() && (it->second.m_state == State::Queued || it->second.m_state == State::Working);
}

timetable::InstalledNetwork const * TransitNetworksManager::FindInstalled(std::string const & id) const
{
  auto const it = std::find_if(m_installed.begin(), m_installed.end(),
                               [&id](auto const & network) { return network.m_info.m_id == id; });
  return it == m_installed.end() ? nullptr : &*it;
}

std::vector<timetable::RealtimeFeed> const & TransitNetworksManager::RealtimeFeedsOf(
    timetable::NetworkInfo const & info) const
{
  auto const * listed = m_directory.Find(info.m_id);
  return listed ? listed->m_realtime : info.m_realtime;
}

bool TransitNetworksManager::IsExpired(std::string const & id, int64_t nowUtc) const
{
  auto const * installed = FindInstalled(id);
  auto const today = timetable::Date::FromDays(static_cast<int32_t>(nowUtc / kTransitSecondsPerDay));
  return installed && installed->m_validTo != timetable::Date{} && installed->m_validTo < today;
}

TransitRealtime::NetworkState TransitNetworksManager::RealtimeOf(std::string const & id, int64_t nowUtc) const
{
  auto const * installed = FindInstalled(id);
  if (!installed || IsExpired(id, nowUtc))
    return {};
  return m_realtime.Get({id, RealtimeFeedsOf(installed->m_info)});
}

std::vector<TransitNetworksManager::StopSource> TransitNetworksManager::SourcesAt(MapStop const & stop) const
{
  std::vector<StopSource> sources;
  for (auto const & network : m_loaded->m_networks)
  {
    auto const & locator = network.m_timetable->m_locator;
    auto const & tt = network.m_timetable->m_timetable;
    auto stops = stop.m_station
                   ? locator.FindForMapObject(stop.m_pos, stop.m_name, kStationRadiusM, kStationSameNameRadiusM)
                   : locator.FindForMapObject(stop.m_pos, stop.m_name, kAnyNameRadiusM, kSameNameRadiusM);
    std::erase_if(stops, [&](timetable::StopIdx s) { return (tt.StopModes(s) & stop.m_modes) == 0; });
    if (!stops.empty())
      sources.push_back({&network, std::move(stops)});
  }
  return sources;
}

void TransitNetworksManager::UpdateWatch()
{
  auto ids = m_watchedNetworks;
  if (m_watchedStop)
    for (auto const & source : SourcesAt(*m_watchedStop))
      if (!base::IsExist(ids, source.m_network->m_id))
        ids.push_back(source.m_network->m_id);

  std::vector<TransitRealtime::Watched> watched;
  auto const nowUtc = m_nowUtc();
  for (auto const & id : ids)
  {
    auto const * installed = FindInstalled(id);
    if (!installed || IsExpired(id, nowUtc))
      continue;
    auto const & feeds = RealtimeFeedsOf(installed->m_info);
    if (!feeds.empty())
      watched.push_back({id, feeds});
  }
  m_realtime.Watch(std::move(watched));
}

void TransitNetworksManager::Run(std::string const & id, bool replacesTimetable, Operation operation)
{
  m_status[id].m_state = State::Queued;
  Notify();

  m_thread.Push([this, worker = m_worker, id, replacesTimetable, operation = std::move(operation)]
  {
    std::lock_guard lock(worker->m_mutex);
    // While the flag holds under the lock, the destructor is blocked and |this| stays valid.
    if (!worker->m_alive)
      return;

    PostToGui([this, id] { OnStarted(id); });
    auto const result = operation(worker->m_store, base::SecondsSinceEpoch());
    PostToGui([this, id, status = result.m_status, installed = worker->m_store.Installed()]() mutable
    { OnFinished(id, status, std::move(installed)); });
    if (replacesTimetable && result.m_status == timetable::InstallStatus::Ok)
      worker->m_replaced.insert(result.m_id);
    if (IsSuccess(result.m_status))
      LoadTimetables();
  });
}

void TransitNetworksManager::ScheduleLoad()
{
  m_thread.Push([this, worker = m_worker]
  {
    std::lock_guard lock(worker->m_mutex);
    if (!worker->m_alive)
      return;
    LoadTimetables();
  });
}

void TransitNetworksManager::LoadTimetables()
{
  base::Timer const timer;
  auto const & previous = m_worker->m_loaded->m_networks;
  auto loaded = std::make_shared<Loaded>();
  size_t stops = 0;
  for (auto const & network : m_worker->m_store.Installed())
  {
    auto const & id = network.m_info.m_id;
    auto const same = m_worker->m_replaced.contains(id)
                        ? previous.end()
                        : std::find_if(previous.begin(), previous.end(), [&](auto const & p)
    { return p.m_id == id && p.m_installedAtSec == network.m_installedAtSec; });

    std::shared_ptr<LoadedTimetable const> data;
    if (same != previous.end())
    {
      data = same->m_timetable;
    }
    else
    {
      auto const path = m_worker->m_store.TimetablePath(id);
      timetable::Timetable tt;
      if (auto const status = timetable::LoadFromFile(path, tt); status != timetable::LoadStatus::Ok)
      {
        LOG(LWARNING, ("Cannot load the timetable of transit network", id, path, status));
        continue;
      }
      data = std::make_shared<LoadedTimetable const>(std::move(tt));
    }
    stops += data->m_timetable.StopCount();
    loaded->m_networks.push_back({id, network.DisplayName(), network.m_installedAtSec, std::move(data)});
  }
  LOG(LINFO, ("Loaded", loaded->m_networks.size(), "transit timetables,", stops, "stops, in",
              timer.ElapsedMilliseconds(), "ms"));

  m_worker->m_loaded = loaded;
  m_worker->m_replaced.clear();
  PostToGui([this, loaded = std::shared_ptr<Loaded const>(std::move(loaded))]() mutable
  {
    m_loaded = std::move(loaded);
    m_isLoading = false;
    UpdateWatch();
    Notify();
  });
}

void TransitNetworksManager::PostToGui(std::function<void()> task)
{
  GetPlatform().RunTask(Platform::Thread::Gui, [worker = m_worker, task = std::move(task)]
  {
    if (worker->m_alive)
      task();
  });
}

void TransitNetworksManager::OnStarted(std::string const & id)
{
  m_status[id].m_state = State::Working;
  Notify();
}

void TransitNetworksManager::OnFinished(std::string const & id, timetable::InstallStatus status,
                                        std::vector<timetable::InstalledNetwork> installed)
{
  m_installed = std::move(installed);
  UpdateWatch();
  bool const success = IsSuccess(status);
  if (success)
    m_customRequests.erase(id);

  if (success && !FindInstalled(id))
    m_status.erase(id);
  else
    m_status[id] = {success ? State::Installed : State::Failed, status};
  Notify();
}

void TransitNetworksManager::Notify() const
{
  // Copies, since a listener may replace itself.
  if (auto const listener = m_journeysListener)
    listener();
  if (auto const listener = m_listener)
    listener();
}

std::string DebugPrint(TransitNetworksManager::State state)
{
  using State = TransitNetworksManager::State;
  switch (state)
  {
  case State::NotInstalled: return "NotInstalled";
  case State::Queued: return "Queued";
  case State::Working: return "Working";
  case State::Installed: return "Installed";
  case State::Failed: return "Failed";
  }
  UNREACHABLE();
}
