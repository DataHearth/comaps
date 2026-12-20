#include "testing/testing.hpp"

#include "timetable/timetable_builder.hpp"
#include "timetable/timetable_serdes.hpp"

#include "platform/platform.hpp"

#include "coding/internal/file_data.hpp"
#include "coding/reader.hpp"
#include "coding/writer.hpp"

#include "base/scope_guard.hpp"

#include <string>
#include <vector>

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
  TEST_EQUAL(loaded.Stops()[1].m_id, "B", ());
  TEST_EQUAL(loaded.Stops()[1].m_name, tt.Stops()[1].m_name, ());
  TEST_EQUAL(loaded.Routes()[0].m_color, 0xFF0000, ());
  TEST_EQUAL(loaded.TripsOf(0)[0].m_id, "T1", ());
  TEST_EQUAL(loaded.DepartureSec(loaded.TripsOf(0)[0], 2), 29520, ());
  TEST_EQUAL(loaded.ValidTo(), tt.ValidTo(), ());
  TEST(loaded.IsActive(0, Date{2026, 12, 21}), ());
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
