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
#include <functional>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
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
uint32_t constexpr kOldestReadableVersion = 1;

// Marks of a pattern stop. Version 1 only has the first one.
uint32_t constexpr kNoPickup = 1 << 0;
uint32_t constexpr kNoDropOff = 1 << 1;
uint32_t constexpr kPhonePickup = 1 << 2;
uint32_t constexpr kPhoneDropOff = 1 << 3;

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

void WriteString(Writer & w, std::string_view s)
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

uint32_t Crc(std::vector<uint8_t> const & bytes, size_t size)
{
  return static_cast<uint32_t>(::crc32(0, bytes.data(), static_cast<uInt>(size)));
}
}  // namespace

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

  WriteVarUint(w, tt.StopCount());
  for (StopIdx s = 0; s < tt.StopCount(); ++s)
  {
    WriteString(w, tt.StopId(s));
    WriteString(w, tt.StopName(s));
    WriteDouble(w, tt.StopPos(s).m_lat);
    WriteDouble(w, tt.StopPos(s).m_lon);
    // kInvalidIdx wraps to 0.
    WriteVarUint(w, static_cast<uint32_t>(tt.StopParent(s) + 1));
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

  WriteVarUint(w, tt.PatternCount());
  for (PatternIdx p = 0; p < tt.PatternCount(); ++p)
  {
    auto const pattern = tt.Pattern(p);
    WriteVarUint(w, pattern.size());
    for (auto const & ps : pattern)
    {
      WriteVarUint(w, ps.m_stop);
      WriteVarUint(w, (ps.m_noPickup ? kNoPickup : 0) | (ps.m_noDropOff ? kNoDropOff : 0) |
                          (ps.m_phonePickup ? kPhonePickup : 0) | (ps.m_phoneDropOff ? kPhoneDropOff : 0));
    }
  }

  WriteVarUint(w, tt.ProfileCount());
  for (ProfileIdx p = 0; p < tt.ProfileCount(); ++p)
  {
    auto const profile = tt.Profile(p);
    WriteVarUint(w, profile.size());
    for (auto const & step : profile)
    {
      WriteVarUint(w, step.m_travelSec);
      WriteVarUint(w, uint64_t{step.m_dwellSec} << 1 | (step.m_approximate ? 1 : 0));
    }
  }

  uint32_t const days = tt.CalendarDays();
  WriteVarUint(w, tt.m_serviceCalendar.size());
  for (uint32_t const calendar : tt.m_serviceCalendar)
  {
    WriteVarUint(w, days);
    uint64_t const * words = tt.m_calendarBits.data() + calendar * tt.CalendarWords();
    for (uint32_t i = 0; i < days; i += 8)
    {
      auto const byte = static_cast<uint8_t>(words[i / 64] >> (i % 64));
      w.Write(&byte, 1);
    }
  }

  // Trips are already sorted by pattern, then by start time.
  for (PatternIdx p = 0; p < tt.PatternCount(); ++p)
  {
    auto const trips = tt.TripsOf(p);
    WriteVarUint(w, trips.size());
    uint32_t prevStart = 0;
    for (auto const & trip : trips)
    {
      WriteString(w, tt.TripId(trip));
      WriteString(w, tt.Headsign(trip));
      WriteVarUint(w, trip.m_profile);
      WriteVarUint(w, trip.m_service);
      WriteVarUint(w, trip.m_route);
      WriteVarUint(w, trip.m_startSec - prevStart);
      prevStart = trip.m_startSec;
    }
  }

  WriteVarUint(w, tt.m_transfers.size());
  StopIdx prevFrom = 0;
  for (auto const & transfer : tt.m_transfers)
  {
    WriteVarUint(w, transfer.m_from - prevFrom);
    prevFrom = transfer.m_from;
    WriteVarUint(w, transfer.m_to);
    // kForbiddenTransfer wraps to 0.
    WriteVarUint(w, transfer.m_minSec + 1);
  }

  size_t const shapeCount = tt.m_shapeBegin.size() - 1;
  WriteVarUint(w, shapeCount);
  for (size_t s = 0; s < shapeCount; ++s)
  {
    WriteVarUint(w, tt.m_shapeBegin[s + 1] - tt.m_shapeBegin[s]);
    Timetable::ShapePoint prev{};
    for (uint32_t i = tt.m_shapeBegin[s]; i < tt.m_shapeBegin[s + 1]; ++i)
    {
      auto const & point = tt.m_shapePoints[i];
      WriteVarInt(w, point.m_lat - prev.m_lat);
      WriteVarInt(w, point.m_lon - prev.m_lon);
      prev = point;
    }
  }
  for (PatternIdx p = 0; p < tt.PatternCount(); ++p)
  {
    // kInvalidIdx wraps to 0.
    WriteVarUint(w, tt.m_patternShape[p] + 1);
    if (tt.m_patternShape[p] == kInvalidIdx)
      continue;
    uint32_t prevPoint = 0;
    for (uint32_t i = tt.m_patternBegin[p]; i < tt.m_patternBegin[p + 1]; ++i)
    {
      WriteVarUint(w, tt.m_stopShapePoint[i] - prevPoint);
      prevPoint = tt.m_stopShapePoint[i];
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
  version = SwapIfBigEndianMacroBased(version);
  if (version < kOldestReadableVersion || version > kTimetableFormatVersion)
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
      tt.AddStop(stop);
    }
    for (StopIdx const parent : tt.m_stopParent)
      Check(parent == kInvalidIdx || parent < tt.StopCount(), "stop parent");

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
      for (auto m = ReadCount(src); m > 0; --m)
      {
        PatternStop ps;
        ps.m_stop = ReadVarUint<uint32_t>(src);
        Check(ps.m_stop < tt.StopCount(), "pattern stop");
        uint32_t const marks = ReadVarUint<uint32_t>(src);
        ps.m_noPickup = marks & kNoPickup;
        ps.m_noDropOff = marks & kNoDropOff;
        ps.m_phonePickup = marks & kPhonePickup;
        ps.m_phoneDropOff = marks & kPhoneDropOff;
        tt.m_patternStops.push_back(ps);
      }
      tt.m_patternBegin.push_back(static_cast<uint32_t>(tt.m_patternStops.size()));
    }

    for (auto n = ReadCount(src); n > 0; --n)
    {
      for (auto m = ReadCount(src); m > 0; --m)
      {
        ProfileStep step;
        step.m_travelSec = ReadVarUint<uint32_t>(src);
        uint64_t dwell = ReadVarUint<uint64_t>(src);
        if (version >= 2)
        {
          step.m_approximate = dwell & 1;
          dwell >>= 1;
        }
        Check(dwell <= std::numeric_limits<uint32_t>::max(), "dwell time");
        step.m_dwellSec = static_cast<uint32_t>(dwell);
        tt.m_profileSteps.push_back(step);
      }
      tt.m_profileBegin.push_back(static_cast<uint32_t>(tt.m_profileSteps.size()));
    }

    Timetable::CalendarIndex calendars;
    for (auto n = ReadCount(src); n > 0; --n)
    {
      uint64_t const count = ReadVarUint<uint64_t>(src);
      Check(count == validDays, "calendar size");
      std::vector<uint64_t> words(tt.CalendarWords(), 0);
      for (uint64_t i = 0; i < count; i += 8)
      {
        uint64_t byte = ReadPrimitiveFromSource<uint8_t>(src);
        // Bits past the last day would make equal calendars look different.
        if (count - i < 8)
          byte &= (uint64_t{1} << (count - i)) - 1;
        words[i / 64] |= byte << (i % 64);
      }
      tt.AddServiceCalendar(std::move(words), calendars);
    }

    std::map<std::string, uint32_t, std::less<>> headsigns;
    for (PatternIdx p = 0; p < tt.PatternCount(); ++p)
    {
      uint32_t start = 0;
      for (auto n = ReadCount(src); n > 0; --n)
      {
        Trip trip;
        tt.m_tripIds.Add(ReadString(src));
        auto headsign = ReadString(src);
        auto const headsignIdx = headsigns.try_emplace(headsign, static_cast<uint32_t>(tt.m_headsigns.size()));
        if (headsignIdx.second)
          tt.m_headsigns.push_back(std::move(headsign));
        trip.m_headsign = headsignIdx.first->second;
        trip.m_pattern = p;
        trip.m_profile = ReadVarUint<uint32_t>(src);
        trip.m_service = ReadVarUint<uint32_t>(src);
        trip.m_route = ReadVarUint<uint32_t>(src);
        Check(trip.m_profile < tt.ProfileCount(), "trip profile");
        Check(trip.m_service < tt.m_serviceCalendar.size(), "trip service");
        Check(trip.m_route < tt.m_routes.size(), "trip route");
        Check(tt.Profile(trip.m_profile).size() == tt.Pattern(p).size(), "profile length");
        start += ReadVarUint<uint32_t>(src);
        trip.m_startSec = start;
        tt.m_trips.push_back(trip);
      }
    }

    tt.m_patternShape.assign(tt.PatternCount(), kInvalidIdx);
    tt.m_stopShapePoint.assign(tt.m_patternStops.size(), 0);
    if (version >= 2)
    {
      StopIdx from = 0;
      for (auto n = ReadCount(src); n > 0; --n)
      {
        PublishedTransfer transfer;
        from += ReadVarUint<uint32_t>(src);
        transfer.m_from = from;
        transfer.m_to = ReadVarUint<uint32_t>(src);
        transfer.m_minSec = ReadVarUint<uint32_t>(src) - 1;
        Check(transfer.m_from < tt.StopCount() && transfer.m_to < tt.StopCount(), "transfer stop");
        Check(tt.m_transfers.empty() || std::tie(tt.m_transfers.back().m_from, tt.m_transfers.back().m_to) <
                                            std::tie(transfer.m_from, transfer.m_to),
              "transfer order");
        tt.m_transfers.push_back(transfer);
      }

      for (auto n = ReadCount(src); n > 0; --n)
      {
        int64_t lat = 0, lon = 0;
        for (auto m = ReadCount(src); m > 0; --m)
        {
          lat += ReadVarInt<int32_t>(src);
          lon += ReadVarInt<int32_t>(src);
          Check(Timetable::IsInWorld(lat, lon), "shape point");
          tt.m_shapePoints.push_back({static_cast<int32_t>(lat), static_cast<int32_t>(lon)});
        }
        tt.m_shapeBegin.push_back(static_cast<uint32_t>(tt.m_shapePoints.size()));
      }

      for (PatternIdx p = 0; p < tt.PatternCount(); ++p)
      {
        uint32_t const shape = ReadVarUint<uint32_t>(src) - 1;
        if (shape == kInvalidIdx)
          continue;
        Check(shape < tt.m_shapeBegin.size() - 1, "pattern shape");
        tt.m_patternShape[p] = shape;
        uint32_t const shapeSize = tt.m_shapeBegin[shape + 1] - tt.m_shapeBegin[shape];
        // 64 bits: a 32-bit sum could wrap, and the points go backwards.
        uint64_t point = 0;
        for (uint32_t i = tt.m_patternBegin[p]; i < tt.m_patternBegin[p + 1]; ++i)
        {
          point += ReadVarUint<uint32_t>(src);
          Check(point < shapeSize, "stop point");
          tt.m_stopShapePoint[i] = static_cast<uint32_t>(point);
        }
      }
    }

    tt.Finish();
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
