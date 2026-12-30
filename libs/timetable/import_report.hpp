#pragma once

#include <cstddef>
#include <string>

namespace timetable
{
struct ImportReport
{
  enum class Status
  {
    Ok,
    MissingFile,
    MissingColumn,
    NoTrips,
    MissingStops,
    InvalidXml,
  };

  Status m_status = Status::Ok;
  // Name of the file or column at fault, id of the first stop without position, or where the XML is invalid.
  std::string m_detail;
  // Unknown trip or stop, invalid time.
  size_t m_skippedStopTimes = 0;
  // Fewer than two stops, unknown route or service. A line of frequencies.txt that goes on for days or makes too many
  // trips counts for one.
  size_t m_skippedTrips = 0;
  // Shapes that go by the stops but that the timetable did not take, or that came after too many points of others.
  size_t m_refusedShapes = 0;
  bool m_stopTimesWereUngrouped = false;
};

std::string DebugPrint(ImportReport::Status status);
}  // namespace timetable
