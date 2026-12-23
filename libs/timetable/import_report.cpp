#include "timetable/import_report.hpp"

#include "base/assert.hpp"

namespace timetable
{
std::string DebugPrint(ImportReport::Status status)
{
  switch (status)
  {
  case ImportReport::Status::Ok: return "Ok";
  case ImportReport::Status::MissingFile: return "MissingFile";
  case ImportReport::Status::MissingColumn: return "MissingColumn";
  case ImportReport::Status::NoTrips: return "NoTrips";
  case ImportReport::Status::MissingStops: return "MissingStops";
  case ImportReport::Status::InvalidXml: return "InvalidXml";
  }
  UNREACHABLE();
}
}  // namespace timetable
