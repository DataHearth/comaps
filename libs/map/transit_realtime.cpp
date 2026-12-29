#include "map/transit_realtime.hpp"

#include "timetable/siri_decoder.hpp"

#include "platform/platform.hpp"

#include "coding/file_reader.hpp"
#include "coding/file_writer.hpp"
#include "coding/internal/file_data.hpp"

#include "base/assert.hpp"
#include "base/file_name_utils.hpp"
#include "base/logging.hpp"
#include "base/timer.hpp"

#include "cppjansson/cppjansson.hpp"

#include <algorithm>
#include <cstdlib>
#include <string_view>

namespace
{
using timetable::RealtimeFeed;

std::string_view constexpr kSizesName = "realtime_sizes.json";

// The log must not show the path or the query, where a key may sit.
std::string HostOf(std::string_view url)
{
  if (auto const scheme = url.find("://"); scheme != std::string_view::npos)
    url.remove_prefix(scheme + 3);
  url = url.substr(0, url.find_first_of("/?#"));
  if (auto const userInfo = url.rfind('@'); userInfo != std::string_view::npos)
    url.remove_prefix(userInfo + 1);
  return std::string(url.substr(0, url.find(':')));
}

bool IsHeavy(uint64_t size)
{
  return size > timetable::kHeavyFeedBytes;
}

uint32_t WaitSec(uint32_t intervalSec, uint32_t failures, uint64_t size)
{
  if (failures == 0)
    return intervalSec;
  // One failure at the pace that saves data would be enough for the estimates to grow too old.
  return timetable::RetryDelaySec(IsHeavy(size) ? intervalSec : timetable::kLightRefreshSec, failures - 1);
}

// Not just "not heavy": the size may not be known yet.
bool IsLight(uint64_t size)
{
  return size != 0 && !IsHeavy(size);
}
}  // namespace

TransitRealtime::TransitRealtime(std::string stateDir, timetable::RealtimeFetcher & fetcher, Env env,
                                 std::function<void()> onChanged)
  : m_stateDir(std::move(stateDir))
  , m_fetcher(fetcher)
  , m_env(std::move(env))
  , m_onChanged(std::move(onChanged))
{
  UNUSED_VALUE(Platform::MkDirRecursively(m_stateDir));
  LoadSizes();
}

TransitRealtime::~TransitRealtime()
{
  *m_alive = false;
  // Both now: while one is joined, the other must not start what waits in its queue.
  m_lightThread.Shutdown(base::DelayedThreadPool::Exit::SkipPending);
  m_otherThread.Shutdown(base::DelayedThreadPool::Exit::SkipPending);
}

void TransitRealtime::SetPolicy(timetable::RefreshPolicy policy)
{
  if (policy == m_policy)
    return;
  m_policy = policy;
  if (!m_policy.m_enabled)
  {
    for (auto & [url, state] : m_feeds)
    {
      state.m_index.reset();
      state.m_lastSuccessUtc = 0;
      state.m_endedAtUtc.reset();
      state.m_failures = 0;
      state.m_dueNow = false;
    }
  }
  Tick();
  m_onChanged();
}

void TransitRealtime::SetKey(std::string const & networkId, RealtimeFeed::Access access, timetable::RealtimeKey key)
{
  if (key.m_secret.empty())
    m_keys.erase({networkId, access});
  else
    m_keys[{networkId, access}] = {std::move(key), false /* refused */};

  for (auto const & network : m_watched)
  {
    if (network.m_networkId != networkId)
      continue;
    for (auto const & feed : network.m_feeds)
      if (feed.m_access == access)
        m_feeds[feed.m_url].m_dueNow = true;
  }
  Tick();
  m_onChanged();
}

void TransitRealtime::Watch(std::vector<Watched> networks)
{
  m_watched = std::move(networks);
  ForgetStaleUnwatched();
  Tick();
}

void TransitRealtime::RefreshNow()
{
  if (!m_policy.m_enabled)
    return;
  auto const connection = m_env.m_connection();
  for (auto const & network : m_watched)
  {
    for (auto const & feed : network.m_feeds)
    {
      FeedState & state = m_feeds[feed.m_url];
      if (!state.m_inProgress && !IntervalSec(feed, &state, connection))
        state.m_dueNow = true;
    }
  }
  Tick();
}

void TransitRealtime::Tick()
{
  // Any timer task armed before this call is now outdated.
  auto const generation = ++m_timerGeneration;
  if (!m_policy.m_enabled || m_watched.empty())
  {
    m_lastConnection.reset();
    return;
  }

  auto const nowUtc = m_env.m_nowUtc();
  auto const connection = m_env.m_connection();
  uint32_t timerSec = timetable::kLightRefreshSec;
  for (auto const & network : m_watched)
  {
    for (auto const & feed : network.m_feeds)
    {
      if (!CanRequest(network.m_networkId, feed))
        continue;
      FeedState const & state = m_feeds[feed.m_url];
      if (state.m_inProgress)
        continue;

      auto const nextUtc = NextReadUtc(feed, state, nowUtc, connection);
      if (!nextUtc)
        continue;
      if (*nextUtc <= nowUtc)
        Start(network.m_networkId, feed, nowUtc);
      else
        timerSec = static_cast<uint32_t>(std::min<int64_t>(timerSec, *nextUtc - nowUtc));
    }
  }

  // Armed even when no feed has a deadline: this beat is what sees the connection change and restarts a heavy feed
  // when Wi-Fi comes back, without the stop card being opened again.
  m_env.m_runLater(timerSec, [this, alive = m_alive, generation]
  {
    if (*alive && generation == m_timerGeneration)
      Tick();
  });

  bool const connectionChanged = m_lastConnection && *m_lastConnection != connection;
  m_lastConnection = connection;
  if (connectionChanged)
    m_onChanged();
}

TransitRealtime::NetworkState TransitRealtime::Get(Watched const & network) const
{
  NetworkState result;
  auto const nowUtc = m_env.m_nowUtc();
  auto const connection = m_env.m_connection();
  for (auto const & feed : network.m_feeds)
  {
    auto const it = m_feeds.find(feed.m_url);
    FeedState const * state = it == m_feeds.end() ? nullptr : &it->second;
    if (state && state->m_index && timetable::IsFresh(state->m_index->TimestampUtc(), nowUtc) &&
        std::find(result.m_fresh.begin(), result.m_fresh.end(), state->m_index) == result.m_fresh.end())
    {
      result.m_fresh.push_back(state->m_index);
    }

    if (!m_policy.m_enabled || !CanRequest(network.m_networkId, feed))
      continue;
    if (state && IsLight(SizeOf(feed, state)))
    {
      auto const nextUtc = state->m_inProgress ? nowUtc : NextReadUtc(feed, *state, nowUtc, connection);
      if (nextUtc && (!result.m_nextLightReadUtc || *nextUtc < *result.m_nextLightReadUtc))
        result.m_nextLightReadUtc = nextUtc;
    }
    if (IntervalSec(feed, state, connection))
      continue;
    result.m_manual = true;
    if (state && state->m_lastSuccessUtc != 0)
    {
      result.m_manualAtUtc =
          result.m_manualAtUtc == 0 ? state->m_lastSuccessUtc : std::min(result.m_manualAtUtc, state->m_lastSuccessUtc);
    }
  }
  return result;
}

TransitRealtime::KeyState TransitRealtime::GetKeyState(std::string const & networkId, RealtimeFeed::Access access) const
{
  auto const * key = FindKey(networkId, access);
  if (!key)
    return KeyState::Required;
  return key->m_refused ? KeyState::Refused : KeyState::Saved;
}

bool TransitRealtime::IsIdleForTesting() const
{
  return m_inProgress == 0;
}

TransitRealtime::StoredKey const * TransitRealtime::FindKey(std::string const & networkId,
                                                            RealtimeFeed::Access access) const
{
  auto const it = m_keys.find({networkId, access});
  return it == m_keys.end() ? nullptr : &it->second;
}

bool TransitRealtime::CanRequest(std::string const & networkId, RealtimeFeed const & feed) const
{
  return feed.m_access == RealtimeFeed::Access::Open || FindKey(networkId, feed.m_access);
}

// static
uint64_t TransitRealtime::SizeOf(RealtimeFeed const & feed, FeedState const * state)
{
  return state && state->m_size != 0 ? state->m_size : feed.m_size;
}

std::optional<uint32_t> TransitRealtime::IntervalSec(RealtimeFeed const & feed, FeedState const * state,
                                                     timetable::Connection connection) const
{
  return timetable::RefreshIntervalSec(SizeOf(feed, state), connection, m_policy);
}

std::optional<int64_t> TransitRealtime::NextReadUtc(RealtimeFeed const & feed, FeedState const & state, int64_t nowUtc,
                                                    timetable::Connection connection) const
{
  if (state.m_dueNow)
    return nowUtc;
  auto const interval = IntervalSec(feed, &state, connection);
  if (!interval)
    return {};
  return state.m_endedAtUtc ? *state.m_endedAtUtc + WaitSec(*interval, state.m_failures, SizeOf(feed, &state)) : nowUtc;
}

void TransitRealtime::Start(std::string const & networkId, RealtimeFeed const & feed, int64_t nowUtc)
{
  FeedState & state = m_feeds[feed.m_url];
  state.m_inProgress = true;
  state.m_dueNow = false;
  ++m_inProgress;

  timetable::RealtimeKey key;
  if (auto const * stored = FindKey(networkId, feed.m_access))
    key = stored->m_key;
  auto path = base::JoinPath(m_stateDir, "realtime-" + std::to_string(m_nextTmpFile++) + ".tmp");

  auto & thread = IsLight(SizeOf(feed, &state)) ? m_lightThread : m_otherThread;
  thread.Push([this, alive = m_alive, &fetcher = m_fetcher, networkId, feed, key = std::move(key),
               path = std::move(path), nowUtc]
  {
    auto result = std::make_shared<Downloaded>();
    base::Timer timer;
    result->m_response = fetcher.Get(feed, key, path);
    auto const downloadMs = timer.ElapsedMilliseconds();

    timer.Reset();
    if (result->m_response.m_status == 200)
    {
      // |nowUtc| stands in for a missing timestamp: the start of the download, so that a feed never looks newer
      // than it is.
      if (auto decoded = timetable::DecodeFeedFile(feed.m_spec, path))
        result->m_index = std::make_shared<timetable::RealtimeIndex const>(std::move(*decoded), nowUtc);
    }
    auto const decodeMs = timer.ElapsedMilliseconds();
    if (Platform::IsFileExistsByFullPath(path))
      base::DeleteFileX(path);

    LOG(LINFO, ("Realtime feed", HostOf(feed.m_url), result->m_response.m_status, result->m_response.m_size, downloadMs,
                decodeMs));

    // |this| is only used on the gui thread, once |alive| shows that it still exists.
    GetPlatform().RunTask(Platform::Thread::Gui, [this, alive, networkId, feed, result]
    {
      if (*alive)
        OnDownloaded(networkId, feed, *result);
    });
  });
}

void TransitRealtime::OnDownloaded(std::string const & networkId, RealtimeFeed const & feed, Downloaded const & result)
{
  auto const nowUtc = m_env.m_nowUtc();
  auto const & response = result.m_response;
  FeedState & state = m_feeds[feed.m_url];
  state.m_inProgress = false;
  ASSERT_GREATER(m_inProgress, 0, ());
  --m_inProgress;

  if (response.m_status == 200 && response.m_size != 0)
  {
    bool const classChanged = state.m_size == 0 || IsHeavy(state.m_size) != IsHeavy(response.m_size);
    state.m_size = response.m_size;
    // Only being heavy matters before the next answer, so the file is not rewritten at every download.
    if (classChanged)
      SaveSizes();
  }

  auto const keyIt = m_keys.find({networkId, feed.m_access});
  // Nothing is kept from a download that was running when real time was turned off.
  if (m_policy.m_enabled)
  {
    state.m_endedAtUtc = nowUtc;
    if (result.m_index)
    {
      state.m_index = result.m_index;
      state.m_lastSuccessUtc = nowUtc;
      state.m_failures = 0;
      if (keyIt != m_keys.end())
        keyIt->second.m_refused = false;
    }
    else
    {
      ++state.m_failures;
      if ((response.m_status == 401 || response.m_status == 403) && response.m_keySent && keyIt != m_keys.end())
        keyIt->second.m_refused = true;
    }
  }

  ForgetStaleUnwatched();
  Tick();
  m_onChanged();
}

void TransitRealtime::ForgetStaleUnwatched()
{
  auto const nowUtc = m_env.m_nowUtc();
  for (auto & [url, state] : m_feeds)
  {
    if (!state.m_index || timetable::IsFresh(state.m_index->TimestampUtc(), nowUtc))
      continue;
    bool const watched = std::any_of(m_watched.begin(), m_watched.end(), [&url](Watched const & network)
    {
      return std::any_of(network.m_feeds.begin(), network.m_feeds.end(),
                         [&url](RealtimeFeed const & feed) { return feed.m_url == url; });
    });
    if (!watched)
      state.m_index.reset();
  }
}

void TransitRealtime::LoadSizes()
{
  auto const path = base::JoinPath(m_stateDir, std::string(kSizesName));
  if (!Platform::IsFileExistsByFullPath(path))
    return;
  try
  {
    std::string json;
    FileReader(path).ReadAsString(json);
    base::Json const root(json);
    char const * url;
    json_t * size;
    json_object_foreach(root.get(), url, size)
    {
      if (json_is_integer(size) && json_integer_value(size) > 0)
        m_feeds[url].m_size = static_cast<uint64_t>(json_integer_value(size));
    }
  }
  catch (RootException const &)
  {
    // The sizes are learned again from the next answers.
  }
}

void TransitRealtime::SaveSizes() const
{
  auto root = base::NewJSONObject();
  for (auto const & [url, state] : m_feeds)
    if (state.m_size != 0)
      json_object_set_new(root.get(), url.c_str(), json_integer(static_cast<json_int_t>(state.m_size)));
  char * text = json_dumps(root.get(), JSON_COMPACT);
  if (!text)
    return;
  std::string const json(text);
  std::free(text);
  try
  {
    FileWriter(base::JoinPath(m_stateDir, std::string(kSizesName))).Write(json.data(), json.size());
  }
  catch (RootException const &)
  {
    // Same as a missing file.
  }
}

std::string DebugPrint(TransitRealtime::KeyState state)
{
  using KeyState = TransitRealtime::KeyState;
  switch (state)
  {
  case KeyState::Required: return "Required";
  case KeyState::Saved: return "Saved";
  case KeyState::Refused: return "Refused";
  }
  UNREACHABLE();
}
