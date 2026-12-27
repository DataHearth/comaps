#pragma once

#include "timetable/realtime_feed.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace timetable
{
struct RealtimeKey
{
  // Basic only.
  std::string m_user;
  // Password or key. Empty: no key.
  std::string m_secret;
};

// |location| as a server sends it in a redirect, which may be relative to |base|.
std::string ResolveLocation(std::string const & base, std::string const & location);

// Only a refusal shows that the address reached without the key is the protected feed. Any other answer (a
// timeout, a 5xx, a 404) may come from the catalogue address, which must never receive the key.
bool ShouldSendKey(int landingStatus);

struct PreparedRequest
{
  std::string m_url;
  std::vector<std::pair<std::string, std::string>> m_headers;
  std::string m_user, m_password;
};

// |finalUrl| is the address after redirects. nullopt: the feed needs a key that is missing, the address is not
// https, or the query parameter is not in the address.
std::optional<PreparedRequest> PrepareRequest(std::string const & finalUrl, RealtimeFeed const & feed,
                                              RealtimeKey const & key);

struct RtResponse
{
  // 0: no answer, or no request could be made.
  int m_status = 0;
  uint64_t m_size = 0;
  bool m_keySent = false;
};

class RealtimeFetcher
{
public:
  virtual ~RealtimeFetcher() = default;
  // Blocking; call it off the gui thread, from several threads at once if need be. The body goes to |toPath| when the
  // status is 200.
  virtual RtResponse Get(RealtimeFeed const & feed, RealtimeKey const & key, std::string const & toPath) = 0;
};

// A closed feed is first requested without the key, following its redirects by hand, so that the key only
// reaches the address that serves the feed.
class HttpRealtimeFetcher : public RealtimeFetcher
{
public:
  RtResponse Get(RealtimeFeed const & feed, RealtimeKey const & key, std::string const & toPath) override;
};
}  // namespace timetable
