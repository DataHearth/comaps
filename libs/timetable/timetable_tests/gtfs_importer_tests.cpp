#include "testing/testing.hpp"

#include "timetable/gtfs_importer.hpp"

#include "platform/platform.hpp"

#include "coding/file_writer.hpp"
#include "coding/internal/file_data.hpp"
#include "coding/zip_creator.hpp"

#include "base/scope_guard.hpp"

#include <map>
#include <string>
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

UNIT_TEST(GtfsImporter_MiniFeed)
{
  MemoryGtfsSource src(MiniFeed());
  Timetable tt;
  auto const report = ImportGtfs(src, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  TEST_EQUAL(tt.Stops().size(), 3, ());
  TEST_EQUAL(tt.Routes()[0].m_color, 0xFF0000, ());
  TEST_EQUAL(tt.TripsOf(0).size(), 1, ());
  TEST_EQUAL(tt.TripsOf(0)[0].m_headsign, "C", ());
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
  TEST_EQUAL(tt.Stops().size(), 3, ());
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
  TEST_EQUAL(tt.Stops().size(), 3, ());
}
}  // namespace gtfs_importer_tests
