#include "timetable/siri_decoder.hpp"

#include "timetable/gtfs_rt_decoder.hpp"

#include "coding/internal/xmlparser.hpp"

#include "base/timer.hpp"

#include "cppjansson/cppjansson.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <unordered_map>
#include <vector>

namespace timetable
{
namespace
{
size_t constexpr kSiriChunkSize = 64 * 1024;

enum class SiriTag : uint8_t
{
  Other,
  ActualArrivalTime,
  ActualDepartureTime,
  AimedArrivalTime,
  AimedDepartureTime,
  Cancellation,
  DataFrameRef,
  DatedVehicleJourneyRef,
  DestinationName,
  EstimatedCall,
  EstimatedJourneyVersionFrame,
  EstimatedTimetableDelivery,
  EstimatedVehicleJourney,
  ExpectedArrivalTime,
  ExpectedDepartureTime,
  ExtraJourney,
  FramedVehicleJourneyRef,
  GeneralMessageDelivery,
  LineRef,
  PublishedLineName,
  RecordedCall,
  ResponseTimestamp,
  SituationExchangeDelivery,
  StopPointRef,
  TrainNumberRef,
  TrainNumbers,
  VehicleJourneyRef,
};

SiriTag ToSiriTag(std::string_view localName)
{
  static std::unordered_map<std::string_view, SiriTag> const kTags = {
      {"ActualArrivalTime", SiriTag::ActualArrivalTime},
      {"ActualDepartureTime", SiriTag::ActualDepartureTime},
      {"AimedArrivalTime", SiriTag::AimedArrivalTime},
      {"AimedDepartureTime", SiriTag::AimedDepartureTime},
      {"Cancellation", SiriTag::Cancellation},
      {"DataFrameRef", SiriTag::DataFrameRef},
      {"DatedVehicleJourneyRef", SiriTag::DatedVehicleJourneyRef},
      {"DestinationName", SiriTag::DestinationName},
      {"EstimatedCall", SiriTag::EstimatedCall},
      {"EstimatedJourneyVersionFrame", SiriTag::EstimatedJourneyVersionFrame},
      {"EstimatedTimetableDelivery", SiriTag::EstimatedTimetableDelivery},
      {"EstimatedVehicleJourney", SiriTag::EstimatedVehicleJourney},
      {"ExpectedArrivalTime", SiriTag::ExpectedArrivalTime},
      {"ExpectedDepartureTime", SiriTag::ExpectedDepartureTime},
      {"ExtraJourney", SiriTag::ExtraJourney},
      {"FramedVehicleJourneyRef", SiriTag::FramedVehicleJourneyRef},
      {"GeneralMessageDelivery", SiriTag::GeneralMessageDelivery},
      {"LineRef", SiriTag::LineRef},
      {"PublishedLineName", SiriTag::PublishedLineName},
      {"RecordedCall", SiriTag::RecordedCall},
      {"ResponseTimestamp", SiriTag::ResponseTimestamp},
      {"SituationExchangeDelivery", SiriTag::SituationExchangeDelivery},
      {"StopPointRef", SiriTag::StopPointRef},
      {"TrainNumberRef", SiriTag::TrainNumberRef},
      {"TrainNumbers", SiriTag::TrainNumbers},
      {"VehicleJourneyRef", SiriTag::VehicleJourneyRef},
  };
  auto const it = kTags.find(localName);
  return it == kTags.end() ? SiriTag::Other : it->second;
}

bool IsSiriBlank(char c)
{
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::string_view TrimSiriBlanks(std::string_view s)
{
  while (!s.empty() && IsSiriBlank(s.front()))
    s.remove_prefix(1);
  while (!s.empty() && IsSiriBlank(s.back()))
    s.remove_suffix(1);
  return s;
}

// What precedes the first useful byte of a document: a UTF-8 byte order mark, then blanks.
std::string_view SkipSiriPreamble(std::string_view s, bool atStart)
{
  std::string_view constexpr kByteOrderMark = "\xEF\xBB\xBF";
  if (atStart && s.starts_with(kByteOrderMark))
    s.remove_prefix(kByteOrderMark.size());
  while (!s.empty() && IsSiriBlank(s.front()))
    s.remove_prefix(1);
  return s;
}

bool IsSiriTrue(std::string_view text)
{
  text = TrimSiriBlanks(text);
  return text == "true" || text == "1";
}

// UTC seconds of an xsd:dateTime, 0 when it cannot be read.
int64_t ParseSiriTime(std::string_view text)
{
  text = TrimSiriBlanks(text);
  // base::TimeGM counts seconds in an int: a year past 2037 would overflow it.
  if (text.size() < 4 || text.substr(0, 4) < "1971" || text.substr(0, 4) > "2037")
    return 0;
  time_t const time = base::StringToTimestamp(std::string(text));
  return time == base::INVALID_TIME_STAMP ? 0 : static_cast<int64_t>(time);
}

// "2026-12-23". Producers also put other things in a DataFrameRef, which give no date.
std::optional<Date> ParseSiriDate(std::string_view text)
{
  text = TrimSiriBlanks(text);
  if (text.size() != 10 || text[4] != '-' || text[7] != '-')
    return {};
  std::string digits(text.substr(0, 4));
  digits += text.substr(5, 2);
  digits += text.substr(8, 2);
  return ParseGtfsDate(digits);
}

// Receives a SIRI document as element events, from XmlParser or from ReplaySiriJson. Elements are told apart by
// their local name and that of their parents, never by their depth: the envelope differs between producers.
class SiriReader
{
public:
  bool Push(std::string_view name)
  {
    if (auto const colon = name.rfind(':'); colon != std::string_view::npos)
      name.remove_prefix(colon + 1);
    SiriTag const tag = ToSiriTag(name);
    m_path.push_back(tag);
    m_text.clear();
    switch (tag)
    {
    case SiriTag::EstimatedTimetableDelivery:
    case SiriTag::SituationExchangeDelivery:
    case SiriTag::GeneralMessageDelivery:
    case SiriTag::EstimatedJourneyVersionFrame: m_sawDelivery = true; break;
    case SiriTag::EstimatedVehicleJourney: m_journey = {}; break;
    case SiriTag::RecordedCall:
    case SiriTag::EstimatedCall: m_call = {}; break;
    default: break;
    }
    return true;
  }

  void AddAttr(std::string_view, std::string_view) {}

  void CharData(std::string & data) { m_text.swap(data); }

  void Pop(std::string_view)
  {
    if (m_path.empty())
      return;
    OnEnd(m_path.back());
    m_path.pop_back();
    m_text.clear();
  }

  // To call once the whole document went through. nullopt when it carried no delivery: an error answer must
  // not pass for a feed without journeys, which would erase the real time the app holds.
  std::optional<RtFeed> TakeFeed()
  {
    if (!m_sawDelivery)
      return {};
    return std::move(m_feed);
  }

private:
  struct PendingJourney
  {
    RtTripUpdate m_trip;
    std::string m_datedRef, m_journeyRef;
    std::vector<std::string> m_trainNumbers;
    bool m_extra = false;
  };

  struct PendingCall
  {
    std::string m_stopId;
    int64_t m_aimedDeparture = 0, m_expectedDeparture = 0, m_actualDeparture = 0;
    int64_t m_aimedArrival = 0, m_expectedArrival = 0, m_actualArrival = 0;
    bool m_cancelled = false;
  };

  // |levels| above the current element.
  SiriTag Parent(size_t levels = 1) const
  {
    return m_path.size() > levels ? m_path[m_path.size() - 1 - levels] : SiriTag::Other;
  }

  bool InCall() const
  {
    SiriTag const parent = Parent();
    return parent == SiriTag::RecordedCall || parent == SiriTag::EstimatedCall;
  }

  std::string Text() const { return std::string(TrimSiriBlanks(m_text)); }

  void OnEnd(SiriTag tag)
  {
    SiriTag const parent = Parent();
    bool const inJourney = parent == SiriTag::EstimatedVehicleJourney;
    switch (tag)
    {
    case SiriTag::ResponseTimestamp:
      // That of the envelope and that of each delivery are the same instant; the first one read is kept.
      if (m_feed.m_timestampUtc == 0)
        m_feed.m_timestampUtc = ParseSiriTime(m_text);
      break;
    case SiriTag::EstimatedVehicleJourney: EndJourney(); break;
    case SiriTag::RecordedCall:
    case SiriTag::EstimatedCall: EndCall(); break;
    case SiriTag::LineRef:
      if (inJourney)
        m_journey.m_trip.m_routeId = Text();
      break;
    case SiriTag::PublishedLineName:
      if (inJourney && m_journey.m_trip.m_lineName.empty())
        m_journey.m_trip.m_lineName = Text();
      break;
    case SiriTag::DestinationName:
      if (inJourney && m_journey.m_trip.m_destination.empty())
        m_journey.m_trip.m_destination = Text();
      break;
    case SiriTag::DataFrameRef:
      if (parent == SiriTag::FramedVehicleJourneyRef && Parent(2) == SiriTag::EstimatedVehicleJourney)
        m_journey.m_trip.m_startDate = ParseSiriDate(m_text);
      break;
    case SiriTag::DatedVehicleJourneyRef:
      if (inJourney || (parent == SiriTag::FramedVehicleJourneyRef && Parent(2) == SiriTag::EstimatedVehicleJourney))
        m_journey.m_datedRef = Text();
      break;
    case SiriTag::VehicleJourneyRef:
      if (inJourney)
        m_journey.m_journeyRef = Text();
      break;
    case SiriTag::TrainNumberRef:
      if (parent == SiriTag::TrainNumbers && Parent(2) == SiriTag::EstimatedVehicleJourney)
        m_journey.m_trainNumbers.push_back(Text());
      break;
    case SiriTag::ExtraJourney:
      if (inJourney)
        m_journey.m_extra = IsSiriTrue(m_text);
      break;
    case SiriTag::Cancellation:
      if (inJourney)
        m_journey.m_trip.m_cancelled = IsSiriTrue(m_text);
      else if (InCall())
        m_call.m_cancelled = IsSiriTrue(m_text);
      break;
    case SiriTag::StopPointRef:
      if (InCall())
        m_call.m_stopId = Text();
      break;
    case SiriTag::AimedDepartureTime: SetCallTime(m_call.m_aimedDeparture); break;
    case SiriTag::ExpectedDepartureTime: SetCallTime(m_call.m_expectedDeparture); break;
    case SiriTag::ActualDepartureTime: SetCallTime(m_call.m_actualDeparture); break;
    case SiriTag::AimedArrivalTime: SetCallTime(m_call.m_aimedArrival); break;
    case SiriTag::ExpectedArrivalTime: SetCallTime(m_call.m_expectedArrival); break;
    case SiriTag::ActualArrivalTime: SetCallTime(m_call.m_actualArrival); break;
    default: break;
    }
  }

  void SetCallTime(int64_t & time)
  {
    if (InCall())
      time = ParseSiriTime(m_text);
  }

  void EndCall()
  {
    // An empty JSON array comes as one empty element.
    if (m_call.m_stopId.empty())
      return;

    RtStopUpdate stop;
    stop.m_stopId = std::move(m_call.m_stopId);
    stop.m_skipped = m_call.m_cancelled;
    int64_t const departure = m_call.m_actualDeparture != 0 ? m_call.m_actualDeparture : m_call.m_expectedDeparture;
    int64_t const arrival = m_call.m_actualArrival != 0 ? m_call.m_actualArrival : m_call.m_expectedArrival;
    // Both times come from the same event: an expected arrival against an aimed departure would read as an
    // early departure at every stop where the vehicle waits.
    if (m_call.m_aimedDeparture != 0 || departure != 0)
    {
      stop.m_aimedUtc = m_call.m_aimedDeparture;
      stop.m_expectedUtc = departure;
    }
    else
    {
      stop.m_aimedUtc = m_call.m_aimedArrival;
      stop.m_expectedUtc = arrival;
    }
    m_journey.m_trip.m_stops.push_back(std::move(stop));
  }

  void EndJourney()
  {
    RtTripUpdate & trip = m_journey.m_trip;
    trip.m_tripId = !m_journey.m_datedRef.empty() ? m_journey.m_datedRef : m_journey.m_journeyRef;
    // A journey that cannot be named cannot be matched; one added to the timetable is not shown.
    if (trip.m_tripId.empty() || m_journey.m_extra)
      return;

    auto const addRef = [&trip](std::string & ref)
    {
      if (!ref.empty() && ref != trip.m_tripId && std::ranges::find(trip.m_refs, ref) == trip.m_refs.end())
        trip.m_refs.push_back(std::move(ref));
    };
    addRef(m_journey.m_journeyRef);
    for (auto & number : m_journey.m_trainNumbers)
      addRef(number);

    m_feed.m_trips.push_back(std::move(trip));
  }

  RtFeed m_feed;
  bool m_sawDelivery = false;
  std::vector<SiriTag> m_path;
  std::string m_text;
  PendingJourney m_journey;
  PendingCall m_call;
};

class SiriXmlStream
{
public:
  bool Feed(std::string_view data)
  {
    while (!data.empty())
    {
      // The parser copies what it is given, so a whole document is handed over piece by piece.
      int const chunk = static_cast<int>(std::min(data.size(), kSiriChunkSize));
      void * buffer = m_parser.GetBuffer(chunk);
      if (!buffer)
        return false;
      memcpy(buffer, data.data(), chunk);
      if (m_parser.ParseBuffer(chunk, false /* isFinal */) == XML_STATUS_ERROR)
        return false;
      data.remove_prefix(chunk);
    }
    return true;
  }

  std::optional<RtFeed> Finish()
  {
    if (m_parser.ParseBuffer(0, true /* isFinal */) == XML_STATUS_ERROR)
      return {};
    return m_reader.TakeFeed();
  }

private:
  SiriReader m_reader;
  XmlParser<SiriReader> m_parser{m_reader, true /* enableCharHandler */};
};

void ReplaySiriJsonElement(std::string const & name, json_t const * value, SiriReader & reader);

// Each member as an element named after its key, first letter in upper case: the camelCase dialect then
// reads as the PascalCase one and as XML.
void ReplaySiriJsonMembers(json_t const * object, SiriReader & reader)
{
  char const * key;
  json_t const * value;
  json_object_foreach(const_cast<json_t *>(object), key, value)
  {
    std::string name(key);
    if ((name == "value" && !json_is_object(value) && !json_is_array(value)) ||
        (name == "lang" && json_is_string(value)))
      continue;
    if (!name.empty() && name[0] >= 'a' && name[0] <= 'z')
      name[0] += 'A' - 'a';
    ReplaySiriJsonElement(name, value, reader);
  }
}

void ReplaySiriJsonText(json_t const * value, SiriReader & reader)
{
  std::string text;
  if (json_is_string(value))
    text.assign(json_string_value(value), json_string_length(value));
  else if (json_is_boolean(value))
    text = json_is_true(value) ? "true" : "false";
  else if (json_is_integer(value))
    text = std::to_string(json_integer_value(value));
  else if (json_is_real(value))
    text = std::to_string(json_real_value(value));
  else
    return;
  reader.CharData(text);
}

void ReplaySiriJsonElement(std::string const & name, json_t const * value, SiriReader & reader)
{
  if (json_is_array(value))
  {
    // An empty list still shows that its element was there, which tells a delivery without journeys from an
    // answer that is not a delivery.
    if (json_array_size(value) == 0)
    {
      reader.Push(name);
      reader.Pop(name);
    }
    size_t index;
    json_t const * item;
    json_array_foreach(value, index, item) ReplaySiriJsonElement(name, item, reader);
    return;
  }

  reader.Push(name);
  if (json_is_object(value))
  {
    if (json_t const * lang = json_object_get(value, "lang"); json_is_string(lang))
      reader.AddAttr("xml:lang", json_string_value(lang));
    ReplaySiriJsonMembers(value, reader);
    // After the members, as each element start drops the text read so far.
    if (json_t const * text = json_object_get(value, "value"))
      ReplaySiriJsonText(text, reader);
  }
  else
  {
    ReplaySiriJsonText(value, reader);
  }
  reader.Pop(name);
}

std::optional<RtFeed> DecodeSiriJson(std::string_view body)
{
  json_error_t error;
  // The parser refuses a nesting deeper than JSON_PARSER_MAX_DEPTH, which bounds the recursion of the replay.
  base::JSONPtr const root(json_loadb(body.data(), body.size(), 0, &error));
  if (!root || !json_is_object(root.get()))
    return {};

  SiriReader reader;
  ReplaySiriJsonMembers(root.get(), reader);
  return reader.TakeFeed();
}

std::optional<std::string> ReadWholeFile(std::ifstream & in, std::string contents = {})
{
  contents.append(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  if (in.bad())
    return {};
  return contents;
}
}  // namespace

std::optional<RtFeed> DecodeSiri(std::string_view body)
{
  body = SkipSiriPreamble(body, true /* atStart */);
  if (body.empty())
    return {};
  if (body.front() == '{')
    return DecodeSiriJson(body);
  if (body.front() != '<')
    return {};

  SiriXmlStream xml;
  if (!xml.Feed(body))
    return {};
  return xml.Finish();
}

std::optional<RtFeed> DecodeSiriFile(std::string const & path)
{
  std::ifstream in(path, std::ios::binary);
  if (!in)
    return {};

  std::vector<char> buffer(kSiriChunkSize);
  auto const readChunk = [&]
  {
    in.read(buffer.data(), buffer.size());
    return std::string_view(buffer.data(), static_cast<size_t>(in.gcount()));
  };

  std::string_view chunk;
  for (bool atStart = true; chunk.empty(); atStart = false)
  {
    chunk = readChunk();
    if (chunk.empty())
      return {};
    chunk = SkipSiriPreamble(chunk, atStart);
  }

  if (chunk.front() == '{')
  {
    auto const body = ReadWholeFile(in, std::string(chunk));
    return body ? DecodeSiriJson(*body) : std::nullopt;
  }
  if (chunk.front() != '<')
    return {};

  SiriXmlStream xml;
  for (; !chunk.empty(); chunk = readChunk())
    if (!xml.Feed(chunk))
      return {};
  if (in.bad())
    return {};
  return xml.Finish();
}

std::optional<RtFeed> DecodeFeedFile(RealtimeFeed::Spec spec, std::string const & path)
{
  switch (spec)
  {
  case RealtimeFeed::Spec::Siri: return DecodeSiriFile(path);
  case RealtimeFeed::Spec::GtfsRt:
  {
    std::ifstream in(path, std::ios::binary);
    if (!in)
      return {};
    auto const bytes = ReadWholeFile(in);
    return bytes ? DecodeGtfsRt(*bytes) : std::nullopt;
  }
  }
  return {};
}
}  // namespace timetable
