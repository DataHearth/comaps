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
#include <cstdint>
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

LoadStatus Load(std::vector<uint8_t> const & bytes, Timetable & out)
{
  return Deserialize(MemReader(bytes.data(), bytes.size()), out);
}

// ImportMiniFeed() written by the app before format 2.
uint8_t constexpr kVersion1File[] = {
    0x43, 0x4d, 0x54, 0x54, 0x01, 0x00, 0x00, 0x00, 0x04, 0x4d, 0x69, 0x6e, 0x69, 0x0c, 0x45, 0x75, 0x72, 0x6f,
    0x70, 0x65, 0x2f, 0x50, 0x61, 0x72, 0x69, 0x73, 0xea, 0x0f, 0x0c, 0x0e, 0xea, 0x0f, 0x0c, 0x19, 0x03, 0x01,
    0x41, 0x01, 0x41, 0xcd, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0x45, 0x40, 0x0a, 0xd7, 0xa3, 0x70, 0x3d, 0x0a, 0xf7,
    0x3f, 0x00, 0x01, 0x42, 0x01, 0x42, 0x3d, 0x0a, 0xd7, 0xa3, 0x70, 0xcd, 0x45, 0x40, 0x1f, 0x85, 0xeb, 0x51,
    0xb8, 0x1e, 0xf7, 0x3f, 0x00, 0x01, 0x43, 0x01, 0x43, 0xae, 0x47, 0xe1, 0x7a, 0x14, 0xce, 0x45, 0x40, 0x33,
    0x33, 0x33, 0x33, 0x33, 0x33, 0xf7, 0x3f, 0x00, 0x01, 0x02, 0x52, 0x31, 0x01, 0x31, 0x06, 0x4c, 0x69, 0x6e,
    0x65, 0x20, 0x31, 0x80, 0x80, 0xfc, 0x07, 0x00, 0x03, 0x01, 0x03, 0x00, 0x00, 0x01, 0x00, 0x02, 0x00, 0x01,
    0x03, 0x00, 0x00, 0xac, 0x02, 0x00, 0xa4, 0x03, 0x00, 0x01, 0x0c, 0x9f, 0x0f, 0x01, 0x02, 0x54, 0x31, 0x01,
    0x43, 0x00, 0x00, 0x00, 0x80, 0xe1, 0x01, 0xb3, 0x22, 0x42, 0xbb,
};

UNIT_TEST(TimetableSerdes_ReadsVersion1)
{
  Timetable const expected = ImportMiniFeed();
  Timetable tt;
  TEST_EQUAL(Deserialize(MemReader(kVersion1File, sizeof(kVersion1File)), tt), LoadStatus::Ok, ());

  TEST_EQUAL(tt.AgencyName(), "Mini", ());
  TEST_EQUAL(tt.Timezone(), "Europe/Paris", ());
  TEST_EQUAL(tt.ValidFrom(), (Date{2026, 12, 14}), ());
  TEST_EQUAL(tt.ValidTo(), (Date{2026, 12, 25}), ());
  TEST_EQUAL(tt.StopCount(), 3, ());
  for (StopIdx s = 0; s < 3; ++s)
  {
    TEST_EQUAL(tt.StopId(s), expected.StopId(s), ());
    TEST_EQUAL(tt.StopName(s), expected.StopName(s), ());
    TEST_EQUAL(tt.StopPos(s), expected.StopPos(s), ());
    TEST_EQUAL(tt.StopParent(s), kInvalidIdx, ());
  }
  TEST_EQUAL(tt.Routes()[0].m_shortName, "1", ());

  TEST_EQUAL(tt.PatternCount(), 1, ());
  TEST_EQUAL(tt.TripsOf(0).size(), 1, ());
  Trip const & trip = tt.TripsOf(0)[0];
  TEST_EQUAL(tt.TripId(trip), "T1", ());
  TEST_EQUAL(tt.Headsign(trip), "C", ());
  TEST_EQUAL(tt.DepartureSec(trip, 0), 28800, ());
  TEST_EQUAL(tt.DepartureSec(trip, 1), 29100, ());
  TEST_EQUAL(tt.DepartureSec(trip, 2), 29520, ());
  TEST(tt.IsActive(trip.m_service, Date{2026, 12, 21}), ());
  TEST(!tt.IsActive(trip.m_service, Date{2026, 12, 20}), ());

  for (uint32_t pos = 0; pos < 3; ++pos)
  {
    TEST(tt.Pattern(0)[pos] == (PatternStop{pos, false}), (pos));
    TEST(!tt.Profile(trip.m_profile)[pos].m_approximate, (pos));
  }
  TEST(tt.Transfers().empty(), ());
  TEST(tt.ShapeBetween(0, 0, 2).empty(), ());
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

void TestShape(std::vector<ms::LatLon> const & actual, std::vector<ms::LatLon> const & expected)
{
  TEST_EQUAL(actual.size(), expected.size(), ());
  for (size_t i = 0; i < actual.size(); ++i)
    TEST(ms::AlmostEqualAbs(actual[i], expected[i], 1e-6), (i, actual[i], expected[i]));
}

UNIT_TEST(TimetableSerdes_RoundTripOfFormat2)
{
  TimetableBuilder b;
  b.SetAgency("Mini", "Europe/Paris");
  for (std::string const name : {"A", "B", "C", "D", "E"})
    b.AddStop({name, name, {43.600, 1.440}, kInvalidIdx});
  b.AddRoute({"R1", "1", "Line 1", 0xFF0000});
  auto const service = b.AddService("WK");
  b.AddServiceDate(service, Date{2026, 12, 14});
  auto const marked = b.AddTrip(
      "T1", "E", 0, service,
      {{.m_stop = 0, .m_arrivalSec = 100, .m_departureSec = 130, .m_noPickup = true},
       {.m_stop = 1, .m_arrivalSec = 200, .m_departureSec = 201, .m_noPickup = false, .m_noDropOff = true},
       {.m_stop = 2, .m_arrivalSec = 300, .m_departureSec = 300, .m_noPickup = false, .m_phonePickup = true},
       {.m_stop = 3, .m_arrivalSec = 400, .m_departureSec = 440, .m_noPickup = false, .m_phoneDropOff = true},
       {.m_stop = 4, .m_arrivalSec = 500, .m_departureSec = 500, .m_noPickup = false, .m_approximate = true}});
  auto const plain = b.AddTrip("T2", "A", 0, service, {{4, 100, 100, false}, {0, 200, 200, false}});
  b.AddTransfer(3, 1, kForbiddenTransfer);
  b.AddTransfer(0, 2, 180);
  std::vector<ms::LatLon> const points = {
      {43.6000004, 1.44}, {43.601, -0.0000017}, {43.602, -1.4421234}, {-12.5, 179.9999}, {43.6, 1.4}};
  b.SetPatternShape(marked, points, {0, 1, 1, 3, 4});
  Timetable const tt = b.Build();

  auto const check = [&](Timetable const & t)
  {
    std::vector<PatternStop> const stops = {{.m_stop = 0, .m_noPickup = true},
                                            {.m_stop = 1, .m_noPickup = false, .m_noDropOff = true},
                                            {.m_stop = 2, .m_noPickup = false, .m_phonePickup = true},
                                            {.m_stop = 3, .m_noPickup = false, .m_phoneDropOff = true},
                                            {.m_stop = 4, .m_noPickup = false}};
    std::vector<ProfileStep> const steps = {{0, 30}, {70, 1}, {99, 0}, {100, 40}, {60, 0, true /* approximate */}};
    auto const profile = t.Profile(t.TripsOf(marked)[0].m_profile);
    TEST_EQUAL(t.Pattern(marked).size(), stops.size(), ());
    TEST_EQUAL(profile.size(), steps.size(), ());
    for (size_t i = 0; i < stops.size(); ++i)
    {
      TEST(t.Pattern(marked)[i] == stops[i], (i));
      TEST(profile[i] == steps[i], (i));
    }

    auto const transfers = t.Transfers();
    TEST_EQUAL(transfers.size(), 2, ());
    TEST(transfers[0] == (PublishedTransfer{0, 2, 180}), ());
    TEST(transfers[1] == (PublishedTransfer{3, 1, kForbiddenTransfer}), ());

    TestShape(t.ShapeBetween(marked, 0, 4), points);
    TestShape(t.ShapeBetween(marked, 1, 3), {points[1], points[2], points[3]});
    TestShape(t.ShapeBetween(marked, 1, 2), {points[1]});
    TEST(t.ShapeBetween(plain, 0, 1).empty(), ());
  };
  check(tt);
  auto const bytes = Bytes(tt);
  Timetable loaded;
  TEST_EQUAL(Load(bytes, loaded), LoadStatus::Ok, ());
  check(loaded);
  TEST_EQUAL(Bytes(loaded), bytes, ());
}

UNIT_TEST(TimetableSerdes_SharedShapeIsStoredOnce)
{
  auto const size = [](double secondLon)
  {
    TimetableBuilder b;
    for (std::string const name : {"A", "B", "C"})
      b.AddStop({name, name, {43.600, 1.440}, kInvalidIdx});
    b.AddRoute({"R1", "1", "Line 1"});
    b.AddService("WK");
    auto const whole = b.AddTrip("T1", "C", 0, 0, {{0, 0, 0, false}, {1, 60, 60, false}, {2, 120, 120, false}});
    auto const partial = b.AddTrip("T2", "C", 0, 0, {{1, 60, 60, false}, {2, 120, 120, false}});
    auto const line = [](double lon)
    {
      std::vector<ms::LatLon> points;
      for (int i = 0; i < 500; ++i)
        points.emplace_back(43.6 + i * 1e-4, lon);
      return points;
    };
    b.SetPatternShape(whole, line(1.44), {0, 200, 499});
    b.SetPatternShape(partial, line(secondLon), {200, 499});
    Timetable const tt = b.Build();
    TEST_EQUAL(tt.ShapeBetween(partial, 0, 1).size(), 300, ());
    return Bytes(tt).size();
  };
  // A point takes at least two bytes.
  TEST_GREATER_OR_EQUAL(size(1.45), size(1.44) + 1000, ());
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
  for (uint8_t const version : {0, 3, 99})
  {
    auto other = bytes;
    other[4] = version;
    TEST_EQUAL(Load(other, out), LoadStatus::UnsupportedVersion, (version));
  }
}

// The fields of a file with two stops, one route, one pattern and its profile, one service, one trip, two transfers
// and one shape, as Serialize lays them out. A file of version 1 ends with the trip.
struct RawFile
{
  uint32_t m_version = kTimetableFormatVersion;
  uint64_t m_agencyLength = 3;
  Date m_validFrom{2026, 12, 14};
  Date m_validTo{2026, 12, 20};
  uint64_t m_stopCount = 2;
  uint32_t m_secondStopParentPlusOne = 0;
  uint32_t m_secondPatternStop = 1;
  uint32_t m_patternStopMarks = 0;
  uint64_t m_profileLength = 2;
  uint64_t m_dwell = 0;
  uint64_t m_calendarDays = 7;
  uint32_t m_tripProfile = 0;
  uint32_t m_tripService = 0;
  uint32_t m_tripRoute = 0;
  uint64_t m_transferCount = 2;
  uint32_t m_secondTransferFromDelta = 1;
  uint32_t m_secondTransferTo = 0;
  uint64_t m_shapeCount = 1;
  uint64_t m_shapeLength = 3;
  int32_t m_shapeLat = 43600000;
  int32_t m_shapeLon = 1440000;
  uint32_t m_patternShapePlusOne = 1;
  uint32_t m_firstStopPoint = 0;
  uint32_t m_secondStopPointDelta = 2;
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
  WriteToSink(w, f.m_version);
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
  for (uint32_t const v : {2u, 0u, f.m_patternStopMarks, f.m_secondPatternStop, f.m_patternStopMarks})
    WriteVarUint(w, v);

  WriteVarUint(w, 1u);
  WriteVarUint(w, f.m_profileLength);
  for (uint64_t i = 0; i < f.m_profileLength; ++i)
  {
    WriteVarUint(w, 60u);
    WriteVarUint(w, f.m_dwell);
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

  if (f.m_version >= 2)
  {
    WriteVarUint(w, f.m_transferCount);
    for (uint32_t const v : {0u, 1u, 181u, f.m_secondTransferFromDelta, f.m_secondTransferTo, 0u})
      WriteVarUint(w, v);

    WriteVarUint(w, f.m_shapeCount);
    WriteVarUint(w, f.m_shapeLength);
    for (int32_t const v : {f.m_shapeLat, f.m_shapeLon, 10, 10, 10, -10})
      WriteVarInt(w, v);
    for (uint32_t const v : {f.m_patternShapePlusOne, f.m_firstStopPoint, f.m_secondStopPointDelta})
      WriteVarUint(w, v);
  }

  WriteToSink(w, static_cast<uint32_t>(::crc32(0, bytes.data(), static_cast<uInt>(bytes.size()))));
  return bytes;
}

LoadStatus Load(RawFile const & f)
{
  Timetable out;
  return Load(Encode(f), out);
}

UNIT_TEST(TimetableSerdes_ReadsMarksAndDwellTimesOfVersion1)
{
  Timetable tt;
  TEST_EQUAL(Load(Encode({.m_version = 1, .m_patternStopMarks = 1, .m_dwell = 31}), tt), LoadStatus::Ok, ());
  for (uint32_t pos = 0; pos < 2; ++pos)
  {
    TEST(tt.Pattern(0)[pos] == (PatternStop{pos, true /* noPickup */}), (pos));
    TEST(tt.Profile(0)[pos] == (ProfileStep{60, 31}), (pos));
  }
  TEST_EQUAL(tt.DepartureSec(tt.TripsOf(0)[0], 1), 28800 + 2 * (60 + 31), ());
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
      {"dwell time", {.m_dwell = uint64_t{1} << 33}},
      {"transfer count", {.m_transferCount = uint64_t{1} << 40}},
      {"transfer from", {.m_secondTransferFromDelta = 2}},
      {"transfer to", {.m_secondTransferTo = 2}},
      {"repeated transfer", {.m_secondTransferFromDelta = 0, .m_secondTransferTo = 1}},
      {"transfer order", {.m_secondTransferFromDelta = 0, .m_secondTransferTo = 0}},
      {"shape count", {.m_shapeCount = uint64_t{1} << 40}},
      {"shape length", {.m_shapeLength = uint64_t{1} << 40}},
      {"shape latitude", {.m_shapeLat = 90000001}},
      {"shape longitude", {.m_shapeLon = -180000001}},
      {"pattern shape", {.m_patternShapePlusOne = 2}},
      {"stop point beyond the shape", {.m_secondStopPointDelta = 3}},
      {"decreasing stop points", {.m_firstStopPoint = 2, .m_secondStopPointDelta = static_cast<uint32_t>(-1)}},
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
