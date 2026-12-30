#pragma once

#include "timetable/date.hpp"
#include "timetable/departures.hpp"
#include "timetable/local_time.hpp"
#include "timetable/realtime.hpp"
#include "timetable/timetable.hpp"

#include "base/macros.hpp"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace timetable
{
struct BoardAlert
{
  enum class Scope : uint8_t
  {
    Stop,
    Line,
    Network
  };
  std::string m_networkId;
  Scope m_scope = Scope::Network;
  std::string m_title, m_text;
};

std::string DebugPrint(BoardAlert::Scope scope);

// Those of one or several networks, for the user to read: the most precise scope first, one per title and text.
void ArrangeAlerts(std::vector<BoardAlert> & alerts);

// A trip departing on the board.
struct BoardTrip
{
  Date m_serviceDate;
  PatternIdx m_pattern;
  uint32_t m_tripInPattern;
};

// A decoded feed with the lookups the board needs. Immutable; built off the gui thread.
class RealtimeIndex
{
public:
  // |fetchedAtUtc| stands in for a header timestamp that is missing or later than it.
  RealtimeIndex(RtFeed feed, int64_t fetchedAtUtc);

  int64_t TimestampUtc() const { return m_timestampUtc; }
  RtFeed const & Feed() const { return m_feed; }
  // By exact id, else by technical id when it names one journey only.
  std::vector<RtTripUpdate const *> TripsById(std::string_view tripId) const;

  struct Call
  {
    RtTripUpdate const * m_trip;
    RtStopUpdate const * m_stop;
  };
  // Calls at the stops with the technical id of |stopId| whose aimed time falls in the minute of |aimedUtc|.
  std::vector<Call> CallsAt(std::string_view stopId, int64_t aimedUtc) const;
  // False for a feed without aimed times, which CallsAt cannot serve.
  bool HasCalls() const { return !m_calls.empty(); }

private:
  struct IndexedCall
  {
    std::string_view m_stop;
    int64_t m_minute;
    Call m_call;
  };

  // The keys and the pointers below point into m_feed.
  DISALLOW_COPY_AND_MOVE(RealtimeIndex);

  RtFeed const m_feed;
  int64_t const m_timestampUtc;
  std::unordered_map<std::string_view, std::vector<RtTripUpdate const *>> m_byId, m_byTechnicalId;
  // Sorted by technical stop id, then minute.
  std::vector<IndexedCall> m_calls;
};

// What the ids of a feed name in a timetable. It reads all the stops, lines and trips: built once per timetable.
class TimetableIds
{
public:
  // |tt| must outlive the object.
  explicit TimetableIds(Timetable const & tt);

  // Several trips have this id (GTFS frequencies.txt).
  bool IsSharedTripId(std::string_view tripId) const { return m_sharedTripIds.contains(tripId); }
  bool IsRouteId(std::string_view id) const { return m_routeIds.contains(id); }
  // Whether |ref| is the id of the object or, when it is the id of no other, has its technical id. A technical id that
  // two stops, two stations, two lines or two trips have, such as the name of a network at the end of every id, names
  // none of them. A stop and a station may have the same.
  bool NamesStop(std::string_view ref, StopIdx stop) const;
  bool NamesRoute(std::string_view ref, RouteIdx route) const;
  // |id| is that of a trip, or a name that the feed gives to the journey matched to it.
  bool NamesTrip(std::string_view ref, std::string_view id) const;
  // Whether |ref| names a trip, or one of several with the same technical id, and does not name the one with |id|. The
  // technical id is enough: |ref| is not always the id of the trip as the timetable writes it.
  bool NamesAnotherTripThan(std::string_view id, std::string_view ref) const;

private:
  void ReadStops();
  void ReadRoutes();
  void ReadTrips();

  Timetable const & m_tt;
  // Sorted. Not a set, which takes three times the memory: a timetable may have several hundred thousand trips.
  std::vector<std::string_view> m_tripTechnicalIds;
  // What two trips have.
  std::unordered_set<std::string_view> m_sharedTripIds, m_sharedTripTechnicalIds;
  std::unordered_set<std::string_view> m_routeIds;
  // By index: another object of the same kind has the same technical id.
  std::vector<bool> m_isStopShared, m_isRouteShared;
  // Ids of the stops and stations that have the same technical id as one of the other kind.
  std::unordered_set<std::string_view> m_stopAndStationIds;
};

class NetworkRealtime : public RealtimeLookup
{
public:
  // |tt|, |ids| must outlive the object. |feeds| may be empty.
  NetworkRealtime(Timetable const & tt, TimetableIds const & ids,
                  std::vector<std::shared_ptr<RealtimeIndex const>> feeds, int64_t nowUtc, UtcOffsetFn offset);

  RtPassage Find(Date serviceDate, PatternIdx pattern, uint32_t tripInPattern, uint32_t pos) const override;
  // The journey matched to a trip, to resolve alerts that name journeys. nullptr when none.
  RtTripUpdate const * MatchedTrip(Date serviceDate, PatternIdx pattern, uint32_t tripInPattern) const;
  // Alerts in force at the |nowUtc| of the constructor that concern |stops|, the lines of |modes| that call there, or
  // the trips of |shown|, each with the most precise scope that holds. In feed order; m_networkId is left empty.
  std::vector<BoardAlert> Alerts(std::vector<StopIdx> const & stops, Modes modes, std::vector<BoardTrip> const & shown,
                                 std::string_view lang) const;
  // The same for |routes| instead of the lines that call at |stops|. The stops, routes and trips must be those of the
  // timetable of this object: a journey over several networks has to be split.
  std::vector<BoardAlert> AlertsFor(std::vector<StopIdx> const & stops, std::vector<RouteIdx> const & routes,
                                    std::vector<BoardTrip> const & shown, std::string_view lang) const;

  // How many trips were looked for in the feeds, the cached answers left out.
  size_t MatchSearchesForTesting() const { return m_searches; }

private:
  struct Match
  {
    RtTripUpdate const * m_trip = nullptr;
    // One per position of the pattern; empty without m_trip.
    std::vector<RtPassage> m_passages;
  };

  Match const & MatchOf(Date serviceDate, PatternIdx pattern, uint32_t tripInPattern) const;
  int64_t DayStartUtc(Date serviceDate) const;
  std::vector<RealtimeIndex::Call> CallsAt(RealtimeIndex const & feed, StopIdx stop, int64_t aimedUtc) const;
  bool IsNearestServiceDay(Date serviceDate, Trip const & trip, std::span<PatternStop const> pattern,
                           RtTripUpdate const & update) const;
  RtTripUpdate const * MatchById(Date serviceDate, Trip const & trip, std::span<PatternStop const> pattern) const;
  RtTripUpdate const * MatchByCalls(Date serviceDate, Trip const & trip, std::span<PatternStop const> pattern) const;
  // Whether |ref|, from an alert, names the |journey| matched to a trip.
  bool NamesJourney(std::string_view ref, RtTripUpdate const & journey) const;
  bool Holds(RtSelector const & selector, std::vector<StopIdx> const & stops, std::vector<RouteIdx> const & routes,
             std::vector<BoardTrip> const & shown) const;
  std::vector<RtPassage> Passages(Date serviceDate, Trip const & trip, std::span<PatternStop const> pattern,
                                  RtTripUpdate const & update) const;

  Timetable const & m_tt;
  TimetableIds const & m_ids;
  // Newest first.
  std::vector<std::shared_ptr<RealtimeIndex const>> m_feeds;
  int64_t const m_nowUtc;
  UtcOffsetFn const m_offset;
  Date m_today;
  // Built and read on one thread, the one that builds the board: no lock.
  mutable std::map<std::tuple<int32_t, PatternIdx, uint32_t>, Match> m_matches;
  mutable std::map<int32_t, int64_t> m_dayStartUtc;
  mutable size_t m_searches = 0;
};
}  // namespace timetable
