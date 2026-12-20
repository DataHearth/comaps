#pragma once

#include "timetable/date.hpp"
#include "timetable/network_directory.hpp"
#include "timetable/network_store.hpp"

#include "base/thread_checker.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// Installs, updates and removes transit networks without blocking the gui thread. Every public method except
// CheckUpdatesSync belongs to the thread that built the manager, which must be the gui thread. The store is only
// touched under |Worker::m_mutex|, from Platform::Thread::Background or from CheckUpdatesSync.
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
    // Vrai si l'annuaire le propose pour une carte présente.
    bool m_suggested = false;
    // Non renseignées tant que le réseau n'est pas installé.
    timetable::Date m_validFrom, m_validTo;
    bool m_expired = false;
    // Statut de la dernière opération, pour le message d'erreur.
    timetable::InstallStatus m_lastStatus = timetable::InstallStatus::Ok;
  };

  using Listener = std::function<void()>;
  using LocalMapsFn = std::function<std::vector<std::string>()>;

  // |fetcher| vit plus longtemps que le gestionnaire.
  TransitNetworksManager(std::string storeDir, std::string const & directoryJson, timetable::Fetcher & fetcher,
                         LocalMapsFn localMaps);
  // Waits for the operation in progress, if any; the queued ones are dropped.
  ~TransitNetworksManager();

  TransitNetworksManager(TransitNetworksManager const &) = delete;
  TransitNetworksManager & operator=(TransitNetworksManager const &) = delete;

  // Installés d'abord, puis proposés, chacun trié par nom. Fil d'interface.
  std::vector<Item> GetItems() const;
  // Vrai si l'annuaire propose pour |mapName| un réseau qui n'est pas encore installé.
  bool HasSuggestionsFor(std::string const & mapName) const;

  void Install(std::string const & id);
  void Update(std::string const & id);
  void Remove(std::string const & id);
  // The address may be invalid: the network then shows as a failed custom item until it is removed.
  void AddCustom(std::string const & gtfsUrl);
  // Bloquant, pour la tâche de fond : met à jour chaque réseau dont la vérification est due.
  // Renvoie le nombre de réseaux réinstallés. Callable from any thread; the manager must outlive the call.
  size_t CheckUpdatesSync();

  // Appelé sur le fil d'interface après chaque changement d'état.
  void SetListener(Listener listener);

private:
  struct Worker
  {
    Worker(std::string dir, timetable::Fetcher & fetcher) : m_store(std::move(dir), fetcher) {}

    std::mutex m_mutex;
    timetable::NetworkStore m_store;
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
  void Run(std::string const & id, Operation operation);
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
  Listener m_listener;

  ThreadChecker m_threadChecker;
};

std::string DebugPrint(TransitNetworksManager::State state);
