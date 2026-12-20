#include "testing/testing.hpp"

#include "timetable/network_name.hpp"

namespace network_name_tests
{
using timetable::NetworkDisplayName;

UNIT_TEST(NetworkName_SingleAgency)
{
  TEST_EQUAL(NetworkDisplayName({"Tisséo"}), "Tisséo", ());
  TEST_EQUAL(NetworkDisplayName({"Tisséo", "Tisséo", ""}), "Tisséo", ());
  TEST_EQUAL(NetworkDisplayName({}), "", ());
}

UNIT_TEST(NetworkName_FollowsTheMajority)
{
  TEST_EQUAL(NetworkDisplayName({"CFF", "SNCF VOYAGEURS", "SNCF Voyageurs SA", "SNCF Voyageurs EA", "TMR SA"}),
             "SNCF VOYAGEURS", ());
  TEST_EQUAL(NetworkDisplayName({".liO 09", ".liO 11", ".liO 12", "Herault Transport"}), "liO", ());
}

UNIT_TEST(NetworkName_CutsBetweenWords)
{
  TEST_EQUAL(NetworkDisplayName({"Sankéo", "Sankéo Scolaire"}), "Sankéo", ());
  TEST_EQUAL(NetworkDisplayName({"Palm à la demande", "Palmbus"}), "Palm à la demande, Palmbus", ());
}

UNIT_TEST(NetworkName_NoCommonStart)
{
  TEST_EQUAL(NetworkDisplayName({"Bibus", "TAD Bibus"}), "Bibus, TAD Bibus", ());
  TEST_EQUAL(NetworkDisplayName({"A1", "B1", "C1", "D1", "E1"}), "A1, B1 +3", ());
}
}  // namespace network_name_tests
