#include "testing/testing.hpp"

#include "timetable/timetable_builder.hpp"
#include "timetable/timetable_serdes.hpp"

#include "platform/platform.hpp"

#include "coding/internal/file_data.hpp"
#include "coding/reader.hpp"
#include "coding/varint.hpp"
#include "coding/write_to_sink.hpp"
#include "coding/writer.hpp"

#include "base/scope_guard.hpp"

#include <bit>
#include <string>
#include <utility>
#include <vector>

#include <zlib.h>

namespace timetable_serdes_tests
{
using namespace timetable;

Timetable ImportMiniFeed()
{
  TimetableBuilder b;
  b.SetAgency("Mini", "Europe/Paris");
  for (auto const & [name, lat, lon] : {std::tuple{"A", 43.600, 1.440}, {"B", 43.605, 1.445}, {"C", 43.610, 1.450}})
    b.AddStop({name, name, {lat, lon}, kInvalidIdx});
  b.AddRoute({"R1", "1", "Line 1", 0xFF0000});
  auto const week = b.AddService("WK");
  for (uint8_t day = 14; day <= 25; ++day)
  {
    Date const date{2026, 12, day};
    if (date.Weekday() < 5)
      b.AddServiceDate(week, date);
  }
  b.AddTrip("T1", "C", 0, week, {{0, 28800, 28800, false}, {1, 29100, 29100, false}, {2, 29520, 29520, false}});
  return b.Build();
}

std::vector<uint8_t> Bytes(Timetable const & tt)
{
  std::vector<uint8_t> bytes;
  MemWriter<std::vector<uint8_t>> writer(bytes);
  Serialize(tt, writer);
  return bytes;
}

UNIT_TEST(TimetableSerdes_RoundTrip)
{
  Timetable const tt = ImportMiniFeed();
  auto const bytes = Bytes(tt);
  Timetable loaded;
  TEST_EQUAL(Deserialize(MemReader(bytes.data(), bytes.size()), loaded), LoadStatus::Ok, ());
  TEST_EQUAL(loaded.StopId(1), "B", ());
  TEST_EQUAL(loaded.StopName(1), tt.StopName(1), ());
  TEST_EQUAL(loaded.Routes()[0].m_color, 0xFF0000, ());
  TEST_EQUAL(loaded.TripId(loaded.TripsOf(0)[0]), "T1", ());
  TEST_EQUAL(loaded.DepartureSec(loaded.TripsOf(0)[0], 2), 29520, ());
  TEST_EQUAL(loaded.ValidTo(), tt.ValidTo(), ());
  TEST(loaded.IsActive(0, Date{2026, 12, 21}), ());
  TEST_EQUAL(Bytes(loaded), bytes, ());
}

UNIT_TEST(TimetableSerdes_SharedCalendarsAndHeadsigns)
{
  TimetableBuilder b;
  b.SetAgency("Mini", "Europe/Paris");
  b.AddStop({"A", "A", {43.600, 1.440}, kInvalidIdx});
  b.AddStop({"B", "B", {43.605, 1.445}, kInvalidIdx});
  b.AddRoute({"R1", "1", "Line 1", 0xFF0000});
  ServiceIdx const weekdays1 = b.AddService("W1");
  ServiceIdx const weekend = b.AddService("WE");
  ServiceIdx const weekdays2 = b.AddService("W2");
  int32_t const first = Date{2026, 12, 14}.ToDays();
  for (int32_t day = first; day < first + 100; ++day)
  {
    Date const date = Date::FromDays(day);
    b.AddServiceDate(date.Weekday() < 5 ? weekdays1 : weekend, date);
    if (date.Weekday() < 5)
      b.AddServiceDate(weekdays2, date);
  }
  auto const trip = [&](std::string id, std::string headsign, ServiceIdx service, uint32_t start)
  {
    b.AddTrip(std::move(id), std::move(headsign), 0, service,
              {{0, start, start, false}, {1, start + 300, start + 300, false}});
  };
  trip("late", "B", weekdays2, 36000);
  trip("early", "Depot", weekend, 28800);
  trip("noon", "B", weekdays1, 43200);
  Timetable const tt = b.Build();

  auto const check = [&](Timetable const & t)
  {
    auto const trips = t.TripsOf(0);
    TEST_EQUAL(trips.size(), 3, ());
    TEST_EQUAL(t.TripId(trips[0]), "early", ());
    TEST_EQUAL(t.TripId(trips[1]), "late", ());
    TEST_EQUAL(t.TripId(trips[2]), "noon", ());
    TEST_EQUAL(t.Headsign(trips[0]), "Depot", ());
    TEST_EQUAL(t.Headsign(trips[1]), "B", ());
    TEST_EQUAL(trips[1].m_headsign, trips[2].m_headsign, ());
    for (int32_t day = first; day < first + 100; ++day)
    {
      Date const date = Date::FromDays(day);
      bool const weekday = date.Weekday() < 5;
      TEST_EQUAL(t.IsActive(weekdays1, date), weekday, (date));
      TEST_EQUAL(t.IsActive(weekdays2, date), weekday, (date));
      TEST_EQUAL(t.IsActive(weekend, date), !weekday, (date));
    }
    TEST(!t.IsActive(weekdays1, Date::FromDays(first + 100)), ());
  };
  check(tt);
  auto const bytes = Bytes(tt);
  Timetable loaded;
  TEST_EQUAL(Deserialize(MemReader(bytes.data(), bytes.size()), loaded), LoadStatus::Ok, ());
  check(loaded);
  TEST_EQUAL(Bytes(loaded), bytes, ());
}

UNIT_TEST(TimetableSerdes_RejectsBadInput)
{
  auto bytes = Bytes(ImportMiniFeed());
  Timetable out;
  auto corrupted = bytes;
  corrupted[bytes.size() / 2] ^= 0xFF;
  TEST_EQUAL(Deserialize(MemReader(corrupted.data(), corrupted.size()), out), LoadStatus::Corrupted, ());
  TEST_EQUAL(Deserialize(MemReader(bytes.data(), bytes.size() / 2), out), LoadStatus::Corrupted, ());
  auto badMagic = bytes;
  badMagic[0] = 'X';
  TEST_EQUAL(Deserialize(MemReader(badMagic.data(), badMagic.size()), out), LoadStatus::BadMagic, ());
  auto newer = bytes;
  newer[4] = 99;
  TEST_EQUAL(Deserialize(MemReader(newer.data(), newer.size()), out), LoadStatus::UnsupportedVersion, ());
}

// The fields of a file with two stops, one route, one pattern and its profile, one service and one trip, as
// Serialize lays them out.
struct RawFile
{
  uint64_t m_agencyLength = 3;
  Date m_validFrom{2026, 12, 14};
  Date m_validTo{2026, 12, 20};
  uint64_t m_stopCount = 2;
  uint32_t m_secondStopParentPlusOne = 0;
  uint32_t m_secondPatternStop = 1;
  uint64_t m_profileLength = 2;
  uint64_t m_calendarDays = 7;
  uint32_t m_tripProfile = 0;
  uint32_t m_tripService = 0;
  uint32_t m_tripRoute = 0;
};

std::vector<uint8_t> Encode(RawFile const & f)
{
  std::vector<uint8_t> bytes;
  MemWriter<std::vector<uint8_t>> w(bytes);
  auto const writeString = [&w](std::string const & s)
  {
    WriteVarUint(w, s.size());
    w.Write(s.data(), s.size());
  };
  auto const writeDate = [&w](Date d)
  {
    WriteVarUint(w, d.m_year);
    WriteVarUint(w, d.m_month);
    WriteVarUint(w, d.m_day);
  };

  w.Write("CMTT", 4);
  WriteToSink(w, kTimetableFormatVersion);
  WriteVarUint(w, f.m_agencyLength);
  w.Write("Raw", 3);
  writeString("Europe/Paris");
  writeDate(f.m_validFrom);
  writeDate(f.m_validTo);

  WriteVarUint(w, f.m_stopCount);
  for (uint32_t const parentPlusOne : {0u, f.m_secondStopParentPlusOne})
  {
    writeString("S");
    writeString("Stop");
    WriteToSink(w, std::bit_cast<uint64_t>(43.6));
    WriteToSink(w, std::bit_cast<uint64_t>(1.44));
    WriteVarUint(w, parentPlusOne);
  }

  WriteVarUint(w, 1u);
  writeString("R");
  writeString("1");
  writeString("Line 1");
  for (uint32_t const v : {0xFFFFFFu, 0u, 3u})
    WriteVarUint(w, v);

  WriteVarUint(w, 1u);
  for (uint32_t const v : {2u, 0u, 0u, f.m_secondPatternStop, 0u})
    WriteVarUint(w, v);

  WriteVarUint(w, 1u);
  WriteVarUint(w, f.m_profileLength);
  for (uint64_t i = 0; i < f.m_profileLength; ++i)
  {
    WriteVarUint(w, 60u);
    WriteVarUint(w, 0u);
  }

  WriteVarUint(w, 1u);
  WriteVarUint(w, f.m_calendarDays);
  for (uint64_t i = 0; i < f.m_calendarDays; i += 8)
    WriteToSink(w, uint8_t{0xFF});

  WriteVarUint(w, 1u);
  writeString("T1");
  writeString("B");
  for (uint32_t const v : {f.m_tripProfile, f.m_tripService, f.m_tripRoute, 28800u})
    WriteVarUint(w, v);

  WriteToSink(w, static_cast<uint32_t>(::crc32(0, bytes.data(), static_cast<uInt>(bytes.size()))));
  return bytes;
}

LoadStatus Load(RawFile const & f)
{
  auto const bytes = Encode(f);
  Timetable out;
  return Deserialize(MemReader(bytes.data(), bytes.size()), out);
}

UNIT_TEST(TimetableSerdes_RejectsInconsistentContents)
{
  TEST_EQUAL(Load(RawFile{}), LoadStatus::Ok, ());

  std::pair<char const *, RawFile> const cases[] = {
      {"stop parent", {.m_secondStopParentPlusOne = 3}},
      {"pattern stop", {.m_secondPatternStop = 2}},
      {"profile length", {.m_profileLength = 3}},
      {"calendar size", {.m_calendarDays = 6}},
      {"validity order", {.m_validFrom = {2026, 12, 20}, .m_validTo = {2026, 12, 14}}},
      {"invalid date", {.m_validFrom = {2026, 13, 14}}},
      {"trip profile", {.m_tripProfile = 1}},
      {"trip service", {.m_tripService = 1}},
      {"trip route", {.m_tripRoute = 1}},
      {"string length", {.m_agencyLength = uint64_t{1} << 40}},
      {"stop count", {.m_stopCount = uint64_t{1} << 40}},
  };
  for (auto const & [name, file] : cases)
    TEST_EQUAL(Load(file), LoadStatus::Corrupted, (name));
}

UNIT_TEST(TimetableSerdes_RoundTripWithoutServiceDays)
{
  TimetableBuilder b;
  b.AddStop({"A", "A", {}, kInvalidIdx});
  b.AddStop({"B", "B", {}, kInvalidIdx});
  b.AddRoute({"R1", "1", "Line 1"});
  auto const never = b.AddService("NEVER");
  b.AddTrip("T1", "B", 0, never, {{0, 28800, 28800, false}, {1, 29100, 29100, false}});
  auto const bytes = Bytes(b.Build());
  Timetable loaded;
  TEST_EQUAL(Deserialize(MemReader(bytes.data(), bytes.size()), loaded), LoadStatus::Ok, ());
}

UNIT_TEST(TimetableSerdes_SaveAtomically)
{
  std::string const path = GetPlatform().TmpPathForFile("timetable_test", ".cmtt");
  SCOPE_GUARD(cleanup, [&] { base::DeleteFileX(path); });
  TEST(SaveAtomically(ImportMiniFeed(), path), ());
  Timetable loaded;
  TEST_EQUAL(LoadFromFile(path, loaded), LoadStatus::Ok, ());
  TEST(!Platform::IsFileExistsByFullPath(path + ".tmp"), ());
  TEST(!SaveAtomically(ImportMiniFeed(), "/nonexistent-dir/x.cmtt"), ());
}
}  // namespace timetable_serdes_tests
