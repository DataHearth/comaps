#include "timetable/gtfs_importer.hpp"

#include "timetable/csv_stream.hpp"
#include "timetable/date.hpp"
#include "timetable/network_name.hpp"
#include "timetable/shape_simplifier.hpp"
#include "timetable/timetable_builder.hpp"

#include "geometry/mercator.hpp"

#include "base/logging.hpp"
#include "base/string_utils.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <span>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace timetable
{
namespace
{
constexpr uint32_t kNoTime = std::numeric_limits<uint32_t>::max();
constexpr double kShapeUnitsPerDegree = 1e6;
constexpr uint32_t kMaxTransferSec = 24 * 60 * 60;
// A line that names stations stands for every pair of their platforms: a few lines could fill the memory.
constexpr uint64_t kMaxStationTransfers = 1'000'000;
// The points of a shape count once for each pattern that it is fitted to, as each keeps its own cut: a small file could
// fill the memory. The networks looked at stay under 1.5 million.
constexpr uint64_t kMaxFittedPoints = 10'000'000;
// All the trips made from frequencies.txt, where a line stands for as many as it likes. The largest networks looked at
// have 150,000 trips, whatever they are made from, and a million of them take about 100 MB.
constexpr uint64_t kMaxFrequencyTrips = 1'000'000;
// The trips of a service day may leave after midnight, but not days later.
constexpr uint32_t kMaxFrequencyEndSec = 3 * 24 * 60 * 60;

// The fallback for ungrouped stop_times.txt holds every row of the file at once.
struct RawStopTime
{
  uint32_t m_trip;
  uint32_t m_sequence;
  uint32_t m_stop : 27;
  uint32_t m_noPickup : 1;
  uint32_t m_noDropOff : 1;
  uint32_t m_phonePickup : 1;
  uint32_t m_phoneDropOff : 1;
  uint32_t m_approximate : 1;
  uint32_t m_arrival;
  uint32_t m_departure;
};
static_assert(sizeof(RawStopTime) == 20);

struct RawShapePoint
{
  uint32_t m_shape;
  uint32_t m_sequence;
  // Millionths of a degree.
  int32_t m_lat, m_lon;
};

struct StringHash
{
  using is_transparent = void;
  size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
};

template <typename T>
using IdMap = std::unordered_map<std::string, T, StringHash, std::equal_to<>>;

struct TripInfo
{
  std::string m_id, m_headsign;
  RouteIdx m_route;
  ServiceIdx m_service;
  // Index in m_shapeIdx, kInvalidIdx if the trip names no shape.
  uint32_t m_shape;
};

struct Frequency
{
  uint32_t m_startSec, m_endSec, m_headwaySec;
  bool m_exact;
};

class Row
{
public:
  Row(std::vector<std::string_view> const & fields, std::vector<int> const & columns)
    : m_fields(fields)
    , m_columns(columns)
  {}

  // Empty if the column is absent from the file.
  std::string_view operator[](size_t column) const
  {
    int const idx = m_columns[column];
    return idx < 0 ? std::string_view() : m_fields[idx];
  }

private:
  std::vector<std::string_view> const & m_fields;
  std::vector<int> const & m_columns;
};

// false if |file| is absent. The first |required| |columns| must be in the file, otherwise |report| gets
// MissingColumn and no row is delivered.
bool ReadTable(GtfsSource & source, std::string const & file, std::vector<std::string_view> const & columns,
               size_t required, std::function<void(Row const &)> const & onRow, ImportReport & report)
{
  std::vector<int> indices;
  bool missingColumn = false;
  CsvStream csv([&](std::vector<std::string_view> const & fields)
  {
    if (indices.empty())
    {
      for (auto const column : columns)
        indices.push_back(csv.ColumnIndex(column));
      for (size_t i = 0; i < required && !missingColumn; ++i)
      {
        if (indices[i] < 0)
        {
          missingColumn = true;
          report.m_status = ImportReport::Status::MissingColumn;
          report.m_detail = file + ":" + std::string(columns[i]);
        }
      }
    }
    if (!missingColumn)
      onRow(Row(fields, indices));
  });

  if (!source.Read(file, [&csv](char const * data, size_t size) { csv.Feed(data, size); }))
    return false;
  csv.Finish();
  return true;
}

std::optional<uint32_t> ParseOptionalTime(std::string_view s)
{
  if (s.empty())
    return kNoTime;
  return ParseGtfsTime(s);
}

uint32_t ParseColor(std::string_view s, uint32_t defaultColor)
{
  uint32_t color;
  if (s.size() != 6 || !strings::to_uint(s, color, 16))
    return defaultColor;
  return color;
}

// Fills missing times by linear interpolation over the stop count. false if the first or last stop has no time,
// or if time goes backwards.
bool FillTimes(std::span<RawStopTime> rows)
{
  for (auto & r : rows)
  {
    if (r.m_arrival == kNoTime)
      r.m_arrival = r.m_departure;
    if (r.m_departure == kNoTime)
      r.m_departure = r.m_arrival;
  }
  if (rows.front().m_arrival == kNoTime || rows.back().m_arrival == kNoTime)
    return false;

  size_t prev = 0;
  for (size_t i = 0; i < rows.size(); ++i)
  {
    if (rows[i].m_arrival == kNoTime)
      continue;
    if (rows[i].m_departure < rows[i].m_arrival)
      return false;
    if (i == 0)
      continue;

    uint32_t const from = rows[prev].m_departure;
    uint32_t const to = rows[i].m_arrival;
    if (to < from)
      return false;
    for (size_t k = prev + 1; k < i; ++k)
    {
      rows[k].m_arrival = rows[k].m_departure =
          from + static_cast<uint32_t>(static_cast<uint64_t>(to - from) * (k - prev) / (i - prev));
      rows[k].m_approximate = 1;
    }
    prev = i;
  }
  return true;
}

class Importer
{
public:
  explicit Importer(GtfsSource & source) : m_source(source) {}

  ImportReport Run(Timetable & out)
  {
    ReadAgency();
    if (!ReadStops() || !ReadRoutes() || !ReadCalendars() || !ReadTrips() || !ReadFrequencies() || !ReadStopTimes())
      return m_report;

    ReadTransfers();
    ReadShapes();
    NameNetwork();
    Timetable tt = m_builder.Build();
    if (tt.PatternCount() == 0)
      m_report.m_status = ImportReport::Status::NoTrips;
    else
      out = std::move(tt);
    return m_report;
  }

private:
  bool Read(std::string const & file, std::vector<std::string_view> const & columns, size_t required,
            std::function<void(Row const &)> const & onRow)
  {
    if (!ReadTable(m_source, file, columns, required, onRow, m_report))
    {
      m_report.m_status = ImportReport::Status::MissingFile;
      m_report.m_detail = file;
    }
    return m_report.m_status == ImportReport::Status::Ok;
  }

  void ReadAgency()
  {
    // Optional file: its absence is not an error.
    ReadTable(m_source, "agency.txt", {"agency_name", "agency_timezone", "agency_id"}, 0, [&](Row const & row)
    {
      if (m_agencyNames.empty())
        m_timezone = std::string(row[1]);
      m_agencyIdx.emplace(row[2], m_agencyNames.size());
      m_agencyNames.emplace_back(row[0]);
    }, m_report);
    m_agencyRoutes.assign(m_agencyNames.size(), 0);
  }

  // After the routes, which tell how much of the feed each agency runs.
  void NameNetwork()
  {
    if (!m_agencyNames.empty())
      m_builder.SetAgency(NetworkDisplayName(m_agencyNames, m_agencyRoutes), std::move(m_timezone));
  }

  bool ReadStops()
  {
    std::vector<std::string> parents;
    bool const ok =
        Read("stops.txt", {"stop_id", "stop_lat", "stop_lon", "stop_name", "parent_station"}, 3, [&](Row const & row)
    {
      double lat, lon;
      if (!strings::to_double(row[1], lat) || !strings::to_double(row[2], lon))
        return;
      m_stopIdx.emplace(row[0], static_cast<StopIdx>(m_stops.size()));
      m_stops.push_back({std::string(row[0]), std::string(row[3]), ms::LatLon(lat, lon), kInvalidIdx});
      parents.emplace_back(row[4]);
    });
    if (!ok)
      return false;

    for (size_t i = 0; i < m_stops.size(); ++i)
    {
      if (auto const it = m_stopIdx.find(parents[i]); it != m_stopIdx.end())
        m_stops[i].m_parent = it->second;
      m_builder.AddStop(m_stops[i]);
    }
    return true;
  }

  bool ReadRoutes()
  {
    return Read("routes.txt",
                {"route_id", "route_short_name", "route_long_name", "route_type", "route_color", "route_text_color",
                 "agency_id"},
                1, [&](Row const & row)
    {
      // Without an id the route belongs to the only agency; when there are several, to none we can tell.
      if (auto const it = m_agencyIdx.find(row[6]); !row[6].empty() && it != m_agencyIdx.end())
        ++m_agencyRoutes[it->second];
      Route route;
      route.m_id = row[0];
      route.m_shortName = row[1];
      route.m_longName = row[2];
      uint16_t type;
      if (strings::to_uint(row[3], type))
        route.m_type = type;
      route.m_color = ParseColor(row[4], route.m_color);
      route.m_textColor = ParseColor(row[5], route.m_textColor);
      m_routeIdx.emplace(route.m_id, m_builder.AddRoute(route));
    });
  }

  ServiceIdx GetService(std::string_view id)
  {
    if (auto const it = m_serviceIdx.find(id); it != m_serviceIdx.end())
      return it->second;
    std::string key(id);
    auto const service = m_builder.AddService(key);
    m_serviceIdx.emplace(std::move(key), service);
    return service;
  }

  bool ReadCalendars()
  {
    // service_id, then monday ... sunday, matching Date::Weekday().
    bool const haveCalendar = ReadTable(m_source, "calendar.txt",
                                        {"service_id", "monday", "tuesday", "wednesday", "thursday", "friday",
                                         "saturday", "sunday", "start_date", "end_date"},
                                        10, [&](Row const & row)
    {
      auto const from = ParseGtfsDate(row[8]);
      auto const to = ParseGtfsDate(row[9]);
      if (!from || !to)
        return;
      auto const service = GetService(row[0]);
      for (int32_t day = from->ToDays(); day <= to->ToDays(); ++day)
      {
        Date const date = Date::FromDays(day);
        if (row[1 + date.Weekday()] == "1")
          m_builder.AddServiceDate(service, date);
      }
    }, m_report);
    if (m_report.m_status != ImportReport::Status::Ok)
      return false;

    bool const haveDates =
        ReadTable(m_source, "calendar_dates.txt", {"service_id", "date", "exception_type"}, 3, [&](Row const & row)
    {
      auto const date = ParseGtfsDate(row[1]);
      if (!date)
        return;
      if (row[2] == "1")
        m_builder.AddServiceDate(GetService(row[0]), *date);
      else if (row[2] == "2")
        m_builder.RemoveServiceDate(GetService(row[0]), *date);
    }, m_report);
    if (m_report.m_status != ImportReport::Status::Ok)
      return false;

    if (!haveCalendar && !haveDates)
    {
      m_report.m_status = ImportReport::Status::MissingFile;
      m_report.m_detail = "calendar.txt";
      return false;
    }
    return true;
  }

  bool ReadTrips()
  {
    return Read("trips.txt", {"route_id", "service_id", "trip_id", "trip_headsign", "shape_id"}, 3, [&](Row const & row)
    {
      auto const route = m_routeIdx.find(row[0]);
      auto const service = m_serviceIdx.find(row[1]);
      if (route == m_routeIdx.end() || service == m_serviceIdx.end())
      {
        ++m_report.m_skippedTrips;
        return;
      }
      uint32_t shape = kInvalidIdx;
      if (!row[4].empty())
        shape = m_shapeIdx.try_emplace(std::string(row[4]), static_cast<uint32_t>(m_shapeIdx.size())).first->second;
      m_tripIdx.emplace(row[2], static_cast<uint32_t>(m_trips.size()));
      m_trips.push_back({std::string(row[2]), std::string(row[3]), route->second, service->second, shape});
    });
  }

  bool ReadFrequencies()
  {
    ReadTable(m_source, "frequencies.txt", {"trip_id", "start_time", "end_time", "headway_secs", "exact_times"}, 4,
              [&](Row const & row)
    {
      auto const trip = m_tripIdx.find(row[0]);
      auto const start = ParseGtfsTime(row[1]);
      auto const end = ParseGtfsTime(row[2]);
      uint32_t headway;
      if (trip == m_tripIdx.end() || !start || !end || !strings::to_uint(row[3], headway) || headway == 0)
        return;
      // Even without a usable line, the times of the trip are only a model: it does not run at them.
      auto & frequencies = m_frequencies[trip->second];
      if (*end > kMaxFrequencyEndSec)
        ++m_report.m_skippedTrips;
      else
        frequencies.push_back({*start, *end, headway, row[4] == "1"});
    }, m_report);
    return m_report.m_status == ImportReport::Status::Ok;
  }

  // nullopt, counted as skipped, if the row references an unknown trip or stop or holds an invalid value.
  std::optional<RawStopTime> ParseStopTime(Row const & row)
  {
    auto const trip = m_tripIdx.find(row[0]);
    auto const arrival = ParseOptionalTime(row[1]);
    auto const departure = ParseOptionalTime(row[2]);
    auto const stop = m_stopIdx.find(row[3]);
    uint32_t sequence;
    if (trip == m_tripIdx.end() || !arrival || !departure || stop == m_stopIdx.end() ||
        !strings::to_uint(row[4], sequence))
    {
      ++m_report.m_skippedStopTimes;
      return std::nullopt;
    }
    return RawStopTime{.m_trip = trip->second,
                       .m_sequence = sequence,
                       .m_stop = stop->second,
                       .m_noPickup = row[5] == "1",
                       .m_noDropOff = row[6] == "1",
                       .m_phonePickup = row[5] == "2",
                       .m_phoneDropOff = row[6] == "2",
                       .m_approximate = 0,
                       .m_arrival = *arrival,
                       .m_departure = *departure};
  }

  bool ReadStopTimes()
  {
    std::vector<std::string_view> const columns = {"trip_id",       "arrival_time", "departure_time", "stop_id",
                                                   "stop_sequence", "pickup_type",  "drop_off_type"};
    ImportReport const reportBefore = m_report;
    TimetableBuilder const builderBefore = m_builder;
    std::vector<bool> seen(m_trips.size(), false);
    m_served.assign(m_stops.size(), false);

    std::vector<RawStopTime> current;
    bool ungrouped = false;
    bool const ok = Read("stop_times.txt", columns, 5, [&](Row const & row)
    {
      if (ungrouped)
        return;
      auto const st = ParseStopTime(row);
      if (!st)
        return;
      if (current.empty() || current.front().m_trip != st->m_trip)
      {
        if (seen[st->m_trip])
        {
          ungrouped = true;
          return;
        }
        seen[st->m_trip] = true;
        if (!current.empty())
          AddTrip(current);
        current.clear();
      }
      current.push_back(*st);
    });
    if (!ok)
      return false;

    if (!ungrouped)
    {
      if (!current.empty())
        AddTrip(current);
    }
    else
    {
      m_report = reportBefore;
      m_report.m_stopTimesWereUngrouped = true;
      m_builder = builderBefore;
      m_served.assign(m_stops.size(), false);
      m_patternShape.clear();
      m_frequencyTrips = 0;
      m_refusedFrequencies = 0;

      std::vector<RawStopTime> all;
      if (!Read("stop_times.txt", columns, 5, [&](Row const & row)
      {
        if (auto const st = ParseStopTime(row))
          all.push_back(*st);
      }))
      {
        return false;
      }
      std::sort(all.begin(), all.end(), [](RawStopTime const & a, RawStopTime const & b)
      { return std::tie(a.m_trip, a.m_sequence) < std::tie(b.m_trip, b.m_sequence); });

      std::span<RawStopTime> rest(all);
      while (!rest.empty())
      {
        auto const trip = rest.front().m_trip;
        seen[trip] = true;
        auto const end =
            std::find_if(rest.begin(), rest.end(), [trip](RawStopTime const & r) { return r.m_trip != trip; });
        AddTrip(rest.first(end - rest.begin()));
        rest = rest.subspan(end - rest.begin());
      }
    }

    if (m_refusedFrequencies != 0)
      LOG(LWARNING, ("Lines of frequencies.txt that make too many trips:", m_refusedFrequencies));
    m_report.m_skippedTrips += static_cast<size_t>(std::count(seen.begin(), seen.end(), false));
    return true;
  }

  // After the trips: only the stops they call at get transfers.
  void ReadTransfers()
  {
    std::vector<std::vector<StopIdx>> servedChildren(m_stops.size());
    for (StopIdx stop = 0; stop < m_stops.size(); ++stop)
      if (m_served[stop] && m_stops[stop].m_parent != kInvalidIdx)
        servedChildren[m_stops[stop].m_parent].push_back(stop);
    auto const forEachServed = [&](StopIdx named, auto const & fn)
    {
      if (m_served[named])
        fn(named, 1);
      for (StopIdx const child : servedChildren[named])
        fn(child, 0);
    };
    auto const servedCount = [&](StopIdx named) { return servedChildren[named].size() + (m_served[named] ? 1 : 0); };

    // The longest time of the lines that name the same two stops, a ban being longer than any.
    using Lines = std::map<std::pair<StopIdx, StopIdx>, uint32_t>;
    auto const keepLongest = [](Lines & lines, StopIdx from, StopIdx to, uint32_t minSec)
    {
      auto & longest = lines.try_emplace({from, to}, minSec).first->second;
      longest = std::max(longest, minSec);
    };
    // Between two stops, and those that a station extends to other pairs.
    Lines ofStops, ofStations;
    uint64_t stationTransfers = 0;
    // Optional file. No column is required, as a missing one would fail the import: its rows are ignored instead.
    ReadTable(m_source, "transfers.txt",
              {"from_stop_id", "to_stop_id", "transfer_type", "min_transfer_time", "from_route_id", "to_route_id",
               "from_trip_id", "to_trip_id"},
              0, [&](Row const & row)
    {
      uint32_t minSec = kForbiddenTransfer;
      if (row[2] != "3" && (row[2] != "2" || !strings::to_uint(row[3], minSec) || minSec > kMaxTransferSec))
        return;
      if (!row[4].empty() || !row[5].empty() || !row[6].empty() || !row[7].empty())
        return;
      auto const from = m_stopIdx.find(row[0]);
      auto const to = m_stopIdx.find(row[1]);
      if (from == m_stopIdx.end() || to == m_stopIdx.end())
        return;
      bool const betweenStops = m_served[from->second] && m_served[to->second];
      if (betweenStops)
        keepLongest(ofStops, from->second, to->second, minSec);

      uint64_t const pairs = uint64_t{servedCount(from->second)} * servedCount(to->second) - (betweenStops ? 1 : 0);
      if (pairs == 0)
        return;
      if (!ofStations.contains({from->second, to->second}))
      {
        if (stationTransfers + pairs > kMaxStationTransfers)
          return;
        stationTransfers += pairs;
      }
      keepLongest(ofStations, from->second, to->second, minSec);
    }, m_report);

    struct Transfer
    {
      // How many of its two ends the line names themselves, not through their station.
      uint32_t m_precision;
      uint32_t m_minSec;
      StopIdx m_from, m_to;
    };
    std::vector<Transfer> transfers;
    transfers.reserve(stationTransfers);
    for (auto const & [named, minSec] : ofStations)
    {
      forEachServed(named.first, [&](StopIdx from, uint32_t fromNamed)
      {
        forEachServed(named.second, [&](StopIdx to, uint32_t toNamed)
        {
          if (fromNamed + toNamed < 2)
            transfers.push_back({fromNamed + toNamed, minSec, from, to});
        });
      });
    }

    // The last time given to the builder wins: the most precise, then the longest.
    std::ranges::sort(transfers, {}, [](Transfer const & t) { return std::pair(t.m_precision, t.m_minSec); });
    for (auto const & t : transfers)
      m_builder.AddTransfer(t.m_from, t.m_to, t.m_minSec);
    for (auto const & [stops, minSec] : ofStops)
      m_builder.AddTransfer(stops.first, stops.second, minSec);
  }

  void NameShape(PatternIdx pattern, uint32_t shape)
  {
    if (pattern >= m_patternShape.size())
      m_patternShape.resize(pattern + 1, kInvalidIdx);
    if (m_patternShape[pattern] == kInvalidIdx)
      m_patternShape[pattern] = shape;
  }

  // nullopt if the point is unreadable, outside the world, or on a shape that no kept trip names.
  std::optional<RawShapePoint> ParseShapePoint(Row const & row, std::vector<std::vector<PatternIdx>> const & patterns)
  {
    auto const shape = m_shapeIdx.find(row[0]);
    if (shape == m_shapeIdx.end() || patterns[shape->second].empty())
      return {};
    double lat, lon;
    uint32_t sequence;
    if (!strings::to_double(row[1], lat) || !strings::to_double(row[2], lon) || !strings::to_uint(row[3], sequence))
      return {};
    if (!mercator::ValidLat(lat) || !mercator::ValidLon(lon))
      return {};
    return RawShapePoint{.m_shape = shape->second,
                         .m_sequence = sequence,
                         .m_lat = static_cast<int32_t>(std::lround(lat * kShapeUnitsPerDegree)),
                         .m_lon = static_cast<int32_t>(std::lround(lon * kShapeUnitsPerDegree))};
  }

  // After the trips, which tell the shapes to read. Without a shape a pattern is drawn straight from stop to stop.
  void ReadShapes()
  {
    std::vector<std::vector<PatternIdx>> patterns(m_shapeIdx.size());
    for (PatternIdx pattern = 0; pattern < m_patternShape.size(); ++pattern)
      if (m_patternShape[pattern] != kInvalidIdx)
        patterns[m_patternShape[pattern]].push_back(pattern);

    uint64_t fittedPoints = 0;
    auto const fit = [&](std::span<RawShapePoint> points)
    {
      std::ranges::stable_sort(points, {}, &RawShapePoint::m_sequence);
      std::vector<ms::LatLon> shape, stops;
      shape.reserve(points.size());
      for (auto const & p : points)
        shape.emplace_back(p.m_lat / kShapeUnitsPerDegree, p.m_lon / kShapeUnitsPerDegree);
      for (PatternIdx const pattern : patterns[points.front().m_shape])
      {
        if (fittedPoints + shape.size() > kMaxFittedPoints)
        {
          ++m_report.m_refusedShapes;
          continue;
        }
        fittedPoints += shape.size();
        stops.clear();
        for (auto const & stop : m_builder.PatternStops(pattern))
          stops.push_back(m_stops[stop.m_stop].m_pos);
        if (auto const fitted = FitShape(shape, stops))
          m_report.m_refusedShapes += !m_builder.SetPatternShape(pattern, fitted->m_points, fitted->m_stopPoints);
      }
    };

    // Optional file. No column is required, as a missing one would fail the import: its rows are ignored instead.
    auto const read = [&](std::function<void(RawShapePoint const &)> const & onPoint)
    {
      ReadTable(m_source, "shapes.txt", {"shape_id", "shape_pt_lat", "shape_pt_lon", "shape_pt_sequence"}, 0,
                [&](Row const & row)
      {
        if (auto const point = ParseShapePoint(row, patterns))
          onPoint(*point);
      }, m_report);
    };

    std::vector<bool> seen(m_shapeIdx.size(), false);
    std::vector<RawShapePoint> points;
    bool ungrouped = false;
    read([&](RawShapePoint const & point)
    {
      if (ungrouped)
        return;
      if (points.empty() || points.front().m_shape != point.m_shape)
      {
        if (seen[point.m_shape])
        {
          ungrouped = true;
          return;
        }
        seen[point.m_shape] = true;
        if (!points.empty())
          fit(points);
        points.clear();
      }
      points.push_back(point);
    });

    if (ungrouped)
    {
      m_builder.ClearPatternShapes();
      m_report.m_refusedShapes = 0;
      fittedPoints = 0;
      points.clear();
      read([&](RawShapePoint const & point) { points.push_back(point); });
      std::ranges::stable_sort(points, {}, &RawShapePoint::m_shape);
    }
    std::span<RawShapePoint> rest(points);
    while (!rest.empty())
    {
      auto const end = std::ranges::upper_bound(rest, rest.front().m_shape, {}, &RawShapePoint::m_shape);
      auto const shape = rest.first(end - rest.begin());
      fit(shape);
      rest = rest.subspan(shape.size());
    }
    if (m_report.m_refusedShapes != 0)
      LOG(LWARNING, ("Shapes refused:", m_report.m_refusedShapes));
  }

  void AddTrip(std::span<RawStopTime> rows)
  {
    std::sort(rows.begin(), rows.end(),
              [](RawStopTime const & a, RawStopTime const & b) { return a.m_sequence < b.m_sequence; });
    if (rows.size() < 2 || !FillTimes(rows))
    {
      ++m_report.m_skippedTrips;
      return;
    }

    std::vector<StopTime> stopTimes;
    stopTimes.reserve(rows.size());
    for (auto const & r : rows)
    {
      stopTimes.push_back({.m_stop = r.m_stop,
                           .m_arrivalSec = r.m_arrival,
                           .m_departureSec = r.m_departure,
                           .m_noPickup = r.m_noPickup != 0,
                           .m_noDropOff = r.m_noDropOff != 0,
                           .m_phonePickup = r.m_phonePickup != 0,
                           .m_phoneDropOff = r.m_phoneDropOff != 0,
                           .m_approximate = r.m_approximate != 0});
      m_served[r.m_stop] = true;
    }

    auto const & trip = m_trips[rows.front().m_trip];
    std::string const headsign = trip.m_headsign.empty() ? m_stops[rows.back().m_stop].m_name : trip.m_headsign;

    auto const frequencies = m_frequencies.find(rows.front().m_trip);
    if (frequencies == m_frequencies.end())
    {
      NameShape(m_builder.AddTrip(trip.m_id, headsign, trip.m_route, trip.m_service, stopTimes), trip.m_shape);
      return;
    }

    uint32_t const firstSec = stopTimes.front().m_arrivalSec;
    for (auto const & f : frequencies->second)
    {
      if (f.m_startSec >= f.m_endSec)
        continue;
      uint64_t const count = (uint64_t{f.m_endSec} - f.m_startSec + f.m_headwaySec - 1) / f.m_headwaySec;
      if (m_frequencyTrips + count > kMaxFrequencyTrips)
      {
        ++m_refusedFrequencies;
        ++m_report.m_skippedTrips;
        continue;
      }
      m_frequencyTrips += count;
      for (uint64_t i = 0; i < count; ++i)
      {
        auto const start = static_cast<uint32_t>(f.m_startSec + i * f.m_headwaySec);
        auto shifted = stopTimes;
        for (auto & st : shifted)
        {
          st.m_arrivalSec = st.m_arrivalSec - firstSec + start;
          st.m_departureSec = st.m_departureSec - firstSec + start;
          if (!f.m_exact)
            st.m_approximate = true;
        }
        NameShape(m_builder.AddTrip(trip.m_id, headsign, trip.m_route, trip.m_service, shifted), trip.m_shape);
      }
    }
  }

  GtfsSource & m_source;
  ImportReport m_report;
  TimetableBuilder m_builder;
  std::vector<Stop> m_stops;
  // Parallel to m_stops: whether a trip calls there.
  std::vector<bool> m_served;
  IdMap<StopIdx> m_stopIdx;
  IdMap<RouteIdx> m_routeIdx;
  IdMap<size_t> m_agencyIdx;
  std::vector<std::string> m_agencyNames;
  std::vector<size_t> m_agencyRoutes;
  std::string m_timezone;
  IdMap<ServiceIdx> m_serviceIdx;
  std::vector<TripInfo> m_trips;
  IdMap<uint32_t> m_tripIdx;
  IdMap<uint32_t> m_shapeIdx;
  // Per pattern, the shape named by its first trip that names one.
  std::vector<uint32_t> m_patternShape;
  std::unordered_map<uint32_t, std::vector<Frequency>> m_frequencies;
  // Made so far from m_frequencies.
  uint64_t m_frequencyTrips = 0;
  size_t m_refusedFrequencies = 0;
};

class BlockDelegate : public ZipFileReader::Delegate
{
public:
  explicit BlockDelegate(std::function<void(char const *, size_t)> const & onBlock) : m_onBlock(onBlock) {}

  void OnBlockUnzipped(size_t size, char const * data) override { m_onBlock(data, size); }

private:
  std::function<void(char const *, size_t)> const & m_onBlock;
};
}  // namespace

ZipGtfsSource::ZipGtfsSource(std::string zipPath) : m_zipPath(std::move(zipPath))
{
  ZipFileReader::FilesList(m_zipPath, m_files);
}

bool ZipGtfsSource::Read(std::string const & file, std::function<void(char const *, size_t)> const & onBlock)
{
  std::string const * path = nullptr;
  size_t inSubfolders = 0;
  for (auto const & entry : m_files)
  {
    std::string_view const name = entry.first;
    if (name == file)
    {
      path = &entry.first;
      inSubfolders = 0;
      break;
    }
    auto const slash = name.find('/');
    if (slash != std::string_view::npos && name.substr(slash + 1) == file)
    {
      path = &entry.first;
      ++inSubfolders;
    }
  }
  if (!path || inSubfolders > 1)
    return false;

  BlockDelegate delegate(onBlock);
  ZipFileReader::UnzipFile(m_zipPath, *path, delegate);
  return true;
}

ImportReport ImportGtfs(GtfsSource & source, Timetable & out)
{
  return Importer(source).Run(out);
}
}  // namespace timetable
