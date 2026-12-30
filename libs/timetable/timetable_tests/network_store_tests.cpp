#include "testing/testing.hpp"

#include "timetable/departures.hpp"
#include "timetable/network_store.hpp"
#include "timetable/stop_locator.hpp"
#include "timetable/timetable_serdes.hpp"
#include "timetable/timetable_tests_support/fake_fetcher.hpp"
#include "timetable/timetable_tests_support/gtfs_feed.hpp"
#include "timetable/timetable_tests_support/netex_feed.hpp"

#include "platform/platform.hpp"

#include "coding/file_reader.hpp"
#include "coding/file_writer.hpp"

#include "base/file_name_utils.hpp"

#include <filesystem>
#include <string>
#include <vector>

#include <unistd.h>

namespace network_store_tests
{
using namespace timetable;

using Files = tests_support::GtfsFiles;

std::string const kUrl = "https://example.org/a.zip";
uint64_t constexpr kDaySec = 24 * 60 * 60;

Files Feed(std::string const & endDate)
{
  return tests_support::MiniFeed(endDate);
}

Files FeedWithoutTrips()
{
  auto files = Feed("20270131");
  files["stop_times.txt"] = "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n";
  return files;
}

NetworkInfo Info(std::string const & id, std::string const & url)
{
  NetworkInfo info;
  info.m_id = id;
  info.m_name = "Network " + id;
  info.m_format = "gtfs";
  info.m_url = url;
  info.m_license = "ODbL-1.0";
  info.m_licenseUrl = "https://example.org/licence";
  RealtimeFeed open;
  open.m_url = "https://example.org/rt";
  open.m_size = 2000;
  RealtimeFeed keyed;
  keyed.m_url = "https://example.org/siri?api-key=";
  keyed.m_spec = RealtimeFeed::Spec::Siri;
  keyed.m_kind = RealtimeFeed::Kind::SituationExchange;
  keyed.m_access = RealtimeFeed::Access::Query;
  keyed.m_param = "api-key";
  info.m_realtime = {open, keyed};
  info.m_maps = {"HG", "Tarn"};
  return info;
}

std::string ReadAll(std::string const & path)
{
  std::string contents;
  FileReader(path).ReadAsString(contents);
  return contents;
}

void WriteAll(std::string const & path, std::string const & contents)
{
  FileWriter(path).Write(contents.data(), contents.size());
}

class Workspace
{
public:
  // std::filesystem, unlike Platform::RmDirRecursively, also removes the dangling links that block writes.
  Workspace() : m_root(GetPlatform().TmpPathForFile("network_store_tests/"))
  {
    std::filesystem::remove_all(m_root);
    TEST(Platform::MkDirRecursively(m_root), (m_root));
    m_dir = base::JoinPath(m_root, "store");
  }

  ~Workspace() { std::filesystem::remove_all(m_root); }

  std::string const & Dir() const { return m_dir; }
  std::string StorePath(std::string const & name) const { return base::JoinPath(m_dir, name); }

  std::string Zip(std::string const & name, Files const & files) const
  {
    return tests_support::ZipFeed(m_root, name, files);
  }

  std::string Raw(std::string const & name, std::string const & contents) const
  {
    std::string const path = base::JoinPath(m_root, name);
    WriteAll(path, contents);
    return path;
  }

  Platform::FilesList StoreFiles() const
  {
    Platform::FilesList files;
    Platform::GetAllFiles(m_dir, files);
    std::erase_if(files, [](auto const & f) { return f == "." || f == ".."; });
    return files;
  }

  Platform::FilesList TmpFiles() const
  {
    Platform::FilesList files;
    Platform::GetFilesByExt(m_dir, ".tmp", files);
    return files;
  }

private:
  std::string m_root, m_dir;
};

using tests_support::FakeFetcher;

UNIT_TEST(NetworkStore_MakeSignature)
{
  TEST_EQUAL(MakeSignature("\"abc\"", "Sat, 19 Dec 2026", "u", "u"), "etag:\"abc\"", ());
  TEST_EQUAL(MakeSignature("", "Sat, 19 Dec 2026", "u", "v"), "lm:Sat, 19 Dec 2026", ());
  TEST_EQUAL(MakeSignature("", "", "u", "v"), "url:v", ());
  TEST_EQUAL(MakeSignature("", "", "u", "u"), "", ());
}

UNIT_TEST(NetworkStore_InstallThenReload)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kUrl] = {ws.Zip("v1", Feed("20261225")), "etag:1"};

  Date validFrom;
  {
    NetworkStore store(ws.Dir(), fetcher);
    auto const result = store.Install(Info("a", kUrl), 1000);
    TEST_EQUAL(result.m_status, InstallStatus::Ok, (result.m_report.m_detail));
    TEST_EQUAL(result.m_id, "a", ());
    TEST_EQUAL(store.TimetablePath("a"), ws.StorePath("a.cmtt"), ());

    Timetable tt;
    TEST_EQUAL(LoadFromFile(store.TimetablePath("a"), tt), LoadStatus::Ok, ());
    TEST_EQUAL(store.Installed().size(), 1, ());
    TEST_EQUAL(store.Installed()[0].m_validTo, tt.ValidTo(), ());
    TEST_EQUAL(store.Installed()[0].m_validTo, (Date{2026, 12, 25}), ());
    validFrom = store.Installed()[0].m_validFrom;
    TEST_EQUAL(validFrom, tt.ValidFrom(), ());
    TEST(ws.TmpFiles().empty(), (ws.TmpFiles()));
  }

  NetworkStore reloaded(ws.Dir(), fetcher);
  TEST_EQUAL(reloaded.Installed().size(), 1, ());
  auto const * network = reloaded.Find("a");
  TEST(network != nullptr, ());
  TEST(network->m_info == Info("a", kUrl), ());
  TEST(!network->m_custom, ());
  TEST_EQUAL(network->m_signature, "etag:1", ());
  TEST_EQUAL(network->m_validFrom, validFrom, ());
  TEST_EQUAL(network->m_validTo, (Date{2026, 12, 25}), ());
  TEST_EQUAL(network->m_installedAtSec, 1000, ());
  TEST_EQUAL(network->m_lastCheckSec, 1000, ());
}

UNIT_TEST(NetworkStore_NotAZipLeavesInstalledVersion)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kUrl] = {ws.Zip("v1", Feed("20261225")), "etag:1"};
  NetworkStore store(ws.Dir(), fetcher);
  TEST_EQUAL(store.Install(Info("a", kUrl), 100).m_status, InstallStatus::Ok, ());
  std::string const before = ReadAll(store.TimetablePath("a"));

  fetcher.m_remotes[kUrl] = {ws.Raw("error.html", "<html>erreur</html>"), "etag:2"};
  TEST_EQUAL(store.Update("a", 200).m_status, InstallStatus::ImportFailed, ());

  Timetable tt;
  TEST_EQUAL(LoadFromFile(store.TimetablePath("a"), tt), LoadStatus::Ok, ());
  TEST_EQUAL(ReadAll(store.TimetablePath("a")), before, ());
  TEST_EQUAL(store.Find("a")->m_signature, "etag:1", ());
  TEST(ws.TmpFiles().empty(), (ws.TmpFiles()));

  fetcher.m_remotes["https://example.org/b.zip"] = {ws.Raw("error.html", "<html>erreur</html>"), "etag:b"};
  TEST_EQUAL(store.Install(Info("b", "https://example.org/b.zip"), 300).m_status, InstallStatus::ImportFailed, ());
  TEST(!Platform::IsFileExistsByFullPath(store.TimetablePath("b")), ());
  TEST_EQUAL(store.Installed().size(), 1, ());

  NetworkStore reloaded(ws.Dir(), fetcher);
  TEST_EQUAL(reloaded.Installed().size(), 1, ());
  TEST_EQUAL(reloaded.Find("a")->m_signature, "etag:1", ());
  TEST_EQUAL(reloaded.Find("a")->m_lastCheckSec, 100, ());
}

UNIT_TEST(NetworkStore_BrokenFeedLeavesInstalledVersion)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kUrl] = {ws.Zip("v1", Feed("20261225")), "etag:1"};
  NetworkStore store(ws.Dir(), fetcher);
  TEST_EQUAL(store.Install(Info("a", kUrl), 100).m_status, InstallStatus::Ok, ());
  std::string const before = ReadAll(store.TimetablePath("a"));

  fetcher.m_remotes[kUrl] = {ws.Zip("v2", FeedWithoutTrips()), "etag:2"};
  auto const result = store.Update("a", 200);
  TEST_EQUAL(result.m_status, InstallStatus::ImportFailed, ());
  TEST_EQUAL(result.m_report.m_status, ImportReport::Status::NoTrips, ());

  TEST_EQUAL(store.Find("a")->m_validTo, (Date{2026, 12, 25}), ());
  TEST_EQUAL(store.Find("a")->m_signature, "etag:1", ());
  TEST_EQUAL(ReadAll(store.TimetablePath("a")), before, ());
  TEST(ws.TmpFiles().empty(), (ws.TmpFiles()));

  NetworkStore reloaded(ws.Dir(), fetcher);
  TEST_EQUAL(reloaded.Find("a")->m_validTo, (Date{2026, 12, 25}), ());
  TEST_EQUAL(reloaded.Find("a")->m_signature, "etag:1", ());
}

UNIT_TEST(NetworkStore_CleansLeftoversOnStart)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kUrl] = {ws.Zip("v1", Feed("20261225")), "etag:1"};
  {
    NetworkStore store(ws.Dir(), fetcher);
    TEST_EQUAL(store.Install(Info("a", kUrl), 100).m_status, InstallStatus::Ok, ());
  }

  WriteAll(ws.StorePath("a.zip.tmp"), "partial download");
  WriteAll(ws.StorePath("a.cmtt.tmp"), "partial timetable");
  WriteAll(ws.StorePath("installed.json.tmp"), "{\"version\":");

  NetworkStore store(ws.Dir(), fetcher);
  TEST(ws.TmpFiles().empty(), (ws.TmpFiles()));
  TEST_EQUAL(store.Installed().size(), 1, ());
  TEST_EQUAL(store.Find("a")->m_signature, "etag:1", ());
  TEST_EQUAL(store.Find("a")->m_validTo, (Date{2026, 12, 25}), ());
  Timetable tt;
  TEST_EQUAL(LoadFromFile(store.TimetablePath("a"), tt), LoadStatus::Ok, ());
}

UNIT_TEST(NetworkStore_UnreadableManifest)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kUrl] = {ws.Zip("v1", Feed("20261225")), "etag:1"};
  TEST(Platform::MkDirRecursively(ws.Dir()), ());
  WriteAll(ws.StorePath("a.cmtt"), "stale");

  for (std::string const manifest :
       {"{", "", "[]", R"({"version":1,"networks":{}})", R"({"version":1,"networks":[{"id":5}]})"})
  {
    WriteAll(ws.StorePath("installed.json"), manifest);
    NetworkStore store(ws.Dir(), fetcher);
    TEST(store.Installed().empty(), (manifest));
  }

  NetworkStore store(ws.Dir(), fetcher);
  TEST_EQUAL(store.Install(Info("a", kUrl), 100).m_status, InstallStatus::Ok, ());
  TEST_EQUAL(store.Installed().size(), 1, ());
  Timetable tt;
  TEST_EQUAL(LoadFromFile(store.TimetablePath("a"), tt), LoadStatus::Ok, ());
  TEST_EQUAL(NetworkStore(ws.Dir(), fetcher).Installed().size(), 1, ());
}

UNIT_TEST(NetworkStore_ManifestKeepsRealtimeFeeds)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kUrl] = {ws.Zip("v1", Feed("20261225")), "etag:1"};
  {
    NetworkStore store(ws.Dir(), fetcher);
    TEST_EQUAL(store.Install(Info("a", kUrl), 100).m_status, InstallStatus::Ok, ());
  }

  NetworkStore reloaded(ws.Dir(), fetcher);
  TEST(reloaded.Find("a") != nullptr, ());
  TEST_EQUAL(reloaded.Find("a")->m_info.m_realtime, Info("a", kUrl).m_realtime, ());
}

UNIT_TEST(NetworkStore_ReadsOldRealtimeManifest)
{
  Workspace ws;
  FakeFetcher fetcher;
  TEST(Platform::MkDirRecursively(ws.Dir()), ());
  WriteAll(ws.StorePath("installed.json"),
           R"({"version":1,"networks":[{"id":"a","name":"A","format":"gtfs","url":"https://example.org/a.zip",)"
           R"("realtime":["https://rt/a"],"maps":["HG"],"custom":false,"signature":"etag:1",)"
           R"("valid_from":"20260101","valid_to":"20261231","installed_at":100,"last_check":100}]})");

  NetworkStore store(ws.Dir(), fetcher);
  TEST(store.Find("a") != nullptr, ());
  RealtimeFeed expected;
  expected.m_url = "https://rt/a";
  TEST_EQUAL(store.Find("a")->m_info.m_realtime, (std::vector<RealtimeFeed>{expected}), ());
}

UNIT_TEST(NetworkStore_CustomUrl)
{
  Workspace ws;
  FakeFetcher fetcher;
  std::string const customUrl = "https://example.org/custom.zip";
  fetcher.m_remotes[customUrl] = {ws.Zip("custom", Feed("20261225")), "etag:c"};
  fetcher.m_remotes[kUrl] = {ws.Zip("v1", Feed("20261225")), "etag:1"};
  NetworkStore store(ws.Dir(), fetcher);

  for (std::string const url : {"ftp://x", "pas une adresse", "https://example.org/a b.zip", "https://", ""})
  {
    auto const result = store.AddCustom(url, 50);
    TEST_EQUAL(result.m_status, InstallStatus::InvalidUrl, (url));
  }
  TEST_EQUAL(fetcher.m_downloads + fetcher.m_probes, 0, ());
  TEST(ws.StoreFiles().empty(), (ws.StoreFiles()));
  TEST(store.Installed().empty(), ());

  auto const result = store.AddCustom(customUrl, 100);
  TEST_EQUAL(result.m_status, InstallStatus::Ok, (result.m_report.m_detail));
  TEST(result.m_id.starts_with("custom-"), (result.m_id));
  TEST_EQUAL(result.m_id, CustomNetworkId(" " + customUrl + "\n"), ());
  auto const * network = store.Find(result.m_id);
  TEST(network != nullptr, ());
  TEST(network->m_custom, ());
  TEST_EQUAL(network->m_info.m_name, "Mini", ());
  TEST_EQUAL(network->m_info.m_url, customUrl, ());
  TEST_EQUAL(network->m_info.m_format, "gtfs", ());
  TEST(network->m_info.m_maps.empty(), ());
  TEST(network->m_info.m_license.empty(), ());

  auto const again = store.AddCustom(customUrl, 200);
  TEST(again.m_status == InstallStatus::UpToDate || again.m_status == InstallStatus::Ok, (again.m_status));
  TEST_EQUAL(again.m_id, result.m_id, ());
  TEST_EQUAL(store.AddCustom(" " + customUrl + "\n", 300).m_id, result.m_id, ());
  TEST_EQUAL(store.Installed().size(), 1, ());

  TEST_EQUAL(store.Install(Info("a", kUrl), 400).m_status, InstallStatus::Ok, ());
  auto const sameAsDirectory = store.AddCustom(kUrl, 500);
  TEST_EQUAL(sameAsDirectory.m_id, "a", ());
  TEST_EQUAL(store.Installed().size(), 2, ());
  TEST(!store.Find("a")->m_custom, ());

  NetworkStore reloaded(ws.Dir(), fetcher);
  TEST_EQUAL(reloaded.Installed().size(), 2, ());
  TEST(reloaded.Find(result.m_id)->m_custom, ());
}

UNIT_TEST(NetworkStore_CustomNameInLatin1)
{
  Workspace ws;
  FakeFetcher fetcher;
  auto files = Feed("20261225");
  files["agency.txt"] =
      "agency_name,agency_url,agency_timezone\nR\xE9gie de la Cit\xE9,https://example.org,Europe/Paris\n";
  fetcher.m_remotes[kUrl] = {ws.Zip("latin1", files), "etag:1"};
  NetworkStore store(ws.Dir(), fetcher);
  auto const id = store.AddCustom(kUrl, 100).m_id;
  std::string const expected = "R\uFFFDgie de la Cit\uFFFD";
  TEST_EQUAL(store.Find(id)->m_info.m_name, expected, ());
  TEST_EQUAL(NetworkStore(ws.Dir(), fetcher).Find(id)->m_info.m_name, expected, ());
}

// The departures from stop A at 07:00 on 2026-12-22 in the installed timetable of |id|.
Departures DeparturesFromA(NetworkStore const & store, std::string const & id)
{
  Timetable tt;
  TEST_EQUAL(LoadFromFile(store.TimetablePath(id), tt), LoadStatus::Ok, ());
  auto const stops = StopLocator(tt).FindNear({43.600, 1.440}, 50.0);
  TEST_EQUAL(stops.size(), 1, ());
  return GetDepartures(tt, stops, Date{2026, 12, 22}, 7 * 3600);
}

UNIT_TEST(NetworkStore_InstallsNetexArchive)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kUrl] = {ws.Zip("netex", {{"export.xml", tests_support::MiniNetex()}}), "etag:1"};
  NetworkStore store(ws.Dir(), fetcher);

  auto info = Info("n", kUrl);
  info.m_format = "netex";
  auto const result = store.Install(info, 100);
  TEST_EQUAL(result.m_status, InstallStatus::Ok, (result.m_report.m_status, result.m_report.m_detail));
  TEST_EQUAL(store.Find("n")->m_info.m_format, "netex", ());
  TEST_EQUAL(store.Find("n")->m_validTo, (Date{2026, 12, 26}), ());

  auto const departures = DeparturesFromA(store, "n");
  TEST_EQUAL(departures.m_status, Departures::Status::Ok, ());
  TEST_EQUAL(departures.m_rows.size(), 1, ());
  TEST_EQUAL(departures.m_rows[0].m_departures[0].m_scheduledSec, 8 * 3600, ());
}

UNIT_TEST(NetworkStore_ManualAddDetectsNetex)
{
  Workspace ws;
  FakeFetcher fetcher;
  std::string const netexUrl = "https://example.org/netex.zip";
  std::string const gtfsUrl = "https://example.org/gtfs.zip";
  std::string const neitherUrl = "https://example.org/neither.zip";
  auto gtfsWithXml = Feed("20261225");
  gtfsWithXml["notes.xml"] = "<notes/>";
  fetcher.m_remotes[netexUrl] = {ws.Zip("netex", {{"export.xml", tests_support::MiniNetex()}}), "etag:n"};
  fetcher.m_remotes[gtfsUrl] = {ws.Zip("gtfs", gtfsWithXml), "etag:g"};
  fetcher.m_remotes[neitherUrl] = {ws.Zip("neither", {{"readme.txt", "Not a timetable."}}), "etag:x"};
  NetworkStore store(ws.Dir(), fetcher);

  auto const netex = store.AddCustom(netexUrl, 100);
  TEST_EQUAL(netex.m_status, InstallStatus::Ok, (netex.m_report.m_status, netex.m_report.m_detail));
  TEST_EQUAL(store.Find(netex.m_id)->m_info.m_format, "netex", ());
  TEST_EQUAL(store.Find(netex.m_id)->m_info.m_name, "Mini Rail", ());
  TEST_EQUAL(DeparturesFromA(store, netex.m_id).m_rows.size(), 1, ());

  // stops.txt wins over the XML files that a GTFS archive may also carry.
  auto const gtfs = store.AddCustom(gtfsUrl, 200);
  TEST_EQUAL(gtfs.m_status, InstallStatus::Ok, (gtfs.m_report.m_status, gtfs.m_report.m_detail));
  TEST_EQUAL(store.Find(gtfs.m_id)->m_info.m_name, "Mini", ());

  auto const neither = store.AddCustom(neitherUrl, 300);
  TEST_EQUAL(neither.m_status, InstallStatus::ImportFailed, ());
  TEST_EQUAL(neither.m_report.m_status, ImportReport::Status::MissingFile, ());
  TEST_EQUAL(store.Installed().size(), 2, ());
}

UNIT_TEST(NetworkStore_UpdateUsesSignature)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kUrl] = {ws.Zip("v1", Feed("20261225")), "etag:1"};
  NetworkStore store(ws.Dir(), fetcher);
  TEST_EQUAL(store.Install(Info("a", kUrl), 100).m_status, InstallStatus::Ok, ());
  TEST_EQUAL(fetcher.m_downloads, 1, ());

  TEST_EQUAL(store.Update("a", 200).m_status, InstallStatus::UpToDate, ());
  TEST_EQUAL(fetcher.m_downloads, 1, ());
  TEST_EQUAL(store.Find("a")->m_lastCheckSec, 200, ());
  TEST_EQUAL(store.Find("a")->m_installedAtSec, 100, ());
  TEST_EQUAL(NetworkStore(ws.Dir(), fetcher).Find("a")->m_lastCheckSec, 200, ());

  fetcher.m_remotes[kUrl] = {ws.Zip("v2", Feed("20270131")), "etag:2"};
  TEST_EQUAL(store.Update("a", 300).m_status, InstallStatus::Ok, ());
  TEST_EQUAL(fetcher.m_downloads, 2, ());
  TEST_EQUAL(store.Find("a")->m_signature, "etag:2", ());
  TEST_EQUAL(store.Find("a")->m_validTo, (Date{2027, 1, 31}), ());
  TEST_EQUAL(store.Find("a")->m_installedAtSec, 300, ());
  TEST_EQUAL(NetworkStore(ws.Dir(), fetcher).Find("a")->m_signature, "etag:2", ());

  fetcher.m_remotes[kUrl].m_signature = "";
  TEST_EQUAL(store.Update("a", 400).m_status, InstallStatus::Ok, ());
  TEST_EQUAL(fetcher.m_downloads, 3, ());
  TEST_EQUAL(store.Update("a", 450).m_status, InstallStatus::Ok, ());
  TEST_EQUAL(fetcher.m_downloads, 4, ());

  fetcher.m_probeFails = true;
  TEST_EQUAL(store.Update("a", 500).m_status, InstallStatus::DownloadFailed, ());
  TEST_EQUAL(store.Find("a")->m_lastCheckSec, 450, ());
  TEST_EQUAL(fetcher.m_downloads, 4, ());

  fetcher.m_probeFails = false;
  fetcher.m_downloadFails = true;
  TEST_EQUAL(store.Update("a", 550).m_status, InstallStatus::DownloadFailed, ());
  TEST_EQUAL(store.Find("a")->m_lastCheckSec, 450, ());
  TEST(ws.TmpFiles().empty(), (ws.TmpFiles()));

  TEST_EQUAL(store.Update("absent", 600).m_status, InstallStatus::NotInstalled, ());
}

UNIT_TEST(NetworkStore_ReimportsAnOlderFormat)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kUrl] = {ws.Zip("v1", Feed("20261225")), "etag:1"};
  TEST(Platform::MkDirRecursively(ws.Dir()), ());
  WriteAll(ws.StorePath("installed.json"),
           R"({"version":1,"networks":[{"id":"a","name":"A","format":"gtfs","url":"https://example.org/a.zip",)"
           R"("maps":["HG"],"custom":false,"signature":"etag:1","user_name":"Tempo",)"
           R"("valid_from":"20260101","valid_to":"20261231","installed_at":100,"last_check":100}]})");

  NetworkStore store(ws.Dir(), fetcher);
  TEST(store.Find("a") != nullptr, ());
  TEST_EQUAL(store.Find("a")->m_formatVersion, 1, ());

  fetcher.m_downloadFails = true;
  TEST_EQUAL(store.Update("a", 200).m_status, InstallStatus::DownloadFailed, ());
  TEST_EQUAL(store.Find("a")->m_formatVersion, 1, ());

  fetcher.m_downloadFails = false;
  fetcher.m_downloads = 0;
  TEST_EQUAL(store.Update("a", 300).m_status, InstallStatus::Ok, ());
  TEST_EQUAL(fetcher.m_downloads, 1, ());
  TEST_EQUAL(store.Find("a")->m_formatVersion, kTimetableFormatVersion, ());
  TEST_EQUAL(store.Find("a")->DisplayName(), "Tempo", ());
  Timetable tt;
  TEST_EQUAL(LoadFromFile(store.TimetablePath("a"), tt), LoadStatus::Ok, ());

  TEST_EQUAL(store.Update("a", 400).m_status, InstallStatus::UpToDate, ());
  NetworkStore reloaded(ws.Dir(), fetcher);
  TEST_EQUAL(reloaded.Find("a")->m_formatVersion, kTimetableFormatVersion, ());
  TEST_EQUAL(reloaded.Update("a", 500).m_status, InstallStatus::UpToDate, ());
  TEST_EQUAL(fetcher.m_downloads, 1, ());
}

UNIT_TEST(NetworkStore_MissingRemoteFileIsNotAConnectionFailure)
{
  Workspace ws;
  FakeFetcher fetcher;
  NetworkStore store(ws.Dir(), fetcher);
  TEST_EQUAL(store.Install(Info("a", kUrl), 100).m_status, InstallStatus::FeedUnavailable, ());

  fetcher.m_remotes[kUrl] = {ws.Zip("v1", Feed("20261225")), "etag:1"};
  TEST_EQUAL(store.Install(Info("a", kUrl), 100).m_status, InstallStatus::Ok, ());
  fetcher.m_remotes.clear();
  TEST_EQUAL(store.Update("a", 200).m_status, InstallStatus::FeedUnavailable, ());
  TEST(store.Find("a"), ());
}

UNIT_TEST(NetworkStore_RenameSurvivesUpdateAndReload)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kUrl] = {ws.Zip("v1", Feed("20261225")), "etag:1"};
  NetworkStore store(ws.Dir(), fetcher);
  TEST_EQUAL(store.Install(Info("a", kUrl), 100).m_status, InstallStatus::Ok, ());
  std::string const feedName = store.Find("a")->m_info.m_name;
  TEST_EQUAL(store.Find("a")->DisplayName(), feedName, ());

  TEST(store.Rename("a", "  Tempo  "), ());
  TEST_EQUAL(store.Find("a")->DisplayName(), "Tempo", ());
  TEST_EQUAL(store.Find("a")->m_info.m_name, feedName, ());

  fetcher.m_remotes[kUrl] = {ws.Zip("v2", Feed("20270131")), "etag:2"};
  TEST_EQUAL(store.Update("a", 200).m_status, InstallStatus::Ok, ());
  TEST_EQUAL(store.Find("a")->m_validTo, (Date{2027, 1, 31}), ());
  TEST_EQUAL(store.Find("a")->DisplayName(), "Tempo", ());
  TEST_EQUAL(NetworkStore(ws.Dir(), fetcher).Find("a")->DisplayName(), "Tempo", ());

  TEST(store.Rename("a", " "), ());
  TEST_EQUAL(store.Find("a")->DisplayName(), feedName, ());
  TEST_EQUAL(NetworkStore(ws.Dir(), fetcher).Find("a")->DisplayName(), feedName, ());
  TEST(!store.Rename("absent", "x"), ());
}

UNIT_TEST(NetworkStore_SaveFailureLeavesInstalledVersion)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kUrl] = {ws.Zip("v1", Feed("20261225")), "etag:1"};
  NetworkStore store(ws.Dir(), fetcher);
  TEST_EQUAL(store.Install(Info("a", kUrl), 100).m_status, InstallStatus::Ok, ());
  std::string const before = ReadAll(store.TimetablePath("a"));
  std::string const manifestBefore = ReadAll(ws.StorePath("installed.json"));
  fetcher.m_remotes[kUrl] = {ws.Zip("v2", Feed("20270131")), "etag:2"};
  fetcher.m_remotes["https://example.org/b.zip"] = {ws.Zip("b", Feed("20261225")), "etag:b"};

  // A link into a missing folder makes the next write to that temporary file fail; the failed save removes it.
  auto const blockWrite = [&](std::string const & name)
  { TEST_EQUAL(symlink(base::JoinPath(ws.StorePath("missing"), "x").c_str(), ws.StorePath(name).c_str()), 0, ()); };

  blockWrite("a.cmtt.tmp");
  TEST_EQUAL(store.Update("a", 200).m_status, InstallStatus::SaveFailed, ());
  TEST_EQUAL(ReadAll(store.TimetablePath("a")), before, ());
  TEST_EQUAL(store.Find("a")->m_signature, "etag:1", ());
  TEST(ws.TmpFiles().empty(), (ws.TmpFiles()));

  blockWrite("installed.json.tmp");
  TEST_EQUAL(store.Install(Info("b", "https://example.org/b.zip"), 300).m_status, InstallStatus::SaveFailed, ());
  TEST(!Platform::IsFileExistsByFullPath(store.TimetablePath("b")), ());
  TEST_EQUAL(store.Installed().size(), 1, ());
  TEST(ws.TmpFiles().empty(), (ws.TmpFiles()));

  blockWrite("installed.json.tmp");
  TEST(!store.Remove("a"), ());
  TEST_EQUAL(ReadAll(store.TimetablePath("a")), before, ());
  TEST(store.Find("a") != nullptr, ());

  blockWrite("installed.json.tmp");
  TEST_EQUAL(store.Update("a", 400).m_status, InstallStatus::SaveFailed, ());
  TEST_EQUAL(store.Find("a")->m_signature, "etag:1", ());
  Timetable tt;
  TEST_EQUAL(LoadFromFile(store.TimetablePath("a"), tt), LoadStatus::Ok, ());

  TEST_EQUAL(ReadAll(ws.StorePath("installed.json")), manifestBefore, ());
  TEST(ws.TmpFiles().empty(), (ws.TmpFiles()));
}

UNIT_TEST(NetworkStore_RemoveDeletesFileAndEntry)
{
  Workspace ws;
  FakeFetcher fetcher;
  fetcher.m_remotes[kUrl] = {ws.Zip("v1", Feed("20261225")), "etag:1"};
  NetworkStore store(ws.Dir(), fetcher);
  TEST_EQUAL(store.Install(Info("a", kUrl), 100).m_status, InstallStatus::Ok, ());

  TEST(store.Remove("a"), ());
  TEST(!Platform::IsFileExistsByFullPath(store.TimetablePath("a")), ());
  TEST(store.Installed().empty(), ());
  TEST(NetworkStore(ws.Dir(), fetcher).Installed().empty(), ());
  TEST(!store.Remove("a"), ());
}

UNIT_TEST(NetworkStore_IsCheckDue)
{
  uint64_t const now = static_cast<uint64_t>(Date{2026, 12, 20}.ToDays()) * kDaySec + 10 * 3600;
  InstalledNetwork network;

  network.m_validTo = Date{2027, 1, 19};
  network.m_lastCheckSec = now - 8 * kDaySec;
  TEST(NetworkStore::IsCheckDue(network, now), ());
  network.m_lastCheckSec = now - 6 * kDaySec;
  TEST(!NetworkStore::IsCheckDue(network, now), ());

  for (auto const validTo : {Date{2026, 12, 25}, Date{2026, 12, 1}})
  {
    network.m_validTo = validTo;
    network.m_lastCheckSec = now - 2 * kDaySec;
    TEST(NetworkStore::IsCheckDue(network, now), (validTo));
    network.m_lastCheckSec = now - kDaySec / 2;
    TEST(!NetworkStore::IsCheckDue(network, now), (validTo));
  }
}
}  // namespace network_store_tests
