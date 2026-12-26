#include "timetable/journey_search.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <limits>
#include <span>
#include <string>
#include <tuple>

namespace timetable
{
namespace
{
// Instants are in seconds since the start of the window or of the service day. Times read from a file or a feed are
// brought within kTimeLimit, so that adding a few of them, or walks, does not overflow.
int32_t constexpr kNever = 1 << 30;
int32_t constexpr kTimeLimit = 1 << 26;

// A service day that starts later than this after the window is left out. Otherwise a missed connection in the morning
// would give a journey that waits for the same trip of the next day.
int64_t constexpr kNextDayReachSec = 12 * 3600;

uint32_t ToMinutes(uint32_t sec)
{
  return (sec + 59) / 60;
}

int32_t ToTime(int64_t sec)
{
  return static_cast<int32_t>(std::clamp<int64_t>(sec, -kTimeLimit, kTimeLimit));
}

// A call to book by phone does not count: the search cannot tell whether the trip will stop.
bool CanBoard(PatternStop const & stop)
{
  return !stop.m_noPickup && !stop.m_phonePickup;
}

bool CanAlight(PatternStop const & stop)
{
  return !stop.m_noDropOff && !stop.m_phoneDropOff;
}
}  // namespace

// Trips that run on a service day, at their estimated times, in seconds since m_startUtc.
struct ServiceDay
{
  // Trips of a pattern, none of which overtakes another: the first one that can be boarded at a stop is also the first
  // one everywhere after it.
  struct Line
  {
    PatternIdx m_pattern;
    uint32_t m_stopCount, m_tripCount;
    // In m_trips.
    uint32_t m_tripsBegin;
    // In m_arrivals, trip after trip, and in m_departures, stop after stop.
    uint32_t m_timesBegin;
    // In m_skipped, or kInvalidIdx when the trips call everywhere. All the trips of a line skip the same stops: at a
    // stop that it skips, a trip cannot replace the next one.
    uint32_t m_skippedBegin;
  };

  // Shortest times among the trips of a pattern.
  struct MinStep
  {
    int32_t m_travelSec, m_dwellSec;
  };

  Date m_date;
  int64_t m_startUtc;
  int32_t m_lastDeparture = -kNever;
  // Lines of pattern p are m_lines[m_lineBegin[p] .. m_lineBegin[p + 1]).
  std::vector<Line> m_lines;
  std::vector<uint32_t> m_lineBegin{0};
  std::vector<uint32_t> m_trips;
  std::vector<int32_t> m_arrivals, m_departures;
  std::vector<uint8_t> m_skipped;
  // Steps of pattern p start at m_stepBegin[p]; without meaning when p has no line.
  std::vector<uint32_t> m_stepBegin;
  std::vector<MinStep> m_minSteps;

  std::span<Line const> LinesOf(PatternIdx pattern) const
  {
    return std::span(m_lines).subspan(m_lineBegin[pattern], m_lineBegin[pattern + 1] - m_lineBegin[pattern]);
  }
  int32_t Arrival(Line const & line, uint32_t trip, uint32_t pos) const
  {
    return m_arrivals[line.m_timesBegin + trip * line.m_stopCount + pos];
  }
  // Sorted.
  std::span<int32_t const> Departures(Line const & line, uint32_t pos) const
  {
    return std::span(m_departures).subspan(line.m_timesBegin + pos * line.m_tripCount, line.m_tripCount);
  }
  bool Skips(Line const & line, uint32_t pos) const
  {
    return line.m_skippedBegin != kInvalidIdx && m_skipped[line.m_skippedBegin + pos] != 0;
  }
};

namespace
{
// Sorts the trips of one pattern after another into lines. Its buffers serve for all of them.
class LineBuilder
{
public:
  LineBuilder(JourneySource const & source, ServiceDay & day)
    : m_tt(*source.m_timetable)
    , m_realtime(source.m_realtime)
    , m_day(day)
  {}

  void Add(PatternIdx pattern)
  {
    m_stopCount = static_cast<uint32_t>(m_tt.Pattern(pattern).size());
    m_rows.clear();
    m_arrivals.clear();
    m_departures.clear();
    m_skipped.clear();

    auto const trips = m_tt.TripsOf(pattern);
    for (uint32_t i = 0; i < trips.size(); ++i)
      if (m_tt.IsActive(trips[i].m_service, m_day.m_date))
        AddRow(pattern, i, trips[i]);

    m_day.m_stepBegin.push_back(static_cast<uint32_t>(m_day.m_minSteps.size()));
    if (!m_rows.empty())
    {
      AddMinSteps();
      AssignQueues();
      for (uint32_t queue = 0; queue < m_queues.size(); ++queue)
        AddLine(pattern, queue);
    }
    m_day.m_lineBegin.push_back(static_cast<uint32_t>(m_day.m_lines.size()));
  }

private:
  // A trip; its times start at m_begin in m_arrivals, m_departures and m_skipped.
  struct Row
  {
    uint32_t m_tripInPattern;
    uint32_t m_begin;
    bool m_skips;
    uint32_t m_queue;
  };

  void AddRow(PatternIdx pattern, uint32_t tripInPattern, Trip const & trip)
  {
    auto const begin = static_cast<uint32_t>(m_arrivals.size());
    uint32_t skippedCount = 0;
    int64_t scheduled = trip.m_startSec;
    // Delays may shrink along the trip, and a feed may contradict itself, but the trip does not reach a stop before
    // leaving the last one, nor leave it before reaching it. Between two estimates, the scheduled times give way to
    // both: a trip that runs early is not held back by a stop that is closed, or that the feed says nothing about.
    int32_t estimated = -kTimeLimit;
    uint32_t afterEstimate = begin;
    auto const profile = m_tt.Profile(trip.m_profile);
    for (uint32_t pos = 0; pos < m_stopCount; ++pos)
    {
      RtPassage passage;
      if (m_realtime)
        passage = m_realtime->Find(m_day.m_date, pattern, tripInPattern, pos);
      if (passage.m_deleted)
        return;
      bool const skipped = passage.m_known && passage.m_cancelled;
      bool const isEstimated = passage.m_known && !skipped;

      scheduled += profile[pos].m_travelSec;
      int32_t const arrival = std::max(estimated, ToTime(scheduled + (isEstimated ? passage.m_arrivalDelaySec : 0)));
      scheduled += profile[pos].m_dwellSec;
      int32_t const departure = std::max(arrival, ToTime(scheduled + (isEstimated ? passage.m_delaySec : 0)));
      if (isEstimated)
      {
        for (uint32_t i = afterEstimate; i < begin + pos; ++i)
        {
          m_arrivals[i] = std::min(m_arrivals[i], arrival);
          m_departures[i] = std::min(m_departures[i], arrival);
        }
        estimated = departure;
        afterEstimate = begin + pos + 1;
      }
      m_arrivals.push_back(arrival);
      m_departures.push_back(departure);
      m_skipped.push_back(skipped);
      skippedCount += skipped;
    }
    if (skippedCount + 1 >= m_stopCount)
      return;
    m_rows.push_back({tripInPattern, begin, skippedCount != 0, 0});
  }

  void AddMinSteps()
  {
    for (uint32_t pos = 0; pos < m_stopCount; ++pos)
    {
      ServiceDay::MinStep step{kNever, kNever};
      for (Row const & row : m_rows)
      {
        int32_t const arrival = m_arrivals[row.m_begin + pos];
        if (pos > 0)
          step.m_travelSec = std::min(step.m_travelSec, arrival - m_departures[row.m_begin + pos - 1]);
        step.m_dwellSec = std::min(step.m_dwellSec, m_departures[row.m_begin + pos] - arrival);
      }
      m_day.m_minSteps.push_back(step);
    }
  }

  void AssignQueues()
  {
    std::ranges::sort(m_rows, {},
                      [this](Row const & row) { return std::pair(m_departures[row.m_begin], row.m_tripInPattern); });
    m_queues.clear();
    for (Row & row : m_rows)
    {
      row.m_queue = 0;
      while (row.m_queue < m_queues.size() && !CanFollow(m_queues[row.m_queue], row))
        ++row.m_queue;
      if (row.m_queue == m_queues.size())
        m_queues.push_back(row);
      else
        m_queues[row.m_queue] = row;
    }
  }

  bool CanFollow(Row const & last, Row const & row) const
  {
    auto const compare = [&](auto const & values, auto && isOrdered)
    {
      auto const a = values.begin() + last.m_begin, b = values.begin() + row.m_begin;
      return std::equal(a, a + m_stopCount, b, isOrdered);
    };
    if (last.m_skips != row.m_skips || (row.m_skips && !compare(m_skipped, std::equal_to{})))
      return false;
    return compare(m_departures, std::less_equal{}) && compare(m_arrivals, std::less_equal{});
  }

  void AddLine(PatternIdx pattern, uint32_t queue)
  {
    ServiceDay::Line line{pattern,
                          m_stopCount,
                          0,
                          static_cast<uint32_t>(m_day.m_trips.size()),
                          static_cast<uint32_t>(m_day.m_arrivals.size()),
                          kInvalidIdx};
    for (Row const & row : m_rows)
    {
      if (row.m_queue != queue)
        continue;
      ++line.m_tripCount;
      m_day.m_trips.push_back(row.m_tripInPattern);
      auto const times = m_arrivals.begin() + row.m_begin;
      m_day.m_arrivals.insert(m_day.m_arrivals.end(), times, times + m_stopCount);
      m_day.m_lastDeparture = std::max(m_day.m_lastDeparture, m_departures[row.m_begin + m_stopCount - 1]);
      if (row.m_skips && line.m_skippedBegin == kInvalidIdx)
      {
        line.m_skippedBegin = static_cast<uint32_t>(m_day.m_skipped.size());
        auto const skipped = m_skipped.begin() + row.m_begin;
        m_day.m_skipped.insert(m_day.m_skipped.end(), skipped, skipped + m_stopCount);
      }
    }
    for (uint32_t pos = 0; pos < m_stopCount; ++pos)
      for (Row const & row : m_rows)
        if (row.m_queue == queue)
          m_day.m_departures.push_back(m_departures[row.m_begin + pos]);
    m_day.m_lines.push_back(line);
  }

  Timetable const & m_tt;
  RealtimeLookup const * m_realtime;
  ServiceDay & m_day;

  uint32_t m_stopCount = 0;
  std::vector<Row> m_rows;
  std::vector<int32_t> m_arrivals, m_departures;
  std::vector<uint8_t> m_skipped;
  // The last trip of each queue.
  std::vector<Row> m_queues;
};

// Sets of T of which none dominates another, one per key. They share one array: most sets hold a few elements, and
// there is one per stop.
template <typename T>
class ParetoSets
{
public:
  explicit ParetoSets(size_t keyCount) : m_sets(keyCount) {}

  std::span<T const> Get(uint32_t key) const
  {
    return std::span(m_items).subspan(m_sets[key].m_begin, m_sets[key].m_size);
  }

  // False when an element of the set is as good as |item|. Otherwise calls |onDominated| for those that |item|
  // replaces.
  template <typename Fn>
  bool Insert(uint32_t key, T const & item, Fn && onDominated)
  {
    Set & set = m_sets[key];
    T * items = m_items.data() + set.m_begin;
    for (uint32_t i = 0; i < set.m_size; ++i)
      if (items[i].Dominates(item))
        return false;
    uint32_t kept = 0;
    for (uint32_t i = 0; i < set.m_size; ++i)
      if (item.Dominates(items[i]))
        onDominated(items[i]);
      else
        items[kept++] = items[i];
    set.m_size = kept;
    if (set.m_size == set.m_capacity)
    {
      auto const begin = static_cast<uint32_t>(m_items.size());
      set.m_capacity = std::max(4u, set.m_capacity * 2);
      m_items.resize(begin + set.m_capacity);
      std::copy_n(m_items.begin() + set.m_begin, set.m_size, m_items.begin() + begin);
      set.m_begin = begin;
    }
    m_items[set.m_begin + set.m_size++] = item;
    return true;
  }

private:
  struct Set
  {
    uint32_t m_begin = 0, m_size = 0, m_capacity = 0;
  };

  std::vector<Set> m_sets;
  std::vector<T> m_items;
};

// Being at a stop at an instant.
struct Label
{
  int32_t m_time;
  uint32_t m_walkSec;
  uint32_t m_rides;
  uint32_t m_id;

  bool Dominates(Label const & other) const
  {
    return m_time <= other.m_time && m_walkSec <= other.m_walkSec && m_rides <= other.m_rides;
  }
};

// Being on board a trip of a line, |m_rides| included this one.
struct Boarding
{
  uint32_t m_trip, m_pos;
  uint32_t m_walkSec;
  uint32_t m_rides;

  bool Dominates(Boarding const & other) const
  {
    return m_trip <= other.m_trip && m_pos <= other.m_pos && m_walkSec <= other.m_walkSec && m_rides <= other.m_rides;
  }
};

// The least that remains until the destination, whatever the trips. The two may come from different ways.
struct Remaining
{
  int32_t m_sec = kNever;
  uint32_t m_walkSec = kNever;

  Remaining Plus(int32_t sec, uint32_t walkSec) const
  {
    return m_sec == kNever ? Remaining{} : Remaining{m_sec + sec, m_walkSec + walkSec};
  }
  void KeepLeast(Remaining const & other)
  {
    m_sec = std::min(m_sec, other.m_sec);
    m_walkSec = std::min(m_walkSec, other.m_walkSec);
  }
};
// With at most as many more rides as the index.
using RemainingByRides = std::array<Remaining, kMaxRides + 1>;

// The search of one window (range RAPTOR, with the walk as a second criterion). First rides are taken from the last
// departure to the first, and what each stop and line knows is kept from one to the next: an earlier departure only
// goes on where it does better than all the later ones.
class WindowSearch
{
public:
  struct NetworkDay
  {
    ServiceDay const * m_day;
    uint32_t m_network;
    // Start of the service day since the start of the window.
    int32_t m_startSec;
  };

  // |days| are sorted by network, then by date.
  WindowSearch(std::vector<JourneySource> const & sources, StopLinks const & links, std::vector<NetworkDay> days,
               std::vector<StopWalk> const & access, std::vector<StopWalk> const & egress, int64_t fromUtc,
               int64_t toUtc, std::optional<int64_t> arriveByUtc, WalkOverrides const & overrides,
               base::Cancellable const & cancellable)
    : m_sources(sources)
    , m_links(links)
    , m_days(std::move(days))
    , m_access(access)
    , m_fromUtc(fromUtc)
    , m_windowSec(ToTime(toUtc - fromUtc))
    , m_overrides(overrides)
    , m_cancellable(cancellable)
    , m_firstStop(FirstStops(sources))
    , m_firstLine(FirstLines(m_days))
    , m_arrivalsAt(m_firstStop.back())
    , m_readyAt(m_firstStop.back())
    , m_onBoard(m_firstLine.back())
    , m_afterRide(m_firstStop.back())
    , m_beforeRide(m_firstStop.back())
  {
    for (uint32_t network = 0; network < sources.size(); ++network)
    {
      auto const range = std::ranges::equal_range(m_days, network, {}, &NetworkDay::m_network);
      m_daysOf.push_back(
          {static_cast<uint32_t>(range.begin() - m_days.begin()), static_cast<uint32_t>(range.end() - m_days.begin())});
    }

    for (StopWalk const & walk : egress)
      m_afterRide[Key(walk.m_stop)][0].KeepLeast({static_cast<int32_t>(walk.m_walkSec), walk.m_walkSec});

    auto const longest = [](std::vector<StopWalk> const & walks)
    { return walks.empty() ? 0 : std::ranges::max_element(walks, {}, &StopWalk::m_walkSec)->m_walkSec; };
    uint32_t longestLink = links.LongestWalkSec();
    for (auto const & [stops, walkSec] : overrides)
      longestLink = std::max(longestLink, walkSec.value_or(0));
    uint32_t const maxWalkSec = longest(access) + longest(egress) + (kMaxRides - 1) * longestLink;
    int32_t const tooLate = arriveByUtc ? ToTime(*arriveByUtc - fromUtc + 1) : kNever;
    for (auto & best : m_best)
      best.assign(ToMinutes(maxWalkSec) + 1, tooLate);
  }

  // Empty when cancelled.
  std::vector<Journey> Run()
  {
    ComputeRemaining();
    auto const departures = FirstRides();

    std::vector<Journey> journeys;
    for (auto it = departures.begin(); it != departures.end();)
    {
      if (m_cancellable.IsCancelled())
        return {};
      auto const end = std::find_if(it, departures.end(),
                                    [time = it->m_time](FirstRide const & ride) { return ride.m_time != time; });
      SearchFrom(std::span(it, end));
      for (Found const & found : m_found)
        journeys.push_back(MakeJourney(it->m_time, found));
      it = end;
    }
    if (m_cancellable.IsCancelled())
      return {};
    std::ranges::sort(journeys, {}, [](Journey const & j)
    { return std::tuple(j.m_departureUtc, j.m_arrivalUtc, j.m_rides.size(), j.WalkMinutes()); });
    return journeys;
  }

private:
  struct FirstRide
  {
    // When to leave the origin.
    int32_t m_time;
    uint32_t m_day, m_line, m_trip, m_pos;
    uint32_t m_walkSec;
    uint32_t m_tripInPattern;
  };

  // A trip boarded in the current round, to be followed until |m_lastPos|.
  struct Segment
  {
    uint32_t m_day, m_line, m_trip, m_boardPos, m_lastPos;
    uint32_t m_walkSec;
    // In m_arrivals; kInvalidIdx for the first ride.
    uint32_t m_previous;
  };

  struct Arrival
  {
    uint32_t m_day, m_line, m_trip, m_boardPos, m_alightPos;
    int32_t m_time;
    uint32_t m_walkSec;
    uint32_t m_previous;
    bool m_dominated = false;
  };

  // Being able to board at a stop.
  struct Ready
  {
    StopRef m_stop;
    int32_t m_time;
    uint32_t m_walkSec;
    // In m_arrivals.
    uint32_t m_previous;
    bool m_dominated = false;
  };

  // A journey that ends with the ride of |m_arrival|.
  struct Found
  {
    int32_t m_time;
    uint32_t m_walkMinutes;
    uint32_t m_rides;
    uint32_t m_arrival;
    uint32_t m_egressSec;
  };

  static std::vector<uint32_t> FirstStops(std::vector<JourneySource> const & sources)
  {
    std::vector<uint32_t> first{0};
    for (auto const & source : sources)
      first.push_back(first.back() + static_cast<uint32_t>(source.m_timetable->StopCount()));
    return first;
  }

  static std::vector<uint32_t> FirstLines(std::vector<NetworkDay> const & days)
  {
    std::vector<uint32_t> first{0};
    for (auto const & day : days)
      first.push_back(first.back() + static_cast<uint32_t>(day.m_day->m_lines.size()));
    return first;
  }

  uint32_t Key(StopRef stop) const { return m_firstStop[stop.m_network] + stop.m_stop; }
  Timetable const & TimetableOf(NetworkDay const & day) const { return *m_sources[day.m_network].m_timetable; }

  // Calls |fn|(stop, walkSec, connectionSec) for the stops to go to on foot from |from|.
  template <typename Fn>
  void ForEachLink(StopRef from, Fn && fn) const
  {
    auto it = m_overrides.lower_bound({from, StopRef{}});
    for (StopLink const & link : m_links.From(from))
    {
      std::pair const stops(from, link.m_to);
      while (it != m_overrides.end() && it->first < stops)
        ++it;
      if (link.m_isPublished || it == m_overrides.end() || it->first != stops)
        fn(link.m_to, link.m_walkSec, link.m_connectionSec);
      else if (it->second)
        fn(link.m_to, *it->second, *it->second + kBoardingMarginSec);
    }
  }

  // Fills m_afterRide and m_beforeRide, from the destination backwards. Without them the search would go through the
  // whole network for each way that walks less than the journeys found, wherever it leads.
  void ComputeRemaining()
  {
    for (uint32_t rides = 1; rides <= kMaxRides && !m_cancellable.IsCancelled(); ++rides)
    {
      for (auto & remaining : m_beforeRide)
        remaining[rides] = remaining[rides - 1];
      for (NetworkDay const & day : m_days)
      {
        Timetable const & tt = TimetableOf(day);
        uint32_t const firstStop = m_firstStop[day.m_network];
        for (PatternIdx p = 0; p < tt.PatternCount(); ++p)
        {
          if (day.m_day->LinesOf(p).empty())
            continue;
          auto const pattern = tt.Pattern(p);
          ServiceDay::MinStep const * steps = day.m_day->m_minSteps.data() + day.m_day->m_stepBegin[p];
          // From the arrival at |pos|, staying on board or not.
          Remaining onBoard;
          for (size_t pos = pattern.size(); pos-- > 0;)
          {
            uint32_t const stop = firstStop + pattern[pos].m_stop;
            if (pos + 1 < pattern.size())
            {
              onBoard = onBoard.Plus(steps[pos + 1].m_travelSec, 0);
              if (CanBoard(pattern[pos]))
                m_beforeRide[stop][rides].KeepLeast(onBoard);
              onBoard = onBoard.Plus(steps[pos].m_dwellSec, 0);
            }
            if (CanAlight(pattern[pos]))
              onBoard.KeepLeast(m_afterRide[stop][rides - 1]);
          }
        }
      }

      for (uint32_t network = 0; network < m_sources.size(); ++network)
      {
        for (StopIdx stop = 0; stop < m_sources[network].m_timetable->StopCount(); ++stop)
        {
          StopRef const from{network, stop};
          auto & remaining = m_afterRide[Key(from)];
          remaining[rides] = remaining[rides - 1];
          if (auto const sameStopSec = m_links.SameStopSec(from))
            remaining[rides].KeepLeast(m_beforeRide[Key(from)][rides].Plus(static_cast<int32_t>(*sameStopSec), 0));
          ForEachLink(from, [&](StopRef to, uint32_t walkSec, uint32_t connectionSec)
          {
            remaining[rides].KeepLeast(m_beforeRide[Key(to)][rides].Plus(static_cast<int32_t>(connectionSec), walkSec));
          });
        }
      }
    }
  }

  // Whether every journey through a point |remaining| away from the destination is as bad as one already found, or
  // arrives after the limit.
  bool IsHopeless(RemainingByRides const & remaining, int32_t time, uint32_t walkSec, uint32_t rides) const
  {
    for (uint32_t more = kMaxRides - rides + 1; more-- > 0;)
    {
      Remaining const & r = remaining[more];
      if (r.m_sec != kNever && time + r.m_sec < m_best[rides + more][ToMinutes(walkSec + r.m_walkSec)])
        return false;
    }
    return true;
  }

  // First rides to catch by leaving in the window just in time, the last to leave first.
  std::vector<FirstRide> FirstRides() const
  {
    std::vector<FirstRide> rides;
    for (StopWalk const & walk : m_access)
    {
      auto const toStopSec = static_cast<int32_t>(walk.m_walkSec + kBoardingMarginSec);
      ForEachLine(walk.m_stop, [&](uint32_t d, uint32_t l, uint32_t pos)
      {
        ServiceDay const & day = *m_days[d].m_day;
        ServiceDay::Line const & line = day.m_lines[l];
        // From the time of a trip to when to leave for it.
        int32_t const toLeave = m_days[d].m_startSec - toStopSec;
        auto const departures = day.Departures(line, pos);
        for (auto it = std::ranges::lower_bound(departures, -toLeave);
             it != departures.end() && *it + toLeave < m_windowSec; ++it)
        {
          if (IsHopeless(m_beforeRide[Key(walk.m_stop)], *it + m_days[d].m_startSec, walk.m_walkSec, 0))
            continue;
          auto const trip = static_cast<uint32_t>(it - departures.begin());
          rides.push_back({*it + toLeave, d, l, trip, pos, walk.m_walkSec, day.m_trips[line.m_tripsBegin + trip]});
        }
      });
    }
    std::ranges::sort(rides, {}, [this](FirstRide const & r)
    {
      NetworkDay const & day = m_days[r.m_day];
      return std::tuple(-r.m_time, day.m_network, day.m_day->m_lines[r.m_line].m_pattern, r.m_tripInPattern, r.m_pos,
                        r.m_day, r.m_walkSec);
    });
    return rides;
  }

  // Calls |fn|(day, line, position) for the lines that can be boarded at |stop|.
  template <typename Fn>
  void ForEachLine(StopRef stop, Fn && fn) const
  {
    auto const visits = m_sources[stop.m_network].m_timetable->VisitsOf(stop.m_stop);
    auto const [begin, end] = m_daysOf[stop.m_network];
    for (uint32_t d = begin; d < end; ++d)
    {
      ServiceDay const & day = *m_days[d].m_day;
      for (StopVisit const & visit : visits)
      {
        auto const lines = day.LinesOf(visit.m_pattern);
        if (lines.empty() || visit.m_pos + 1 == lines.front().m_stopCount ||
            !CanBoard(m_sources[stop.m_network].m_timetable->Pattern(visit.m_pattern)[visit.m_pos]))
        {
          continue;
        }
        for (ServiceDay::Line const & line : lines)
          if (!day.Skips(line, visit.m_pos))
            fn(d, static_cast<uint32_t>(&line - day.m_lines.data()), visit.m_pos);
      }
    }
  }

  // Fills m_found with the journeys that start with one of |firstRides|, which all leave at the same time.
  void SearchFrom(std::span<FirstRide const> firstRides)
  {
    m_found.clear();
    m_segments.clear();
    m_firstArrivalId += static_cast<uint32_t>(m_arrivals.size());
    m_arrivals.clear();
    for (FirstRide const & r : firstRides)
      Board(r.m_day, r.m_line, r.m_trip, r.m_pos, r.m_walkSec, 1, kInvalidIdx);

    size_t roundBegin = 0;
    for (uint32_t rides = 1; !m_segments.empty(); ++rides)
    {
      for (Segment const & segment : m_segments)
        Follow(segment, rides);
      m_segments.clear();
      if (rides == kMaxRides)
        break;

      m_firstReadyId += static_cast<uint32_t>(m_ready.size());
      m_ready.clear();
      size_t const roundEnd = m_arrivals.size();
      for (size_t i = roundBegin; i < roundEnd; ++i)
        if (!m_arrivals[i].m_dominated)
          Transfer(static_cast<uint32_t>(i), rides);
      roundBegin = roundEnd;

      for (Ready const & ready : m_ready)
        if (!ready.m_dominated)
          BoardAll(ready, rides + 1);
    }
  }

  void BoardAll(Ready const & ready, uint32_t rides)
  {
    ForEachLine(ready.m_stop, [&](uint32_t d, uint32_t l, uint32_t pos)
    {
      ServiceDay const & day = *m_days[d].m_day;
      auto const departures = day.Departures(day.m_lines[l], pos);
      auto const it = std::ranges::lower_bound(departures, ready.m_time - m_days[d].m_startSec);
      if (it != departures.end())
        Board(d, l, static_cast<uint32_t>(it - departures.begin()), pos, ready.m_walkSec, rides, ready.m_previous);
    });
  }

  void Board(uint32_t day, uint32_t line, uint32_t trip, uint32_t pos, uint32_t walkSec, uint32_t rides,
             uint32_t previous)
  {
    uint32_t const key = m_firstLine[day] + line;
    if (!m_onBoard.Insert(key, {trip, pos, walkSec, rides}, [](Boarding const &) {}))
      return;
    // Past the stop where someone as well off got on, there is nothing more to gain.
    uint32_t lastPos = m_days[day].m_day->m_lines[line].m_stopCount - 1;
    for (Boarding const & other : m_onBoard.Get(key))
      if (other.m_pos > pos && other.m_trip <= trip && other.m_walkSec <= walkSec && other.m_rides <= rides)
        lastPos = std::min(lastPos, other.m_pos);
    m_segments.push_back({day, line, trip, pos, lastPos, walkSec, previous});
  }

  // Gets off at each stop of the trip where it is worth it.
  void Follow(Segment const & s, uint32_t rides)
  {
    NetworkDay const & networkDay = m_days[s.m_day];
    ServiceDay const & day = *networkDay.m_day;
    ServiceDay::Line const & line = day.m_lines[s.m_line];
    auto const pattern = TimetableOf(networkDay).Pattern(line.m_pattern);
    for (uint32_t pos = s.m_boardPos + 1; pos <= s.m_lastPos; ++pos)
    {
      if (day.Skips(line, pos) || !CanAlight(pattern[pos]))
        continue;
      uint32_t const stop = m_firstStop[networkDay.m_network] + pattern[pos].m_stop;
      int32_t const time = networkDay.m_startSec + day.Arrival(line, s.m_trip, pos);
      if (IsHopeless(m_afterRide[stop], time, s.m_walkSec, rides))
        continue;
      auto const index = static_cast<uint32_t>(m_arrivals.size());
      bool const isNew =
          m_arrivalsAt.Insert(stop, {time, s.m_walkSec, rides, m_firstArrivalId + index}, [this](Label const & old)
      {
        if (old.m_id >= m_firstArrivalId)
          m_arrivals[old.m_id - m_firstArrivalId].m_dominated = true;
      });
      if (!isNew)
        continue;
      m_arrivals.push_back({s.m_day, s.m_line, s.m_trip, s.m_boardPos, pos, time, s.m_walkSec, s.m_previous});
      if (m_afterRide[stop][0].m_sec != kNever)
        Finish(index, m_afterRide[stop][0].m_walkSec, rides);
    }
  }

  void Transfer(uint32_t arrivalIdx, uint32_t rides)
  {
    Arrival const & arrival = m_arrivals[arrivalIdx];
    NetworkDay const & day = m_days[arrival.m_day];
    auto const pattern = TimetableOf(day).Pattern(day.m_day->m_lines[arrival.m_line].m_pattern);
    StopRef const from{day.m_network, pattern[arrival.m_alightPos].m_stop};
    auto const add = [&](StopRef to, uint32_t walkSec, uint32_t connectionSec)
    {
      int32_t const time = arrival.m_time + static_cast<int32_t>(connectionSec);
      uint32_t const totalWalkSec = arrival.m_walkSec + walkSec;
      if (IsHopeless(m_beforeRide[Key(to)], time, totalWalkSec, rides))
        return;
      auto const id = m_firstReadyId + static_cast<uint32_t>(m_ready.size());
      bool const isNew = m_readyAt.Insert(Key(to), {time, totalWalkSec, rides, id}, [this](Label const & old)
      {
        if (old.m_id >= m_firstReadyId)
          m_ready[old.m_id - m_firstReadyId].m_dominated = true;
      });
      if (isNew)
        m_ready.push_back({to, time, totalWalkSec, arrivalIdx});
    };
    if (auto const sameStopSec = m_links.SameStopSec(from))
      add(from, 0, *sameStopSec);
    ForEachLink(from, add);
  }

  void Finish(uint32_t arrivalIdx, uint32_t egressSec, uint32_t rides)
  {
    Arrival const & arrival = m_arrivals[arrivalIdx];
    int32_t const time = arrival.m_time + static_cast<int32_t>(egressSec);
    uint32_t const minutes = ToMinutes(arrival.m_walkSec + egressSec);
    if (m_best[rides][minutes] <= time)
      return;
    std::erase_if(
        m_found, [&](Found const & f) { return f.m_time >= time && f.m_walkMinutes >= minutes && f.m_rides >= rides; });
    m_found.push_back({time, minutes, rides, arrivalIdx, egressSec});
    for (uint32_t r = rides; r <= kMaxRides; ++r)
      for (uint32_t m = minutes; m < m_best[r].size() && m_best[r][m] > time; ++m)
        m_best[r][m] = time;
  }

  Journey MakeJourney(int32_t departure, Found const & found) const
  {
    Journey journey;
    journey.m_departureUtc = m_fromUtc + departure;
    journey.m_arrivalUtc = m_fromUtc + found.m_time;
    journey.m_walks.emplace_back().m_sec = found.m_egressSec;
    for (uint32_t i = found.m_arrival; i != kInvalidIdx; i = m_arrivals[i].m_previous)
    {
      Arrival const & arrival = m_arrivals[i];
      uint32_t const before = arrival.m_previous == kInvalidIdx ? 0 : m_arrivals[arrival.m_previous].m_walkSec;
      journey.m_walks.emplace_back().m_sec = arrival.m_walkSec - before;
      journey.m_rides.push_back(MakeRide(arrival));
    }
    std::ranges::reverse(journey.m_walks);
    std::ranges::reverse(journey.m_rides);
    return journey;
  }

  JourneyRide MakeRide(Arrival const & arrival) const
  {
    NetworkDay const & networkDay = m_days[arrival.m_day];
    ServiceDay const & day = *networkDay.m_day;
    ServiceDay::Line const & line = day.m_lines[arrival.m_line];
    Timetable const & tt = TimetableOf(networkDay);

    JourneyRide ride;
    ride.m_network = networkDay.m_network;
    ride.m_serviceDate = day.m_date;
    ride.m_pattern = line.m_pattern;
    ride.m_tripInPattern = day.m_trips[line.m_tripsBegin + arrival.m_trip];
    ride.m_boardPos = arrival.m_boardPos;
    ride.m_alightPos = arrival.m_alightPos;
    ride.m_departureUtc = day.m_startUtc + day.Departures(line, arrival.m_boardPos)[arrival.m_trip];
    ride.m_arrivalUtc = day.m_startUtc + day.Arrival(line, arrival.m_trip, arrival.m_alightPos);

    Trip const & trip = tt.TripsOf(line.m_pattern)[ride.m_tripInPattern];
    ride.m_scheduledDepartureUtc = day.m_startUtc + tt.DepartureSec(trip, ride.m_boardPos);
    auto const profile = tt.Profile(trip.m_profile);
    ride.m_scheduledArrivalUtc =
        day.m_startUtc + tt.DepartureSec(trip, ride.m_alightPos) - profile[ride.m_alightPos].m_dwellSec;
    ride.m_approximateDeparture = profile[ride.m_boardPos].m_approximate;
    ride.m_approximateArrival = profile[ride.m_alightPos].m_approximate;
    if (auto const * realtime = m_sources[ride.m_network].m_realtime)
    {
      // A time that no feed gives is an estimate too when one before or after it moves it.
      auto const isKnown = [&](uint32_t pos)
      { return realtime->Find(ride.m_serviceDate, ride.m_pattern, ride.m_tripInPattern, pos).m_known; };
      ride.m_realtimeDeparture = ride.m_departureUtc != ride.m_scheduledDepartureUtc || isKnown(ride.m_boardPos);
      ride.m_realtimeArrival = ride.m_arrivalUtc != ride.m_scheduledArrivalUtc || isKnown(ride.m_alightPos);
    }
    return ride;
  }

  std::vector<JourneySource> const & m_sources;
  StopLinks const & m_links;
  std::vector<NetworkDay> const m_days;
  std::vector<StopWalk> const & m_access;
  int64_t const m_fromUtc;
  int32_t const m_windowSec;
  WalkOverrides const & m_overrides;
  base::Cancellable const & m_cancellable;

  // Stops of all networks are numbered in a row, and so are the lines of all days.
  std::vector<uint32_t> const m_firstStop, m_firstLine;
  // Range in m_days of each network.
  std::vector<std::pair<uint32_t, uint32_t>> m_daysOf;

  // Kept from one departure to the next. Getting off and being able to board are apart: someone who has just walked
  // to a stop cannot walk on.
  ParetoSets<Label> m_arrivalsAt, m_readyAt;
  ParetoSets<Boarding> m_onBoard;
  // Earliest arrival at the destination found so far, by greatest number of rides and of minutes of walk.
  std::array<std::vector<int32_t>, kMaxRides + 1> m_best;
  // By stop: from getting off there, and from being able to board there.
  std::vector<RemainingByRides> m_afterRide, m_beforeRide;

  // Of the current departure. Ids of labels go on from one to the next: smaller ones are not in these arrays any more.
  std::vector<Segment> m_segments;
  std::vector<Arrival> m_arrivals;
  std::vector<Ready> m_ready;
  std::vector<Found> m_found;
  uint32_t m_firstArrivalId = 0, m_firstReadyId = 0;
};
}  // namespace

JourneySearch::JourneySearch(std::vector<JourneySource> sources, StopLinks const & links, UtcOffsetFn offset,
                             base::Cancellable const & cancellable)
  : m_sources(std::move(sources))
  , m_links(links)
  , m_offset(std::move(offset))
  , m_cancellable(cancellable)
{}

JourneySearch::~JourneySearch() = default;

std::vector<Journey> JourneySearch::Run(std::vector<StopWalk> const & access, std::vector<StopWalk> const & egress,
                                        int64_t fromUtc, int64_t toUtc, std::optional<int64_t> arriveByUtc,
                                        WalkOverrides const & overrides)
{
  if (fromUtc >= toUtc)
    return {};

  // A journey that leaves before midnight may change after it, onto a trip of the next service day.
  int64_t const lastStartUtc =
      std::min(toUtc + kNextDayReachSec, arriveByUtc.value_or(std::numeric_limits<int64_t>::max()));
  std::vector<WindowSearch::NetworkDay> days;
  for (uint32_t network = 0; network < m_sources.size(); ++network)
  {
    std::string const & timezone = m_sources[network].m_timetable->Timezone();
    int32_t const first = ToLocal(fromUtc, timezone, m_offset).m_date.ToDays() - 1;
    for (int32_t date = first;; ++date)
    {
      int64_t const startUtc = ServiceTimeToUtc(Date::FromDays(date), 0, timezone, m_offset);
      if (startUtc > lastStartUtc)
        break;
      ServiceDay const * day = GetServiceDay(network, date, startUtc);
      if (!day)
        return {};
      int32_t const startSec = ToTime(day->m_startUtc - fromUtc);
      if (!day->m_lines.empty() && startSec + day->m_lastDeparture >= 0)
        days.push_back({day, network, startSec});
    }
  }
  return WindowSearch(m_sources, m_links, std::move(days), access, egress, fromUtc, toUtc, arriveByUtc, overrides,
                      m_cancellable)
      .Run();
}

ServiceDay const * JourneySearch::GetServiceDay(uint32_t network, int32_t day, int64_t startUtc)
{
  auto & cached = m_serviceDays[{network, day}];
  if (cached)
    return cached.get();

  JourneySource const & source = m_sources[network];
  auto built = std::make_unique<ServiceDay>();
  built->m_date = Date::FromDays(day);
  built->m_startUtc = startUtc;
  LineBuilder builder(source, *built);
  for (PatternIdx pattern = 0; pattern < source.m_timetable->PatternCount(); ++pattern)
  {
    if (m_cancellable.IsCancelled())
      return nullptr;
    builder.Add(pattern);
  }
  cached = std::move(built);
  return cached.get();
}
}  // namespace timetable
