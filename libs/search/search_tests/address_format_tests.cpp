#include "testing/testing.hpp"

#include "search/reverse_geocoder.hpp"

namespace address_format_tests
{
using namespace search;

UNIT_TEST(FormatStreetAndHouse_France)
{
  TEST_EQUAL(FormatStreetAndHouse("Rue Arria Ly", "2", "France_Midi-Pyrenees_Haute-Garonne"), "2 Rue Arria Ly", ());
  TEST_EQUAL(FormatStreetAndHouse("Rue Arria Ly", "2", "France"), "2 Rue Arria Ly", ());
  TEST_EQUAL(FormatStreetAndHouse("Rue Arria Ly", "", "France_Paris"), "Rue Arria Ly", ());
  TEST_EQUAL(FormatStreetAndHouse("", "2", "France_Paris"), "2", ());
}

UNIT_TEST(FormatStreetAndHouse_OtherCountries)
{
  TEST_EQUAL(FormatStreetAndHouse("vulica Frunze", "7", "Belarus_Minsk Region"), "vulica Frunze, 7", ());
  TEST_EQUAL(FormatStreetAndHouse("vulica Frunze", "7", ""), "vulica Frunze, 7", ());
  TEST_EQUAL(FormatStreetAndHouse("vulica Frunze", "", "Belarus_Minsk Region"), "vulica Frunze", ());
  // A name that only starts like France is another country.
  TEST_EQUAL(FormatStreetAndHouse("Main Street", "1", "Francestown"), "Main Street, 1", ());
}

UNIT_TEST(AppendPostcodeAndCity)
{
  TEST_EQUAL(AppendPostcodeAndCity("2 Rue Arria Ly", "31200", "Toulouse"), "2 Rue Arria Ly, 31200 Toulouse", ());
  TEST_EQUAL(AppendPostcodeAndCity("2 Rue Arria Ly", "", "Toulouse"), "2 Rue Arria Ly, Toulouse", ());
  TEST_EQUAL(AppendPostcodeAndCity("2 Rue Arria Ly", "31200", ""), "2 Rue Arria Ly, 31200", ());
  TEST_EQUAL(AppendPostcodeAndCity("2 Rue Arria Ly", "", ""), "2 Rue Arria Ly", ());
}
}  // namespace address_format_tests
