#pragma once

#include "testing/testing.hpp"

#include "coding/file_writer.hpp"
#include "coding/zip_creator.hpp"

#include "base/file_name_utils.hpp"

#include <map>
#include <string>
#include <vector>

namespace timetable
{
namespace tests_support
{
using GtfsFiles = std::map<std::string, std::string>;

// One trip running every day from 2026-12-14 to |endDate| ("YYYYMMDD").
inline GtfsFiles MiniFeed(std::string const & endDate)
{
  return {
      {"agency.txt", "agency_name,agency_url,agency_timezone\nMini,https://example.org,Europe/Paris\n"},
      {"stops.txt", "stop_id,stop_name,stop_lat,stop_lon\nA,A,43.600,1.440\nB,B,43.605,1.445\n"},
      {"routes.txt", "route_id,route_short_name,route_long_name,route_type\nR1,1,Line 1,3\n"},
      {"calendar.txt",
       "service_id,monday,tuesday,wednesday,thursday,friday,saturday,sunday,start_date,end_date\n"
       "WK,1,1,1,1,1,1,1,20261214," +
           endDate + "\n"},
      {"trips.txt", "route_id,service_id,trip_id,trip_headsign\nR1,WK,T1,\n"},
      {"stop_times.txt",
       "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
       "T1,08:00:00,08:00:00,A,1\nT1,08:05:00,08:05:00,B,2\n"},
  };
}

// Writes |files| into |dir| and zips them as "<dir>/<name>.zip". Returns the zip path.
inline std::string ZipFeed(std::string const & dir, std::string const & name, GtfsFiles const & files)
{
  std::vector<std::string> paths, namesInZip;
  for (auto const & [file, contents] : files)
  {
    paths.push_back(base::JoinPath(dir, name + "_" + file));
    namesInZip.push_back(file);
    FileWriter(paths.back()).Write(contents.data(), contents.size());
  }
  std::string const zipPath = base::JoinPath(dir, name + ".zip");
  TEST(CreateZipFromFiles(paths, namesInZip, zipPath), ());
  return zipPath;
}
}  // namespace tests_support
}  // namespace timetable
