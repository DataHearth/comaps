#pragma once

#include "timetable/realtime_fetcher.hpp"

#include "platform/platform.hpp"

#include "coding/file_writer.hpp"
#include "coding/internal/file_data.hpp"

#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>

namespace timetable
{
namespace tests_support
{
// Answers 404 for the urls that are not in |m_remotes|. Lock |m_mutex| to read the members while Get may run.
// Unlike HttpRealtimeFetcher, which sends the key only after a keyless 401 or 403, it reports m_keySent for every
// closed feed given a key, whatever the status.
class FakeRealtimeFetcher : public RealtimeFetcher
{
public:
  struct Remote
  {
    int m_status = 200;
    std::string m_body;
  };

  RtResponse Get(RealtimeFeed const & feed, RealtimeKey const & key, std::string const & toPath) override
  {
    int delayMs = 0;
    Remote remote{404, {}};
    {
      std::lock_guard lock(m_mutex);
      ++m_gets[feed.m_url];
      m_keys[feed.m_url] = key;
      delayMs = m_delayMs;
      if (auto const it = m_remotes.find(feed.m_url); it != m_remotes.end())
        remote = it->second;
    }

    if (delayMs > 0)
      std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
    {
      // Not for ever, so that a test that fails ends.
      std::unique_lock lock(m_mutex);
      m_heldChanged.wait_for(lock, std::chrono::seconds(10), [&] { return !m_held.contains(feed.m_url); });
    }

    RtResponse response;
    response.m_status = remote.m_status;
    response.m_keySent = feed.m_access != RealtimeFeed::Access::Open && !key.m_secret.empty();
    if (remote.m_status == 200)
    {
      FileWriter(toPath).Write(remote.m_body.data(), remote.m_body.size());
      response.m_size = remote.m_body.size();
    }
    else if (Platform::IsFileExistsByFullPath(toPath))
    {
      base::DeleteFileX(toPath);
    }
    return response;
  }

  // A feed that is held is asked for, but does not answer.
  void Hold(std::string const & url, bool hold)
  {
    std::lock_guard lock(m_mutex);
    if (hold)
      m_held.insert(url);
    else
      m_held.erase(url);
    m_heldChanged.notify_all();
  }

  std::mutex m_mutex;
  std::map<std::string, Remote> m_remotes;
  std::map<std::string, int> m_gets;
  std::map<std::string, RealtimeKey> m_keys;
  int m_delayMs = 0;

private:
  std::condition_variable m_heldChanged;
  std::set<std::string> m_held;
};
}  // namespace tests_support
}  // namespace timetable
