#include "timetable/netex_importer.hpp"

#include "timetable/date.hpp"
#include "timetable/timetable_builder.hpp"

#include "coding/internal/xmlparser.hpp"

#include "base/string_utils.hpp"

#include <algorithm>
#include <cstring>
#include <map>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace timetable
{
namespace
{
constexpr uint32_t kNetexNone = kInvalidIdx;
constexpr uint32_t kNetexDaySec = 24 * 60 * 60;
constexpr uint16_t kNetexDefaultRouteType = 3;
// A Nordic period, which may have no end or a far one (2099), is kept to the days around the export: from
// kNetexDaysBeforePublication before the publication of the feed to kNetexMaxPeriodDays after it, or, in a feed
// without publication date, to kNetexMaxPeriodDays from the start of the period.
constexpr int32_t kNetexDaysBeforePublication = 30;
constexpr int32_t kNetexMaxPeriodDays = 400;

enum class NetexTag : uint8_t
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
  ForAlighting,
  ForBoarding,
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
  PublicationDelivery,
  PublicationTimestamp,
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
NetexTag ToNetexTag(std::string_view name)
{
  static std::unordered_map<std::string_view, NetexTag> const kTags = {
      {"ArrivalDayOffset", NetexTag::ArrivalDayOffset},
      {"ArrivalTime", NetexTag::ArrivalTime},
      {"Centroid", NetexTag::Centroid},
      {"Date", NetexTag::Date},
      {"DayType", NetexTag::DayType},
      {"DayTypeAssignment", NetexTag::DayTypeAssignment},
      {"DayTypeRef", NetexTag::DayTypeRef},
      {"DaysOfWeek", NetexTag::DaysOfWeek},
      {"DefaultLocale", NetexTag::DefaultLocale},
      {"DepartureDayOffset", NetexTag::DepartureDayOffset},
      {"DepartureTime", NetexTag::DepartureTime},
      {"DestinationDisplay", NetexTag::DestinationDisplay},
      {"DestinationDisplayRef", NetexTag::DestinationDisplayRef},
      {"ForAlighting", NetexTag::ForAlighting},
      {"ForBoarding", NetexTag::ForBoarding},
      {"FromDate", NetexTag::FromDate},
      {"FrontText", NetexTag::FrontText},
      {"JourneyPattern", NetexTag::JourneyPattern},
      {"JourneyPatternRef", NetexTag::JourneyPatternRef},
      {"Latitude", NetexTag::Latitude},
      {"Line", NetexTag::Line},
      {"LineRef", NetexTag::LineRef},
      {"Locale", NetexTag::Locale},
      {"Location", NetexTag::Location},
      {"Longitude", NetexTag::Longitude},
      {"Name", NetexTag::Name},
      {"OperatingPeriod", NetexTag::OperatingPeriod},
      {"OperatingPeriodRef", NetexTag::OperatingPeriodRef},
      {"Operator", NetexTag::Operator},
      {"PassengerStopAssignment", NetexTag::PassengerStopAssignment},
      {"PublicationDelivery", NetexTag::PublicationDelivery},
      {"PublicationTimestamp", NetexTag::PublicationTimestamp},
      {"PointInJourneyPatternRef", NetexTag::PointInJourneyPatternRef},
      {"PropertyOfDay", NetexTag::PropertyOfDay},
      {"PublicCode", NetexTag::PublicCode},
      {"ScheduledStopPoint", NetexTag::ScheduledStopPoint},
      {"ScheduledStopPointRef", NetexTag::ScheduledStopPointRef},
      {"ServiceAlteration", NetexTag::ServiceAlteration},
      {"ServiceJourney", NetexTag::ServiceJourney},
      {"ServiceJourneyPattern", NetexTag::JourneyPattern},
      {"StopPlace", NetexTag::StopPlace},
      {"StopPlaceRef", NetexTag::StopPlaceRef},
      {"StopPointInJourneyPattern", NetexTag::StopPointInJourneyPattern},
      {"StopPointInJourneyPatternRef", NetexTag::PointInJourneyPatternRef},
      {"TimeZone", NetexTag::TimeZone},
      {"TimetabledPassingTime", NetexTag::TimetabledPassingTime},
      {"ToDate", NetexTag::ToDate},
      {"TransportMode", NetexTag::TransportMode},
      {"UicOperatingPeriod", NetexTag::OperatingPeriod},
      {"ValidDayBits", NetexTag::ValidDayBits},
      {"isAvailable", NetexTag::IsAvailable},
  };
  if (auto const colon = name.rfind(':'); colon != std::string_view::npos)
    name.remove_prefix(colon + 1);
  auto const it = kTags.find(name);
  return it == kTags.end() ? NetexTag::Other : it->second;
}

// nullopt for a mode that tells nothing, "unknown" included.
std::optional<uint16_t> RouteTypeOfNetexMode(std::string_view mode)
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
  return kNetexDefaultRouteType;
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

// xsd:time: "08:00:00", "08:00:00.250", "08:00:00Z", "08:00:00+01:00" -> seconds, fractions dropped. The zone is
// dropped too: both profiles write local times.
std::optional<uint32_t> ParseNetexTime(std::string_view s)
{
  if (s.ends_with('Z'))
    s.remove_suffix(1);
  else if (size_t const n = s.size(); n > 6 && (s[n - 6] == '+' || s[n - 6] == '-') && s[n - 3] == ':')
    s.remove_suffix(6);
  if (auto const dot = s.find('.'); dot != std::string_view::npos)
  {
    if (dot + 1 == s.size() || s.find_first_not_of("0123456789", dot + 1) != std::string_view::npos)
      return std::nullopt;
    s = s.substr(0, dot);
  }
  return ParseGtfsTime(s);
}

bool IsNetexFalse(std::string_view s)
{
  return s == "false" || s == "0";
}

constexpr uint8_t kNetexEveryDay = 0x7F;

// "Monday Wednesday" -> bits by Date::Weekday().
uint8_t ParseNetexDaysOfWeek(std::string_view s)
{
  static std::unordered_map<std::string_view, uint8_t> const kDays = {
      {"Monday", 1 << 0}, {"Tuesday", 1 << 1},          {"Wednesday", 1 << 2}, {"Thursday", 1 << 3},
      {"Friday", 1 << 4}, {"Saturday", 1 << 5},         {"Sunday", 1 << 6},    {"Weekdays", 0x1F},
      {"Weekend", 0x60},  {"Everyday", kNetexEveryDay},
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
class NetexInterned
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

struct NetexPosition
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
  NetexPosition m_pos;
  uint32_t m_stopPlace = kNetexNone;
};

struct NetexStopPlace
{
  std::string m_name;
  NetexPosition m_pos;
};

struct NetexLine
{
  std::string m_code, m_name;
  std::optional<uint16_t> m_type;
  bool m_defined = false;
  RouteIdx m_route = kInvalidIdx;
};

struct NetexCall
{
  uint32_t m_point = kNetexNone;
  bool m_noPickup = false, m_noDropOff = false;
};

struct NetexPattern
{
  uint32_t m_display = kNetexNone;
  // In the order of the document. A pattern that calls twice at a stop may give both calls the same point.
  std::vector<NetexCall> m_calls;
};

struct NetexPointInPattern
{
  uint32_t m_stopPoint = kNetexNone;
  uint32_t m_pattern = kNetexNone;
};

struct NetexPeriod
{
  std::optional<Date> m_from, m_to;
  // One character per day from m_from. Empty in the Nordic profile, where the period runs to m_to within the
  // bounds of kNetexMaxPeriodDays.
  std::string m_dayBits;
};

struct NetexDayAssignment
{
  // kNetexNone when the assignment names m_date instead.
  uint32_t m_period = kNetexNone;
  std::optional<Date> m_date;
  bool m_available = true;
};

struct NetexDayType
{
  // Narrows the periods, not the dates assigned one by one.
  std::optional<uint8_t> m_daysOfWeek;
  std::vector<NetexDayAssignment> m_assignments;
};

struct NetexPassingTime
{
  uint32_t m_point;
  uint32_t m_arrivalSec, m_departureSec;
};

struct NetexJourney
{
  std::string m_id;
  uint32_t m_pattern = kNetexNone;
  uint32_t m_line = kNetexNone;
  uint32_t m_display = kNetexNone;
  std::vector<uint32_t> m_dayTypes;
  std::optional<uint16_t> m_type;
  bool m_cancelled = false;
  // In NetexData::m_passingTimes.
  uint32_t m_firstPassingTime = 0, m_passingTimeCount = 0;
};

struct NetexData
{
  NetexInterned<NetexStopPoint> m_stopPoints;
  NetexInterned<NetexStopPlace> m_stopPlaces;
  NetexInterned<NetexLine> m_lines;
  NetexInterned<std::string> m_displays;
  NetexInterned<NetexPattern> m_patterns;
  NetexInterned<NetexPointInPattern> m_points;
  NetexInterned<NetexPeriod> m_periods;
  NetexInterned<NetexDayType> m_dayTypes;
  std::vector<NetexJourney> m_journeys;
  // Hundreds of thousands in a national feed, hence one array and 12 bytes each.
  std::vector<NetexPassingTime> m_passingTimes;
  std::string m_operatorName, m_timezone;
  // The latest of the files.
  std::optional<Date> m_published;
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
    NetexTag const tag = ToNetexTag(name);
    m_path.push_back(tag);
    m_text.clear();
    switch (tag)
    {
    case NetexTag::ScheduledStopPoint: m_stopPoint = kNetexNone; break;
    case NetexTag::StopPlace: m_stopPlace = kNetexNone; break;
    case NetexTag::Line: m_line = kNetexNone; break;
    case NetexTag::DestinationDisplay: m_display = kNetexNone; break;
    case NetexTag::JourneyPattern: m_pattern = kNetexNone; break;
    case NetexTag::OperatingPeriod: m_period = kNetexNone; break;
    case NetexTag::DayType: m_dayType = kNetexNone; break;
    case NetexTag::StopPointInJourneyPattern:
      m_point = m_refA = kNetexNone;
      m_call = {};
      break;
    case NetexTag::PassengerStopAssignment: m_refA = m_refB = kNetexNone; break;
    case NetexTag::DayTypeAssignment:
      m_refB = kNetexNone;
      m_assignment = {};
      break;
    case NetexTag::ServiceJourney:
      m_data.m_journeys.emplace_back();
      m_data.m_journeys.back().m_firstPassingTime = static_cast<uint32_t>(m_data.m_passingTimes.size());
      break;
    case NetexTag::TimetabledPassingTime: m_passing = {}; break;
    default: break;
    }
    return true;
  }

  void AddAttr(std::string_view key, std::string_view value)
  {
    NetexTag const tag = m_path.back();
    if (key == "id")
      OnId(tag, value);
    else if (key == "ref")
      OnRef(tag, value);
  }

  void CharData(std::string & data) { m_text.swap(data); }

  void Pop(std::string_view)
  {
    NetexTag const tag = m_path.back();
    OnEnd(tag);
    m_path.pop_back();
    m_text.clear();
  }

private:
  struct PendingPassingTime
  {
    uint32_t m_point = kNetexNone;
    std::optional<uint32_t> m_arrivalSec, m_departureSec;
    uint32_t m_arrivalDayOffset = 0, m_departureDayOffset = 0;
  };

  // |levels| above the current element.
  NetexTag Parent(size_t levels = 1) const
  {
    return m_path.size() > levels ? m_path[m_path.size() - 1 - levels] : NetexTag::Other;
  }

  NetexJourney * Journey() { return m_data.m_journeys.empty() ? nullptr : &m_data.m_journeys.back(); }

  void OnId(NetexTag tag, std::string_view id)
  {
    switch (tag)
    {
    case NetexTag::ScheduledStopPoint: m_stopPoint = m_data.m_stopPoints.Intern(id); break;
    case NetexTag::StopPlace: m_stopPlace = m_data.m_stopPlaces.Intern(id); break;
    case NetexTag::Line:
      m_line = m_data.m_lines.Intern(id);
      m_data.m_lines[m_line].m_defined = true;
      break;
    case NetexTag::DestinationDisplay: m_display = m_data.m_displays.Intern(id); break;
    case NetexTag::JourneyPattern: m_pattern = m_data.m_patterns.Intern(id); break;
    case NetexTag::StopPointInJourneyPattern: m_point = m_data.m_points.Intern(id); break;
    case NetexTag::OperatingPeriod: m_period = m_data.m_periods.Intern(id); break;
    case NetexTag::DayType: m_dayType = m_data.m_dayTypes.Intern(id); break;
    case NetexTag::ServiceJourney: Journey()->m_id = id; break;
    default: break;
    }
  }

  void OnRef(NetexTag tag, std::string_view ref)
  {
    NetexTag const parent = Parent();
    switch (tag)
    {
    case NetexTag::ScheduledStopPointRef:
      if (parent == NetexTag::StopPointInJourneyPattern || parent == NetexTag::PassengerStopAssignment)
        m_refA = m_data.m_stopPoints.Intern(ref);
      break;
    case NetexTag::StopPlaceRef:
      if (parent == NetexTag::PassengerStopAssignment)
        m_refB = m_data.m_stopPlaces.Intern(ref);
      break;
    case NetexTag::OperatingPeriodRef:
      if (parent == NetexTag::DayTypeAssignment)
        m_assignment.m_period = m_data.m_periods.Intern(ref);
      break;
    case NetexTag::DayTypeRef:
      if (parent == NetexTag::DayTypeAssignment)
        m_refB = m_data.m_dayTypes.Intern(ref);
      else if (Parent(2) == NetexTag::ServiceJourney)
        Journey()->m_dayTypes.push_back(m_data.m_dayTypes.Intern(ref));
      break;
    case NetexTag::DestinationDisplayRef:
      if (parent == NetexTag::JourneyPattern && m_pattern != kNetexNone)
      {
        m_data.m_patterns[m_pattern].m_display = m_data.m_displays.Intern(ref);
      }
      // The Nordic profile names the display on the points, from the first one on.
      else if (parent == NetexTag::StopPointInJourneyPattern && Parent(3) == NetexTag::JourneyPattern &&
               m_pattern != kNetexNone && m_data.m_patterns[m_pattern].m_display == kNetexNone)
      {
        m_data.m_patterns[m_pattern].m_display = m_data.m_displays.Intern(ref);
      }
      else if (parent == NetexTag::ServiceJourney)
        Journey()->m_display = m_data.m_displays.Intern(ref);
      break;
    case NetexTag::JourneyPatternRef:
      if (parent == NetexTag::ServiceJourney)
        Journey()->m_pattern = m_data.m_patterns.Intern(ref);
      break;
    case NetexTag::LineRef:
      if (parent == NetexTag::ServiceJourney)
        Journey()->m_line = m_data.m_lines.Intern(ref);
      break;
    case NetexTag::PointInJourneyPatternRef:
      if (parent == NetexTag::TimetabledPassingTime)
        m_passing.m_point = m_data.m_points.Intern(ref);
      break;
    default: break;
    }
  }

  void OnEnd(NetexTag tag)
  {
    NetexTag const parent = Parent();
    std::string_view text = m_text;
    strings::Trim(text);
    switch (tag)
    {
    case NetexTag::Name:
      if (parent == NetexTag::ScheduledStopPoint && m_stopPoint != kNetexNone)
        m_data.m_stopPoints[m_stopPoint].m_name = text;
      else if (parent == NetexTag::StopPlace && m_stopPlace != kNetexNone)
        m_data.m_stopPlaces[m_stopPlace].m_name = text;
      else if (parent == NetexTag::Line && m_line != kNetexNone)
        m_data.m_lines[m_line].m_name = text;
      else if (parent == NetexTag::Operator && m_data.m_operatorName.empty())
        m_data.m_operatorName = text;
      break;
    case NetexTag::PublicCode:
      if (parent == NetexTag::Line && m_line != kNetexNone)
        m_data.m_lines[m_line].m_code = text;
      break;
    case NetexTag::TransportMode:
      if (parent == NetexTag::Line && m_line != kNetexNone)
        m_data.m_lines[m_line].m_type = RouteTypeOfNetexMode(text);
      else if (parent == NetexTag::ServiceJourney)
        Journey()->m_type = RouteTypeOfNetexMode(text);
      break;
    case NetexTag::FrontText:
      if (parent == NetexTag::DestinationDisplay && m_display != kNetexNone)
        m_data.m_displays[m_display] = text;
      break;
    case NetexTag::Longitude:
    case NetexTag::Latitude:
      if (NetexPosition * pos = CurrentPosition())
      {
        double value;
        if (strings::to_double(text, value))
          (tag == NetexTag::Latitude ? pos->m_lat : pos->m_lon) = value;
      }
      break;
    case NetexTag::PublicationTimestamp:
      if (parent == NetexTag::PublicationDelivery)
        if (auto const date = ParseNetexDate(text); date && (!m_data.m_published || *date > *m_data.m_published))
          m_data.m_published = date;
      break;
    case NetexTag::TimeZone:
      if ((parent == NetexTag::Locale || parent == NetexTag::DefaultLocale) && m_data.m_timezone.empty())
        m_data.m_timezone = text;
      break;
    case NetexTag::FromDate:
      if (parent == NetexTag::OperatingPeriod && m_period != kNetexNone)
        m_data.m_periods[m_period].m_from = ParseNetexDate(text);
      break;
    case NetexTag::ToDate:
      if (parent == NetexTag::OperatingPeriod && m_period != kNetexNone)
        m_data.m_periods[m_period].m_to = ParseNetexDate(text);
      break;
    case NetexTag::ValidDayBits:
      if (parent == NetexTag::OperatingPeriod && m_period != kNetexNone)
        m_data.m_periods[m_period].m_dayBits = text;
      break;
    case NetexTag::DaysOfWeek:
      // DayType/properties/PropertyOfDay/DaysOfWeek; a day type may hold several properties.
      if (parent == NetexTag::PropertyOfDay && Parent(3) == NetexTag::DayType && m_dayType != kNetexNone)
      {
        auto & days = m_data.m_dayTypes[m_dayType].m_daysOfWeek;
        days = days.value_or(0) | ParseNetexDaysOfWeek(text);
      }
      break;
    case NetexTag::Date:
      if (parent == NetexTag::DayTypeAssignment)
        m_assignment.m_date = ParseNetexDate(text);
      break;
    case NetexTag::IsAvailable:
      if (parent == NetexTag::DayTypeAssignment)
        m_assignment.m_available = !IsNetexFalse(text);
      break;
    case NetexTag::ForAlighting:
      if (parent == NetexTag::StopPointInJourneyPattern)
        m_call.m_noDropOff = IsNetexFalse(text);
      break;
    case NetexTag::ForBoarding:
      if (parent == NetexTag::StopPointInJourneyPattern)
        m_call.m_noPickup = IsNetexFalse(text);
      break;
    case NetexTag::StopPointInJourneyPattern:
      if (m_point != kNetexNone)
      {
        auto & point = m_data.m_points[m_point];
        point.m_stopPoint = m_refA;
        if (Parent(2) == NetexTag::JourneyPattern && m_pattern != kNetexNone)
        {
          point.m_pattern = m_pattern;
          m_call.m_point = m_point;
          m_data.m_patterns[m_pattern].m_calls.push_back(m_call);
        }
      }
      m_refA = kNetexNone;
      break;
    case NetexTag::PassengerStopAssignment:
      if (m_refA != kNetexNone && m_refB != kNetexNone)
        m_data.m_stopPoints[m_refA].m_stopPlace = m_refB;
      break;
    case NetexTag::DayTypeAssignment:
      if (m_refB != kNetexNone && (m_assignment.m_period != kNetexNone || m_assignment.m_date))
        m_data.m_dayTypes[m_refB].m_assignments.push_back(m_assignment);
      break;
    case NetexTag::ServiceAlteration:
      if (parent == NetexTag::ServiceJourney)
        Journey()->m_cancelled = text == "cancellation";
      break;
    case NetexTag::ArrivalTime:
      if (parent == NetexTag::TimetabledPassingTime)
        m_passing.m_arrivalSec = ParseNetexTime(text);
      break;
    case NetexTag::DepartureTime:
      if (parent == NetexTag::TimetabledPassingTime)
        m_passing.m_departureSec = ParseNetexTime(text);
      break;
    case NetexTag::ArrivalDayOffset:
      if (parent == NetexTag::TimetabledPassingTime && !strings::to_uint(text, m_passing.m_arrivalDayOffset))
        m_passing.m_arrivalDayOffset = 0;
      break;
    case NetexTag::DepartureDayOffset:
      if (parent == NetexTag::TimetabledPassingTime && !strings::to_uint(text, m_passing.m_departureDayOffset))
        m_passing.m_departureDayOffset = 0;
      break;
    case NetexTag::TimetabledPassingTime:
      if (Parent(2) == NetexTag::ServiceJourney)
        EndPassingTime();
      break;
    default: break;
    }
  }

  // Where the Location being read belongs, nullptr if nowhere of interest.
  NetexPosition * CurrentPosition()
  {
    if (Parent() != NetexTag::Location)
      return nullptr;
    if (Parent(2) == NetexTag::ScheduledStopPoint && m_stopPoint != kNetexNone)
      return &m_data.m_stopPoints[m_stopPoint].m_pos;
    if (Parent(2) == NetexTag::Centroid && Parent(3) == NetexTag::StopPlace && m_stopPlace != kNetexNone)
      return &m_data.m_stopPlaces[m_stopPlace].m_pos;
    return nullptr;
  }

  void EndPassingTime()
  {
    auto & journey = *Journey();
    // Counted even when it holds no time, so that the journey is known to have lost a stop.
    ++journey.m_passingTimeCount;
    NetexPassingTime passing{m_passing.m_point, kNetexNone, kNetexNone};
    // An offset comes with its own time only: the terminus has an arrival and no departure.
    if (m_passing.m_arrivalSec)
      passing.m_arrivalSec = *m_passing.m_arrivalSec + m_passing.m_arrivalDayOffset * kNetexDaySec;
    if (m_passing.m_departureSec)
      passing.m_departureSec = *m_passing.m_departureSec + m_passing.m_departureDayOffset * kNetexDaySec;
    if (passing.m_arrivalSec == kNetexNone)
      passing.m_arrivalSec = passing.m_departureSec;
    if (passing.m_departureSec == kNetexNone)
      passing.m_departureSec = passing.m_arrivalSec;
    m_data.m_passingTimes.push_back(passing);
  }

  NetexData & m_data;
  std::vector<NetexTag> m_path;
  std::string m_text;
  // The object being read, of each kind that has children to collect; kNetexNone when it has no id.
  uint32_t m_stopPoint = kNetexNone, m_stopPlace = kNetexNone, m_line = kNetexNone, m_display = kNetexNone,
           m_pattern = kNetexNone, m_point = kNetexNone, m_period = kNetexNone, m_dayType = kNetexNone;
  // The two references of a stop assignment, the stop point of a point in a pattern (A), the day type of a
  // day type assignment (B).
  uint32_t m_refA = kNetexNone, m_refB = kNetexNone;
  NetexCall m_call;
  NetexDayAssignment m_assignment;
  PendingPassingTime m_passing;
};

struct NetexParseError
{
  std::string m_message;
};

// Empty if |file| is well-formed, else where it is not.
std::string ParseNetexFile(NetexSource & source, std::string const & file, NetexReader & reader)
{
  // A source may hand over a whole file as one block, and the parser copies what it is given.
  size_t constexpr kChunkSize = 64 * 1024;

  reader.StartFile();
  XmlParser<NetexReader> parser(reader, true /* enableCharHandler */);
  auto const errorMessage = [&]
  {
    std::string message = parser.GetErrorMessage();
    return message.empty() ? std::string("XML parser out of memory") : message;
  };

  try
  {
    // The error is thrown through the source to stop it: a zip member would otherwise be inflated to its end.
    source.Read(file, [&](char const * data, size_t size)
    {
      while (size != 0)
      {
        int const chunk = static_cast<int>(std::min(size, kChunkSize));
        void * buffer = parser.GetBuffer(chunk);
        if (!buffer)
          throw NetexParseError{errorMessage()};
        memcpy(buffer, data, chunk);
        if (parser.ParseBuffer(chunk, false /* isFinal */) == XML_STATUS_ERROR)
          throw NetexParseError{errorMessage()};
        data += chunk;
        size -= chunk;
      }
    });
  }
  catch (NetexParseError const & e)
  {
    return e.m_message;
  }
  if (parser.ParseBuffer(0, true /* isFinal */) == XML_STATUS_ERROR)
    return errorMessage();
  return {};
}

// Any character outside ASCII counts as one.
bool IsPartOfAWord(char c)
{
  return static_cast<unsigned char>(c) >= 0x80 || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
         (c >= 'a' && c <= 'z');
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
      if (auto const error = ParseNetexFile(m_source, file, reader); !error.empty())
        return Fail(ImportReport::Status::InvalidXml, file + ": " + error);

    m_builder.SetAgency(m_data.m_operatorName, m_data.m_timezone);
    AddStops();
    ForgetPlaceholderNames();
    NameUnknownModes();
    for (auto const & journey : m_data.m_journeys)
      if (!AddTrip(journey))
        ++m_report.m_skippedTrips;

    Timetable tt = m_builder.Build();
    if (tt.PatternCount() != 0)
      out = std::move(tt);
    else if (m_firstStopWithoutPosition != kNetexNone)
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
      NetexStopPlace const * place =
          point.m_stopPlace == kNetexNone ? nullptr : &m_data.m_stopPlaces[point.m_stopPlace];
      auto pos = point.m_pos.Get();
      if (!pos && place)
        pos = place->m_pos.Get();
      if (!pos)
        continue;
      m_stopNames[i] = point.m_name.empty() && place ? place->m_name : point.m_name;
      m_stops[i] = m_builder.AddStop({stopPoints.Id(i), m_stopNames[i], *pos, kInvalidIdx});
    }
  }

  // A name such as "-" is not one. When lines of unknown mode without a name also share a code, it is not one either.
  void ForgetPlaceholderNames()
  {
    std::unordered_map<std::string, std::vector<NetexLine *>> unknown;
    for (uint32_t i = 0; i < m_data.m_lines.Size(); ++i)
    {
      auto & line = m_data.m_lines[i];
      if (line.m_name.empty() || std::ranges::any_of(line.m_name, IsPartOfAWord))
        continue;
      line.m_name.clear();
      if (!line.m_type)
        unknown[line.m_code].push_back(&line);
    }
    for (auto const & [code, lines] : unknown)
      if (lines.size() > 1)
        for (auto * line : lines)
          line->m_code.clear();
  }

  // A line of unknown mode takes the mode of the first journey that runs on it, so that it is not filed
  // under buses when it is a train.
  void NameUnknownModes()
  {
    for (auto const & journey : m_data.m_journeys)
    {
      if (journey.m_cancelled || journey.m_line == kNetexNone || !journey.m_type)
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
      route.m_type = line.m_type.value_or(kNetexDefaultRouteType);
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
      if (assignment.m_period != kNetexNone)
        AddDaysOfPeriod(m_data.m_periods[assignment.m_period], dayType.m_daysOfWeek.value_or(kNetexEveryDay), days);
    }
    std::ranges::sort(unavailable);
    std::erase_if(available, [&](int32_t day) { return std::ranges::binary_search(unavailable, day); });
    return available;
  }

  void AddDaysOfPeriod(NetexPeriod const & period, uint8_t daysOfWeek, std::vector<int32_t> & days) const
  {
    if (!period.m_from)
      return;
    auto const add = [&](int32_t day)
    {
      if (daysOfWeek & (1 << Date::FromDays(day).Weekday()))
        days.push_back(day);
    };

    int32_t const from = period.m_from->ToDays();
    if (!period.m_dayBits.empty())
    {
      for (size_t i = 0; i < period.m_dayBits.size(); ++i)
        if (period.m_dayBits[i] == '1')
          add(from + static_cast<int32_t>(i));
      return;
    }

    int32_t first = from;
    int32_t last = from + kNetexMaxPeriodDays - 1;
    if (m_data.m_published)
    {
      int32_t const published = m_data.m_published->ToDays();
      first = std::max(from, published - kNetexDaysBeforePublication);
      last = published + kNetexMaxPeriodDays - 1;
    }
    if (period.m_to)
      last = std::min(last, period.m_to->ToDays());
    for (int32_t day = first; day <= last; ++day)
      add(day);
  }

  // The call of the pattern that the passing time |idx| of |journey| is about: the n-th use of a point by the
  // journey is its n-th use by the pattern. nullptr if the pattern has no such call.
  NetexCall const * FindCall(NetexJourney const & journey, uint32_t idx)
  {
    auto const passings = std::span(m_data.m_passingTimes).subspan(journey.m_firstPassingTime, idx + 1);
    uint32_t const point = passings.back().m_point;
    // A journey may name no pattern, or one that the feed does not define.
    uint32_t pattern = journey.m_pattern;
    if (pattern == kNetexNone || m_data.m_patterns[pattern].m_calls.empty())
      pattern = m_data.m_points[point].m_pattern;
    if (pattern == kNetexNone)
      return nullptr;

    auto left = std::ranges::count(passings, point, &NetexPassingTime::m_point);
    for (auto const & call : m_data.m_patterns[pattern].m_calls)
      if (call.m_point == point && --left == 0)
        return &call;
    return nullptr;
  }

  // false if the journey makes no trip.
  bool AddTrip(NetexJourney const & journey)
  {
    if (journey.m_cancelled || journey.m_line == kNetexNone || !m_data.m_lines[journey.m_line].m_defined ||
        journey.m_dayTypes.empty())
    {
      return false;
    }

    // In the order of the document: a pattern that calls twice at a stop may give both calls the same id, so
    // the order written on the points of the pattern cannot sort them.
    std::vector<StopTime> stopTimes;
    stopTimes.reserve(journey.m_passingTimeCount);
    uint32_t lastStopPoint = kNetexNone;
    for (uint32_t i = 0; i < journey.m_passingTimeCount; ++i)
    {
      auto const & passing = m_data.m_passingTimes[journey.m_firstPassingTime + i];
      uint32_t const stopPoint =
          passing.m_point == kNetexNone ? kNetexNone : m_data.m_points[passing.m_point].m_stopPoint;
      StopIdx const stop = stopPoint == kNetexNone ? kInvalidIdx : m_stops[stopPoint];
      if (stop == kInvalidIdx || passing.m_arrivalSec == kNetexNone)
      {
        if (stopPoint != kNetexNone && stop == kInvalidIdx && m_firstStopWithoutPosition == kNetexNone)
          m_firstStopWithoutPosition = stopPoint;
        ++m_report.m_skippedStopTimes;
        continue;
      }
      if (passing.m_departureSec < passing.m_arrivalSec ||
          (!stopTimes.empty() && passing.m_arrivalSec < stopTimes.back().m_departureSec))
      {
        return false;
      }
      auto const * call = FindCall(journey, i);
      stopTimes.push_back({.m_stop = stop,
                           .m_arrivalSec = passing.m_arrivalSec,
                           .m_departureSec = passing.m_departureSec,
                           .m_noPickup = call && call->m_noPickup,
                           .m_noDropOff = call && call->m_noDropOff});
      lastStopPoint = stopPoint;
    }
    if (stopTimes.size() < 2)
      return false;

    uint32_t display = journey.m_display;
    if (display == kNetexNone && journey.m_pattern != kNetexNone)
      display = m_data.m_patterns[journey.m_pattern].m_display;
    std::string headsign = display == kNetexNone ? std::string() : m_data.m_displays[display];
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
  uint32_t m_firstStopWithoutPosition = kNetexNone;
};

class NetexUnzippedBlocks : public ZipFileReader::Delegate
{
public:
  explicit NetexUnzippedBlocks(std::function<void(char const *, size_t)> const & onBlock) : m_onBlock(onBlock) {}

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
  NetexUnzippedBlocks delegate(onBlock);
  ZipFileReader::UnzipFile(m_zipPath, file, delegate);
}

ImportReport ImportNetex(NetexSource & source, Timetable & out)
{
  return NetexImporter(source).Run(out);
}
}  // namespace timetable
