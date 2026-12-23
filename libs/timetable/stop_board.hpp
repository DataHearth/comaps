#pragma once

#include "timetable/departures.hpp"
#include "timetable/local_time.hpp"
#include "timetable/realtime_matcher.hpp"
#include "timetable/timetable.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace timetable
{
struct BoardSource
{
  std::string m_networkId, m_networkName;
  Timetable const * m_timetable;
  std::vector<StopIdx> m_stops;
  Modes m_modes = kAllModes;
  RealtimeLookup const * m_realtime = nullptr;
  NetworkRealtime const * m_alertSource = nullptr;
};

struct BoardDeparture
{
  // UTC seconds: estimated when m_realtime and not m_cancelled, else scheduled.
  int64_t m_timeUtc = 0;
  int64_t m_scheduledUtc = 0;
  bool m_realtime = false;
  bool m_cancelled = false;

  bool operator==(BoardDeparture const &) const = default;
};

struct BoardRow
{
  std::string m_networkId;
  Route m_route;
  std::string m_headsign;
  // Sorted by m_timeUtc.
  std::vector<BoardDeparture> m_departures;
  // The departures are on the next service day: nothing more today on this network.
  bool m_nextDay = false;
};

struct ExpiredNetwork
{
  std::string m_networkId, m_networkName;
  Date m_validTo;
};

struct StopBoard
{
  enum class Status
  {
    NoNetwork,    // no source
    Ok,           // at least one row departs today
    NoMoreToday,  // every row is on the next day
    NoService,    // sources serve the stop, but neither today nor tomorrow, or start after tomorrow
    Expired       // every source ended before today
  };
  Status m_status = Status::NoNetwork;
  // Sorted by first departure that is not cancelled.
  std::vector<BoardRow> m_rows;
  std::vector<ExpiredNetwork> m_expired;
  // Stop, then Line, then Network; one per title and text across networks.
  std::vector<BoardAlert> m_alerts;
};

std::string DebugPrint(StopBoard::Status status);
std::string DebugPrint(BoardDeparture const & departure);

StopBoard BuildStopBoard(std::vector<BoardSource> const & sources, int64_t nowUtc, UtcOffsetFn const & offset,
                         size_t maxPerRow = 3, std::string_view lang = {});
}  // namespace timetable
