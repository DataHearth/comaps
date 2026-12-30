#pragma once

#include "timetable/date.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace timetable
{
struct RtStopUpdate
{
  std::string m_stopId;
  std::optional<uint32_t> m_stopSequence;
  // Departure when the feed gives one, else arrival. 0: not given.
  int64_t m_aimedUtc = 0;  // SIRI only
  int64_t m_expectedUtc = 0;
  std::optional<int32_t> m_delaySec;
  // Arrival, whether or not the feed gives a departure too. 0: not given.
  int64_t m_arrivalAimedUtc = 0;  // SIRI only
  int64_t m_arrivalExpectedUtc = 0;
  std::optional<int32_t> m_arrivalDelaySec;
  // The feed gives nothing for the departure: the departure times and delay above are those of the arrival.
  bool m_isArrivalOnly = false;
  bool m_skipped = false;
  bool m_noData = false;
};

struct RtTripUpdate
{
  // GTFS-RT trip_id; SIRI DatedVehicleJourneyRef, else VehicleJourneyRef.
  std::string m_tripId;
  // Other names of the same journey: SIRI VehicleJourneyRef, train numbers.
  std::vector<std::string> m_refs;
  std::string m_routeId, m_lineName, m_destination;
  std::optional<Date> m_startDate;
  std::optional<uint32_t> m_startSec;
  bool m_cancelled = false;
  // Does not run either, but the producer wants nothing shown about it: another trip usually replaces it.
  bool m_deleted = false;
  std::optional<int32_t> m_delaySec;
  std::vector<RtStopUpdate> m_stops;
};

struct RtText
{
  std::string m_lang, m_text;
};

// Every non-empty field must hold. All empty: the whole network.
struct RtSelector
{
  std::string m_routeId, m_stopId;
  std::vector<std::string> m_tripRefs;
  int32_t m_routeType = -1;
};

struct RtAlert
{
  // [start, end) in UTC seconds, 0 for an open side. No period: in force.
  std::vector<std::pair<int64_t, int64_t>> m_periods;
  std::vector<RtSelector> m_selectors;
  std::vector<RtText> m_title, m_text;
};

struct RtFeed
{
  // 0 when the feed gives none.
  int64_t m_timestampUtc = 0;
  std::vector<RtTripUpdate> m_trips;
  std::vector<RtAlert> m_alerts;
};

// The part of a reference that names the object for its producer: the last non-empty component between colons,
// leaving out the closing "LOC" of the French SIRI/NeTEx profile ([provider]:[type]:[subtype]:[id]:LOC).
std::string_view TechnicalId(std::string_view ref);
// True for equal references, and for references with the same non-empty technical id.
bool SameRef(std::string_view a, std::string_view b);
// Strips tags, decodes &amp; &lt; &gt; &quot; &apos; &nbsp; and numeric entities, collapses blanks.
std::string CleanAlertText(std::string_view text);
}  // namespace timetable
