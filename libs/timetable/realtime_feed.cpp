#include "timetable/realtime_feed.hpp"

#include "cppjansson/cppjansson.hpp"

#include <algorithm>
#include <array>
#include <sstream>
#include <string_view>
#include <utility>

namespace timetable
{
namespace
{
template <typename Enum, size_t N>
using Names = std::array<std::pair<Enum, std::string_view>, N>;

Names<RealtimeFeed::Spec, 2> constexpr kSpecs = {{
    {RealtimeFeed::Spec::GtfsRt, "gtfs-rt"},
    {RealtimeFeed::Spec::Siri, "siri"},
}};

// Unknown is written by leaving "kind" out.
Names<RealtimeFeed::Kind, 4> constexpr kKinds = {{
    {RealtimeFeed::Kind::Unknown, ""},
    {RealtimeFeed::Kind::EstimatedTimetable, "estimated-timetable"},
    {RealtimeFeed::Kind::SituationExchange, "situation-exchange"},
    {RealtimeFeed::Kind::GeneralMessage, "general-message"},
}};

Names<RealtimeFeed::Access, 4> constexpr kAccesses = {{
    {RealtimeFeed::Access::Open, "open"},
    {RealtimeFeed::Access::Basic, "basic"},
    {RealtimeFeed::Access::Header, "header"},
    {RealtimeFeed::Access::Query, "query"},
}};

template <typename Enum, size_t N>
std::optional<Enum> FromName(Names<Enum, N> const & names, std::string_view name)
{
  auto const it = std::find_if(names.begin(), names.end(), [&](auto const & n) { return n.second == name; });
  if (it == names.end())
    return std::nullopt;
  return it->first;
}

template <typename Enum, size_t N>
std::string_view ToName(Names<Enum, N> const & names, Enum value)
{
  auto const it = std::find_if(names.begin(), names.end(), [&](auto const & n) { return n.first == value; });
  return it == names.end() ? std::string_view{} : it->second;
}

std::optional<std::string_view> ReadStringView(json_t const * obj, char const * key)
{
  auto const * value = json_object_get(obj, key);
  if (!json_is_string(value))
    return std::nullopt;
  return std::string_view(json_string_value(value), json_string_length(value));
}

void SetString(json_t & obj, char const * key, std::string_view value)
{
  json_object_set_new(&obj, key, json_stringn(value.data(), value.size()));
}
}  // namespace

std::optional<RealtimeFeed> ReadRealtimeFeed(json_t const * obj)
{
  if (!json_is_object(obj))
    return std::nullopt;

  auto const url = ReadStringView(obj, "url");
  auto const specName = ReadStringView(obj, "spec");
  auto const accessName = ReadStringView(obj, "access");
  if (!url || url->empty() || !specName || !accessName)
    return std::nullopt;

  auto const spec = FromName(kSpecs, *specName);
  auto const access = FromName(kAccesses, *accessName);
  if (!spec || !access)
    return std::nullopt;

  RealtimeFeed feed;
  feed.m_url = *url;
  feed.m_spec = *spec;
  feed.m_access = *access;

  if (feed.m_spec == RealtimeFeed::Spec::Siri)
  {
    if (auto const kindName = ReadStringView(obj, "kind"))
    {
      auto const kind = FromName(kKinds, *kindName);
      if (!kind)
        return std::nullopt;
      feed.m_kind = *kind;
    }
  }

  if (feed.m_access == RealtimeFeed::Access::Query)
  {
    auto const param = ReadStringView(obj, "param");
    if (!param || param->empty())
      return std::nullopt;
    feed.m_param = *param;
  }

  auto const * size = json_object_get(obj, "size");
  if (json_is_integer(size) && json_integer_value(size) > 0)
    feed.m_size = static_cast<uint64_t>(json_integer_value(size));
  return feed;
}

void AppendRealtimeFeed(json_t & array, RealtimeFeed const & feed)
{
  base::JSONPtr obj = base::NewJSONObject();
  SetString(*obj, "url", feed.m_url);
  SetString(*obj, "spec", ToName(kSpecs, feed.m_spec));
  if (feed.m_kind != RealtimeFeed::Kind::Unknown)
    SetString(*obj, "kind", ToName(kKinds, feed.m_kind));
  SetString(*obj, "access", ToName(kAccesses, feed.m_access));
  if (!feed.m_param.empty())
    SetString(*obj, "param", feed.m_param);
  if (feed.m_size != 0)
    json_object_set_new(obj.get(), "size", json_integer(static_cast<json_int_t>(feed.m_size)));
  json_array_append_new(&array, obj.release());
}

std::string DebugPrint(RealtimeFeed::Spec spec)
{
  return std::string(ToName(kSpecs, spec));
}

std::string DebugPrint(RealtimeFeed::Kind kind)
{
  return kind == RealtimeFeed::Kind::Unknown ? "unknown" : std::string(ToName(kKinds, kind));
}

std::string DebugPrint(RealtimeFeed::Access access)
{
  return std::string(ToName(kAccesses, access));
}

std::string DebugPrint(RealtimeFeed const & feed)
{
  std::ostringstream out;
  out << "RealtimeFeed [" << feed.m_url << ", " << DebugPrint(feed.m_spec) << ", " << DebugPrint(feed.m_kind) << ", "
      << DebugPrint(feed.m_access);
  if (!feed.m_param.empty())
    out << ", " << feed.m_param;
  out << ", " << feed.m_size << "]";
  return out.str();
}
}  // namespace timetable
