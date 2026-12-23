#pragma once

#include "timetable/realtime_feed.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace timetable
{
struct NetworkInfo
{
  std::string m_id, m_name, m_format, m_url, m_license, m_licenseUrl;
  std::vector<RealtimeFeed> m_realtime;
  std::vector<std::string> m_maps;

  bool operator==(NetworkInfo const &) const = default;
};

// Formats that NetworkStore can import.
bool IsReadableFormat(std::string_view format);

class NetworkDirectory
{
public:
  // false si le JSON est illisible ou d'une version inconnue ; l'annuaire reste alors vide.
  bool Load(std::string const & json);
  size_t Size() const;
  NetworkInfo const * Find(std::string_view id) const;
  // Networks of at least one of the maps, each once, sorted by name.
  std::vector<NetworkInfo const *> ForMaps(std::vector<std::string> const & mapNames) const;

private:
  std::vector<NetworkInfo> m_networks;
};
}  // namespace timetable
