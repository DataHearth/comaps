#include "timetable/stop_board.hpp"

#include "timetable/departures.hpp"

#include "base/assert.hpp"

#include <algorithm>
#include <sstream>

namespace timetable
{
std::string DebugPrint(StopBoard::Status status)
{
  switch (status)
  {
  case StopBoard::Status::NoNetwork: return "NoNetwork";
  case StopBoard::Status::Ok: return "Ok";
  case StopBoard::Status::NoMoreToday: return "NoMoreToday";
  case StopBoard::Status::NoService: return "NoService";
  case StopBoard::Status::Expired: return "Expired";
  }
  UNREACHABLE();
}

std::string DebugPrint(BoardDeparture const & departure)
{
  std::ostringstream out;
  out << "BoardDeparture[" << departure.m_timeUtc << ", scheduled " << departure.m_scheduledUtc
      << (departure.m_realtime ? ", realtime" : "") << (departure.m_cancelled ? ", cancelled" : "") << "]";
  return out.str();
}

StopBoard BuildStopBoard(std::vector<BoardSource> const & sources, int64_t nowUtc, UtcOffsetFn const & offset,
                         size_t maxPerRow, std::string_view lang)
{
  StopBoard board;
  if (sources.empty())
    return board;

  for (BoardSource const & source : sources)
  {
    Timetable const & tt = *source.m_timetable;
    auto const now = ToLocal(nowUtc, tt.Timezone(), offset);
    Departures const departures =
        GetDepartures(tt, source.m_stops, now.m_date, now.m_secOfDay, maxPerRow, source.m_modes, source.m_realtime);
    // GetDepartures also says Expired when the feed starts after tomorrow; it has no hours yet, it is not out of date,
    // and its alerts still count.
    if (departures.m_status == Departures::Status::Expired && tt.ValidTo() < now.m_date)
    {
      board.m_expired.push_back({source.m_networkId, source.m_networkName, tt.ValidTo()});
      continue;
    }

    bool const nextDay = departures.m_status == Departures::Status::NoMoreToday;
    std::vector<BoardTrip> shown;
    for (DepartureRow const & row : departures.m_rows)
    {
      for (Departure const & d : row.m_departures)
        shown.push_back({d.m_serviceDate, d.m_pattern, d.m_tripInPattern});
      BoardRow & out = board.m_rows.emplace_back(source.m_networkId, tt.Routes()[row.m_route], row.m_headsign,
                                                 std::vector<BoardDeparture>{}, nextDay);
      out.m_departures.reserve(row.m_departures.size());
      for (Departure const & d : row.m_departures)
      {
        int64_t const scheduled = ServiceTimeToUtc(d.m_serviceDate, d.m_scheduledSec, tt.Timezone(), offset);
        out.m_departures.push_back({scheduled + d.m_delaySec, scheduled, d.m_realtime, d.m_cancelled});
      }
    }

    if (source.m_alertSource)
    {
      for (BoardAlert & alert : source.m_alertSource->Alerts(source.m_stops, source.m_modes, shown, lang))
      {
        alert.m_networkId = source.m_networkId;
        board.m_alerts.push_back(std::move(alert));
      }
    }
  }

  std::ranges::stable_sort(board.m_alerts, {}, &BoardAlert::m_scope);
  std::vector<BoardAlert> unique;
  for (BoardAlert & alert : board.m_alerts)
    if (std::ranges::none_of(unique, [&](BoardAlert const & kept)
    { return kept.m_title == alert.m_title && kept.m_text == alert.m_text; }))
      unique.push_back(std::move(alert));
  board.m_alerts = std::move(unique);

  auto const firstTime = [](BoardRow const & row)
  {
    auto const it = std::find_if(row.m_departures.begin(), row.m_departures.end(),
                                 [](BoardDeparture const & d) { return !d.m_cancelled; });
    return (it == row.m_departures.end() ? row.m_departures.front() : *it).m_timeUtc;
  };
  std::stable_sort(board.m_rows.begin(), board.m_rows.end(),
                   [&](BoardRow const & a, BoardRow const & b) { return firstTime(a) < firstTime(b); });

  if (board.m_expired.size() == sources.size())
    board.m_status = StopBoard::Status::Expired;
  else if (std::any_of(board.m_rows.begin(), board.m_rows.end(), [](BoardRow const & row) { return !row.m_nextDay; }))
    board.m_status = StopBoard::Status::Ok;
  else if (!board.m_rows.empty())
    board.m_status = StopBoard::Status::NoMoreToday;
  else
    board.m_status = StopBoard::Status::NoService;
  return board;
}
}  // namespace timetable
