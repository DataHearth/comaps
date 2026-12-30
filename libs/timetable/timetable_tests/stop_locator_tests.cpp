#include "testing/testing.hpp"

#include "timetable/stop_locator.hpp"
#include "timetable/timetable_builder.hpp"

#include "base/stl_helpers.hpp"

namespace stop_locator_tests
{
using namespace timetable;

UNIT_TEST(StopLocator_RadiusAndParentExpansion)
{
  TimetableBuilder b;
  // Station (parent) et ses deux quais à ~30 m et ~400 m ; un arrêt isolé à ~2 km.
  StopIdx const station = b.AddStop({"ST", "Station", {43.6000, 1.4400}, kInvalidIdx});
  StopIdx const near = b.AddStop({"Q1", "Quai 1", {43.6002, 1.4402}, station});
  StopIdx const far = b.AddStop({"Q2", "Quai 2", {43.6036, 1.4400}, station});
  StopIdx const other = b.AddStop({"X", "Ailleurs", {43.6180, 1.4400}, kInvalidIdx});
  Timetable const tt = b.Build();
  StopLocator const locator(tt);

  auto const found = locator.FindNear({43.6001, 1.4401}, 100.0);
  TEST_EQUAL(found.size(), 3, ());
  TEST(base::IsExist(found, far), ());
  TEST(!base::IsExist(found, other), ());
  TEST(locator.FindNear({43.7000, 1.4400}, 100.0).empty(), ());
}

UNIT_TEST(StopLocator_FindForMapObject)
{
  TimetableBuilder b;
  // Au sud du point : quai « Pastel » à ~120 m, sa station à ~200 m, l'autre quai à ~400 m.
  StopIdx const mairie = b.AddStop({"M", "Mairie", {43.60009, 1.4400}, kInvalidIdx});
  StopIdx const italiens = b.AddStop({"I", "Italiens", {43.60036, 1.4400}, kInvalidIdx});
  StopIdx const station = b.AddStop({"PS", "Pastel", {43.59820, 1.4400}, kInvalidIdx});
  StopIdx const pastel = b.AddStop({"P1", "Pastel", {43.59892, 1.4400}, station});
  StopIdx const quai2 = b.AddStop({"P2", "Quai 2", {43.59640, 1.4400}, station});
  Timetable const tt = b.Build();
  StopLocator const locator(tt);
  ms::LatLon const point{43.6000, 1.4400};

  auto const found = locator.FindForMapObject(point, "Pastel", 30.0, 150.0);
  TEST_EQUAL(found, (std::vector<StopIdx>{mairie, pastel, station, quai2}), ());
  TEST(!base::IsExist(found, italiens), ());

  TEST_EQUAL(locator.FindForMapObject(point, "", 30.0, 150.0), (std::vector<StopIdx>{mairie}), ());
}
}  // namespace stop_locator_tests
