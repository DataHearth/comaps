#include "testing/testing.hpp"

#include "timetable/transit_mode.hpp"

namespace transit_mode_tests
{
using namespace timetable;

UNIT_TEST(TransitMode_BasicRouteTypes)
{
  TEST_EQUAL(ModeOfRouteType(0), Mode::Tram, ());
  TEST_EQUAL(ModeOfRouteType(1), Mode::Metro, ());
  TEST_EQUAL(ModeOfRouteType(2), Mode::Rail, ());
  TEST_EQUAL(ModeOfRouteType(3), Mode::Bus, ());
  TEST_EQUAL(ModeOfRouteType(4), Mode::Ferry, ());
  TEST_EQUAL(ModeOfRouteType(5), Mode::Tram, ());
  TEST_EQUAL(ModeOfRouteType(6), Mode::AerialLift, ());
  TEST_EQUAL(ModeOfRouteType(7), Mode::Funicular, ());
  TEST_EQUAL(ModeOfRouteType(8), Mode::Other, ());
  TEST_EQUAL(ModeOfRouteType(11), Mode::Bus, ());
  TEST_EQUAL(ModeOfRouteType(12), Mode::Metro, ());
}

UNIT_TEST(TransitMode_ExtendedRouteTypes)
{
  TEST_EQUAL(ModeOfRouteType(100), Mode::Rail, ());
  TEST_EQUAL(ModeOfRouteType(116), Mode::Rail, ());
  TEST_EQUAL(ModeOfRouteType(202), Mode::Bus, ());
  TEST_EQUAL(ModeOfRouteType(401), Mode::Metro, ());
  TEST_EQUAL(ModeOfRouteType(405), Mode::Metro, ());
  TEST_EQUAL(ModeOfRouteType(704), Mode::Bus, ());
  TEST_EQUAL(ModeOfRouteType(800), Mode::Bus, ());
  TEST_EQUAL(ModeOfRouteType(901), Mode::Tram, ());
  TEST_EQUAL(ModeOfRouteType(1000), Mode::Ferry, ());
  TEST_EQUAL(ModeOfRouteType(1200), Mode::Ferry, ());
  TEST_EQUAL(ModeOfRouteType(1301), Mode::AerialLift, ());
  TEST_EQUAL(ModeOfRouteType(1400), Mode::Funicular, ());
  TEST_EQUAL(ModeOfRouteType(1100), Mode::Other, ());
  TEST_EQUAL(ModeOfRouteType(1501), Mode::Other, ());
}

UNIT_TEST(TransitMode_Symbols)
{
  TEST_EQUAL(SymbolOf(Mode::Bus), "🚌", ());
  TEST_EQUAL(SymbolOf(Mode::Tram), "🚊", ());
  TEST_EQUAL(SymbolOf(Mode::Metro), "🚇", ());
  TEST_EQUAL(SymbolOf(Mode::Rail), "🚆", ());
  TEST_EQUAL(SymbolOf(Mode::Ferry), "⛴", ());
  TEST_EQUAL(SymbolOf(Mode::AerialLift), "🚡", ());
  TEST_EQUAL(SymbolOf(Mode::Funicular), "🚞", ());
  TEST_EQUAL(SymbolOf(Mode::Other), "🚏", ());
}

UNIT_TEST(TransitMode_Bits)
{
  Modes const metroOrTram = ModeBit(Mode::Metro) | ModeBit(Mode::Tram);
  TEST(Has(metroOrTram, Mode::Metro), ());
  TEST(!Has(metroOrTram, Mode::Bus), ());
  TEST(Has(kAllModes, Mode::Other), ());
}
}  // namespace transit_mode_tests
