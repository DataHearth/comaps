#include "timetable/date.hpp"
#include "timetable/departures.hpp"
#include "timetable/gtfs_importer.hpp"
#include "timetable/http_fetcher.hpp"
#include "timetable/network_directory.hpp"
#include "timetable/network_store.hpp"
#include "timetable/realtime.hpp"
#include "timetable/realtime_feed.hpp"
#include "timetable/siri_decoder.hpp"
#include "timetable/stop_locator.hpp"
#include "timetable/timetable_serdes.hpp"

#include "indexer/classificator.hpp"
#include "indexer/classificator_loader.hpp"
#include "indexer/feature.hpp"
#include "indexer/feature_algo.hpp"
#include "indexer/feature_processor.hpp"
#include "indexer/ftypes_matcher.hpp"
#include "indexer/search_string_utils.hpp"

#include "geometry/distance_on_sphere.hpp"
#include "geometry/mercator.hpp"

#include "i18n/localisation.hpp"

#include "base/exception.hpp"
#include "base/file_name_utils.hpp"
#include "base/string_utils.hpp"

#include "defines.hpp"

#include <sys/resource.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace
{
using namespace timetable;

int Usage()
{
  std::cerr << "Usage:\n"
               "  timetable_tool import <gtfs-or-netex.zip> <output.cmtt>\n"
               "  timetable_tool departures <file.cmtt> <lat> <lon> <radius_m> <YYYYMMDD> <HH:MM>\n"
               "  timetable_tool match <mwm_dir> <map_name> <file.cmtt> <output.csv>\n"
               "  timetable_tool networks <directory.json> <map_name>\n"
               "  timetable_tool probe <url>\n"
               "  timetable_tool install <store_dir> <directory.json> <network_id>\n"
               "  timetable_tool add <store_dir> <gtfs_url>\n"
               "  timetable_tool rt-dump gtfs-rt|siri <file>\n";
  return 2;
}

int Import(std::string const & zipPath, std::string const & outPath)
{
  auto const start = std::chrono::steady_clock::now();

  Timetable tt;
  ImportReport report;
  try
  {
    report = ImportArchive(zipPath, tt);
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
            << "stops: " << tt.StopCount() << "\n"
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

std::string NormalizeName(std::string_view name)
{
  std::string result;
  for (auto const & token : search::NormalizeAndTokenizeString(name))
    result += strings::ToUtf8(token);
  return result;
}

std::string CsvField(std::string_view value)
{
  if (value.find_first_of(",\"\n\r") == std::string_view::npos)
    return std::string(value);
  std::string quoted = "\"";
  for (char const c : value)
  {
    if (c == '"')
      quoted += '"';
    quoted += c;
  }
  return quoted + '"';
}

struct MatchStats
{
  size_t m_objects = 0;
  size_t m_matched = 0;
  size_t m_nameDiffers = 0;
  size_t m_inCoverage = 0;
  size_t m_matchedInCoverage = 0;
  std::vector<double> m_distances;
};

double Percent(size_t part, size_t whole)
{
  return whole == 0 ? 0.0 : 100.0 * part / whole;
}

int Match(std::string const & mwmDir, std::string const & mapName, std::string const & ttPath,
          std::string const & csvPath)
{
  double constexpr kAnyNameRadiusM = 30.0;
  double constexpr kSameNameRadiusM = 150.0;
  double constexpr kStationRadiusM = 150.0;
  double constexpr kCoverageRadiusM = 1000.0;

  Timetable tt;
  auto const status = LoadFromFile(ttPath, tt);
  if (status != LoadStatus::Ok)
  {
    std::cerr << "Cannot load " << ttPath << ": " << DebugPrint(status) << '\n';
    return 1;
  }

  try
  {
    classificator::Load();
  }
  catch (RootException const & e)
  {
    std::cerr << "Cannot load the classificator from the resources directory: " << e.Msg() << '\n';
    return 1;
  }

  std::ofstream csv(csvPath);
  if (!csv)
  {
    std::cerr << "Cannot write " << csvPath << '\n';
    return 1;
  }
  csv << "type,map_name,lat,lon,gtfs_stops,nearest_distance_m,nearest_name\n";

  StopLocator const locator(tt);
  std::vector<bool> reached(tt.StopCount(), false);
  std::map<std::string, MatchStats> statsByType;

  auto const & stopChecker = ftypes::IsPublicTransportStopChecker::Instance();
  // IsRailwayStationChecker compares types truncated to two levels, so it also covers railway-station-subway.
  auto const & stationChecker = ftypes::IsRailwayStationChecker::Instance();

  std::string const mapPath = base::JoinPath(mwmDir, mapName + DATA_FILE_EXTENSION);
  try
  {
    feature::ForEachFeature(mapPath, [&](FeatureType & f, uint32_t)
    {
      uint32_t stationType = 0, stopType = 0;
      f.ForEachType([&](uint32_t type)
      {
        if (stationType == 0 && stationChecker(type))
          stationType = type;
        else if (stopType == 0 && stopChecker(type))
          stopType = type;
      });
      if (stationType == 0 && stopType == 0)
        return;

      std::string const type = classif().GetReadableObjectName(stationType != 0 ? stationType : stopType);
      std::string const name(f.GetName(localisation::kDefaultNameIndex));
      ms::LatLon const pos = mercator::ToLatLon(feature::GetCenter(f));

      auto const found = stationType != 0 ? locator.FindNear(pos, kStationRadiusM)
                                          : locator.FindForMapObject(pos, name, kAnyNameRadiusM, kSameNameRadiusM);
      auto & stats = statsByType[type];
      ++stats.m_objects;
      bool const inCoverage = !locator.FindNear(pos, kCoverageRadiusM).empty();
      if (inCoverage)
        ++stats.m_inCoverage;

      csv << CsvField(type) << ',' << CsvField(name) << ',' << strings::to_string_dac(pos.m_lat, 6) << ','
          << strings::to_string_dac(pos.m_lon, 6) << ',' << found.size();
      if (found.empty())
      {
        csv << ",,\n";
        return;
      }

      StopIdx const nearest = found.front();
      double const distanceM = ms::DistanceOnEarth(pos, tt.StopPos(nearest));
      csv << ',' << strings::to_string_dac(distanceM, 1) << ',' << CsvField(tt.StopName(nearest)) << '\n';

      ++stats.m_matched;
      if (inCoverage)
        ++stats.m_matchedInCoverage;
      if (NormalizeName(name) != NormalizeName(tt.StopName(nearest)))
        ++stats.m_nameDiffers;
      stats.m_distances.push_back(distanceM);
      for (StopIdx const stop : found)
        reached[stop] = true;
    });
  }
  catch (RootException const & e)
  {
    std::cerr << "Cannot read map " << mapPath << ": " << e.Msg() << '\n';
    return 1;
  }

  csv.close();
  if (!csv)
  {
    std::cerr << "Cannot write " << csvPath << '\n';
    return 1;
  }

  for (auto & [type, stats] : statsByType)
  {
    double median = 0.0;
    if (!stats.m_distances.empty())
    {
      auto const mid = stats.m_distances.begin() + stats.m_distances.size() / 2;
      std::nth_element(stats.m_distances.begin(), mid, stats.m_distances.end());
      median = *mid;
    }
    std::cout << type << ": objects " << stats.m_objects << ", matched " << Percent(stats.m_matched, stats.m_objects)
              << "%, name differs " << Percent(stats.m_nameDiffers, stats.m_matched) << "% of matched, median distance "
              << median << " m, within " << kCoverageRadiusM << " m of a GTFS stop " << stats.m_inCoverage
              << ", matched among them " << Percent(stats.m_matchedInCoverage, stats.m_inCoverage) << "%\n";
  }
  std::cout << "GTFS stops never reached: " << std::count(reached.begin(), reached.end(), false) << " of "
            << tt.StopCount() << '\n';
  return 0;
}
bool LoadDirectory(std::string const & path, NetworkDirectory & directory)
{
  std::ifstream in(path, std::ios::binary);
  std::string const json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (!in.is_open() || !directory.Load(json))
  {
    std::cerr << "Cannot read the directory " << path << '\n';
    return false;
  }
  return true;
}

int PrintNetworks(std::string const & directoryPath, std::string const & mapName)
{
  NetworkDirectory directory;
  if (!LoadDirectory(directoryPath, directory))
    return 1;

  for (auto const * network : directory.ForMaps({mapName}))
    std::cout << network->m_id << '\t' << network->m_name << '\t' << network->m_license << '\n';
  return 0;
}

int PrintProbe(std::string const & url)
{
  HttpFetcher fetcher;
  auto const result = fetcher.Probe(url);
  if (!result.m_ok)
  {
    std::cerr << "Probe failed\n";
    return 1;
  }
  std::cout << "signature: " << result.m_signature << '\n';
  return 0;
}

uint64_t NowSec()
{
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

int PrintInstallResult(NetworkStore const & store, InstallResult const & result)
{
  std::cout << "status: " << DebugPrint(result.m_status) << '\n';
  if (result.m_status == InstallStatus::ImportFailed)
    std::cout << "import: " << DebugPrint(result.m_report.m_status) << " " << result.m_report.m_detail << '\n';

  if (auto const * installed = store.Find(result.m_id))
  {
    std::cout << "id: " << installed->m_info.m_id << "\nname: " << installed->m_info.m_name
              << "\nvalid: " << DebugPrint(installed->m_validFrom) << " .. " << DebugPrint(installed->m_validTo)
              << "\nsignature: " << installed->m_signature << '\n';
    std::error_code ec;
    auto const size = std::filesystem::file_size(store.TimetablePath(result.m_id), ec);
    if (!ec)
      std::cout << "file size: " << size << " bytes\n";
  }
  return result.m_status == InstallStatus::Ok || result.m_status == InstallStatus::UpToDate ? 0 : 1;
}

int InstallNetwork(std::string const & storeDir, std::string const & directoryPath, std::string const & id)
{
  NetworkDirectory directory;
  if (!LoadDirectory(directoryPath, directory))
    return 1;

  auto const * info = directory.Find(id);
  if (!info)
  {
    std::cerr << "Unknown network " << id << '\n';
    return 1;
  }

  HttpFetcher fetcher;
  NetworkStore store(storeDir, fetcher);
  auto const start = std::chrono::steady_clock::now();
  auto const result = store.Find(id) ? store.Update(id, NowSec()) : store.Install(*info, NowSec());
  auto const seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  int const code = PrintInstallResult(store, result);
  std::cout << "duration: " << seconds << " s\n";
  return code;
}

int AddNetwork(std::string const & storeDir, std::string const & url)
{
  HttpFetcher fetcher;
  NetworkStore store(storeDir, fetcher);
  auto const start = std::chrono::steady_clock::now();
  auto const result = store.AddCustom(url, NowSec());
  auto const seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  int const code = PrintInstallResult(store, result);
  std::cout << "duration: " << seconds << " s\n";
  return code;
}

int DumpRealtime(std::string const & spec, std::string const & path)
{
  std::optional<RealtimeFeed::Spec> feedSpec;
  if (spec == "gtfs-rt")
    feedSpec = RealtimeFeed::Spec::GtfsRt;
  else if (spec == "siri")
    feedSpec = RealtimeFeed::Spec::Siri;
  else
    return Usage();

  if (!std::ifstream(path, std::ios::binary))
  {
    std::cerr << "Cannot read " << path << '\n';
    return 1;
  }

  auto const feed = DecodeFeedFile(*feedSpec, path);
  if (!feed)
  {
    std::cout << "unreadable\n";
    return 1;
  }

  size_t stopUpdates = 0;
  for (auto const & trip : feed->m_trips)
    stopUpdates += trip.m_stops.size();
  std::cout << "timestamp: " << feed->m_timestampUtc << "\ntrips: " << feed->m_trips.size()
            << "\nstop updates: " << stopUpdates
            << "\ncancelled trips: " << std::ranges::count_if(feed->m_trips, &RtTripUpdate::m_cancelled)
            << "\nalerts: " << feed->m_alerts.size() << '\n';
  return 0;
}
}  // namespace

int main(int argc, char ** argv)
{
  if (argc == 4 && std::string(argv[1]) == "import")
    return Import(argv[2], argv[3]);
  if (argc == 8 && std::string(argv[1]) == "departures")
    return PrintDepartures(argv[2], std::atof(argv[3]), std::atof(argv[4]), std::atof(argv[5]), argv[6], argv[7]);
  if (argc == 6 && std::string(argv[1]) == "match")
    return Match(argv[2], argv[3], argv[4], argv[5]);
  if (argc == 4 && std::string(argv[1]) == "networks")
    return PrintNetworks(argv[2], argv[3]);
  if (argc == 3 && std::string(argv[1]) == "probe")
    return PrintProbe(argv[2]);
  if (argc == 5 && std::string(argv[1]) == "install")
    return InstallNetwork(argv[2], argv[3], argv[4]);
  if (argc == 4 && std::string(argv[1]) == "add")
    return AddNetwork(argv[2], argv[3]);
  if (argc == 4 && std::string(argv[1]) == "rt-dump")
    return DumpRealtime(argv[2], argv[3]);
  return Usage();
}
