#include "testing/testing.hpp"

#include "timetable/network_store.hpp"
#include "timetable/timetable_serdes.hpp"

#include "platform/platform.hpp"

#include "coding/file_reader.hpp"
#include "coding/file_writer.hpp"
#include "coding/internal/file_data.hpp"
#include "coding/zip_creator.hpp"

#include "base/file_name_utils.hpp"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include <unistd.h>

namespace network_store_tests
{
using namespace timetable;

using Files = std::map<std::string, std::string>;

std::string const kUrl = "https://example.org/a.zip";
uint64_t constexpr kDaySec = 24 * 60 * 60;

Files Feed(std::string const & endDate)
{
  return {
      {"agency.txt", "agency_name,agency_url,agency_timezone\nMini,https://example.org,Europe/Paris\n"},
      {"stops.txt", "stop_id,stop_name,stop_lat,stop_lon\nA,A,43.600,1.440\nB,B,43.605,1.445\n"},
      {"routes.txt", "route_id,route_short_name,route_long_name,route_type\nR1,1,Line 1,3\n"},
      {"calendar.txt",
       "service_id,monday,tuesday,wednesday,thursday,friday,saturday,sunday,start_date,end_date\n"
       "WK,1,1,1,1,1,1,1,20261214," +
           endDate + "\n"},
      {"trips.txt", "route_id,service_id,trip_id,trip_headsign\nR1,WK,T1,\n"},
      {"stop_times.txt",
       "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
       "T1,08:00:00,08:00:00,A,1\nT1,08:05:00,08:05:00,B,2\n"},
  };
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
  info.m_realtimeUrls = {"https://example.org/rt"};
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
    std::vector<std::string> paths, namesInZip;
    for (auto const & [file, contents] : files)
    {
      paths.push_back(base::JoinPath(m_root, name + "_" + file));
      namesInZip.push_back(file);
      WriteAll(paths.back(), contents);
    }
    std::string const zipPath = base::JoinPath(m_root, name + ".zip");
    TEST(CreateZipFromFiles(paths, namesInZip, zipPath), ());
    return zipPath;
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

class FakeFetcher : public Fetcher
{
public:
  struct Remote
  {
    std::string m_file;
    std::string m_signature;
  };

  FetchResult Download(std::string const & url, std::string const & toPath) override
  {
    ++m_downloads;
    auto const it = m_remotes.find(url);
    if (m_downloadFails || it == m_remotes.end() || !base::CopyFileX(it->second.m_file, toPath))
      return {};
    return {true, it->second.m_signature};
  }

  FetchResult Probe(std::string const & url) override
  {
    ++m_probes;
    auto const it = m_remotes.find(url);
    if (m_probeFails || it == m_remotes.end())
      return {};
    return {true, it->second.m_signature};
  }

  std::map<std::string, Remote> m_remotes;
  bool m_probeFails = false;
  bool m_downloadFails = false;
  int m_downloads = 0;
  int m_probes = 0;
};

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
