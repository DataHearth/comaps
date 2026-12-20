#include "timetable/timetable_serdes.hpp"

#include "coding/file_reader.hpp"
#include "coding/file_writer.hpp"
#include "coding/internal/file_data.hpp"
#include "coding/reader.hpp"
#include "coding/varint.hpp"
#include "coding/write_to_sink.hpp"
#include "coding/writer.hpp"

#include "base/assert.hpp"
#include "base/logging.hpp"

#include "std/target_os.hpp"

#include <bit>
#include <cerrno>
#include <cstring>
#include <vector>

#include <fcntl.h>
#include <zlib.h>

#ifdef OMIM_OS_WINDOWS
#include <io.h>
#else
#include <unistd.h>
#endif

namespace timetable
{
namespace
{
char constexpr kMagic[4] = {'C', 'M', 'T', 'T'};
size_t constexpr kHeaderSize = sizeof(kMagic) + sizeof(uint32_t);
size_t constexpr kCrcSize = sizeof(uint32_t);

DECLARE_EXCEPTION(InconsistentException, RootException);

void Check(bool consistent, char const * what)
{
  if (!consistent)
    MYTHROW(InconsistentException, (what));
}

// Every counted item takes at least one byte, so a larger count can only come from corruption, and must not reach
// an allocation.
template <typename Source>
uint64_t ReadCount(Source & src)
{
  auto const count = ReadVarUint<uint64_t>(src);
  Check(count <= src.Size(), "count beyond the end of the file");
  return count;
}

void WriteString(Writer & w, std::string const & s)
{
  WriteVarUint(w, s.size());
  w.Write(s.data(), s.size());
}

void WriteDate(Writer & w, Date d)
{
  WriteVarUint(w, d.m_year);
  WriteVarUint(w, d.m_month);
  WriteVarUint(w, d.m_day);
}

void WriteDouble(Writer & w, double v)
{
  WriteToSink(w, std::bit_cast<uint64_t>(v));
}

template <typename Source>
std::string ReadString(Source & src)
{
  std::string s(ReadCount(src), '\0');
  src.Read(s.data(), s.size());
  return s;
}

template <typename Source>
Date ReadDate(Source & src)
{
  Date d;
  d.m_year = static_cast<uint16_t>(ReadVarUint<uint32_t>(src));
  d.m_month = static_cast<uint8_t>(ReadVarUint<uint32_t>(src));
  d.m_day = static_cast<uint8_t>(ReadVarUint<uint32_t>(src));
  return d;
}

template <typename Source>
double ReadDouble(Source & src)
{
  return std::bit_cast<double>(ReadPrimitiveFromSource<uint64_t>(src));
}

bool IsRealDate(Date d)
{
  return Date::FromDays(d.ToDays()) == d;
}

// Closing the file only hands its data to the OS: without a sync, a power cut after the rename can leave an empty
// file under the final name.
bool SyncToDisk(std::string const & path)
{
#ifdef OMIM_OS_WINDOWS
  int const fd = _open(path.c_str(), _O_WRONLY);
  bool const synced = fd >= 0 && _commit(fd) == 0;
  bool const closed = fd >= 0 && _close(fd) == 0;
#else
  int const fd = open(path.c_str(), O_WRONLY);
  bool const synced = fd >= 0 && fsync(fd) == 0;
  bool const closed = fd >= 0 && close(fd) == 0;
#endif
  if (!synced || !closed)
    LOG(LWARNING, ("Cannot sync", path, std::strerror(errno)));
  return synced && closed;
}

uint32_t Crc(std::vector<uint8_t> const & bytes, size_t size)
{
  return static_cast<uint32_t>(::crc32(0, bytes.data(), static_cast<uInt>(size)));
}
}  // namespace

std::string DebugPrint(LoadStatus status)
{
  switch (status)
  {
  case LoadStatus::Ok: return "Ok";
  case LoadStatus::BadMagic: return "BadMagic";
  case LoadStatus::UnsupportedVersion: return "UnsupportedVersion";
  case LoadStatus::Corrupted: return "Corrupted";
  }
  UNREACHABLE();
}

void Serialize(Timetable const & tt, Writer & writer)
{
  std::vector<uint8_t> body;
  MemWriter<std::vector<uint8_t>> w(body);

  w.Write(kMagic, sizeof(kMagic));
  WriteToSink(w, kTimetableFormatVersion);

  WriteString(w, tt.m_agencyName);
  WriteString(w, tt.m_timezone);
  WriteDate(w, tt.m_validFrom);
  WriteDate(w, tt.m_validTo);

  WriteVarUint(w, tt.m_stops.size());
  for (auto const & stop : tt.m_stops)
  {
    WriteString(w, stop.m_id);
    WriteString(w, stop.m_name);
    WriteDouble(w, stop.m_pos.m_lat);
    WriteDouble(w, stop.m_pos.m_lon);
    // kInvalidIdx wraps to 0.
    WriteVarUint(w, static_cast<uint32_t>(stop.m_parent + 1));
  }

  WriteVarUint(w, tt.m_routes.size());
  for (auto const & route : tt.m_routes)
  {
    WriteString(w, route.m_id);
    WriteString(w, route.m_shortName);
    WriteString(w, route.m_longName);
    WriteVarUint(w, route.m_color);
    WriteVarUint(w, route.m_textColor);
    WriteVarUint(w, route.m_type);
  }

  WriteVarUint(w, tt.m_patterns.size());
  for (auto const & pattern : tt.m_patterns)
  {
    WriteVarUint(w, pattern.size());
    for (auto const & ps : pattern)
    {
      WriteVarUint(w, ps.m_stop);
      WriteVarUint(w, ps.m_noPickup ? 1u : 0u);
    }
  }

  WriteVarUint(w, tt.m_profiles.size());
  for (auto const & profile : tt.m_profiles)
  {
    WriteVarUint(w, profile.size());
    for (auto const & step : profile)
    {
      WriteVarUint(w, step.m_travelSec);
      WriteVarUint(w, step.m_dwellSec);
    }
  }

  WriteVarUint(w, tt.m_calendars.size());
  for (auto const & days : tt.m_calendars)
  {
    WriteVarUint(w, days.size());
    for (size_t i = 0; i < days.size(); i += 8)
    {
      uint8_t byte = 0;
      for (size_t bit = 0; bit < 8 && i + bit < days.size(); ++bit)
        byte |= days[i + bit] << bit;
      w.Write(&byte, 1);
    }
  }

  // Trips are already sorted by pattern, then by start time.
  for (PatternIdx p = 0; p < tt.m_patterns.size(); ++p)
  {
    auto const trips = tt.TripsOf(p);
    WriteVarUint(w, trips.size());
    uint32_t prevStart = 0;
    for (auto const & trip : trips)
    {
      WriteString(w, trip.m_id);
      WriteString(w, trip.m_headsign);
      WriteVarUint(w, trip.m_profile);
      WriteVarUint(w, trip.m_service);
      WriteVarUint(w, trip.m_route);
      WriteVarUint(w, trip.m_startSec - prevStart);
      prevStart = trip.m_startSec;
    }
  }

  WriteToSink(w, Crc(body, body.size()));
  writer.Write(body.data(), body.size());
}

LoadStatus Deserialize(Reader const & reader, Timetable & out)
{
  uint64_t const size = reader.Size();
  if (size < sizeof(kMagic))
    return LoadStatus::Corrupted;

  std::vector<uint8_t> bytes(size);
  reader.Read(0, bytes.data(), bytes.size());

  if (std::memcmp(bytes.data(), kMagic, sizeof(kMagic)) != 0)
    return LoadStatus::BadMagic;
  if (size < kHeaderSize)
    return LoadStatus::Corrupted;
  uint32_t version;
  std::memcpy(&version, bytes.data() + sizeof(kMagic), sizeof(version));
  if (SwapIfBigEndianMacroBased(version) != kTimetableFormatVersion)
    return LoadStatus::UnsupportedVersion;
  if (size < kHeaderSize + kCrcSize)
    return LoadStatus::Corrupted;

  size_t const bodySize = size - kCrcSize;
  uint32_t crc;
  std::memcpy(&crc, bytes.data() + bodySize, sizeof(crc));
  if (SwapIfBigEndianMacroBased(crc) != Crc(bytes, bodySize))
    return LoadStatus::Corrupted;

  try
  {
    MemReaderWithExceptions memReader(bytes.data(), bodySize);
    ReaderSource<MemReaderWithExceptions> src(memReader);
    src.Skip(kHeaderSize);

    Timetable tt;
    tt.m_agencyName = ReadString(src);
    tt.m_timezone = ReadString(src);
    tt.m_validFrom = ReadDate(src);
    tt.m_validTo = ReadDate(src);
    // Build() leaves both dates unset when no trip has a service day.
    bool const noServiceDay = tt.m_validFrom == Date{} && tt.m_validTo == Date{};
    Check(noServiceDay || (IsRealDate(tt.m_validFrom) && IsRealDate(tt.m_validTo) && tt.m_validFrom <= tt.m_validTo),
          "validity period");
    uint64_t const validDays = noServiceDay ? 0 : tt.m_validTo.ToDays() - tt.m_validFrom.ToDays() + 1;

    for (auto n = ReadCount(src); n > 0; --n)
    {
      Stop stop;
      stop.m_id = ReadString(src);
      stop.m_name = ReadString(src);
      stop.m_pos.m_lat = ReadDouble(src);
      stop.m_pos.m_lon = ReadDouble(src);
      stop.m_parent = ReadVarUint<uint32_t>(src) - 1;
      tt.m_stops.push_back(std::move(stop));
    }
    for (auto const & stop : tt.m_stops)
      Check(stop.m_parent == kInvalidIdx || stop.m_parent < tt.m_stops.size(), "stop parent");

    for (auto n = ReadCount(src); n > 0; --n)
    {
      Route route;
      route.m_id = ReadString(src);
      route.m_shortName = ReadString(src);
      route.m_longName = ReadString(src);
      route.m_color = ReadVarUint<uint32_t>(src);
      route.m_textColor = ReadVarUint<uint32_t>(src);
      route.m_type = static_cast<uint16_t>(ReadVarUint<uint32_t>(src));
      tt.m_routes.push_back(std::move(route));
    }

    for (auto n = ReadCount(src); n > 0; --n)
    {
      auto & pattern = tt.m_patterns.emplace_back();
      for (auto m = ReadCount(src); m > 0; --m)
      {
        PatternStop ps;
        ps.m_stop = ReadVarUint<uint32_t>(src);
        Check(ps.m_stop < tt.m_stops.size(), "pattern stop");
        ps.m_noPickup = ReadVarUint<uint32_t>(src) != 0;
        pattern.push_back(ps);
      }
    }

    for (auto n = ReadCount(src); n > 0; --n)
    {
      auto & profile = tt.m_profiles.emplace_back();
      for (auto m = ReadCount(src); m > 0; --m)
      {
        ProfileStep step;
        step.m_travelSec = ReadVarUint<uint32_t>(src);
        step.m_dwellSec = ReadVarUint<uint32_t>(src);
        profile.push_back(step);
      }
    }

    for (auto n = ReadCount(src); n > 0; --n)
    {
      auto & days = tt.m_calendars.emplace_back();
      uint64_t const count = ReadVarUint<uint64_t>(src);
      Check(count == validDays, "calendar size");
      for (uint64_t i = 0; i < count; i += 8)
      {
        auto const byte = ReadPrimitiveFromSource<uint8_t>(src);
        for (uint64_t bit = 0; bit < 8 && i + bit < count; ++bit)
          days.push_back((byte >> bit) & 1);
      }
    }

    for (PatternIdx p = 0; p < tt.m_patterns.size(); ++p)
    {
      uint32_t start = 0;
      for (auto n = ReadCount(src); n > 0; --n)
      {
        Trip trip;
        trip.m_id = ReadString(src);
        trip.m_headsign = ReadString(src);
        trip.m_pattern = p;
        trip.m_profile = ReadVarUint<uint32_t>(src);
        trip.m_service = ReadVarUint<uint32_t>(src);
        trip.m_route = ReadVarUint<uint32_t>(src);
        Check(trip.m_profile < tt.m_profiles.size(), "trip profile");
        Check(trip.m_service < tt.m_calendars.size(), "trip service");
        Check(trip.m_route < tt.m_routes.size(), "trip route");
        Check(tt.m_profiles[trip.m_profile].size() == tt.m_patterns[p].size(), "profile length");
        start += ReadVarUint<uint32_t>(src);
        trip.m_startSec = start;
        tt.m_trips.push_back(std::move(trip));
      }
    }

    tt.BuildIndexes();
    out = std::move(tt);
  }
  catch (RootException const & e)
  {
    LOG(LWARNING, ("Corrupted timetable:", e.Msg()));
    return LoadStatus::Corrupted;
  }
  return LoadStatus::Ok;
}

bool SaveAtomically(Timetable const & tt, std::string const & path)
{
  std::string const tmpPath = path + ".tmp";
  try
  {
    {
      FileWriter file(tmpPath);
      Serialize(tt, file);
    }
    if (SyncToDisk(tmpPath) && base::RenameFileX(tmpPath, path))
      return true;
  }
  catch (RootException const & e)
  {
    LOG(LWARNING, ("Cannot write", tmpPath, e.Msg()));
  }
  base::DeleteFileX(tmpPath);
  return false;
}

LoadStatus LoadFromFile(std::string const & path, Timetable & out)
{
  try
  {
    return Deserialize(FileReader(path), out);
  }
  catch (RootException const & e)
  {
    LOG(LWARNING, ("Cannot read", path, e.Msg()));
    return LoadStatus::Corrupted;
  }
}
}  // namespace timetable
