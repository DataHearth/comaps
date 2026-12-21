#pragma once

#include "timetable/local_time.hpp"
#include "timetable/timetable.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace timetable
{
struct BoardSource
{
  std::string m_networkId, m_networkName;
  Timetable const * m_timetable;
  std::vector<StopIdx> m_stops;
  Modes m_modes = kAllModes;
};

struct BoardRow
{
  std::string m_networkId;
  Route m_route;
  std::string m_headsign;
  // UTC seconds, increasing.
  std::vector<int64_t> m_departures;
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
  // Sorted by first departure.
  std::vector<BoardRow> m_rows;
  std::vector<ExpiredNetwork> m_expired;
};

std::string DebugPrint(StopBoard::Status status);

StopBoard BuildStopBoard(std::vector<BoardSource> const & sources, int64_t nowUtc, UtcOffsetFn const & offset,
                         size_t maxPerRow = 3);
}  // namespace timetable
