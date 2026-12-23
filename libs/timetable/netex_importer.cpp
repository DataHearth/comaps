#include "timetable/netex_importer.hpp"

#include "timetable/date.hpp"
#include "timetable/timetable_builder.hpp"

#include "coding/internal/xmlparser.hpp"

#include "base/string_utils.hpp"

#include <algorithm>
#include <cstring>
#include <map>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace timetable
{
namespace
{
constexpr uint32_t kNone = kInvalidIdx;
constexpr uint32_t kDayOffsetSec = 24 * 60 * 60;
constexpr uint16_t kDefaultRouteType = 3;

enum class Tag : uint8_t
{
  Other,
  ArrivalDayOffset,
  ArrivalTime,
  Centroid,
  Date,
  DayType,
  DayTypeAssignment,
  DayTypeRef,
  DaysOfWeek,
  DefaultLocale,
  DepartureDayOffset,
  DepartureTime,
  DestinationDisplay,
  DestinationDisplayRef,
  FromDate,
  FrontText,
  IsAvailable,
  JourneyPattern,
  JourneyPatternRef,
  Latitude,
  Line,
  LineRef,
  Locale,
  Location,
  Longitude,
  Name,
  OperatingPeriod,
  OperatingPeriodRef,
  Operator,
  PassengerStopAssignment,
  PointInJourneyPatternRef,
  PropertyOfDay,
  PublicCode,
  ScheduledStopPoint,
  ScheduledStopPointRef,
  ServiceAlteration,
  ServiceJourney,
  StopPlace,
  StopPlaceRef,
  StopPointInJourneyPattern,
  TimeZone,
  TimetabledPassingTime,
  ToDate,
  TransportMode,
  ValidDayBits,
};

// The French profile writes ServiceJourneyPattern, UicOperatingPeriod and PointInJourneyPatternRef where the
// Nordic one writes JourneyPattern, OperatingPeriod and StopPointInJourneyPatternRef: each pair is one tag, and
// the two operating periods are told apart by what they hold.
Tag ToTag(std::string_view name)
{
  static std::unordered_map<std::string_view, Tag> const kTags = {
      {"ArrivalDayOffset", Tag::ArrivalDayOffset},
      {"ArrivalTime", Tag::ArrivalTime},
      {"Centroid", Tag::Centroid},
      {"Date", Tag::Date},
      {"DayType", Tag::DayType},
      {"DayTypeAssignment", Tag::DayTypeAssignment},
      {"DayTypeRef", Tag::DayTypeRef},
      {"DaysOfWeek", Tag::DaysOfWeek},
      {"DefaultLocale", Tag::DefaultLocale},
      {"DepartureDayOffset", Tag::DepartureDayOffset},
      {"DepartureTime", Tag::DepartureTime},
      {"DestinationDisplay", Tag::DestinationDisplay},
      {"DestinationDisplayRef", Tag::DestinationDisplayRef},
      {"FromDate", Tag::FromDate},
      {"FrontText", Tag::FrontText},
      {"JourneyPattern", Tag::JourneyPattern},
      {"JourneyPatternRef", Tag::JourneyPatternRef},
      {"Latitude", Tag::Latitude},
      {"Line", Tag::Line},
      {"LineRef", Tag::LineRef},
      {"Locale", Tag::Locale},
      {"Location", Tag::Location},
      {"Longitude", Tag::Longitude},
      {"Name", Tag::Name},
      {"OperatingPeriod", Tag::OperatingPeriod},
      {"OperatingPeriodRef", Tag::OperatingPeriodRef},
      {"Operator", Tag::Operator},
      {"PassengerStopAssignment", Tag::PassengerStopAssignment},
      {"PointInJourneyPatternRef", Tag::PointInJourneyPatternRef},
      {"PropertyOfDay", Tag::PropertyOfDay},
      {"PublicCode", Tag::PublicCode},
      {"ScheduledStopPoint", Tag::ScheduledStopPoint},
      {"ScheduledStopPointRef", Tag::ScheduledStopPointRef},
      {"ServiceAlteration", Tag::ServiceAlteration},
      {"ServiceJourney", Tag::ServiceJourney},
      {"ServiceJourneyPattern", Tag::JourneyPattern},
      {"StopPlace", Tag::StopPlace},
      {"StopPlaceRef", Tag::StopPlaceRef},
      {"StopPointInJourneyPattern", Tag::StopPointInJourneyPattern},
      {"StopPointInJourneyPatternRef", Tag::PointInJourneyPatternRef},
      {"TimeZone", Tag::TimeZone},
      {"TimetabledPassingTime", Tag::TimetabledPassingTime},
      {"ToDate", Tag::ToDate},
      {"TransportMode", Tag::TransportMode},
      {"UicOperatingPeriod", Tag::OperatingPeriod},
      {"ValidDayBits", Tag::ValidDayBits},
      {"isAvailable", Tag::IsAvailable},
  };
  if (auto const colon = name.rfind(':'); colon != std::string_view::npos)
    name.remove_prefix(colon + 1);
  auto const it = kTags.find(name);
  return it == kTags.end() ? Tag::Other : it->second;
}

// nullopt for a mode that tells nothing, "unknown" included.
std::optional<uint16_t> RouteTypeOfMode(std::string_view mode)
{
  if (mode.empty() || mode == "unknown")
    return std::nullopt;
  if (mode == "tram")
    return 0;
  if (mode == "metro")
    return 1;
  if (mode == "rail")
    return 2;
  if (mode == "water")
    return 4;
  if (mode == "cableway" || mode == "telecabin")
    return 6;
  if (mode == "funicular")
    return 7;
  if (mode == "coach")
    return 200;
  if (mode == "air")
    return 1100;
  return kDefaultRouteType;
}

// "2026-12-22T00:00:00", "2026-12-22" -> Date.
std::optional<Date> ParseNetexDate(std::string_view s)
{
  if (s.size() < 10 || s[4] != '-' || s[7] != '-')
    return std::nullopt;
  std::string digits(s.substr(0, 4));
  digits.append(s.substr(5, 2)).append(s.substr(8, 2));
  return ParseGtfsDate(digits);
}

constexpr uint8_t kEveryDay = 0x7F;

// "Monday Wednesday" -> bits by Date::Weekday().
uint8_t ParseDaysOfWeek(std::string_view s)
{
  static std::unordered_map<std::string_view, uint8_t> const kDays = {
      {"Monday", 1 << 0},   {"Tuesday", 1 << 1}, {"Wednesday", 1 << 2}, {"Thursday", 1 << 3}, {"Friday", 1 << 4},
      {"Saturday", 1 << 5}, {"Sunday", 1 << 6},  {"Weekdays", 0x1F},    {"Weekend", 0x60},    {"Everyday", kEveryDay},
  };
  uint8_t days = 0;
  for (auto const day : strings::Tokenize(s, " \t\r\n"))
    if (auto const it = kDays.find(day); it != kDays.end())
      days |= it->second;
  return days;
}

struct NetexIdHash
{
  using is_transparent = void;
  size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
};

// The objects of one kind. A reference may come before the object it names, in another file even, so both give
// the object its index.
template <typename T>
class Interned
{
public:
  uint32_t Intern(std::string_view id)
  {
    auto it = m_idx.find(id);
    if (it == m_idx.end())
    {
      it = m_idx.emplace(id, static_cast<uint32_t>(m_items.size())).first;
      m_items.emplace_back();
      m_ids.push_back(&it->first);
    }
    return it->second;
  }

  size_t Size() const { return m_items.size(); }
  T & operator[](uint32_t idx) { return m_items[idx]; }
  std::string const & Id(uint32_t idx) const { return *m_ids[idx]; }

private:
  std::unordered_map<std::string, uint32_t, NetexIdHash, std::equal_to<>> m_idx;
  std::vector<T> m_items;
  // Keys of m_idx, which stay in place when it grows.
  std::vector<std::string const *> m_ids;
};

struct Position
{
  std::optional<double> m_lat, m_lon;

  std::optional<ms::LatLon> Get() const
  {
    if (!m_lat || !m_lon)
      return std::nullopt;
    return ms::LatLon(*m_lat, *m_lon);
  }
};

struct NetexStopPoint
{
  std::string m_name;
  Position m_pos;
  uint32_t m_stopPlace = kNone;
};

struct NetexStopPlace
{
  std::string m_name;
  Position m_pos;
};

struct NetexLine
{
  std::string m_code, m_name;
  std::optional<uint16_t> m_type;
  bool m_defined = false;
  RouteIdx m_route = kInvalidIdx;
};

struct NetexPattern
{
  uint32_t m_display = kNone;
};

struct NetexPointInPattern
{
  uint32_t m_stopPoint = kNone;
};

struct NetexPeriod
{
  std::optional<Date> m_from, m_to;
  // One character per day from m_from. Empty in the Nordic profile, where the period runs to m_to.
  std::string m_dayBits;
};

struct DayAssignment
{
  // kNone when the assignment names m_date instead.
  uint32_t m_period = kNone;
  std::optional<Date> m_date;
  bool m_available = true;
};

struct NetexDayType
{
  // Narrows the periods, not the dates assigned one by one.
  std::optional<uint8_t> m_daysOfWeek;
  std::vector<DayAssignment> m_assignments;
};

struct PassingTime
{
  uint32_t m_point;
  uint32_t m_arrivalSec, m_departureSec;
};

struct NetexJourney
{
  std::string m_id;
  uint32_t m_pattern = kNone;
  uint32_t m_line = kNone;
  uint32_t m_display = kNone;
  std::vector<uint32_t> m_dayTypes;
  std::optional<uint16_t> m_type;
  bool m_cancelled = false;
  // In NetexData::m_passingTimes.
  uint32_t m_firstPassingTime = 0, m_passingTimeCount = 0;
};

struct NetexData
{
  Interned<NetexStopPoint> m_stopPoints;
  Interned<NetexStopPlace> m_stopPlaces;
  Interned<NetexLine> m_lines;
  Interned<std::string> m_displays;
  Interned<NetexPattern> m_patterns;
  Interned<NetexPointInPattern> m_points;
  Interned<NetexPeriod> m_periods;
  Interned<NetexDayType> m_dayTypes;
  std::vector<NetexJourney> m_journeys;
  // Hundreds of thousands in a national feed, hence one array and 12 bytes each.
  std::vector<PassingTime> m_passingTimes;
  std::string m_operatorName, m_timezone;
};

// Dispatcher of XmlParser. Elements are told apart by their local name and that of their parents, so a
// namespace prefix changes nothing.
class NetexReader
{
public:
  explicit NetexReader(NetexData & data) : m_data(data) {}

  void StartFile() { m_path.clear(); }

  bool Push(std::string_view name)
  {
    Tag const tag = ToTag(name);
    m_path.push_back(tag);
    m_text.clear();
    switch (tag)
    {
    case Tag::ScheduledStopPoint: m_stopPoint = kNone; break;
    case Tag::StopPlace: m_stopPlace = kNone; break;
    case Tag::Line: m_line = kNone; break;
    case Tag::DestinationDisplay: m_display = kNone; break;
    case Tag::JourneyPattern: m_pattern = kNone; break;
    case Tag::OperatingPeriod: m_period = kNone; break;
    case Tag::DayType: m_dayType = kNone; break;
    case Tag::StopPointInJourneyPattern: m_point = m_refA = kNone; break;
    case Tag::PassengerStopAssignment: m_refA = m_refB = kNone; break;
    case Tag::DayTypeAssignment:
      m_refB = kNone;
      m_assignment = {};
      break;
    case Tag::ServiceJourney:
      m_data.m_journeys.emplace_back();
      m_data.m_journeys.back().m_firstPassingTime = static_cast<uint32_t>(m_data.m_passingTimes.size());
      break;
    case Tag::TimetabledPassingTime: m_passing = {}; break;
    default: break;
    }
    return true;
  }

  void AddAttr(std::string_view key, std::string_view value)
  {
    Tag const tag = m_path.back();
    if (key == "id")
      OnId(tag, value);
    else if (key == "ref")
      OnRef(tag, value);
  }

  void CharData(std::string & data) { m_text.swap(data); }

  void Pop(std::string_view)
  {
    Tag const tag = m_path.back();
    OnEnd(tag);
    m_path.pop_back();
    m_text.clear();
  }

private:
  struct PendingPassingTime
  {
    uint32_t m_point = kNone;
    std::optional<uint32_t> m_arrivalSec, m_departureSec;
    uint32_t m_arrivalDayOffset = 0, m_departureDayOffset = 0;
  };

  // |levels| above the current element.
  Tag Parent(size_t levels = 1) const
  {
    return m_path.size() > levels ? m_path[m_path.size() - 1 - levels] : Tag::Other;
  }

  NetexJourney * Journey() { return m_data.m_journeys.empty() ? nullptr : &m_data.m_journeys.back(); }

  void OnId(Tag tag, std::string_view id)
  {
    switch (tag)
    {
    case Tag::ScheduledStopPoint: m_stopPoint = m_data.m_stopPoints.Intern(id); break;
    case Tag::StopPlace: m_stopPlace = m_data.m_stopPlaces.Intern(id); break;
    case Tag::Line:
      m_line = m_data.m_lines.Intern(id);
      m_data.m_lines[m_line].m_defined = true;
      break;
    case Tag::DestinationDisplay: m_display = m_data.m_displays.Intern(id); break;
    case Tag::JourneyPattern: m_pattern = m_data.m_patterns.Intern(id); break;
    case Tag::StopPointInJourneyPattern: m_point = m_data.m_points.Intern(id); break;
    case Tag::OperatingPeriod: m_period = m_data.m_periods.Intern(id); break;
    case Tag::DayType: m_dayType = m_data.m_dayTypes.Intern(id); break;
    case Tag::ServiceJourney: Journey()->m_id = id; break;
    default: break;
    }
  }

  void OnRef(Tag tag, std::string_view ref)
  {
    Tag const parent = Parent();
    switch (tag)
    {
    case Tag::ScheduledStopPointRef:
      if (parent == Tag::StopPointInJourneyPattern || parent == Tag::PassengerStopAssignment)
        m_refA = m_data.m_stopPoints.Intern(ref);
      break;
    case Tag::StopPlaceRef:
      if (parent == Tag::PassengerStopAssignment)
        m_refB = m_data.m_stopPlaces.Intern(ref);
      break;
    case Tag::OperatingPeriodRef:
      if (parent == Tag::DayTypeAssignment)
        m_assignment.m_period = m_data.m_periods.Intern(ref);
      break;
    case Tag::DayTypeRef:
      if (parent == Tag::DayTypeAssignment)
        m_refB = m_data.m_dayTypes.Intern(ref);
      else if (Parent(2) == Tag::ServiceJourney)
        Journey()->m_dayTypes.push_back(m_data.m_dayTypes.Intern(ref));
      break;
    case Tag::DestinationDisplayRef:
      if (parent == Tag::JourneyPattern && m_pattern != kNone)
        m_data.m_patterns[m_pattern].m_display = m_data.m_displays.Intern(ref);
      else if (parent == Tag::ServiceJourney)
        Journey()->m_display = m_data.m_displays.Intern(ref);
      break;
    case Tag::JourneyPatternRef:
      if (parent == Tag::ServiceJourney)
        Journey()->m_pattern = m_data.m_patterns.Intern(ref);
      break;
    case Tag::LineRef:
      if (parent == Tag::ServiceJourney)
        Journey()->m_line = m_data.m_lines.Intern(ref);
      break;
    case Tag::PointInJourneyPatternRef:
      if (parent == Tag::TimetabledPassingTime)
        m_passing.m_point = m_data.m_points.Intern(ref);
      break;
    default: break;
    }
  }

  void OnEnd(Tag tag)
  {
    Tag const parent = Parent();
    std::string_view text = m_text;
    strings::Trim(text);
    switch (tag)
    {
    case Tag::Name:
      if (parent == Tag::ScheduledStopPoint && m_stopPoint != kNone)
        m_data.m_stopPoints[m_stopPoint].m_name = text;
      else if (parent == Tag::StopPlace && m_stopPlace != kNone)
        m_data.m_stopPlaces[m_stopPlace].m_name = text;
      else if (parent == Tag::Line && m_line != kNone)
        m_data.m_lines[m_line].m_name = text;
      else if (parent == Tag::Operator && m_data.m_operatorName.empty())
        m_data.m_operatorName = text;
      break;
    case Tag::PublicCode:
      if (parent == Tag::Line && m_line != kNone)
        m_data.m_lines[m_line].m_code = text;
      break;
    case Tag::TransportMode:
      if (parent == Tag::Line && m_line != kNone)
        m_data.m_lines[m_line].m_type = RouteTypeOfMode(text);
      else if (parent == Tag::ServiceJourney)
        Journey()->m_type = RouteTypeOfMode(text);
      break;
    case Tag::FrontText:
      if (parent == Tag::DestinationDisplay && m_display != kNone)
        m_data.m_displays[m_display] = text;
      break;
    case Tag::Longitude:
    case Tag::Latitude:
      if (Position * pos = CurrentPosition())
      {
        double value;
        if (strings::to_double(text, value))
          (tag == Tag::Latitude ? pos->m_lat : pos->m_lon) = value;
      }
      break;
    case Tag::TimeZone:
      if ((parent == Tag::Locale || parent == Tag::DefaultLocale) && m_data.m_timezone.empty())
        m_data.m_timezone = text;
      break;
    case Tag::FromDate:
      if (parent == Tag::OperatingPeriod && m_period != kNone)
        m_data.m_periods[m_period].m_from = ParseNetexDate(text);
      break;
    case Tag::ToDate:
      if (parent == Tag::OperatingPeriod && m_period != kNone)
        m_data.m_periods[m_period].m_to = ParseNetexDate(text);
      break;
    case Tag::ValidDayBits:
      if (parent == Tag::OperatingPeriod && m_period != kNone)
        m_data.m_periods[m_period].m_dayBits = text;
      break;
    case Tag::DaysOfWeek:
      // DayType/properties/PropertyOfDay/DaysOfWeek; a day type may hold several properties.
      if (parent == Tag::PropertyOfDay && Parent(3) == Tag::DayType && m_dayType != kNone)
      {
        auto & days = m_data.m_dayTypes[m_dayType].m_daysOfWeek;
        days = days.value_or(0) | ParseDaysOfWeek(text);
      }
      break;
    case Tag::Date:
      if (parent == Tag::DayTypeAssignment)
        m_assignment.m_date = ParseNetexDate(text);
      break;
    case Tag::IsAvailable:
      if (parent == Tag::DayTypeAssignment)
        m_assignment.m_available = text != "false";
      break;
    case Tag::StopPointInJourneyPattern:
      if (m_point != kNone)
        m_data.m_points[m_point].m_stopPoint = m_refA;
      m_refA = kNone;
      break;
    case Tag::PassengerStopAssignment:
      if (m_refA != kNone && m_refB != kNone)
        m_data.m_stopPoints[m_refA].m_stopPlace = m_refB;
      break;
    case Tag::DayTypeAssignment:
      if (m_refB != kNone && (m_assignment.m_period != kNone || m_assignment.m_date))
        m_data.m_dayTypes[m_refB].m_assignments.push_back(m_assignment);
      break;
    case Tag::ServiceAlteration:
      if (parent == Tag::ServiceJourney)
        Journey()->m_cancelled = text == "cancellation";
      break;
    case Tag::ArrivalTime:
      if (parent == Tag::TimetabledPassingTime)
        m_passing.m_arrivalSec = ParseGtfsTime(text);
      break;
    case Tag::DepartureTime:
      if (parent == Tag::TimetabledPassingTime)
        m_passing.m_departureSec = ParseGtfsTime(text);
      break;
    case Tag::ArrivalDayOffset:
      if (parent == Tag::TimetabledPassingTime && !strings::to_uint(text, m_passing.m_arrivalDayOffset))
        m_passing.m_arrivalDayOffset = 0;
      break;
    case Tag::DepartureDayOffset:
      if (parent == Tag::TimetabledPassingTime && !strings::to_uint(text, m_passing.m_departureDayOffset))
        m_passing.m_departureDayOffset = 0;
      break;
    case Tag::TimetabledPassingTime:
      if (Parent(2) == Tag::ServiceJourney)
        EndPassingTime();
      break;
    default: break;
    }
  }

  // Where the Location being read belongs, nullptr if nowhere of interest.
  Position * CurrentPosition()
  {
    if (Parent() != Tag::Location)
      return nullptr;
    if (Parent(2) == Tag::ScheduledStopPoint && m_stopPoint != kNone)
      return &m_data.m_stopPoints[m_stopPoint].m_pos;
    if (Parent(2) == Tag::Centroid && Parent(3) == Tag::StopPlace && m_stopPlace != kNone)
      return &m_data.m_stopPlaces[m_stopPlace].m_pos;
    return nullptr;
  }

  void EndPassingTime()
  {
    auto & journey = *Journey();
    // Counted even when it holds no time, so that the journey is known to have lost a stop.
    ++journey.m_passingTimeCount;
    PassingTime passing{m_passing.m_point, kNone, kNone};
    // An offset comes with its own time only: the terminus has an arrival and no departure.
    if (m_passing.m_arrivalSec)
      passing.m_arrivalSec = *m_passing.m_arrivalSec + m_passing.m_arrivalDayOffset * kDayOffsetSec;
    if (m_passing.m_departureSec)
      passing.m_departureSec = *m_passing.m_departureSec + m_passing.m_departureDayOffset * kDayOffsetSec;
    if (passing.m_arrivalSec == kNone)
      passing.m_arrivalSec = passing.m_departureSec;
    if (passing.m_departureSec == kNone)
      passing.m_departureSec = passing.m_arrivalSec;
    m_data.m_passingTimes.push_back(passing);
  }

  NetexData & m_data;
  std::vector<Tag> m_path;
  std::string m_text;
  // The object being read, of each kind that has children to collect; kNone when it has no id.
  uint32_t m_stopPoint = kNone, m_stopPlace = kNone, m_line = kNone, m_display = kNone, m_pattern = kNone,
           m_point = kNone, m_period = kNone, m_dayType = kNone;
  // The two references of a stop assignment, the stop point of a point in a pattern (A), the day type of a
  // day type assignment (B).
  uint32_t m_refA = kNone, m_refB = kNone;
  DayAssignment m_assignment;
  PendingPassingTime m_passing;
};

// Empty if |file| is well-formed, else where it is not.
std::string ParseFile(NetexSource & source, std::string const & file, NetexReader & reader)
{
  // A source may hand over a whole file as one block, and the parser copies what it is given.
  size_t constexpr kChunkSize = 64 * 1024;

  reader.StartFile();
  XmlParser<NetexReader> parser(reader, true /* enableCharHandler */);
  std::string error;
  auto const onError = [&]
  {
    error = parser.GetErrorMessage();
    if (error.empty())
      error = "XML parser out of memory";
  };

  source.Read(file, [&](char const * data, size_t size)
  {
    while (size != 0 && error.empty())
    {
      int const chunk = static_cast<int>(std::min(size, kChunkSize));
      void * buffer = parser.GetBuffer(chunk);
      if (!buffer)
        return onError();
      memcpy(buffer, data, chunk);
      if (parser.ParseBuffer(chunk, false /* isFinal */) == XML_STATUS_ERROR)
        return onError();
      data += chunk;
      size -= chunk;
    }
  });
  if (error.empty() && parser.ParseBuffer(0, true /* isFinal */) == XML_STATUS_ERROR)
    onError();
  return error;
}

class NetexImporter
{
public:
  explicit NetexImporter(NetexSource & source) : m_source(source) {}

  ImportReport Run(Timetable & out)
  {
    auto const files = m_source.XmlFiles();
    if (files.empty())
      return Fail(ImportReport::Status::MissingFile, "*.xml");

    NetexReader reader(m_data);
    for (auto const & file : files)
      if (auto const error = ParseFile(m_source, file, reader); !error.empty())
        return Fail(ImportReport::Status::InvalidXml, file + ": " + error);

    m_builder.SetAgency(m_data.m_operatorName, m_data.m_timezone);
    AddStops();
    NameUnknownModes();
    for (auto const & journey : m_data.m_journeys)
      if (!AddTrip(journey))
        ++m_report.m_skippedTrips;

    Timetable tt = m_builder.Build();
    if (tt.PatternCount() != 0)
      out = std::move(tt);
    else if (m_firstStopWithoutPosition != kNone)
      return Fail(ImportReport::Status::MissingStops, m_data.m_stopPoints.Id(m_firstStopWithoutPosition));
    else
      m_report.m_status = ImportReport::Status::NoTrips;
    return m_report;
  }

private:
  ImportReport Fail(ImportReport::Status status, std::string detail)
  {
    m_report.m_status = status;
    m_report.m_detail = std::move(detail);
    return m_report;
  }

  void AddStops()
  {
    auto & stopPoints = m_data.m_stopPoints;
    m_stops.assign(stopPoints.Size(), kInvalidIdx);
    m_stopNames.assign(stopPoints.Size(), {});
    for (uint32_t i = 0; i < stopPoints.Size(); ++i)
    {
      auto const & point = stopPoints[i];
      NetexStopPlace const * place = point.m_stopPlace == kNone ? nullptr : &m_data.m_stopPlaces[point.m_stopPlace];
      auto pos = point.m_pos.Get();
      if (!pos && place)
        pos = place->m_pos.Get();
      if (!pos)
        continue;
      m_stopNames[i] = point.m_name.empty() && place ? place->m_name : point.m_name;
      m_stops[i] = m_builder.AddStop({stopPoints.Id(i), m_stopNames[i], *pos, kInvalidIdx});
    }
  }

  // A line of unknown mode takes the mode of the first journey that runs on it, so that it is not filed
  // under buses when it is a train.
  void NameUnknownModes()
  {
    for (auto const & journey : m_data.m_journeys)
    {
      if (journey.m_line == kNone || !journey.m_type)
        continue;
      auto & line = m_data.m_lines[journey.m_line];
      if (!line.m_type)
        line.m_type = journey.m_type;
    }
  }

  RouteIdx GetRoute(uint32_t lineIdx)
  {
    auto & line = m_data.m_lines[lineIdx];
    if (line.m_route == kInvalidIdx)
    {
      Route route;
      route.m_id = m_data.m_lines.Id(lineIdx);
      route.m_shortName = line.m_code;
      route.m_longName = line.m_name;
      route.m_type = line.m_type.value_or(kDefaultRouteType);
      line.m_route = m_builder.AddRoute(std::move(route));
    }
    return line.m_route;
  }

  // One service per set of day types: a journey may name several.
  ServiceIdx GetService(std::vector<uint32_t> const & dayTypes)
  {
    auto const it = m_services.find(dayTypes);
    if (it != m_services.end())
      return it->second;

    auto const service = m_builder.AddService({});
    for (uint32_t const dayType : dayTypes)
      for (int32_t const day : DaysOf(m_data.m_dayTypes[dayType]))
        m_builder.AddServiceDate(service, Date::FromDays(day));
    m_services.emplace(dayTypes, service);
    return service;
  }

  // The days, since 1970-01-01, that |dayType| runs on. What an assignment makes unavailable is taken out of
  // this day type alone, wherever it stands among the assignments: the journey may run that day under another
  // of its day types.
  std::vector<int32_t> DaysOf(NetexDayType const & dayType)
  {
    std::vector<int32_t> available, unavailable;
    for (auto const & assignment : dayType.m_assignments)
    {
      auto & days = assignment.m_available ? available : unavailable;
      if (assignment.m_date)
        days.push_back(assignment.m_date->ToDays());
      if (assignment.m_period != kNone)
        AddDaysOfPeriod(m_data.m_periods[assignment.m_period], dayType.m_daysOfWeek.value_or(kEveryDay), days);
    }
    std::ranges::sort(unavailable);
    std::erase_if(available, [&](int32_t day) { return std::ranges::binary_search(unavailable, day); });
    return available;
  }

  static void AddDaysOfPeriod(NetexPeriod const & period, uint8_t daysOfWeek, std::vector<int32_t> & days)
  {
    if (!period.m_from)
      return;
    int32_t const first = period.m_from->ToDays();
    int32_t count = static_cast<int32_t>(period.m_dayBits.size());
    if (period.m_dayBits.empty() && period.m_to)
      count = period.m_to->ToDays() - first + 1;
    for (int32_t i = 0; i < count; ++i)
    {
      if (!period.m_dayBits.empty() && period.m_dayBits[i] != '1')
        continue;
      int32_t const day = first + i;
      if (daysOfWeek & (1 << Date::FromDays(day).Weekday()))
        days.push_back(day);
    }
  }

  // false if the journey makes no trip.
  bool AddTrip(NetexJourney const & journey)
  {
    if (journey.m_cancelled || journey.m_line == kNone || !m_data.m_lines[journey.m_line].m_defined ||
        journey.m_dayTypes.empty())
    {
      return false;
    }

    // In the order of the document: a pattern that calls twice at a stop may give both calls the same id, so
    // the order written on the points of the pattern cannot sort them.
    std::vector<StopTime> stopTimes;
    stopTimes.reserve(journey.m_passingTimeCount);
    uint32_t lastStopPoint = kNone;
    for (uint32_t i = 0; i < journey.m_passingTimeCount; ++i)
    {
      auto const & passing = m_data.m_passingTimes[journey.m_firstPassingTime + i];
      uint32_t const stopPoint = passing.m_point == kNone ? kNone : m_data.m_points[passing.m_point].m_stopPoint;
      StopIdx const stop = stopPoint == kNone ? kInvalidIdx : m_stops[stopPoint];
      if (stop == kInvalidIdx || passing.m_arrivalSec == kNone)
      {
        if (stopPoint != kNone && stop == kInvalidIdx && m_firstStopWithoutPosition == kNone)
          m_firstStopWithoutPosition = stopPoint;
        ++m_report.m_skippedStopTimes;
        continue;
      }
      if (passing.m_departureSec < passing.m_arrivalSec ||
          (!stopTimes.empty() && passing.m_arrivalSec < stopTimes.back().m_departureSec))
      {
        return false;
      }
      stopTimes.push_back({stop, passing.m_arrivalSec, passing.m_departureSec, false /* noPickup */});
      lastStopPoint = stopPoint;
    }
    if (stopTimes.size() < 2)
      return false;

    uint32_t display = journey.m_display;
    if (display == kNone && journey.m_pattern != kNone)
      display = m_data.m_patterns[journey.m_pattern].m_display;
    std::string headsign = display == kNone ? std::string() : m_data.m_displays[display];
    if (headsign.empty())
      headsign = m_stopNames[lastStopPoint];

    m_builder.AddTrip(journey.m_id, std::move(headsign), GetRoute(journey.m_line), GetService(journey.m_dayTypes),
                      stopTimes);
    return true;
  }

  NetexSource & m_source;
  ImportReport m_report;
  NetexData m_data;
  TimetableBuilder m_builder;
  // Parallel to m_data.m_stopPoints; kInvalidIdx and empty for a stop point without position.
  std::vector<StopIdx> m_stops;
  std::vector<std::string> m_stopNames;
  std::map<std::vector<uint32_t>, ServiceIdx> m_services;
  uint32_t m_firstStopWithoutPosition = kNone;
};

class UnzippedBlocks : public ZipFileReader::Delegate
{
public:
  explicit UnzippedBlocks(std::function<void(char const *, size_t)> const & onBlock) : m_onBlock(onBlock) {}

  void OnBlockUnzipped(size_t size, char const * data) override { m_onBlock(data, size); }

private:
  std::function<void(char const *, size_t)> const & m_onBlock;
};
}  // namespace

ZipNetexSource::ZipNetexSource(std::string zipPath) : m_zipPath(std::move(zipPath))
{
  ZipFileReader::FilesList(m_zipPath, m_files);
}

std::vector<std::string> ZipNetexSource::XmlFiles()
{
  std::vector<std::string> files;
  for (auto const & entry : m_files)
    if (strings::MakeLowerCase(entry.first).ends_with(".xml"))
      files.push_back(entry.first);
  return files;
}

void ZipNetexSource::Read(std::string const & file, std::function<void(char const *, size_t)> const & onBlock)
{
  UnzippedBlocks delegate(onBlock);
  ZipFileReader::UnzipFile(m_zipPath, file, delegate);
}

ImportReport ImportNetex(NetexSource & source, Timetable & out)
{
  return NetexImporter(source).Run(out);
}
}  // namespace timetable
