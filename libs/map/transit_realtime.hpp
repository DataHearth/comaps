#pragma once

#include "timetable/realtime_feed.hpp"
#include "timetable/realtime_fetcher.hpp"
#include "timetable/realtime_matcher.hpp"
#include "timetable/realtime_policy.hpp"

#include "base/thread_pool_delayed.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Downloads the real-time feeds of the watched networks, off the gui thread. Public methods belong to the gui
// thread.
class TransitRealtime
{
public:
  struct Env
  {
    std::function<int64_t()> m_nowUtc;
    std::function<timetable::Connection()> m_connection;
    // Runs |task| on the gui thread after |delaySec|. The tests give a queue that the fake clock drains.
    std::function<void(uint32_t delaySec, std::function<void()> task)> m_runLater;
  };
  enum class KeyState : uint8_t
  {
    Required,
    Saved,
    Refused
  };
  struct Watched
  {
    std::string m_networkId;
    std::vector<timetable::RealtimeFeed> m_feeds;
  };
  struct NetworkState
  {
    // Feeds whose timestamp is at most kFeedMaxAgeSec old.
    std::vector<std::shared_ptr<timetable::RealtimeIndex const>> m_fresh;
    // A feed of the network is not refreshed automatically under the current policy and connection.
    bool m_manual = false;
    // Oldest last successful download among those feeds; 0 before the first.
    int64_t m_manualAtUtc = 0;
    // When its next light feed is due, or now while one is being read. nullopt when none is, or when no feed of it was
    // ever watched.
    std::optional<int64_t> m_nextLightReadUtc;
  };

  // |fetcher| must outlive the object. |stateDir| keeps the last known sizes (realtime_sizes.json).
  TransitRealtime(std::string stateDir, timetable::RealtimeFetcher & fetcher, Env env, std::function<void()> onChanged);
  ~TransitRealtime();

  TransitRealtime(TransitRealtime const &) = delete;
  TransitRealtime & operator=(TransitRealtime const &) = delete;

  void SetPolicy(timetable::RefreshPolicy policy);
  // An empty m_secret erases the key.
  void SetKey(std::string const & networkId, timetable::RealtimeFeed::Access access, timetable::RealtimeKey key);
  // Empty: no stop card is open, nothing is downloaded.
  void Watch(std::vector<Watched> networks);
  // Downloads now the watched feeds that are not automatic.
  void RefreshNow();
  // Starts the downloads that are due and arms the timer. Run by the timer and by every setter above.
  void Tick();

  NetworkState Get(Watched const & network) const;
  KeyState GetKeyState(std::string const & networkId, timetable::RealtimeFeed::Access access) const;

  bool IsIdleForTesting() const;

private:
  // By address: a feed that several networks share is downloaded once.
  struct FeedState
  {
    std::shared_ptr<timetable::RealtimeIndex const> m_index;
    int64_t m_lastSuccessUtc = 0;
    // Bytes of the last answer; 0 when none was ever received.
    uint64_t m_size = 0;
    uint32_t m_failures = 0;
    // End of the last download, from which the next one is counted. Kept instead of a deadline, so that a change
    // of policy or connection applies to the wait in progress.
    std::optional<int64_t> m_endedAtUtc;
    bool m_dueNow = false;
    bool m_inProgress = false;
  };

  struct StoredKey
  {
    timetable::RealtimeKey m_key;
    bool m_refused = false;
  };

  struct Downloaded
  {
    timetable::RtResponse m_response;
    std::shared_ptr<timetable::RealtimeIndex const> m_index;
  };

  using KeyId = std::pair<std::string, timetable::RealtimeFeed::Access>;

  // 0: unknown.
  static uint64_t SizeOf(timetable::RealtimeFeed const & feed, FeedState const * state);

  StoredKey const * FindKey(std::string const & networkId, timetable::RealtimeFeed::Access access) const;
  bool CanRequest(std::string const & networkId, timetable::RealtimeFeed const & feed) const;
  std::optional<uint32_t> IntervalSec(timetable::RealtimeFeed const & feed, FeedState const * state,
                                      timetable::Connection connection) const;
  // nullopt: only when the user asks.
  std::optional<int64_t> NextReadUtc(timetable::RealtimeFeed const & feed, FeedState const & state, int64_t nowUtc,
                                     timetable::Connection connection) const;
  void Start(std::string const & networkId, timetable::RealtimeFeed const & feed, int64_t nowUtc);
  void OnDownloaded(std::string const & networkId, timetable::RealtimeFeed const & feed, Downloaded const & result);
  void ForgetStaleUnwatched();
  void LoadSizes();
  void SaveSizes() const;

  std::string const m_stateDir;
  timetable::RealtimeFetcher & m_fetcher;
  Env const m_env;
  std::function<void()> const m_onChanged;

  timetable::RefreshPolicy m_policy;
  std::map<KeyId, StoredKey> m_keys;
  std::vector<Watched> m_watched;
  std::map<std::string, FeedState> m_feeds;
  std::optional<timetable::Connection> m_lastConnection;
  // Only the timer task armed last carries the current value; the earlier ones do nothing.
  uint64_t m_timerGeneration = 0;
  uint64_t m_nextTmpFile = 0;
  size_t m_inProgress = 0;

  // Read and written on the gui thread only; cleared by the destructor so that tasks still queued there do nothing.
  std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);

  // Their own threads: a slow feed must not delay an installation, nor the reverse. A heavy one, which can take twenty
  // seconds, must not delay the light ones either, nor may one that turns out to be heavy. Last members, so that they
  // are joined before anything a running download uses goes away.
  base::DelayedThreadPool m_lightThread, m_otherThread;
};

std::string DebugPrint(TransitRealtime::KeyState state);
