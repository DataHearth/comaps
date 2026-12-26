#include "timetable/realtime_matcher.hpp"

#include "base/assert.hpp"
#include "base/checked_cast.hpp"
#include "base/string_utils.hpp"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <utility>

namespace timetable
{
namespace
{
int64_t constexpr kMinuteSec = 60;

// Position in |pattern| of each stop of |update|, kInvalidIdx for a stop that is not on it.
std::vector<uint32_t> AttachStops(Timetable const & tt, std::span<PatternStop const> pattern,
                                  RtTripUpdate const & update)
{
  auto const size = static_cast<uint32_t>(pattern.size());

  // stop_sequence is any increasing number in GTFS: it is a position only when every one of the update fits positions
  // counted from 0 or from 1, and one of the two only.
  bool hasSequence = false;
  bool fits[2] = {true, true};
  for (RtStopUpdate const & stop : update.m_stops)
  {
    if (!stop.m_stopSequence)
      continue;
    hasSequence = true;
    for (uint32_t const base : {0u, 1u})
    {
      uint32_t const sequence = *stop.m_stopSequence;
      if (sequence < base || sequence - base >= size)
        fits[base] = false;
      else if (!stop.m_stopId.empty() && !SameRef(stop.m_stopId, tt.StopId(pattern[sequence - base].m_stop)))
        fits[base] = false;
    }
  }
  std::optional<uint32_t> sequenceBase;
  if (hasSequence && fits[0] != fits[1])
    sequenceBase = fits[0] ? 0 : 1;

  std::vector<uint32_t> positions(update.m_stops.size(), kInvalidIdx);
  // A pattern may call twice at a stop: each update takes the first position that the previous ones left ahead.
  uint32_t next = 0;
  for (size_t i = 0; i < update.m_stops.size(); ++i)
  {
    RtStopUpdate const & stop = update.m_stops[i];
    uint32_t pos = kInvalidIdx;
    if (!stop.m_stopId.empty())
    {
      for (uint32_t q = next; q < size && pos == kInvalidIdx; ++q)
        if (SameRef(stop.m_stopId, tt.StopId(pattern[q].m_stop)))
          pos = q;
    }
    else if (stop.m_stopSequence && sequenceBase && *stop.m_stopSequence - *sequenceBase >= next)
    {
      pos = *stop.m_stopSequence - *sequenceBase;
    }
    if (pos == kInvalidIdx)
      continue;
    positions[i] = pos;
    next = pos + 1;
  }
  return positions;
}

// |a| - |b|, wrapping around: a feed may give any number for a time.
int64_t WrappingDifference(int64_t a, int64_t b)
{
  return static_cast<int64_t>(static_cast<uint64_t>(a) - static_cast<uint64_t>(b));
}

// Estimated minus scheduled departure at a stop, nullopt when the feed gives no time for it.
std::optional<int32_t> DepartureDelayAt(RtStopUpdate const & stop, int64_t scheduledUtc)
{
  if (stop.m_expectedUtc == 0)
    return stop.m_delaySec;
  return static_cast<int32_t>(
      WrappingDifference(stop.m_expectedUtc, stop.m_aimedUtc != 0 ? stop.m_aimedUtc : scheduledUtc));
}

// The same for the arrival, nullopt also when the time given cannot be one.
std::optional<int32_t> ArrivalDelayAt(RtStopUpdate const & stop, int64_t scheduledUtc)
{
  if (stop.m_arrivalExpectedUtc == 0)
    return stop.m_arrivalDelaySec;
  int64_t const delay = WrappingDifference(stop.m_arrivalExpectedUtc,
                                           stop.m_arrivalAimedUtc != 0 ? stop.m_arrivalAimedUtc : scheduledUtc);
  if (!base::IsCastValid<int32_t>(delay))
    return {};
  return static_cast<int32_t>(delay);
}

struct ScheduledStop
{
  int64_t m_arrivalMinute, m_departureMinute;
};

// A feed holds a part of the journeys only: the one call found at a stop in the minute of a trip may belong to another
// line that leaves at the same time, while the trip itself is not in the feed. The journey is the trip when most of
// its calls are stops of the trip at their scheduled minute, or most stops of the trip when the journey goes on
// further than the installed trip does.
bool RunsLike(Timetable const & tt, std::span<PatternStop const> pattern, std::vector<ScheduledStop> const & schedule,
              RtTripUpdate const & journey)
{
  size_t timed = 0, agreeing = 0;
  auto const positions = AttachStops(tt, pattern, journey);
  for (size_t i = 0; i < positions.size(); ++i)
  {
    int64_t const aimedUtc = journey.m_stops[i].m_aimedUtc;
    if (aimedUtc == 0)
      continue;
    ++timed;
    if (positions[i] == kInvalidIdx)
      continue;
    int64_t const minute = aimedUtc / kMinuteSec;
    if (minute == schedule[positions[i]].m_arrivalMinute || minute == schedule[positions[i]].m_departureMinute)
      ++agreeing;
  }
  return agreeing * 2 > std::min(timed, pattern.size());
}

bool SameText(std::string const & a, std::string const & b)
{
  return !a.empty() && strings::MakeLowerCase(a) == strings::MakeLowerCase(b);
}

// The one journey of |calls| that can be |trip|, nullptr when none or several can.
RtTripUpdate const * PickJourney(Timetable const & tt, Trip const & trip,
                                 std::vector<RealtimeIndex::Call> const & calls)
{
  std::vector<RtTripUpdate const *> journeys;
  for (auto const & call : calls)
    if (std::ranges::find(journeys, call.m_trip) == journeys.end())
      journeys.push_back(call.m_trip);
  if (journeys.size() == 1)
    return journeys.front();

  Route const & route = tt.Routes()[trip.m_route];
  std::vector<RtTripUpdate const *> ofLine;
  std::ranges::copy_if(journeys, std::back_inserter(ofLine), [&](RtTripUpdate const * journey)
  { return SameText(journey->m_lineName, route.m_shortName) || SameRef(journey->m_routeId, route.m_id); });
  if (ofLine.size() == 1)
    return ofLine.front();
  // A feed that names no line, or names it in its own way, still has the destination to tell journeys apart.
  if (!ofLine.empty())
    journeys = std::move(ofLine);

  std::string const & headsign = tt.Headsign(trip);
  RtTripUpdate const * found = nullptr;
  for (RtTripUpdate const * journey : journeys)
  {
    if (!SameText(journey->m_destination, headsign))
      continue;
    if (found)
      return nullptr;
    found = journey;
  }
  return found;
}
bool InForce(RtAlert const & alert, int64_t nowUtc)
{
  if (alert.m_periods.empty())
    return true;
  return std::ranges::any_of(alert.m_periods, [nowUtc](auto const & period)
  {
    auto const [start, end] = period;
    return (start == 0 || start <= nowUtc) && (end == 0 || nowUtc < end);
  });
}

bool SameLanguage(std::string_view a, std::string_view b)
{
  if (a.size() < 2 || b.size() < 2)
    return false;
  return strings::MakeLowerCase(std::string(a.substr(0, 2))) == strings::MakeLowerCase(std::string(b.substr(0, 2)));
}

std::string Translation(std::vector<RtText> const & texts, std::string_view lang)
{
  RtText const * first = nullptr;
  for (RtText const & text : texts)
  {
    if (text.m_text.empty())
      continue;
    if (SameLanguage(text.m_lang, lang))
      return text.m_text;
    if (!first)
      first = &text;
  }
  return first ? first->m_text : std::string{};
}

BoardAlert::Scope ScopeOf(RtSelector const & selector)
{
  if (!selector.m_stopId.empty())
    return BoardAlert::Scope::Stop;
  if (!selector.m_routeId.empty() || selector.m_routeType >= 0 || !selector.m_tripRefs.empty())
    return BoardAlert::Scope::Line;
  return BoardAlert::Scope::Network;
}

bool SameNonEmptyRef(std::string_view a, std::string_view b)
{
  return !a.empty() && !b.empty() && SameRef(a, b);
}

// Routes of |modes| with a trip that calls at one of |stops|.
std::vector<RouteIdx> RoutesAt(Timetable const & tt, std::vector<StopIdx> const & stops, Modes modes)
{
  std::vector<bool> seen(tt.Routes().size(), false);
  std::vector<RouteIdx> routes;
  for (StopIdx const stop : stops)
  {
    for (StopVisit const & visit : tt.VisitsOf(stop))
    {
      for (Trip const & trip : tt.TripsOf(visit.m_pattern))
      {
        if (seen[trip.m_route])
          continue;
        seen[trip.m_route] = true;
        if (Has(modes, ModeOfRouteType(tt.Routes()[trip.m_route].m_type)))
          routes.push_back(trip.m_route);
      }
    }
  }
  return routes;
}
}  // namespace

std::string DebugPrint(BoardAlert::Scope scope)
{
  switch (scope)
  {
  case BoardAlert::Scope::Stop: return "Stop";
  case BoardAlert::Scope::Line: return "Line";
  case BoardAlert::Scope::Network: return "Network";
  }
  UNREACHABLE();
}

RealtimeIndex::RealtimeIndex(RtFeed feed, int64_t fetchedAtUtc)
  : m_feed(std::move(feed))
  , m_timestampUtc(m_feed.m_timestampUtc != 0 ? m_feed.m_timestampUtc : fetchedAtUtc)
{
  for (RtTripUpdate const & trip : m_feed.m_trips)
  {
    if (!trip.m_tripId.empty())
    {
      m_byId[trip.m_tripId].push_back(&trip);
      if (auto const technical = TechnicalId(trip.m_tripId); !technical.empty())
        m_byTechnicalId[technical].push_back(&trip);
    }
    for (RtStopUpdate const & stop : trip.m_stops)
    {
      auto const technical = TechnicalId(stop.m_stopId);
      if (stop.m_aimedUtc != 0 && !technical.empty())
        m_calls.push_back({technical, stop.m_aimedUtc / kMinuteSec, {&trip, &stop}});
    }
  }
  std::ranges::stable_sort(m_calls, [](IndexedCall const & a, IndexedCall const & b)
  { return std::tie(a.m_stop, a.m_minute) < std::tie(b.m_stop, b.m_minute); });
}

std::vector<RtTripUpdate const *> RealtimeIndex::TripsById(std::string_view tripId) const
{
  if (auto const it = m_byId.find(tripId); it != m_byId.end())
    return it->second;
  auto const it = m_byTechnicalId.find(TechnicalId(tripId));
  if (it != m_byTechnicalId.end() && it->second.size() == 1)
    return it->second;
  return {};
}

std::vector<RealtimeIndex::Call> RealtimeIndex::CallsAt(std::string_view stopId, int64_t aimedUtc) const
{
  std::pair const key(TechnicalId(stopId), aimedUtc / kMinuteSec);
  auto const range = std::ranges::equal_range(
      m_calls, key, {}, [](IndexedCall const & call) { return std::pair(call.m_stop, call.m_minute); });
  std::vector<Call> calls;
  for (IndexedCall const & call : range)
    calls.push_back(call.m_call);
  return calls;
}

SharedTripIds::SharedTripIds(Timetable const & tt)
{
  std::set<std::string_view> seen;
  for (PatternIdx pattern = 0; pattern < tt.PatternCount(); ++pattern)
  {
    for (Trip const & trip : tt.TripsOf(pattern))
    {
      auto const id = tt.TripId(trip);
      if (!seen.insert(id).second)
        m_ids.emplace(id);
    }
  }
}

NetworkRealtime::NetworkRealtime(Timetable const & tt, SharedTripIds const & shared,
                                 std::vector<std::shared_ptr<RealtimeIndex const>> feeds, int64_t nowUtc,
                                 UtcOffsetFn offset)
  : m_tt(tt)
  , m_shared(shared)
  , m_feeds(std::move(feeds))
  , m_nowUtc(nowUtc)
  , m_offset(std::move(offset))
  , m_today(ToLocal(nowUtc, tt.Timezone(), m_offset).m_date)
{
  std::ranges::stable_sort(m_feeds, std::ranges::greater{}, &RealtimeIndex::TimestampUtc);
}

RtPassage NetworkRealtime::Find(Date serviceDate, PatternIdx pattern, uint32_t tripInPattern, uint32_t pos) const
{
  Match const & match = MatchOf(serviceDate, pattern, tripInPattern);
  return pos < match.m_passages.size() ? match.m_passages[pos] : RtPassage{};
}

RtTripUpdate const * NetworkRealtime::MatchedTrip(Date serviceDate, PatternIdx pattern, uint32_t tripInPattern) const
{
  return MatchOf(serviceDate, pattern, tripInPattern).m_trip;
}

NetworkRealtime::Match const & NetworkRealtime::MatchOf(Date serviceDate, PatternIdx pattern,
                                                        uint32_t tripInPattern) const
{
  auto const [it, isNew] = m_matches.try_emplace({serviceDate.ToDays(), pattern, tripInPattern});
  Match & match = it->second;
  if (!isNew || m_feeds.empty())
    return match;

  ++m_searches;
  Trip const & trip = m_tt.TripsOf(pattern)[tripInPattern];
  auto const stops = m_tt.Pattern(pattern);
  match.m_trip = MatchById(serviceDate, trip, stops);
  if (!match.m_trip)
    match.m_trip = MatchByCalls(serviceDate, trip, stops);
  if (match.m_trip)
    match.m_passages = Passages(serviceDate, trip, stops, *match.m_trip);
  return match;
}

std::vector<BoardAlert> NetworkRealtime::Alerts(std::vector<StopIdx> const & stops, Modes modes,
                                                std::vector<BoardTrip> const & shown, std::string_view lang) const
{
  std::vector<BoardAlert> alerts;
  std::optional<std::vector<RouteIdx>> routes;
  for (auto const & feed : m_feeds)
  {
    for (RtAlert const & alert : feed->Feed().m_alerts)
    {
      if (!InForce(alert, m_nowUtc))
        continue;

      std::optional<BoardAlert::Scope> scope;
      if (alert.m_selectors.empty())
        scope = BoardAlert::Scope::Network;
      for (RtSelector const & selector : alert.m_selectors)
      {
        if (!routes && (!selector.m_routeId.empty() || selector.m_routeType >= 0))
          routes = RoutesAt(m_tt, stops, modes);
        if (Holds(selector, stops, routes ? *routes : std::vector<RouteIdx>{}, shown))
          scope = std::min(scope.value_or(BoardAlert::Scope::Network), ScopeOf(selector));
      }
      if (!scope)
        continue;

      BoardAlert out{{}, *scope, Translation(alert.m_title, lang), Translation(alert.m_text, lang)};
      if (out.m_title.empty())
        std::swap(out.m_title, out.m_text);
      if (!out.m_title.empty())
        alerts.push_back(std::move(out));
    }
  }
  return alerts;
}

bool NetworkRealtime::Holds(RtSelector const & selector, std::vector<StopIdx> const & stops,
                            std::vector<RouteIdx> const & routes, std::vector<BoardTrip> const & shown) const
{
  if (!selector.m_stopId.empty())
  {
    bool const atStop = std::ranges::any_of(stops, [&](StopIdx stop)
    {
      StopIdx const parent = m_tt.StopParent(stop);
      return SameRef(selector.m_stopId, m_tt.StopId(stop)) ||
             (parent != kInvalidIdx && SameRef(selector.m_stopId, m_tt.StopId(parent)));
    });
    if (!atStop)
      return false;
  }
  if (!selector.m_routeId.empty() &&
      !std::ranges::any_of(routes, [&](RouteIdx r) { return SameRef(selector.m_routeId, m_tt.Routes()[r].m_id); }))
  {
    return false;
  }
  if (selector.m_routeType >= 0 &&
      !std::ranges::any_of(routes, [&](RouteIdx r) { return m_tt.Routes()[r].m_type == selector.m_routeType; }))
  {
    return false;
  }
  if (!selector.m_tripRefs.empty())
  {
    bool const isShown = std::ranges::any_of(shown, [&](BoardTrip const & trip)
    {
      auto const id = m_tt.TripId(m_tt.TripsOf(trip.m_pattern)[trip.m_tripInPattern]);
      RtTripUpdate const * matched = MatchedTrip(trip.m_serviceDate, trip.m_pattern, trip.m_tripInPattern);
      return std::ranges::any_of(selector.m_tripRefs, [&](std::string const & ref)
      {
        if (SameNonEmptyRef(ref, id))
          return true;
        if (!matched)
          return false;
        return SameNonEmptyRef(ref, matched->m_tripId) ||
               std::ranges::any_of(matched->m_refs, [&](std::string const & r) { return SameNonEmptyRef(ref, r); });
      });
    });
    if (!isShown)
      return false;
  }
  return true;
}

int64_t NetworkRealtime::DayStartUtc(Date serviceDate) const
{
  // The offset may be asked to the system at each call, and a board looks at thousands of trips of the same days.
  auto const [it, isNew] = m_dayStartUtc.try_emplace(serviceDate.ToDays());
  if (isNew)
    it->second = ServiceTimeToUtc(serviceDate, 0, m_tt.Timezone(), m_offset);
  return it->second;
}

bool NetworkRealtime::IsNearestServiceDay(Date serviceDate, Trip const & trip, std::span<PatternStop const> pattern,
                                          RtTripUpdate const & update) const
{
  // The update dates itself by the first absolute time it gives for a stop of the trip; one that gives only delays is
  // taken for the trip running now, or the nearest to it.
  int64_t updateUtc = 0;
  uint32_t updatePos = 0;
  auto const positions = AttachStops(m_tt, pattern, update);
  for (size_t i = 0; i < positions.size() && updateUtc == 0; ++i)
  {
    if (positions[i] == kInvalidIdx)
      continue;
    RtStopUpdate const & stop = update.m_stops[i];
    updateUtc = stop.m_aimedUtc != 0 ? stop.m_aimedUtc : stop.m_expectedUtc;
    updatePos = positions[i];
  }

  int64_t const firstSec = trip.m_startSec;
  int64_t const lastSec = m_tt.DepartureSec(trip, static_cast<uint32_t>(pattern.size() - 1));
  int64_t const scheduledSec = updateUtc != 0 ? m_tt.DepartureSec(trip, updatePos) : 0;

  std::optional<Date> nearest;
  int64_t nearestGap = 0;
  for (int32_t day = m_today.ToDays() - 1; day <= m_today.ToDays() + 1; ++day)
  {
    Date const date = Date::FromDays(day);
    if (!m_tt.IsActive(trip.m_service, date))
      continue;
    int64_t const start = DayStartUtc(date);
    int64_t gap;
    if (updateUtc != 0)
      gap = std::abs(start + scheduledSec - std::max<int64_t>(updateUtc, 0));
    else
      gap = std::max<int64_t>({start + firstSec - m_nowUtc, m_nowUtc - (start + lastSec), 0});
    // On a tie the earlier day wins: a trip is more often late than early.
    if (!nearest || gap < nearestGap)
    {
      nearest = date;
      nearestGap = gap;
    }
  }
  return nearest == serviceDate;
}

RtTripUpdate const * NetworkRealtime::MatchById(Date serviceDate, Trip const & trip,
                                                std::span<PatternStop const> pattern) const
{
  auto const id = m_tt.TripId(trip);
  bool const isShared = m_shared.Contains(id);
  for (auto const & feed : m_feeds)
  {
    for (RtTripUpdate const * update : feed->TripsById(id))
    {
      if (update->m_startDate && *update->m_startDate != serviceDate)
        continue;
      if (isShared && update->m_startSec != trip.m_startSec)
        continue;
      if (!update->m_startDate && !IsNearestServiceDay(serviceDate, trip, pattern, *update))
        continue;
      return update;
    }
  }
  return nullptr;
}

RtTripUpdate const * NetworkRealtime::MatchByCalls(Date serviceDate, Trip const & trip,
                                                   std::span<PatternStop const> pattern) const
{
  std::vector<ScheduledStop> schedule;
  for (auto const & feed : m_feeds)
  {
    if (!feed->HasCalls())
      continue;
    if (schedule.empty())
    {
      auto const profile = m_tt.Profile(trip.m_profile);
      int64_t sec = DayStartUtc(serviceDate) + trip.m_startSec;
      for (uint32_t pos = 0; pos < pattern.size(); ++pos)
      {
        int64_t const arrival = sec + profile[pos].m_travelSec;
        sec = arrival + profile[pos].m_dwellSec;
        schedule.push_back({arrival / kMinuteSec, sec / kMinuteSec});
      }
    }

    for (uint32_t pos = 0; pos < pattern.size(); ++pos)
    {
      auto const stopId = m_tt.StopId(pattern[pos].m_stop);
      // A feed gives the arrival where the journey ends, and may give nothing else anywhere.
      auto calls = feed->CallsAt(stopId, schedule[pos].m_departureMinute * kMinuteSec);
      if (calls.empty() && schedule[pos].m_arrivalMinute != schedule[pos].m_departureMinute)
        calls = feed->CallsAt(stopId, schedule[pos].m_arrivalMinute * kMinuteSec);
      if (calls.empty())
        continue;
      auto const * journey = PickJourney(m_tt, trip, calls);
      if (journey && RunsLike(m_tt, pattern, schedule, *journey))
        return journey;
    }
  }
  return nullptr;
}

std::vector<RtPassage> NetworkRealtime::Passages(Date serviceDate, Trip const & trip,
                                                 std::span<PatternStop const> pattern,
                                                 RtTripUpdate const & update) const
{
  if (update.m_deleted)
    return std::vector<RtPassage>(pattern.size(), RtPassage{true, 0, false, true});
  if (update.m_cancelled)
    return std::vector<RtPassage>(pattern.size(), RtPassage{true, 0, true});

  std::vector<RtStopUpdate const *> stopAt(pattern.size(), nullptr);
  auto const positions = AttachStops(m_tt, pattern, update);
  for (size_t i = 0; i < positions.size(); ++i)
    if (positions[i] != kInvalidIdx)
      stopAt[positions[i]] = &update.m_stops[i];

  std::vector<RtPassage> passages(pattern.size());
  auto const profile = m_tt.Profile(trip.m_profile);
  int64_t scheduledUtc = DayStartUtc(serviceDate) + trip.m_startSec;
  // What the last stop with an answer said, which holds until the next one.
  RtPassage current;
  if (update.m_delaySec)
    current = {true, *update.m_delaySec, false, false, *update.m_delaySec};
  for (uint32_t pos = 0; pos < pattern.size(); ++pos)
  {
    int64_t const scheduledArrivalUtc = scheduledUtc + profile[pos].m_travelSec;
    scheduledUtc = scheduledArrivalUtc + profile[pos].m_dwellSec;
    RtStopUpdate const * stop = stopAt[pos];
    if (!stop)
    {
      passages[pos] = current;
    }
    else if (stop->m_skipped)
    {
      passages[pos] = {true, 0, true};
    }
    else if (stop->m_noData)
    {
      current = {};
    }
    else if (auto const delay = DepartureDelayAt(*stop, scheduledUtc))
    {
      current = {true, *delay, false, false, *delay};
      passages[pos] = current;
      passages[pos].m_arrivalDelaySec = ArrivalDelayAt(*stop, scheduledArrivalUtc).value_or(*delay);
    }
  }
  return passages;
}
}  // namespace timetable
