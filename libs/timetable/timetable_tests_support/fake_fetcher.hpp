#pragma once

#include "timetable/network_store.hpp"

#include "coding/internal/file_data.hpp"

#include <map>
#include <string>

namespace timetable
{
namespace tests_support
{
// Serves local files for the urls of |m_remotes| and refuses the other urls, as a server answering 404 would.
class FakeFetcher : public Fetcher
{
public:
  struct Remote
  {
    std::string m_file;
    std::string m_signature;
  };

  FetchResult Download(std::string const & url, std::string const & toPath) override
  {
    ++m_downloads;
    auto const it = m_remotes.find(url);
    if (!m_downloadFails && it == m_remotes.end())
      return {false, {}, true /* refused */};
    if (m_downloadFails || !base::CopyFileX(it->second.m_file, toPath))
      return {};
    return {true, it->second.m_signature};
  }

  FetchResult Probe(std::string const & url) override
  {
    ++m_probes;
    auto const it = m_remotes.find(url);
    if (!m_probeFails && it == m_remotes.end())
      return {false, {}, true /* refused */};
    if (m_probeFails)
      return {};
    return {true, it->second.m_signature};
  }

  std::map<std::string, Remote> m_remotes;
  bool m_probeFails = false;
  bool m_downloadFails = false;
  int m_downloads = 0;
  int m_probes = 0;
};
}  // namespace tests_support
}  // namespace timetable
