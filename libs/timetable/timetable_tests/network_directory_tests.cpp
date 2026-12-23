#include "testing/testing.hpp"

#include "timetable/network_directory.hpp"

namespace network_directory_tests
{
using namespace timetable;

char const * const kTwoNetworksJson = R"({
  "version": 1,
  "networks": [
    {"id": "tisseo", "name": "Tisséo", "format": "gtfs", "url": "https://example.org/tisseo.zip",
     "realtime": ["https://example.org/tisseo-rt"], "license": "ODbL-1.0",
     "license_url": "https://example.org/licence", "maps": ["HG"]},
    {"id": "lio", "name": "liO", "format": "gtfs", "url": "https://example.org/lio.zip",
     "realtime": [], "license": "etalab-2.0", "license_url": "", "maps": ["HG", "Tarn"]}
  ]
})";

char const * const kOneGoodOneBrokenJson = R"({
  "version": 1,
  "networks": [
    {"id": "good", "name": "Good", "format": "gtfs", "url": "https://example.org/good.zip", "maps": ["HG"]},
    {"name": "No id", "format": "gtfs", "url": "https://example.org/a.zip", "maps": ["HG"]},
    {"id": "nourl", "name": "No url", "format": "gtfs", "maps": ["HG"]},
    {"id": "siri", "name": "Siri", "format": "siri", "url": "https://example.org/s.xml", "maps": ["HG"]}
  ]
})";

char const * const kThreeFormatsJson = R"({
  "version": 1,
  "networks": [
    {"id": "tisseo", "name": "Tisséo", "format": "gtfs", "url": "https://example.org/tisseo.zip", "maps": ["HG"]},
    {"id": "sncf", "name": "SNCF", "format": "netex", "url": "https://example.org/sncf.zip", "maps": ["HG"]},
    {"id": "siri", "name": "Siri", "format": "siri", "url": "https://example.org/s.xml", "maps": ["HG"]}
  ]
})";

UNIT_TEST(NetworkDirectory_LoadsAndFinds)
{
  NetworkDirectory dir;
  TEST(dir.Load(kTwoNetworksJson), ());
  TEST_EQUAL(dir.Size(), 2, ());
  auto const * n = dir.Find("tisseo");
  TEST(n != nullptr, ());
  TEST_EQUAL(n->m_name, "Tisséo", ());
  TEST_EQUAL(n->m_url, "https://example.org/tisseo.zip", ());
  TEST_EQUAL(n->m_format, "gtfs", ());
  TEST_EQUAL(n->m_realtimeUrls.size(), 1, ());
  TEST_EQUAL(n->m_license, "ODbL-1.0", ());
  TEST(dir.Find("absent") == nullptr, ());
}

UNIT_TEST(NetworkDirectory_ForMapsListsEachNetworkOnce)
{
  NetworkDirectory dir;
  TEST(dir.Load(kTwoNetworksJson), ());
  auto const both = dir.ForMaps({"HG", "Tarn"});
  TEST_EQUAL(both.size(), 2, ());
  TEST_EQUAL(both[0]->m_id, "lio", ());  // tri par nom : "liO" avant "Tisséo"
  TEST_EQUAL(dir.ForMaps({"Tarn"}).size(), 1, ());
  TEST(dir.ForMaps({"Ailleurs"}).empty(), ());
}

UNIT_TEST(NetworkDirectory_RejectsBadInput)
{
  NetworkDirectory dir;
  TEST(!dir.Load("pas du json"), ());
  TEST(!dir.Load(R"({"version":2,"networks":[]})"), ());
  TEST(!dir.Load(R"({"version":1})"), ());
  TEST_EQUAL(dir.Size(), 0, ());
  // Une entrée sans "id", sans "url", ou d'un format illisible est ignorée, les autres sont gardées.
  TEST(dir.Load(kOneGoodOneBrokenJson), ());
  TEST_EQUAL(dir.Size(), 1, ());
}
UNIT_TEST(NetworkDirectory_SkipsUnknownFormats)
{
  TEST(IsReadableFormat("gtfs"), ());
  TEST(IsReadableFormat("netex"), ());
  TEST(!IsReadableFormat("siri"), ());
  TEST(!IsReadableFormat(""), ());

  NetworkDirectory dir;
  TEST(dir.Load(kThreeFormatsJson), ());
  auto const networks = dir.ForMaps({"HG"});
  TEST_EQUAL(networks.size(), 2, ());
  TEST_EQUAL(networks[0]->m_id, "sncf", ());
  TEST_EQUAL(networks[0]->m_format, "netex", ());
  TEST_EQUAL(networks[1]->m_id, "tisseo", ());
}
}  // namespace network_directory_tests
