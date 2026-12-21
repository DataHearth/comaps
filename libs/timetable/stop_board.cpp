#include "timetable/stop_board.hpp"

#include "timetable/departures.hpp"

#include "base/assert.hpp"

#include <algorithm>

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

StopBoard BuildStopBoard(std::vector<BoardSource> const & sources, int64_t nowUtc, UtcOffsetFn const & offset,
                         size_t maxPerRow)
{
  StopBoard board;
  if (sources.empty())
    return board;

  for (BoardSource const & source : sources)
  {
    Timetable const & tt = *source.m_timetable;
    auto const now = ToLocal(nowUtc, tt.Timezone(), offset);
    Departures const departures =
        GetDepartures(tt, source.m_stops, now.m_date, now.m_secOfDay, maxPerRow, source.m_modes);
    // GetDepartures also says Expired when the feed starts after tomorrow; it has no hours yet, it is not out of date.
    if (departures.m_status == Departures::Status::Expired)
    {
      if (tt.ValidTo() < now.m_date)
        board.m_expired.push_back({source.m_networkId, source.m_networkName, tt.ValidTo()});
      continue;
    }

    bool const nextDay = departures.m_status == Departures::Status::NoMoreToday;
    for (DepartureRow const & row : departures.m_rows)
    {
      BoardRow & out = board.m_rows.emplace_back(source.m_networkId, tt.Routes()[row.m_route], row.m_headsign,
                                                 std::vector<int64_t>{}, nextDay);
      out.m_departures.reserve(row.m_departures.size());
      for (Departure const & d : row.m_departures)
        out.m_departures.push_back(ServiceTimeToUtc(d.m_serviceDate, d.m_scheduledSec, tt.Timezone(), offset));
    }
  }

  std::stable_sort(board.m_rows.begin(), board.m_rows.end(), [](BoardRow const & a, BoardRow const & b)
  { return a.m_departures.front() < b.m_departures.front(); });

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
