#include "timetable/network_directory.hpp"

#include "base/string_utils.hpp"

#include "cppjansson/cppjansson.hpp"

#include <algorithm>
#include <optional>

namespace timetable
{
namespace
{
uint8_t constexpr kSupportedVersion = 2;

std::optional<std::string> ReadString(json_t const * obj, char const * key)
{
  auto const * value = json_object_get(obj, key);
  if (!json_is_string(value))
    return std::nullopt;
  return std::string(json_string_value(value));
}

std::vector<std::string> ReadStrings(json_t const * obj, char const * key)
{
  std::vector<std::string> result;
  auto const * array = json_object_get(obj, key);
  if (!json_is_array(array))
    return result;

  size_t i;
  json_t const * item;
  json_array_foreach(array, i, item) if (json_is_string(item)) result.emplace_back(json_string_value(item));
  return result;
}

std::vector<RealtimeFeed> ReadRealtimeFeeds(json_t const * obj)
{
  std::vector<RealtimeFeed> result;
  auto const * array = json_object_get(obj, "realtime");
  if (!json_is_array(array))
    return result;

  size_t i;
  json_t const * item;
  json_array_foreach(array, i, item) if (auto feed = ReadRealtimeFeed(item)) result.push_back(std::move(*feed));
  return result;
}

std::optional<NetworkInfo> ParseNetwork(json_t const * obj)
{
  if (!json_is_object(obj))
    return std::nullopt;

  auto id = ReadString(obj, "id");
  auto url = ReadString(obj, "url");
  if (!id || id->empty() || !url || url->empty())
    return std::nullopt;

  auto const format = ReadString(obj, "format");
  if (!format || !IsReadableFormat(*format))
    return std::nullopt;

  NetworkInfo info;
  info.m_id = std::move(*id);
  info.m_url = std::move(*url);
  info.m_format = *format;
  info.m_name = ReadString(obj, "name").value_or(info.m_id);
  info.m_license = ReadString(obj, "license").value_or("");
  info.m_licenseUrl = ReadString(obj, "license_url").value_or("");
  info.m_realtime = ReadRealtimeFeeds(obj);
  info.m_maps = ReadStrings(obj, "maps");
  return info;
}
}  // namespace

bool IsReadableFormat(std::string_view format)
{
  return format == "gtfs" || format == "netex";
}

bool NetworkDirectory::Load(std::string const & json)
{
  m_networks.clear();

  base::JSONPtr root;
  try
  {
    root = base::LoadFromString(json);
  }
  catch (base::Json::Exception const &)
  {
    return false;
  }

  auto const * version = json_object_get(root.get(), "version");
  auto const * networks = json_object_get(root.get(), "networks");
  if (!json_is_integer(version) || json_integer_value(version) != kSupportedVersion || !json_is_array(networks))
    return false;

  size_t i;
  json_t const * item;
  json_array_foreach(networks, i, item) if (auto info = ParseNetwork(item)) m_networks.push_back(std::move(*info));
  return true;
}

size_t NetworkDirectory::Size() const
{
  return m_networks.size();
}

NetworkInfo const * NetworkDirectory::Find(std::string_view id) const
{
  auto const it = std::find_if(m_networks.begin(), m_networks.end(), [&](auto const & n) { return n.m_id == id; });
  return it == m_networks.end() ? nullptr : &*it;
}

std::vector<NetworkInfo const *> NetworkDirectory::ForMaps(std::vector<std::string> const & mapNames) const
{
  std::vector<NetworkInfo const *> result;
  for (auto const & network : m_networks)
  {
    bool const listed = std::any_of(network.m_maps.begin(), network.m_maps.end(), [&](auto const & map)
    { return std::find(mapNames.begin(), mapNames.end(), map) != mapNames.end(); });
    if (listed)
      result.push_back(&network);
  }

  std::stable_sort(result.begin(), result.end(), [](auto const * a, auto const * b)
  { return strings::MakeLowerCase(a->m_name) < strings::MakeLowerCase(b->m_name); });
  return result;
}
}  // namespace timetable
