#pragma once

#include <cstdint>
#include <optional>
#include <string>

struct json_t;

namespace timetable
{
struct RealtimeFeed
{
  enum class Spec : uint8_t
  {
    GtfsRt,
    Siri
  };
  // Read from the content when Unknown.
  enum class Kind : uint8_t
  {
    Unknown,
    EstimatedTimetable,
    SituationExchange,
    GeneralMessage
  };
  enum class Access : uint8_t
  {
    Open,
    Basic,
    Header,
    Query
  };

  std::string m_url;
  Spec m_spec = Spec::GtfsRt;
  Kind m_kind = Kind::Unknown;
  Access m_access = Access::Open;
  // Name of the query parameter that carries the key, for Access::Query.
  std::string m_param;
  // Bytes of the answer when the directory was built; 0 when unknown.
  uint64_t m_size = 0;

  bool operator==(RealtimeFeed const &) const = default;
};

// An element of a "realtime" array, as the directory and the store manifest write it.
// nullopt when the app cannot use the feed.
std::optional<RealtimeFeed> ReadRealtimeFeed(json_t const * obj);
void AppendRealtimeFeed(json_t & array, RealtimeFeed const & feed);

std::string DebugPrint(RealtimeFeed::Spec spec);
std::string DebugPrint(RealtimeFeed::Kind kind);
std::string DebugPrint(RealtimeFeed::Access access);
std::string DebugPrint(RealtimeFeed const & feed);
}  // namespace timetable
