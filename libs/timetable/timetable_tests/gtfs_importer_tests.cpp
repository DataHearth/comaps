#include "testing/testing.hpp"

#include "timetable/departures.hpp"
#include "timetable/gtfs_importer.hpp"

#include "platform/platform.hpp"

#include "coding/file_writer.hpp"
#include "coding/internal/file_data.hpp"
#include "coding/zip_creator.hpp"

#include "base/scope_guard.hpp"

#include <algorithm>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace gtfs_importer_tests
{
using namespace timetable;

using Files = std::map<std::string, std::string>;

class MemoryGtfsSource : public GtfsSource
{
public:
  explicit MemoryGtfsSource(Files files) : m_files(std::move(files)) {}

  bool Read(std::string const & file, std::function<void(char const *, size_t)> const & onBlock) override
  {
    auto const it = m_files.find(file);
    if (it == m_files.end())
      return false;
    onBlock(it->second.data(), it->second.size());
    return true;
  }

private:
  Files m_files;
};

Files MiniFeed()
{
  return {
      {"agency.txt", "agency_name,agency_url,agency_timezone\nMini,https://example.org,Europe/Paris\n"},
      {"stops.txt", "stop_id,stop_name,stop_lat,stop_lon\nA,A,43.600,1.440\nB,B,43.605,1.445\nC,C,43.610,1.450\n"},
      {"routes.txt", "route_id,route_short_name,route_long_name,route_type,route_color\nR1,1,Line 1,3,FF0000\n"},
      {"calendar.txt",
       "service_id,monday,tuesday,wednesday,thursday,friday,saturday,sunday,start_date,end_date\n"
       "WK,1,1,1,1,1,0,0,20261214,20261225\n"},
      {"trips.txt", "route_id,service_id,trip_id,trip_headsign\nR1,WK,T1,\n"},
      {"stop_times.txt",
       "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
       "T1,08:00:00,08:00:00,A,1\nT1,08:05:00,08:05:00,B,2\nT1,08:12:00,08:12:00,C,3\n"},
  };
}

std::string MakeZip(Files const & files, std::string const & folder)
{
  std::vector<std::string> paths, namesInZip;
  for (auto const & [name, contents] : files)
  {
    paths.push_back(GetPlatform().TmpPathForFile("gtfs_importer_tests_" + name));
    namesInZip.push_back(folder + name);
    FileWriter(paths.back()).Write(contents.data(), contents.size());
  }
  std::string const zipPath = GetPlatform().TmpPathForFile("gtfs_importer_tests.zip");
  TEST(CreateZipFromFiles(paths, namesInZip, zipPath), ());
  for (auto const & path : paths)
    TEST(base::DeleteFileX(path), (path));
  return zipPath;
}

Timetable ImportOk(Files const & files)
{
  MemoryGtfsSource src(files);
  Timetable tt;
  auto const report = ImportGtfs(src, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  return tt;
}

std::vector<bool> ApproximateStops(Timetable const & tt, Trip const & trip)
{
  std::vector<bool> result;
  for (auto const & step : tt.Profile(trip.m_profile))
    result.push_back(step.m_approximate);
  return result;
}

UNIT_TEST(GtfsImporter_MiniFeed)
{
  MemoryGtfsSource src(MiniFeed());
  Timetable tt;
  auto const report = ImportGtfs(src, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  TEST_EQUAL(tt.StopCount(), 3, ());
  TEST_EQUAL(tt.Routes()[0].m_color, 0xFF0000, ());
  TEST_EQUAL(tt.TripsOf(0).size(), 1, ());
  TEST_EQUAL(tt.Headsign(tt.TripsOf(0)[0]), "C", ());
  TEST_EQUAL(tt.DepartureSec(tt.TripsOf(0)[0], 1), 29100, ());
  TEST(tt.IsActive(0, Date{2026, 12, 21}), ());
  TEST(!tt.IsActive(0, Date{2026, 12, 20}), ());  // Sunday
}

UNIT_TEST(GtfsImporter_NamesTheFeedAfterMostAgencies)
{
  auto files = MiniFeed();
  files["agency.txt"] =
      "agency_name,agency_url,agency_timezone\n"
      "CFF,https://example.org,Europe/Zurich\n"
      "SNCF VOYAGEURS,https://example.org,Europe/Paris\n"
      "SNCF Voyageurs SA,https://example.org,Europe/Paris\n";
  MemoryGtfsSource src(files);
  Timetable tt;
  auto const report = ImportGtfs(src, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  TEST_EQUAL(tt.AgencyName(), "SNCF VOYAGEURS", ());
  TEST_EQUAL(tt.Timezone(), "Europe/Zurich", ());
}

UNIT_TEST(GtfsImporter_NamesTheFeedAfterTheAgencyRunningMostRoutes)
{
  auto files = MiniFeed();
  files["agency.txt"] =
      "agency_id,agency_name,agency_url,agency_timezone\n"
      "op1,Arc-en-Ciel 2,https://example.org,Europe/Paris\n"
      "op2,Arc-en-Ciel 3,https://example.org,Europe/Paris\n"
      "net,Transvilles,https://example.org,Europe/Paris\n";
  files["routes.txt"] = "route_id,route_short_name,route_long_name,route_type,agency_id\nR1,1,Line 1,3,net\n";
  MemoryGtfsSource src(files);
  Timetable tt;
  auto const report = ImportGtfs(src, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  TEST_EQUAL(tt.AgencyName(), "Transvilles", ());
}

UNIT_TEST(GtfsImporter_SpaceAfterSeparator)
{
  Files files = MiniFeed();
  for (auto & [name, contents] : files)
  {
    std::string spaced;
    for (char const c : contents)
      spaced += c == ',' ? std::string(", ") : std::string(1, c);
    contents = std::move(spaced);
  }
  MemoryGtfsSource src(files);
  Timetable tt;
  auto const report = ImportGtfs(src, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  TEST_EQUAL(tt.StopCount(), 3, ());
  TEST_EQUAL(tt.TripsOf(0).size(), 1, ());
}

UNIT_TEST(GtfsImporter_CalendarDatesOnly)
{
  auto files = MiniFeed();
  files.erase("calendar.txt");
  files["calendar_dates.txt"] = "service_id,date,exception_type\nWK,20261221,1\nWK,20261222,2\n";
  MemoryGtfsSource src(files);
  Timetable tt;
  TEST_EQUAL(ImportGtfs(src, tt).m_status, ImportReport::Status::Ok, ());
  TEST(tt.IsActive(0, Date{2026, 12, 21}), ());
  TEST(!tt.IsActive(0, Date{2026, 12, 22}), ());
}

UNIT_TEST(GtfsImporter_UngroupedStopTimes)
{
  auto files = MiniFeed();
  files["trips.txt"] += "R1,WK,T2,\n";
  files["stop_times.txt"] =
      "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
      "T1,08:12:00,08:12:00,C,3\nT2,09:00:00,09:00:00,A,1\nT1,08:00:00,08:00:00,A,1\n"
      "T2,09:12:00,09:12:00,C,3\nT1,08:05:00,08:05:00,B,2\nT2,09:05:00,09:05:00,B,2\n";
  MemoryGtfsSource src(files);
  Timetable tt;
  auto const report = ImportGtfs(src, tt);
  TEST(report.m_stopTimesWereUngrouped, ());
  TEST_EQUAL(tt.PatternCount(), 1, ());
  TEST_EQUAL(tt.TripsOf(0).size(), 2, ());
  TEST_EQUAL(tt.DepartureSec(tt.TripsOf(0)[1], 2), 33120, ());
}

UNIT_TEST(GtfsImporter_InterpolatesMissingTimes)
{
  auto files = MiniFeed();
  files["stop_times.txt"] =
      "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
      "T1,08:00:00,08:00:00,A,1\nT1,,,B,2\nT1,08:10:00,08:10:00,C,3\n";
  MemoryGtfsSource src(files);
  Timetable tt;
  TEST_EQUAL(ImportGtfs(src, tt).m_status, ImportReport::Status::Ok, ());
  TEST_EQUAL(tt.DepartureSec(tt.TripsOf(0)[0], 1), 29100, ());  // 08:05:00
}

UNIT_TEST(GtfsImporter_SkipsUnknownReferences)
{
  auto files = MiniFeed();
  files["stop_times.txt"] += "T1,08:20:00,08:20:00,NOWHERE,4\nGHOST,08:00:00,08:00:00,A,1\n";
  MemoryGtfsSource src(files);
  Timetable tt;
  auto const report = ImportGtfs(src, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, ());
  TEST_EQUAL(report.m_skippedStopTimes, 2, ());
  TEST_EQUAL(tt.Pattern(0).size(), 3, ());
}

UNIT_TEST(GtfsImporter_Frequencies)
{
  auto files = MiniFeed();
  files["frequencies.txt"] = "trip_id,start_time,end_time,headway_secs\nT1,10:00:00,10:30:00,600\n";
  MemoryGtfsSource src(files);
  Timetable tt;
  TEST_EQUAL(ImportGtfs(src, tt).m_status, ImportReport::Status::Ok, ());
  TEST_EQUAL(tt.TripsOf(0).size(), 3, ());
  TEST_EQUAL(tt.TripsOf(0)[2].m_startSec, 37200, ());  // 10:20:00
}

std::string const kFrequenciesHeader = "trip_id,start_time,end_time,headway_secs\n";

UNIT_TEST(GtfsImporter_FrequencyBounds)
{
  struct Kept
  {
    size_t m_trips, m_skipped;
    bool operator==(Kept const &) const = default;
  };
  auto files = MiniFeed();
  files["trips.txt"] += "R1,WK,T2,\n";
  files["stop_times.txt"] += "T2,08:00:00,08:00:00,A,1\nT2,08:05:00,08:05:00,B,2\nT2,08:12:00,08:12:00,C,3\n";
  auto const kept = [&files](std::string const & lines)
  {
    files["frequencies.txt"] = kFrequenciesHeader + lines;
    MemoryGtfsSource src(files);
    Timetable tt;
    auto const report = ImportGtfs(src, tt);
    TEST_EQUAL(report.m_status, ImportReport::Status::Ok, ());
    return Kept{tt.TripsOf(0).size(), report.m_skippedTrips};
  };
  // T2 has no line in all of them.
  TEST(kept("T1,10:00:00,10:30:00,4294967295\n") == (Kept{2, 0}), ("The next start would wrap to 09:59:59."));
  TEST(kept("T1,10:30:00,10:00:00,600\n") == (Kept{1, 0}), ());
  TEST(kept("T1,71:50:00,72:00:00,600\n") == (Kept{2, 0}), ());
  TEST(kept("T1,71:50:00,72:00:01,600\n") == (Kept{1, 1}), ("No trip at the time of the model either."));
  TEST(kept("T1,00:00:00,99999:00:00,3600\nT1,10:00:00,10:30:00,600\n") == (Kept{4, 1}), ());
}

UNIT_TEST(GtfsImporter_TooManyFrequencyTrips)
{
  auto files = MiniFeed();
  // 250,000 trips each.
  std::string const line = "T1,00:00:00,69:26:40,1\n";
  files["frequencies.txt"] =
      kFrequenciesHeader + line + line + line + "T1,00:00:00,69:26:41,1\nT1,10:00:00,10:30:00,600\n" + line;
  MemoryGtfsSource src(files);
  Timetable tt;
  auto report = ImportGtfs(src, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, ());
  TEST_EQUAL(tt.TripsOf(0).size(), 750'003, ("A line is taken whole or not at all."));
  TEST_EQUAL(report.m_skippedTrips, 2, ());

  // Read again from the start, as T1 comes back after T2.
  files["trips.txt"] += "R1,WK,T2,\n";
  files["stop_times.txt"] +=
      "T2,08:00:00,08:00:00,A,1\nT2,08:05:00,08:05:00,B,2\nT2,08:12:00,08:12:00,C,3\nT1,08:20:00,08:20:00,A,4\n";
  files["frequencies.txt"] = kFrequenciesHeader + line + line + line;
  MemoryGtfsSource ungrouped(files);
  report = ImportGtfs(ungrouped, tt);
  TEST(report.m_stopTimesWereUngrouped, ());
  TEST_EQUAL(report.m_skippedTrips, 0, ());
}

UNIT_TEST(GtfsImporter_Errors)
{
  Timetable tt;
  auto files = MiniFeed();
  files.erase("stop_times.txt");
  MemoryGtfsSource missing(files);
  auto report = ImportGtfs(missing, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::MissingFile, ());
  TEST_EQUAL(report.m_detail, "stop_times.txt", ());

  files = MiniFeed();
  files["stops.txt"] = "stop_id,stop_name\nA,A\n";
  MemoryGtfsSource noColumn(files);
  report = ImportGtfs(noColumn, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::MissingColumn, ());
  TEST_EQUAL(report.m_detail, "stops.txt:stop_lat", ());

  files = MiniFeed();
  files["stop_times.txt"] = "";
  MemoryGtfsSource empty(files);
  TEST_EQUAL(ImportGtfs(empty, tt).m_status, ImportReport::Status::NoTrips, ());
}

UNIT_TEST(GtfsImporter_ZipWithSubfolder)
{
  std::string const zipPath = MakeZip(MiniFeed(), "export/");
  SCOPE_GUARD(removeZip, [&zipPath] { base::DeleteFileX(zipPath); });
  ZipGtfsSource src(zipPath);
  Timetable tt;
  TEST_EQUAL(ImportGtfs(src, tt).m_status, ImportReport::Status::Ok, ());
  TEST_EQUAL(tt.StopCount(), 3, ());
}

UNIT_TEST(GtfsImporter_PickupAndDropOffTypes)
{
  auto files = MiniFeed();
  files["stop_times.txt"] =
      "trip_id,arrival_time,departure_time,stop_id,stop_sequence,pickup_type,drop_off_type\n"
      "T1,08:00:00,08:00:00,A,1,0,1\n"
      "T1,08:01:00,08:01:00,B,2,1,0\n"
      "T1,08:02:00,08:02:00,C,3,2,3\n"
      "T1,08:03:00,08:03:00,A,4,3,2\n"
      "T1,08:04:00,08:04:00,B,5,,\n"
      "T1,08:05:00,08:05:00,C,6,9,9\n"
      "T1,08:06:00,08:06:00,A,7,1,1\n"
      "T1,08:07:00,08:07:00,B,8,2,2\n";
  auto const tt = ImportOk(files);
  std::vector<PatternStop> const expected = {
      {.m_stop = 0, .m_noPickup = false, .m_noDropOff = true},
      {.m_stop = 1, .m_noPickup = true},
      {.m_stop = 2, .m_noPickup = false, .m_phonePickup = true},
      {.m_stop = 0, .m_noPickup = false, .m_phoneDropOff = true},
      {.m_stop = 1, .m_noPickup = false},
      {.m_stop = 2, .m_noPickup = false},
      {.m_stop = 0, .m_noPickup = true, .m_noDropOff = true},
      {.m_stop = 1, .m_noPickup = false, .m_phonePickup = true, .m_phoneDropOff = true},
  };
  TEST(std::ranges::equal(tt.Pattern(0), expected), ());
}

UNIT_TEST(GtfsImporter_InterpolatedTimesAreApproximate)
{
  auto files = MiniFeed();
  // Feeds set timepoint to 0 on times they do publish, so it tells nothing.
  files["stop_times.txt"] =
      "trip_id,arrival_time,departure_time,stop_id,stop_sequence,timepoint\n"
      "T1,08:00:00,08:00:00,A,1,0\nT1,,,B,2,1\nT1,08:10:00,,C,3,0\nT1,,,A,4,0\nT1,,08:20:00,B,5,0\n";
  auto const tt = ImportOk(files);
  TEST_EQUAL(ApproximateStops(tt, tt.TripsOf(0)[0]), (std::vector<bool>{false, true, false, true, false}), ());
}

UNIT_TEST(GtfsImporter_FrequenciesAreApproximateUnlessExact)
{
  auto files = MiniFeed();
  files["stop_times.txt"] =
      "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
      "T1,08:00:00,08:00:00,A,1\nT1,,,B,2\nT1,08:12:00,08:12:00,C,3\n";
  files["frequencies.txt"] =
      "trip_id,start_time,end_time,headway_secs,exact_times\n"
      "T1,10:00:00,10:10:00,600,1\nT1,11:00:00,11:10:00,600,0\nT1,12:00:00,12:10:00,600,\n";
  std::vector<bool> const interpolated = {false, true, false};
  std::vector<bool> const all = {true, true, true};
  auto tt = ImportOk(files);
  auto trips = tt.TripsOf(0);
  TEST_EQUAL(trips.size(), 3, ());
  TEST_EQUAL(ApproximateStops(tt, trips[0]), interpolated, ());
  TEST_EQUAL(ApproximateStops(tt, trips[1]), all, ());
  TEST_EQUAL(ApproximateStops(tt, trips[2]), all, ());

  files["frequencies.txt"] = "trip_id,start_time,end_time,headway_secs\nT1,10:00:00,10:10:00,600\n";
  tt = ImportOk(files);
  TEST_EQUAL(ApproximateStops(tt, tt.TripsOf(0)[0]), all, ());
}

std::vector<PublishedTransfer> Transfers(Files files, std::string const & transfers)
{
  files["transfers.txt"] = transfers;
  auto const tt = ImportOk(files);
  return {tt.Transfers().begin(), tt.Transfers().end()};
}

UNIT_TEST(GtfsImporter_TransferTypes)
{
  std::vector<PublishedTransfer> const expected = {{0, 0, 180}, {0, 1, 0}, {1, 0, kForbiddenTransfer}};
  TEST(Transfers(MiniFeed(),
                 "from_stop_id,to_stop_id,transfer_type,min_transfer_time\n"
                 "A,A,2,180\n"
                 "A,B,2,0\n"
                 "B,A,3,\n"
                 // Recommended, timed, in-seat and unknown types tell no time.
                 "A,C,0,\nC,A,1,60\nB,C,4,60\nC,B,5,60\nB,B,,60\n"
                 // No usable time.
                 "C,C,2,\nA,C,2,-5\nA,C,2,soon\n"
                 "NOWHERE,A,2,60\nA,NOWHERE,3,\n") == expected,
       ());
  // Optional file: a broken one does not cost the timetable.
  TEST(Transfers(MiniFeed(), "from_stop_id,to_stop_id\nA,B\n").empty(), ());
  TEST(Transfers(MiniFeed(), "").empty(), ());
}

UNIT_TEST(GtfsImporter_TransferTimeOfMoreThanADay)
{
  std::vector<PublishedTransfer> const expected = {{0, 1, 86400}};
  TEST(Transfers(MiniFeed(),
                 "from_stop_id,to_stop_id,transfer_type,min_transfer_time\n"
                 "A,B,2,86400\nA,B,2,86401\nB,A,2,86401\nA,C,2,4294967000\nC,A,2,4294967295\n") == expected,
       ());
}

UNIT_TEST(GtfsImporter_TransfersOfARouteOrTripAreIgnored)
{
  std::vector<PublishedTransfer> const expected = {{0, 1, 120}};
  TEST(Transfers(MiniFeed(),
                 "from_stop_id,to_stop_id,from_route_id,to_route_id,from_trip_id,to_trip_id,transfer_type,"
                 "min_transfer_time\n"
                 "A,B,,,,,2,120\n"
                 "A,B,R1,,,,3,\nA,B,,R1,,,3,\nA,B,,,T1,,3,\nA,B,,,,T1,3,\n") == expected,
       ());
}

UNIT_TEST(GtfsImporter_TransferOfAStationAppliesToItsStops)
{
  auto files = MiniFeed();
  // A and B are platforms of S, where E is an entrance; C stands alone.
  files["stops.txt"] =
      "stop_id,stop_name,stop_lat,stop_lon,location_type,parent_station\n"
      "A,A,43.600,1.440,0,S\nB,B,43.605,1.445,0,S\nC,C,43.610,1.450,0,\nS,S,43.602,1.442,1,\n"
      "E,E,43.602,1.442,2,S\n";
  std::string const header = "from_stop_id,to_stop_id,transfer_type,min_transfer_time\n";

  std::vector<PublishedTransfer> const station = {{0, 0, 300}, {0, 1, 300}, {0, 2, 240},
                                                  {1, 0, 300}, {1, 1, 300}, {1, 2, 240}};
  TEST(Transfers(files, header + "S,S,2,300\nS,C,2,240\n") == station, ());

  // The most precise line wins, wherever it stands: two stops, then one stop and a station, then two stations.
  std::vector<PublishedTransfer> const precise = {{0, 0, 200}, {0, 1, 60}, {1, 0, kForbiddenTransfer}, {1, 1, 300}};
  std::vector<std::string> lines = {"A,B,2,60\n", "A,S,2,200\n", "S,S,2,300\n", "B,A,3,\n"};
  std::ranges::sort(lines);
  do
  {
    std::string transfers = header;
    for (auto const & line : lines)
      transfers += line;
    TEST(Transfers(files, transfers) == precise, (transfers));
  }
  while (std::ranges::next_permutation(lines).found);

  // Between equally precise lines, the most careful one.
  std::vector<PublishedTransfer> const careful = {{0, 0, 200}, {0, 1, 250}, {1, 1, 250}};
  TEST(Transfers(files, header + "A,S,2,200\nS,B,2,250\n") == careful, ());
  TEST(Transfers(files, header + "S,B,2,250\nA,S,2,200\n") == careful, ());
  std::vector<PublishedTransfer> const swapped = {{0, 0, 250}, {0, 1, 250}, {1, 1, 200}};
  TEST(Transfers(files, header + "A,S,2,250\nS,B,2,200\n") == swapped, ());
}

UNIT_TEST(GtfsImporter_TooManyTransfersOfStations)
{
  struct Kept
  {
    size_t m_ofS = 0, m_ofT = 0, m_ofPlatforms = 0;
    bool operator==(Kept const &) const = default;
  };
  // S has |platforms| platforms, T has one, A and B belong to no station. A trip calls at all of them.
  auto const kept = [](uint32_t platforms)
  {
    auto files = MiniFeed();
    files["stops.txt"] =
        "stop_id,stop_name,stop_lat,stop_lon,parent_station\n"
        "A,A,43.600,1.440,\nB,B,43.605,1.445,\nT,T,43.6,1.44,\nT1,T1,43.6,1.44,T\nS,S,43.6,1.44,\n";
    files["trips.txt"] += "R1,WK,T2,\n";
    files["stop_times.txt"] =
        "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
        "T1,08:00:00,08:00:00,A,1\nT1,08:05:00,08:05:00,B,2\nT1,08:12:00,08:12:00,T1,3\n";
    for (uint32_t i = 0; i < platforms; ++i)
    {
      auto const n = std::to_string(i);
      files["stops.txt"] += "S" + n + ",S,43.6,1.44,S\n";
      files["stop_times.txt"] += "T2,08:00:00,08:00:00,S" + n + "," + n + "\n";
    }
    Kept result;
    for (auto const & t : Transfers(files,
                                    "from_stop_id,to_stop_id,transfer_type,min_transfer_time\n"
                                    "S,S,2,60\nS,S,2,300\nS,S,2,60\nT,T,2,60\nA,B,2,60\n"))
    {
      if (t.m_from >= 5 && t.m_to >= 5 && t.m_minSec == 300)
        ++result.m_ofS;
      else if (t == PublishedTransfer{3, 3, 60})
        ++result.m_ofT;
      else if (t == PublishedTransfer{0, 1, 60})
        ++result.m_ofPlatforms;
      else
        TEST(false, (t.m_from, t.m_to, t.m_minSec));
    }
    return result;
  };
  TEST(kept(708) == (Kept{501'264, 1, 1}), ("A line written again does not count again."));
  TEST(kept(1000) == (Kept{1'000'000, 0, 1}), ());
  TEST(kept(1001) == (Kept{0, 1, 1}), ("A line is taken whole or not at all."));
}

UNIT_TEST(GtfsImporter_NoTransferWhereNoTripCalls)
{
  auto files = MiniFeed();
  files["stops.txt"] += "D,D,43.620,1.460\n";
  std::vector<PublishedTransfer> const expected = {{0, 1, 60}};
  TEST(Transfers(files, "from_stop_id,to_stop_id,transfer_type,min_transfer_time\nA,D,2,60\nD,D,3,\nA,B,2,60\n") ==
           expected,
       ());
}

UNIT_TEST(GtfsImporter_NewColumnsKeepTheDepartures)
{
  auto files = MiniFeed();
  files["trips.txt"] += "R1,WK,T2,\nR1,WK,T3,\n";
  files["frequencies.txt"] = "trip_id,start_time,end_time,headway_secs\nT3,08:20:00,08:40:00,600\n";
  files["stop_times.txt"] =
      "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
      "T1,08:00:00,08:00:00,A,1\nT1,08:05:00,08:05:00,B,2\nT1,08:12:00,08:12:00,C,3\n"
      "T2,08:10:00,08:10:00,A,1\nT2,,,B,2\nT2,08:22:00,08:22:00,C,3\n"
      "T3,08:00:00,08:00:00,A,1\nT3,08:05:00,08:05:00,B,2\nT3,08:12:00,08:12:00,C,3\n";
  auto const before = ImportOk(files);

  files["frequencies.txt"] = "trip_id,start_time,end_time,headway_secs,exact_times\nT3,08:20:00,08:40:00,600,1\n";
  files["transfers.txt"] = "from_stop_id,to_stop_id,transfer_type,min_transfer_time\nA,A,2,180\nA,B,3,\n";
  files["stop_times.txt"] =
      "trip_id,arrival_time,departure_time,stop_id,stop_sequence,pickup_type,drop_off_type\n"
      "T1,08:00:00,08:00:00,A,1,2,1\nT1,08:05:00,08:05:00,B,2,3,1\nT1,08:12:00,08:12:00,C,3,0,2\n"
      "T2,08:10:00,08:10:00,A,1,0,0\nT2,,,B,2,2,2\nT2,08:22:00,08:22:00,C,3,0,0\n"
      "T3,08:00:00,08:00:00,A,1,0,3\nT3,08:05:00,08:05:00,B,2,2,0\nT3,08:12:00,08:12:00,C,3,2,0\n";
  auto const after = ImportOk(files);
  TEST_GREATER(after.PatternCount(), before.PatternCount(), ("The marks must be there to change nothing."));

  using Shown = std::tuple<RouteIdx, std::string, std::vector<uint32_t>>;
  auto const shown = [](Timetable const & tt, StopIdx stop)
  {
    auto const departures = GetDepartures(tt, {stop}, Date{2026, 12, 21}, 7 * 3600, 10);
    std::vector<Shown> rows;
    for (auto const & row : departures.m_rows)
    {
      std::vector<uint32_t> times;
      for (auto const & d : row.m_departures)
        times.push_back(d.m_scheduledSec);
      rows.emplace_back(row.m_route, row.m_headsign, times);
    }
    return rows;
  };
  // 08:00, 08:10, 08:20 and 08:30 at A.
  TEST(shown(after, 0) == (std::vector<Shown>{{0, "C", {28800, 29400, 30000, 30600}}}), ());
  for (StopIdx stop = 0; stop < 3; ++stop)
    TEST(shown(after, stop) == shown(before, stop), (stop));
}

// Along the line of MiniFeed(), with a detour of about 100 m between B and C.
std::string const kShapeHeader = "shape_id,shape_pt_lat,shape_pt_lon,shape_pt_sequence\n";
std::vector<ms::LatLon> const kShapeFromB = {{43.605, 1.445}, {43.608, 1.446}, {43.61, 1.45}};

Files FeedWithShape()
{
  auto files = MiniFeed();
  files["trips.txt"] = "route_id,service_id,trip_id,trip_headsign,shape_id\nR1,WK,T1,,S1\n";
  files["shapes.txt"] = kShapeHeader +
                        "S1,43.600,1.440,1\nS1,43.6025,1.4425,2\nS1,43.605,1.445,3\n"
                        "S1,43.608,1.446,4\nS1,43.610,1.450,5\n";
  return files;
}

void TestShape(Timetable const & tt, PatternIdx pattern, uint32_t from, uint32_t to,
               std::vector<ms::LatLon> const & expected)
{
  auto const points = tt.ShapeBetween(pattern, from, to);
  TEST_EQUAL(points.size(), expected.size(), (points));
  for (size_t i = 0; i < points.size(); ++i)
    TEST(ms::AlmostEqualAbs(points[i], expected[i], 2e-6), (i, points));
}

UNIT_TEST(GtfsImporter_Shape)
{
  auto const tt = ImportOk(FeedWithShape());
  TestShape(tt, 0, 0, 1, {{43.6, 1.44}, {43.605, 1.445}});
  TestShape(tt, 0, 1, 2, kShapeFromB);
}

UNIT_TEST(GtfsImporter_ShapePointsInAnyOrder)
{
  auto files = FeedWithShape();
  files["trips.txt"] += "R1,WK,T2,,S2\n";
  files["stop_times.txt"] += "T2,09:00:00,09:00:00,B,1\nT2,09:05:00,09:05:00,C,2\n";
  // The sequence decides, as a number and with gaps, whether the points of a shape are together or not.
  std::vector<std::string> const s1 = {"S1,43.608,1.446,40\n", "S1,43.600,1.440,5\n", "S1,43.610,1.450,100\n",
                                       "S1,43.605,1.445,30\n"};
  std::vector<std::string> const s2 = {"S2,43.610,1.450,12\n", "S2,43.608,1.446,9\n", "S2,43.605,1.445,0\n"};
  std::string const together = s1[0] + s1[1] + s1[2] + s1[3] + s2[0] + s2[1] + s2[2];
  // The first points of S1 already make a shape, but not the right one.
  std::string const mixed = s1[0] + s1[1] + s1[2] + s2[0] + s1[3] + s2[1] + s2[2];
  for (auto const & lines : {together, mixed})
  {
    files["shapes.txt"] = kShapeHeader + lines;
    auto const tt = ImportOk(files);
    TestShape(tt, 0, 0, 1, {{43.6, 1.44}, {43.605, 1.445}});
    TestShape(tt, 0, 1, 2, kShapeFromB);
    TestShape(tt, 1, 0, 1, kShapeFromB);
  }
}

UNIT_TEST(GtfsImporter_NoRefusedShape)
{
  auto files = FeedWithShape();
  files["trips.txt"] += "R1,WK,T2,,S2\n";
  files["stop_times.txt"] += "T2,09:00:00,09:00:00,B,1\nT2,09:05:00,09:05:00,C,2\n";
  std::string const s1 = files["shapes.txt"].substr(kShapeHeader.size());
  std::string const s2 = "S2,43.605,1.445,1\nS2,43.608,1.446,2\nS2,43.610,1.450,3\n";
  // In the second file S1 comes back after S2: the shapes are read, then all read again.
  for (auto const & lines : {s1 + s2, s1 + s2 + "S1,43.610,1.450,6\n"})
  {
    files["shapes.txt"] = kShapeHeader + lines;
    MemoryGtfsSource src(files);
    Timetable tt;
    auto const report = ImportGtfs(src, tt);
    TEST_EQUAL(report.m_status, ImportReport::Status::Ok, ());
    TEST_EQUAL(report.m_refusedShapes, 0, ());
    TestShape(tt, 0, 1, 2, kShapeFromB);
    TestShape(tt, 1, 0, 1, kShapeFromB);
  }
}

UNIT_TEST(GtfsImporter_NoUsableShape)
{
  auto const good = FeedWithShape();
  auto const testStraight = [](Files const & files)
  {
    auto const tt = ImportOk(files);
    TEST_EQUAL(tt.TripsOf(0).size(), 1, ());
    TEST(tt.ShapeBetween(0, 0, 2).empty(), ());
  };

  auto files = good;
  files.erase("shapes.txt");
  testStraight(files);

  files = good;
  files["trips.txt"] = "route_id,service_id,trip_id,trip_headsign,shape_id\nR1,WK,T1,,\n";
  testStraight(files);

  files["trips.txt"] = "route_id,service_id,trip_id,trip_headsign,shape_id\nR1,WK,T1,,S2\n";
  testStraight(files);

  files = good;
  files["shapes.txt"] = "shape_id,shape_pt_lat,shape_pt_sequence\nS1,43.600,1\nS1,43.610,2\n";
  testStraight(files);

  // B is more than 500 m away.
  files["shapes.txt"] = kShapeHeader + "S1,43.600,1.440,1\nS1,43.600,1.453,2\nS1,43.610,1.450,3\n";
  testStraight(files);
}

UNIT_TEST(GtfsImporter_UnreadableShapePoints)
{
  auto files = FeedWithShape();
  // All between two good points, except those without a sequence.
  files["shapes.txt"] +=
      "S1,,,4\nS1,143.61,1.45,4\nS1,43.61,181,4\nS1,43.61,1e300,4\nS1,nan,1.45,4\nS1,43.70,1.45,x\n"
      "S1,43.70,1.45,-1\n";
  TestShape(ImportOk(files), 0, 1, 2, kShapeFromB);
}

UNIT_TEST(GtfsImporter_FirstShapeOfAPatternStays)
{
  auto files = FeedWithShape();
  // T1 names no shape, T2 and T3 two different ones; T0, which would name another, is never served.
  files["trips.txt"] =
      "route_id,service_id,trip_id,trip_headsign,shape_id\nR1,WK,T0,,S2\nR1,WK,T1,,\nR1,WK,T2,,S1\nR1,WK,T3,,S2\n";
  files["stop_times.txt"] =
      "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
      "T1,08:00:00,08:00:00,A,1\nT1,08:05:00,08:05:00,B,2\nT1,08:12:00,08:12:00,C,3\n"
      "T2,09:00:00,09:00:00,A,1\nT2,09:05:00,09:05:00,B,2\nT2,09:12:00,09:12:00,C,3\n"
      "T3,10:00:00,10:00:00,A,1\nT3,10:05:00,10:05:00,B,2\nT3,10:12:00,10:12:00,C,3\n";
  std::string const s2 = "S2,43.600,1.440,1\nS2,43.610,1.450,2\n";
  std::string const s1 = files["shapes.txt"].substr(kShapeHeader.size());
  for (auto const & lines : {s1 + s2, s2 + s1})
  {
    files["shapes.txt"] = kShapeHeader + lines;
    auto const tt = ImportOk(files);
    TEST_EQUAL(tt.PatternCount(), 1, ());
    TestShape(tt, 0, 1, 2, kShapeFromB);
  }
}

UNIT_TEST(GtfsImporter_ShapesWithUngroupedStopTimes)
{
  auto files = FeedWithShape();
  files["trips.txt"] += "R1,WK,T2,,S2\n";
  // Until the last line, T2 seems to call at A and C only, and its pattern comes first.
  files["stop_times.txt"] =
      "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
      "T2,09:00:00,09:00:00,A,1\nT2,09:05:00,09:05:00,C,2\n"
      "T1,08:00:00,08:00:00,A,1\nT1,08:05:00,08:05:00,B,2\nT1,08:12:00,08:12:00,C,3\n"
      "T2,09:12:00,09:12:00,B,3\n";
  auto const tt = ImportOk(files);
  TEST_EQUAL(tt.PatternCount(), 2, ());
  TestShape(tt, 0, 1, 2, kShapeFromB);
  TEST(tt.ShapeBetween(1, 0, 1).empty(), ());
}

// Each of |patternCount| patterns asks for its own cut of a shape of 10,000 points, which goes nowhere near its stops.
Files FeedWithLongShape(size_t patternCount)
{
  auto files = FeedWithShape();
  auto & stops = files["stops.txt"];
  auto & trips = files["trips.txt"];
  auto & times = files["stop_times.txt"];
  size_t constexpr kStopCount = 40;
  for (size_t i = 0; i < kStopCount; ++i)
    stops += "L" + std::to_string(i) + ",L,45.0,2.0\n";
  for (size_t i = 0; i < patternCount; ++i)
  {
    auto const id = "LT" + std::to_string(i);
    trips += "R1,WK," + id + ",,LONG\n";
    times += id + ",08:00:00,08:00:00,L" + std::to_string(i % kStopCount) + ",1\n";
    times += id + ",08:05:00,08:05:00,L" + std::to_string(i / kStopCount) + ",2\n";
  }
  std::string points;
  for (size_t i = 0; i < 10'000; ++i)
    points += "LONG,43.6,1." + std::to_string(10'000 + i) + "," + std::to_string(i) + "\n";
  files["shapes.txt"].insert(kShapeHeader.size(), points);
  return files;
}

UNIT_TEST(GtfsImporter_TooManyShapePoints)
{
  auto const refused = [](Files const & files, bool isFitted)
  {
    MemoryGtfsSource src(files);
    Timetable tt;
    auto const report = ImportGtfs(src, tt);
    TEST_EQUAL(report.m_status, ImportReport::Status::Ok, ());
    TEST_EQUAL(tt.ShapeBetween(0, 1, 2).size(), isFitted ? kShapeFromB.size() : 0, ());
    return report.m_refusedShapes;
  };
  // The five points of S1 come last.
  TEST_EQUAL(refused(FeedWithLongShape(999), true /* isFitted */), 0, ());
  TEST_EQUAL(refused(FeedWithLongShape(1000), false /* isFitted */), 1, ());
  TEST_EQUAL(refused(FeedWithLongShape(1002), false /* isFitted */), 3, ());

  // The shapes are read twice, as the long one comes back at the end.
  auto files = FeedWithLongShape(600);
  files["shapes.txt"] += "LONG,43.6,1.2,10000\n";
  TEST_EQUAL(refused(files, true /* isFitted */), 0, ());
}
}  // namespace gtfs_importer_tests
