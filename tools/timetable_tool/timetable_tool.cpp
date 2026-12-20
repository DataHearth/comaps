#include "timetable/date.hpp"
#include "timetable/departures.hpp"
#include "timetable/gtfs_importer.hpp"
#include "timetable/stop_locator.hpp"
#include "timetable/timetable_serdes.hpp"

#include "coding/zip_reader.hpp"

#include "base/exception.hpp"

#include <sys/resource.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

namespace
{
using namespace timetable;

int Usage()
{
  std::cerr << "Usage:\n"
               "  timetable_tool import <gtfs.zip> <output.cmtt>\n"
               "  timetable_tool departures <file.cmtt> <lat> <lon> <radius_m> <YYYYMMDD> <HH:MM>\n";
  return 2;
}

int Import(std::string const & zipPath, std::string const & outPath)
{
  auto const start = std::chrono::steady_clock::now();

  Timetable tt;
  ImportReport report;
  try
  {
    ZipGtfsSource source(zipPath);
    report = ImportGtfs(source, tt);
  }
  catch (RootException const & e)
  {
    std::cerr << "Cannot read " << zipPath << ": " << e.Msg() << '\n';
    return 1;
  }

  if (report.m_status != ImportReport::Status::Ok)
  {
    std::cerr << "Import failed: " << DebugPrint(report.m_status) << " " << report.m_detail << '\n';
    return 1;
  }

  if (!SaveAtomically(tt, outPath))
  {
    std::cerr << "Cannot write " << outPath << '\n';
    return 1;
  }
  auto const seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

  size_t trips = 0;
  for (PatternIdx p = 0; p < tt.PatternCount(); ++p)
    trips += tt.TripsOf(p).size();

  rusage usage;
  getrusage(RUSAGE_SELF, &usage);

  std::cout << "skipped stop_times: " << report.m_skippedStopTimes << "\n"
            << "skipped trips: " << report.m_skippedTrips << "\n"
            << "stop_times were ungrouped: " << (report.m_stopTimesWereUngrouped ? "yes" : "no") << "\n"
            << "stops: " << tt.Stops().size() << "\n"
            << "routes: " << tt.Routes().size() << "\n"
            << "patterns: " << tt.PatternCount() << "\n"
            << "trips: " << trips << "\n"
            << "valid: " << DebugPrint(tt.ValidFrom()) << " .. " << DebugPrint(tt.ValidTo()) << "\n"
            << "file size: " << std::filesystem::file_size(outPath) << " bytes\n"
            << "duration: " << seconds << " s\n"
            << "peak memory: " << usage.ru_maxrss / 1024 << " MB\n";
  return 0;
}

int PrintDepartures(std::string const & path, double lat, double lon, double radiusM, std::string const & dateArg,
                    std::string const & timeArg)
{
  auto const date = ParseGtfsDate(dateArg);
  unsigned hours, minutes;
  if (!date || sscanf(timeArg.c_str(), "%u:%u", &hours, &minutes) != 2)
    return Usage();

  Timetable tt;
  auto const status = LoadFromFile(path, tt);
  if (status != LoadStatus::Ok)
  {
    std::cerr << "Cannot load " << path << ": " << DebugPrint(status) << '\n';
    return 1;
  }

  auto const stops = StopLocator(tt).FindNear({lat, lon}, radiusM);
  auto const result = GetDepartures(tt, stops, *date, hours * 3600 + minutes * 60);

  std::cout << "status: " << DebugPrint(result.m_status) << ", stops: " << stops.size() << '\n';
  for (auto const & row : result.m_rows)
  {
    std::cout << tt.Routes()[row.m_route].m_shortName << " -> " << row.m_headsign << ":";
    for (auto const & departure : row.m_departures)
      std::cout << ' ' << departure.m_waitSec / 60 << " min";
    std::cout << '\n';
  }
  return 0;
}
}  // namespace

int main(int argc, char ** argv)
{
  if (argc == 4 && std::string(argv[1]) == "import")
    return Import(argv[2], argv[3]);
  if (argc == 8 && std::string(argv[1]) == "departures")
    return PrintDepartures(argv[2], std::atof(argv[3]), std::atof(argv[4]), std::atof(argv[5]), argv[6], argv[7]);
  return Usage();
}
