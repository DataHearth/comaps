#include "timetable/departures.hpp"

#include "base/assert.hpp"

#include <algorithm>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

namespace timetable
{
namespace
{
int64_t constexpr kDaySec = 24 * 3600;

struct Candidate
{
  StopIdx m_stop;
  Departure m_departure;
};

// Keyed by headsign text, not index, so that rows tied on their first departure keep the order of their text.
using Candidates = std::map<std::pair<RouteIdx, std::string_view>, std::vector<Candidate>>;

// Adds the departures of |serviceDate| whose estimated time is at or after |nowSec|, which counts from the start of
// |serviceDate|.
void Collect(Timetable const & tt, std::vector<StopIdx> const & stops, Modes modes, RealtimeLookup const * realtime,
             Date serviceDate, int64_t nowSec, Candidates & out)
{
  int64_t const earliestScheduled = realtime ? nowSec - kRealtimeLookBackSec : nowSec;
  for (StopIdx const stop : stops)
  {
    for (StopVisit const & visit : tt.VisitsOf(stop))
    {
      auto const & pattern = tt.Pattern(visit.m_pattern);
      if (visit.m_pos + 1 == pattern.size() || pattern[visit.m_pos].m_noPickup)
        continue;
      // Trips are sorted by departure from the first stop, not from this one, so all of them are examined.
      auto const trips = tt.TripsOf(visit.m_pattern);
      for (uint32_t i = 0; i < trips.size(); ++i)
      {
        Trip const & trip = trips[i];
        if (!tt.IsActive(trip.m_service, serviceDate) || !Has(modes, ModeOfRouteType(tt.Routes()[trip.m_route].m_type)))
          continue;
        uint32_t const sec = tt.DepartureSec(trip, visit.m_pos);
        if (sec < earliestScheduled)
          continue;

        Departure d{serviceDate, sec, 0, visit.m_pattern, i, visit.m_pos};
        if (realtime)
        {
          RtPassage const passage = realtime->Find(serviceDate, visit.m_pattern, i, visit.m_pos);
          if (passage.m_deleted)
            continue;
          d.m_realtime = passage.m_known;
          d.m_cancelled = passage.m_known && passage.m_cancelled;
          if (passage.m_known && !passage.m_cancelled)
            d.m_delaySec = passage.m_delaySec;
        }
        int64_t const estimated = int64_t{sec} + d.m_delaySec;
        if (estimated < nowSec)
          continue;
        d.m_waitSec = static_cast<uint32_t>(estimated - nowSec);
        out[{trip.m_route, tt.Headsign(trip)}].push_back({stop, d});
      }
    }
  }
}

std::vector<DepartureRow> MakeRows(Candidates & candidates, size_t maxPerRow)
{
  std::vector<DepartureRow> rows;
  rows.reserve(candidates.size());
  for (auto & [key, list] : candidates)
  {
    std::stable_sort(list.begin(), list.end(), [](Candidate const & a, Candidate const & b)
    { return a.m_departure.m_waitSec < b.m_departure.m_waitSec; });

    std::map<std::tuple<Date, PatternIdx, uint32_t>, StopIdx> stopOfTrip;
    DepartureRow row{key.first, std::string(key.second), {}};
    for (Candidate const & c : list)
    {
      Departure const & d = c.m_departure;
      auto const it = stopOfTrip.try_emplace({d.m_serviceDate, d.m_pattern, d.m_tripInPattern}, c.m_stop).first;
      if (it->second != c.m_stop)
        continue;
      row.m_departures.push_back(d);
      if (row.m_departures.size() == maxPerRow)
        break;
    }
    rows.push_back(std::move(row));
  }
  // A row whose departures are all cancelled goes by its first one.
  auto const firstWait = [](DepartureRow const & row)
  {
    auto const it = std::find_if(row.m_departures.begin(), row.m_departures.end(),
                                 [](Departure const & d) { return !d.m_cancelled; });
    return (it == row.m_departures.end() ? row.m_departures.front() : *it).m_waitSec;
  };
  std::stable_sort(rows.begin(), rows.end(),
                   [&](DepartureRow const & a, DepartureRow const & b) { return firstWait(a) < firstWait(b); });
  return rows;
}
}  // namespace

std::string DebugPrint(Departures::Status status)
{
  switch (status)
  {
  case Departures::Status::Ok: return "Ok";
  case Departures::Status::NoMoreToday: return "NoMoreToday";
  case Departures::Status::NoService: return "NoService";
  case Departures::Status::Expired: return "Expired";
  }
  UNREACHABLE();
}

Departures GetDepartures(Timetable const & tt, std::vector<StopIdx> const & stops, Date date, uint32_t secOfDay,
                         size_t maxPerRow, Modes modes, RealtimeLookup const * realtime)
{
  Departures result;
  int32_t const day = date.ToDays();
  if (day + 1 < tt.ValidFrom().ToDays() || tt.ValidTo() < date)
  {
    result.m_status = Departures::Status::Expired;
    return result;
  }

  Candidates today;
  if (!(date < tt.ValidFrom()))
  {
    Collect(tt, stops, modes, realtime, Date::FromDays(day - 1), secOfDay + kDaySec, today);
    Collect(tt, stops, modes, realtime, date, secOfDay, today);
  }
  if (!today.empty())
  {
    result.m_rows = MakeRows(today, maxPerRow);
    return result;
  }

  Candidates nextDay;
  Collect(tt, stops, modes, realtime, Date::FromDays(day + 1), secOfDay - kDaySec, nextDay);
  result.m_status = nextDay.empty() ? Departures::Status::NoService : Departures::Status::NoMoreToday;
  result.m_rows = MakeRows(nextDay, maxPerRow);
  return result;
}
}  // namespace timetable
