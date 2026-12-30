#pragma once

#include "timetable/network_store.hpp"

#include <string>

namespace timetable
{
// Blocking; call it off the gui thread.
class HttpFetcher : public Fetcher
{
public:
  FetchResult Download(std::string const & url, std::string const & toPath) override;
  FetchResult Probe(std::string const & url) override;
};
}  // namespace timetable
