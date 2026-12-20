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
}  // namespace stop_locator_tests
