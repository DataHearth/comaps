#include "timetable/gtfs_rt_decoder.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace timetable
{
namespace
{
// Reads the fields of one protocol buffers message. Any read past the end, or of a value in another encoding than
// the one asked for, makes the reader fail for good: Next() then returns false and Ok() tells the two ends apart.
class WireReader
{
public:
  explicit WireReader(std::string_view data) : m_data(data) {}

  // Moves to the next field, over the value of the current one when nobody read it.
  bool Next()
  {
    if (m_hasValue)
      SkipValue();
    if (m_failed || m_data.empty())
      return false;

    uint64_t const tag = ReadVarint();
    m_field = static_cast<uint32_t>(tag >> 3);
    m_wireType = static_cast<WireType>(tag & 7);
    bool const isKnownType = m_wireType == WireType::Varint || m_wireType == WireType::Fixed64 ||
                             m_wireType == WireType::Length || m_wireType == WireType::Fixed32;
    if (tag > std::numeric_limits<uint32_t>::max() || m_field == 0 || !isKnownType)
      m_failed = true;
    m_hasValue = !m_failed;
    return m_hasValue;
  }

  uint32_t Field() const { return m_field; }
  bool Ok() const { return !m_failed; }

  uint64_t Varint()
  {
    Expect(WireType::Varint);
    return ReadVarint();
  }

  std::string_view Bytes()
  {
    Expect(WireType::Length);
    return Take(ReadVarint());
  }

private:
  enum class WireType : uint8_t
  {
    Varint = 0,
    Fixed64 = 1,
    Length = 2,
    Fixed32 = 5
  };

  void Expect(WireType type)
  {
    if (!m_hasValue || m_wireType != type)
      m_failed = true;
    m_hasValue = false;
  }

  void SkipValue()
  {
    m_hasValue = false;
    switch (m_wireType)
    {
    case WireType::Varint: ReadVarint(); break;
    case WireType::Fixed64: Take(8); break;
    case WireType::Length: Take(ReadVarint()); break;
    case WireType::Fixed32: Take(4); break;
    }
  }

  uint64_t ReadVarint()
  {
    size_t constexpr kMaxVarintBytes = 10;
    uint64_t value = 0;
    for (size_t i = 0; i < kMaxVarintBytes && !m_failed; ++i)
    {
      if (m_data.empty())
        break;
      auto const byte = static_cast<uint8_t>(m_data.front());
      m_data.remove_prefix(1);
      value |= uint64_t{byte & 0x7Fu} << (7 * i);
      if ((byte & 0x80) == 0)
        return value;
    }
    m_failed = true;
    return 0;
  }

  std::string_view Take(uint64_t size)
  {
    if (m_failed || size > m_data.size())
    {
      m_failed = true;
      return {};
    }
    auto const taken = m_data.substr(0, size);
    m_data.remove_prefix(size);
    return taken;
  }

  std::string_view m_data;
  uint32_t m_field = 0;
  WireType m_wireType = WireType::Varint;
  bool m_hasValue = false;
  bool m_failed = false;
};

// Field numbers and enum values of gtfs-realtime.proto.
namespace feed_message
{
uint32_t constexpr kHeader = 1, kEntity = 2;
}
namespace feed_header
{
uint32_t constexpr kTimestamp = 3;
}
namespace feed_entity
{
uint32_t constexpr kIsDeleted = 2, kTripUpdate = 3, kAlert = 5;
}
namespace trip_update
{
uint32_t constexpr kTrip = 1, kStopTimeUpdate = 2, kDelay = 5;
}
namespace trip_descriptor
{
uint32_t constexpr kTripId = 1, kStartTime = 2, kStartDate = 3, kScheduleRelationship = 4, kRouteId = 5;
uint64_t constexpr kScheduled = 0, kCanceled = 3, kDeleted = 7;
}  // namespace trip_descriptor
namespace stop_time_update
{
uint32_t constexpr kStopSequence = 1, kArrival = 2, kDeparture = 3, kStopId = 4, kScheduleRelationship = 5;
uint64_t constexpr kSkipped = 1, kNoData = 2;
}  // namespace stop_time_update
namespace stop_time_event
{
uint32_t constexpr kDelay = 1, kTime = 2;
}
namespace alert
{
uint32_t constexpr kActivePeriod = 1, kInformedEntity = 5, kHeaderText = 10, kDescriptionText = 11;
}
namespace time_range
{
uint32_t constexpr kStart = 1, kEnd = 2;
}
namespace entity_selector
{
uint32_t constexpr kAgencyId = 1, kRouteId = 2, kRouteType = 3, kTrip = 4, kStopId = 5;
}
namespace translated_string
{
uint32_t constexpr kTranslation = 1;
}
namespace translation
{
uint32_t constexpr kText = 1, kLanguage = 2;
}

struct TripDescriptor
{
  std::string m_tripId, m_routeId;
  std::optional<Date> m_startDate;
  std::optional<uint32_t> m_startSec;
  uint64_t m_relationship = trip_descriptor::kScheduled;
};

struct StopTimeEvent
{
  int64_t m_time = 0;
  std::optional<int32_t> m_delaySec;

  bool IsGiven() const { return m_time != 0 || m_delaySec; }
};

// int32 values travel sign-extended to 64 bits.
int32_t ToInt32(uint64_t value)
{
  return static_cast<int32_t>(value);
}

bool ReadTripDescriptor(std::string_view bytes, TripDescriptor & trip)
{
  WireReader reader(bytes);
  while (reader.Next())
  {
    switch (reader.Field())
    {
    case trip_descriptor::kTripId: trip.m_tripId = reader.Bytes(); break;
    case trip_descriptor::kRouteId: trip.m_routeId = reader.Bytes(); break;
    case trip_descriptor::kStartDate: trip.m_startDate = ParseGtfsDate(reader.Bytes()); break;
    case trip_descriptor::kStartTime: trip.m_startSec = ParseGtfsTime(reader.Bytes()); break;
    case trip_descriptor::kScheduleRelationship: trip.m_relationship = reader.Varint(); break;
    }
  }
  return reader.Ok();
}

bool ReadStopTimeEvent(std::string_view bytes, StopTimeEvent & event)
{
  WireReader reader(bytes);
  while (reader.Next())
  {
    switch (reader.Field())
    {
    case stop_time_event::kDelay: event.m_delaySec = ToInt32(reader.Varint()); break;
    case stop_time_event::kTime: event.m_time = static_cast<int64_t>(reader.Varint()); break;
    }
  }
  return reader.Ok();
}

bool ReadStopTimeUpdate(std::string_view bytes, RtStopUpdate & stop)
{
  StopTimeEvent arrival, departure;
  WireReader reader(bytes);
  while (reader.Next())
  {
    switch (reader.Field())
    {
    case stop_time_update::kStopSequence: stop.m_stopSequence = static_cast<uint32_t>(reader.Varint()); break;
    case stop_time_update::kStopId: stop.m_stopId = reader.Bytes(); break;
    case stop_time_update::kArrival:
      if (!ReadStopTimeEvent(reader.Bytes(), arrival))
        return false;
      break;
    case stop_time_update::kDeparture:
      if (!ReadStopTimeEvent(reader.Bytes(), departure))
        return false;
      break;
    case stop_time_update::kScheduleRelationship:
    {
      uint64_t const relationship = reader.Varint();
      stop.m_skipped = relationship == stop_time_update::kSkipped;
      stop.m_noData = relationship == stop_time_update::kNoData;
      break;
    }
    }
  }

  auto const & event = departure.IsGiven() ? departure : arrival;
  stop.m_expectedUtc = event.m_time;
  stop.m_delaySec = event.m_delaySec;
  stop.m_arrivalExpectedUtc = arrival.m_time;
  stop.m_arrivalDelaySec = arrival.m_delaySec;
  stop.m_isArrivalOnly = arrival.IsGiven() && !departure.IsGiven();
  return reader.Ok();
}

bool ReadTripUpdate(std::string_view bytes, RtFeed & feed)
{
  TripDescriptor trip;
  RtTripUpdate update;
  WireReader reader(bytes);
  while (reader.Next())
  {
    switch (reader.Field())
    {
    case trip_update::kTrip:
      if (!ReadTripDescriptor(reader.Bytes(), trip))
        return false;
      break;
    case trip_update::kStopTimeUpdate:
      if (!ReadStopTimeUpdate(reader.Bytes(), update.m_stops.emplace_back()))
        return false;
      break;
    case trip_update::kDelay: update.m_delaySec = ToInt32(reader.Varint()); break;
    }
  }
  if (!reader.Ok())
    return false;

  bool const isCancelled = trip.m_relationship == trip_descriptor::kCanceled;
  bool const isDeleted = trip.m_relationship == trip_descriptor::kDeleted;
  // Added, duplicated and replacement trips are not in the installed timetable, and a trip without an id cannot
  // be looked up from the board.
  if (trip.m_tripId.empty() || (!isCancelled && !isDeleted && trip.m_relationship != trip_descriptor::kScheduled))
    return true;

  update.m_tripId = std::move(trip.m_tripId);
  update.m_routeId = std::move(trip.m_routeId);
  update.m_startDate = trip.m_startDate;
  update.m_startSec = trip.m_startSec;
  update.m_cancelled = isCancelled;
  update.m_deleted = isDeleted;
  feed.m_trips.push_back(std::move(update));
  return true;
}

bool ReadTimeRange(std::string_view bytes, std::pair<int64_t, int64_t> & period)
{
  WireReader reader(bytes);
  while (reader.Next())
  {
    switch (reader.Field())
    {
    case time_range::kStart: period.first = static_cast<int64_t>(reader.Varint()); break;
    case time_range::kEnd: period.second = static_cast<int64_t>(reader.Varint()); break;
    }
  }
  return reader.Ok();
}

// |isUsable| is false for a selector made only of fields the app does not read (a direction, a trip known by its
// start time): turning it into an empty selector would show the alert on the whole network.
bool ReadEntitySelector(std::string_view bytes, RtSelector & selector, bool & isUsable)
{
  bool hasAgency = false;
  TripDescriptor trip;
  WireReader reader(bytes);
  while (reader.Next())
  {
    switch (reader.Field())
    {
    case entity_selector::kAgencyId: hasAgency = !reader.Bytes().empty(); break;
    case entity_selector::kRouteId: selector.m_routeId = reader.Bytes(); break;
    case entity_selector::kRouteType: selector.m_routeType = ToInt32(reader.Varint()); break;
    case entity_selector::kStopId: selector.m_stopId = reader.Bytes(); break;
    case entity_selector::kTrip:
      if (!ReadTripDescriptor(reader.Bytes(), trip))
        return false;
      break;
    }
  }

  if (!trip.m_tripId.empty())
    selector.m_tripRefs.push_back(std::move(trip.m_tripId));
  else if (selector.m_routeId.empty())
    selector.m_routeId = std::move(trip.m_routeId);
  if (selector.m_routeType < 0)
    selector.m_routeType = -1;

  isUsable = hasAgency || !selector.m_routeId.empty() || !selector.m_stopId.empty() || !selector.m_tripRefs.empty() ||
             selector.m_routeType != -1;
  return reader.Ok();
}

bool ReadTranslation(std::string_view bytes, std::vector<RtText> & texts)
{
  RtText text;
  WireReader reader(bytes);
  while (reader.Next())
  {
    switch (reader.Field())
    {
    case translation::kText: text.m_text = CleanAlertText(reader.Bytes()); break;
    case translation::kLanguage: text.m_lang = reader.Bytes(); break;
    }
  }
  if (!text.m_text.empty())
    texts.push_back(std::move(text));
  return reader.Ok();
}

bool ReadTranslatedString(std::string_view bytes, std::vector<RtText> & texts)
{
  WireReader reader(bytes);
  while (reader.Next())
    if (reader.Field() == translated_string::kTranslation && !ReadTranslation(reader.Bytes(), texts))
      return false;
  return reader.Ok();
}

bool ReadAlert(std::string_view bytes, RtFeed & feed)
{
  RtAlert result;
  WireReader reader(bytes);
  while (reader.Next())
  {
    switch (reader.Field())
    {
    case alert::kActivePeriod:
      if (!ReadTimeRange(reader.Bytes(), result.m_periods.emplace_back()))
        return false;
      break;
    case alert::kInformedEntity:
    {
      RtSelector selector;
      bool isUsable = false;
      if (!ReadEntitySelector(reader.Bytes(), selector, isUsable))
        return false;
      if (isUsable)
        result.m_selectors.push_back(std::move(selector));
      break;
    }
    case alert::kHeaderText:
      if (!ReadTranslatedString(reader.Bytes(), result.m_title))
        return false;
      break;
    case alert::kDescriptionText:
      if (!ReadTranslatedString(reader.Bytes(), result.m_text))
        return false;
      break;
    }
  }
  if (!reader.Ok())
    return false;

  bool const hasText = !result.m_title.empty() || !result.m_text.empty();
  if (hasText && !result.m_selectors.empty())
    feed.m_alerts.push_back(std::move(result));
  return true;
}

bool ReadEntity(std::string_view bytes, RtFeed & feed)
{
  // Read into a feed of its own: is_deleted may come after the content it withdraws.
  RtFeed content;
  bool isDeleted = false;
  WireReader reader(bytes);
  while (reader.Next())
  {
    switch (reader.Field())
    {
    case feed_entity::kIsDeleted: isDeleted = reader.Varint() != 0; break;
    case feed_entity::kTripUpdate:
      if (!ReadTripUpdate(reader.Bytes(), content))
        return false;
      break;
    case feed_entity::kAlert:
      if (!ReadAlert(reader.Bytes(), content))
        return false;
      break;
    }
  }
  if (!reader.Ok())
    return false;

  if (!isDeleted)
  {
    std::ranges::move(content.m_trips, std::back_inserter(feed.m_trips));
    std::ranges::move(content.m_alerts, std::back_inserter(feed.m_alerts));
  }
  return true;
}

bool ReadHeader(std::string_view bytes, RtFeed & feed)
{
  WireReader reader(bytes);
  while (reader.Next())
    if (reader.Field() == feed_header::kTimestamp)
      feed.m_timestampUtc = static_cast<int64_t>(reader.Varint());
  return reader.Ok();
}
}  // namespace

std::optional<RtFeed> DecodeGtfsRt(std::string_view bytes)
{
  RtFeed feed;
  bool hasHeader = false;
  WireReader reader(bytes);
  while (reader.Next())
  {
    switch (reader.Field())
    {
    case feed_message::kHeader:
      hasHeader = true;
      if (!ReadHeader(reader.Bytes(), feed))
        return std::nullopt;
      break;
    case feed_message::kEntity:
      if (!ReadEntity(reader.Bytes(), feed))
        return std::nullopt;
      break;
    }
  }
  if (!reader.Ok() || !hasHeader)
    return std::nullopt;
  return feed;
}
}  // namespace timetable
