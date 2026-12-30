#include "timetable/network_store.hpp"

#include "timetable/gtfs_importer.hpp"
#include "timetable/netex_importer.hpp"
#include "timetable/timetable.hpp"
#include "timetable/timetable_serdes.hpp"

#include "platform/platform.hpp"

#include "coding/file_reader.hpp"
#include "coding/file_writer.hpp"
#include "coding/internal/file_data.hpp"
#include "coding/zip_reader.hpp"

#include "base/assert.hpp"
#include "base/file_name_utils.hpp"
#include "base/logging.hpp"
#include "base/scope_guard.hpp"
#include "base/string_utils.hpp"

#include "cppjansson/cppjansson.hpp"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <iterator>
#include <optional>
#include <utility>

#include <utf8.h>
#include <zlib.h>

namespace timetable
{
namespace
{
uint8_t constexpr kManifestVersion = 1;
std::string_view constexpr kManifestName = "installed.json";
std::string_view constexpr kTimetableExt = ".cmtt";
std::string_view constexpr kTmpExt = ".tmp";
uint64_t constexpr kSecondsPerDay = 24 * 60 * 60;

bool IsValidUrl(std::string_view url)
{
  for (std::string_view const scheme : {"http://", "https://"})
    if (url.starts_with(scheme) && url.size() > scheme.size())
      return std::none_of(url.begin(), url.end(), [](char c) { return strings::IsASCIISpace(c); });
  return false;
}

std::string CustomId(std::string const & url)
{
  auto const crc = ::crc32(0, reinterpret_cast<Bytef const *>(url.data()), static_cast<uInt>(url.size()));
  char hex[9];
  std::snprintf(hex, sizeof(hex), "%08lx", static_cast<unsigned long>(crc));
  return std::string("custom-") + hex;
}

std::string FormatDate(Date date)
{
  if (date == Date{})
    return {};
  char text[16];
  std::snprintf(text, sizeof(text), "%04u%02u%02u", unsigned(date.m_year), unsigned(date.m_month),
                unsigned(date.m_day));
  return text;
}

// The manifest cannot hold what is not UTF-8.
std::string WithoutInvalidUtf8(std::string const & s)
{
  std::string valid;
  utf8::replace_invalid(s.begin(), s.end(), std::back_inserter(valid));
  return valid;
}

// "gtfs" when the archive has a stops.txt where ZipGtfsSource looks for it, else "netex" when it has an XML file, else
// empty.
std::string ArchiveFormat(std::string const & zipPath)
{
  ZipFileReader::FileList files;
  ZipFileReader::FilesList(zipPath, files);
  bool const hasStops = std::any_of(files.begin(), files.end(), [](auto const & entry)
  {
    std::string_view const name = entry.first;
    auto const slash = name.find('/');
    return name == "stops.txt" || (slash != std::string_view::npos && name.substr(slash + 1) == "stops.txt");
  });
  if (hasStops)
    return "gtfs";
  if (!ZipNetexSource(zipPath).XmlFiles().empty())
    return "netex";
  return {};
}

ImportReport ImportAs(std::string const & zipPath, std::string_view format, Timetable & out)
{
  if (format == "gtfs")
  {
    ZipGtfsSource source(zipPath);
    return ImportGtfs(source, out);
  }
  if (format == "netex")
  {
    ZipNetexSource source(zipPath);
    return ImportNetex(source, out);
  }
  ImportReport report;
  report.m_status = ImportReport::Status::MissingFile;
  report.m_detail = "stops.txt or *.xml";
  return report;
}

bool Import(std::string const & zipPath, Timetable & out, ImportReport & report, std::string & format)
{
  try
  {
    format = ArchiveFormat(zipPath);
    report = ImportAs(zipPath, format, out);
  }
  catch (std::exception const & e)
  {
    LOG(LWARNING, ("Cannot import", zipPath, e.what()));
    report.m_detail = e.what();
    return false;
  }
  return report.m_status == ImportReport::Status::Ok;
}

base::JSONPtr ToJson(std::vector<RealtimeFeed> const & feeds)
{
  auto array = base::NewJSONArray();
  for (auto const & feed : feeds)
    AppendRealtimeFeed(*array, feed);
  return array;
}

// Manifests written before the directory described its feeds hold bare GTFS-RT addresses.
std::vector<RealtimeFeed> ReadManifestRealtimeFeeds(json_t const * obj)
{
  std::vector<RealtimeFeed> result;
  auto const * array = json_object_get(obj, "realtime");
  if (!json_is_array(array))
    return result;

  size_t i;
  json_t const * item;
  json_array_foreach(array, i, item)
  {
    if (json_is_string(item))
    {
      RealtimeFeed feed;
      feed.m_url = json_string_value(item);
      result.push_back(std::move(feed));
    }
    else if (auto feed = ReadRealtimeFeed(item))
    {
      result.push_back(std::move(*feed));
    }
  }
  return result;
}

base::JSONPtr ToJson(InstalledNetwork const & network)
{
  auto obj = base::NewJSONObject();
  auto const & info = network.m_info;
  ToJSONObject(*obj, "id", info.m_id);
  ToJSONObject(*obj, "name", info.m_name);
  ToJSONObject(*obj, "format", info.m_format);
  ToJSONObject(*obj, "url", info.m_url);
  ToJSONObject(*obj, "license", info.m_license);
  ToJSONObject(*obj, "license_url", info.m_licenseUrl);
  ToJSONObject(*obj, "realtime", ToJson(info.m_realtime));
  ToJSONObject(*obj, "maps", info.m_maps);
  ToJSONObject(*obj, "custom", network.m_custom);
  ToJSONObject(*obj, "signature", network.m_signature);
  ToJSONObject(*obj, "valid_from", FormatDate(network.m_validFrom));
  ToJSONObject(*obj, "valid_to", FormatDate(network.m_validTo));
  ToJSONObject(*obj, "installed_at", network.m_installedAtSec);
  ToJSONObject(*obj, "last_check", network.m_lastCheckSec);
  ToJSONObject(*obj, "format_version", network.m_formatVersion);
  if (!network.m_userName.empty())
    ToJSONObject(*obj, "user_name", network.m_userName);
  return obj;
}

// Throws base::Json::Exception when a field has the wrong type.
InstalledNetwork FromJsonObject(json_t const * obj)
{
  InstalledNetwork network;
  auto & info = network.m_info;
  FromJSONObjectOptionalField(obj, "id", info.m_id);
  FromJSONObjectOptionalField(obj, "name", info.m_name);
  FromJSONObjectOptionalField(obj, "format", info.m_format);
  FromJSONObjectOptionalField(obj, "url", info.m_url);
  FromJSONObjectOptionalField(obj, "license", info.m_license);
  FromJSONObjectOptionalField(obj, "license_url", info.m_licenseUrl);
  info.m_realtime = ReadManifestRealtimeFeeds(obj);
  FromJSONObjectOptionalField(obj, "maps", info.m_maps);
  FromJSONObjectOptionalField(obj, "custom", network.m_custom);
  FromJSONObjectOptionalField(obj, "signature", network.m_signature);
  FromJSONObjectOptionalField(obj, "installed_at", network.m_installedAtSec);
  FromJSONObjectOptionalField(obj, "last_check", network.m_lastCheckSec);
  FromJSONObjectOptionalField(obj, "user_name", network.m_userName);
  network.m_formatVersion = FromJSONObjectOptional<uint32_t>(obj, "format_version").value_or(1);

  std::string date;
  FromJSONObjectOptionalField(obj, "valid_from", date);
  network.m_validFrom = ParseGtfsDate(date).value_or(Date{});
  FromJSONObjectOptionalField(obj, "valid_to", date);
  network.m_validTo = ParseGtfsDate(date).value_or(Date{});
  return network;
}

std::optional<InstalledNetwork> FromJson(json_t const * obj)
{
  if (!json_is_object(obj))
    return std::nullopt;

  try
  {
    return FromJsonObject(obj);
  }
  catch (base::Json::Exception const & e)
  {
    LOG(LWARNING, ("Skipping a manifest entry:", e.Msg()));
    return std::nullopt;
  }
}
}  // namespace

ImportReport ImportArchive(std::string const & zipPath, Timetable & out)
{
  return ImportAs(zipPath, ArchiveFormat(zipPath), out);
}

std::string MakeSignature(std::string const & etag, std::string const & lastModified, std::string const & requestedUrl,
                          std::string const & receivedUrl)
{
  if (!etag.empty())
    return "etag:" + etag;
  if (!lastModified.empty())
    return "lm:" + lastModified;
  if (receivedUrl != requestedUrl)
    return "url:" + receivedUrl;
  return {};
}

std::string CustomNetworkId(std::string const & gtfsUrl)
{
  std::string url = gtfsUrl;
  strings::Trim(url);
  return CustomId(url);
}

std::string DebugPrint(InstallStatus status)
{
  switch (status)
  {
  case InstallStatus::Ok: return "Ok";
  case InstallStatus::UpToDate: return "UpToDate";
  case InstallStatus::InvalidUrl: return "InvalidUrl";
  case InstallStatus::DownloadFailed: return "DownloadFailed";
  case InstallStatus::ImportFailed: return "ImportFailed";
  case InstallStatus::SaveFailed: return "SaveFailed";
  case InstallStatus::NotInstalled: return "NotInstalled";
  case InstallStatus::FeedUnavailable: return "FeedUnavailable";
  }
  UNREACHABLE();
}

NetworkStore::NetworkStore(std::string dir, Fetcher & fetcher) : m_dir(std::move(dir)), m_fetcher(fetcher)
{
  if (!Platform::MkDirRecursively(m_dir))
    LOG(LWARNING, ("Cannot create", m_dir));

  // Left by a download, an import or a manifest write that the app did not live to finish.
  Platform::FilesList leftovers;
  Platform::GetFilesByExt(m_dir, kTmpExt, leftovers);
  for (auto const & file : leftovers)
    base::DeleteFileX(base::JoinPath(m_dir, file));

  LoadManifest();
}

std::vector<InstalledNetwork> const & NetworkStore::Installed() const
{
  return m_installed;
}

InstalledNetwork const * NetworkStore::Find(std::string_view id) const
{
  auto const it =
      std::find_if(m_installed.begin(), m_installed.end(), [&](auto const & n) { return n.m_info.m_id == id; });
  return it == m_installed.end() ? nullptr : &*it;
}

std::string NetworkStore::TimetablePath(std::string_view id) const
{
  return base::JoinPath(m_dir, std::string(id).append(kTimetableExt));
}

InstallResult NetworkStore::Install(NetworkInfo const & info, uint64_t nowSec)
{
  if (!IsValidUrl(info.m_url))
  {
    InstallResult result;
    result.m_status = InstallStatus::InvalidUrl;
    result.m_id = info.m_id;
    return result;
  }
  return Fetch(info, false /* custom */, nowSec);
}

InstallResult NetworkStore::AddCustom(std::string const & gtfsUrl, uint64_t nowSec)
{
  std::string url = gtfsUrl;
  strings::Trim(url);
  if (!IsValidUrl(url))
  {
    InstallResult result;
    result.m_status = InstallStatus::InvalidUrl;
    return result;
  }

  auto const sameUrl =
      std::find_if(m_installed.begin(), m_installed.end(), [&](auto const & n) { return n.m_info.m_url == url; });
  if (sameUrl != m_installed.end())
    return Update(sameUrl->m_info.m_id, nowSec);

  NetworkInfo info;
  info.m_id = CustomId(url);
  info.m_url = std::move(url);
  return Fetch(std::move(info), true /* custom */, nowSec);
}

InstallResult NetworkStore::Update(std::string_view id, uint64_t nowSec)
{
  InstallResult result;
  result.m_id = std::string(id);
  auto const * network = Find(id);
  if (!network)
  {
    result.m_status = InstallStatus::NotInstalled;
    return result;
  }

  auto const probe = m_fetcher.Probe(network->m_info.m_url);
  if (!probe.m_ok)
  {
    result.m_status = probe.m_refused ? InstallStatus::FeedUnavailable : InstallStatus::DownloadFailed;
    return result;
  }

  if (probe.m_signature.empty() || probe.m_signature != network->m_signature ||
      network->m_formatVersion != kTimetableFormatVersion)
  {
    return Fetch(network->m_info, network->m_custom, nowSec);
  }

  auto networks = m_installed;
  std::find_if(networks.begin(), networks.end(), [&](auto const & n) { return n.m_info.m_id == id; })->m_lastCheckSec =
      nowSec;
  if (!SaveManifest(networks))
  {
    result.m_status = InstallStatus::SaveFailed;
    return result;
  }
  m_installed = std::move(networks);
  result.m_status = InstallStatus::UpToDate;
  return result;
}

bool NetworkStore::Remove(std::string_view id)
{
  auto networks = m_installed;
  if (std::erase_if(networks, [&](auto const & n) { return n.m_info.m_id == id; }) == 0)
    return false;

  // The manifest goes first so that it never lists a missing timetable.
  if (!SaveManifest(networks))
    return false;
  m_installed = std::move(networks);
  base::DeleteFileX(TimetablePath(id));
  return true;
}

bool NetworkStore::Rename(std::string_view id, std::string name)
{
  strings::Trim(name);
  auto networks = m_installed;
  auto const it = std::find_if(networks.begin(), networks.end(), [&](auto const & n) { return n.m_info.m_id == id; });
  if (it == networks.end())
    return false;
  it->m_userName = name == it->m_info.m_name ? std::string() : std::move(name);
  if (!SaveManifest(networks))
    return false;
  m_installed = std::move(networks);
  return true;
}

bool NetworkStore::IsCheckDue(InstalledNetwork const & network, uint64_t nowSec)
{
  if (nowSec < network.m_lastCheckSec)
    return true;

  auto const today = static_cast<int64_t>(nowSec / kSecondsPerDay);
  bool const expiresSoon = network.m_validTo != Date{} && network.m_validTo.ToDays() - today <= 7;
  return nowSec - network.m_lastCheckSec > (expiresSoon ? 1 : 7) * kSecondsPerDay;
}

InstallResult NetworkStore::Fetch(NetworkInfo info, bool custom, uint64_t nowSec)
{
  InstallResult result;
  result.m_id = info.m_id;

  std::string const zipPath = base::JoinPath(m_dir, info.m_id + ".zip" + std::string(kTmpExt));
  SCOPE_GUARD(removeZip, [&zipPath]
  {
    if (Platform::IsFileExistsByFullPath(zipPath))
      base::DeleteFileX(zipPath);
  });

  auto const fetched = m_fetcher.Download(info.m_url, zipPath);
  if (!fetched.m_ok)
  {
    result.m_status = fetched.m_refused ? InstallStatus::FeedUnavailable : InstallStatus::DownloadFailed;
    return result;
  }

  Timetable tt;
  std::string format;
  if (!Import(zipPath, tt, result.m_report, format))
  {
    result.m_status = InstallStatus::ImportFailed;
    return result;
  }

  if (custom)
  {
    info.m_name = tt.AgencyName().empty() ? info.m_url : WithoutInvalidUtf8(tt.AgencyName());
    info.m_format = std::move(format);
  }

  auto networks = m_installed;
  auto it = std::find_if(networks.begin(), networks.end(), [&](auto const & n) { return n.m_info.m_id == info.m_id; });
  bool const wasInstalled = it != networks.end();
  if (!wasInstalled)
    it = networks.insert(networks.end(), InstalledNetwork{});
  *it = {std::move(info), custom, fetched.m_signature,       tt.ValidFrom(),         tt.ValidTo(),
         nowSec,          nowSec, std::move(it->m_userName), kTimetableFormatVersion};

  // The timetable goes first so that the manifest never lists a missing timetable.
  std::string const ttPath = TimetablePath(result.m_id);
  if (!SaveAtomically(tt, ttPath))
  {
    result.m_status = InstallStatus::SaveFailed;
    return result;
  }
  if (!SaveManifest(networks))
  {
    if (!wasInstalled)
      base::DeleteFileX(ttPath);
    result.m_status = InstallStatus::SaveFailed;
    return result;
  }

  m_installed = std::move(networks);
  result.m_status = InstallStatus::Ok;
  return result;
}

std::string NetworkStore::ManifestPath() const
{
  return base::JoinPath(m_dir, std::string(kManifestName));
}

void NetworkStore::LoadManifest()
{
  m_installed.clear();
  std::string const path = ManifestPath();
  if (!Platform::IsFileExistsByFullPath(path))
    return;

  try
  {
    std::string json;
    FileReader(path).ReadAsString(json);
    base::Json const root(json);
    auto const * version = json_object_get(root.get(), "version");
    auto const * networks = json_object_get(root.get(), "networks");
    if (!json_is_integer(version) || json_integer_value(version) != kManifestVersion || !json_is_array(networks))
    {
      LOG(LWARNING, ("Unusable manifest", path));
      return;
    }

    size_t i;
    json_t const * item;
    json_array_foreach(networks, i, item)
    {
      auto network = FromJson(item);
      if (network && !network->m_info.m_id.empty() && !Find(network->m_info.m_id))
        m_installed.push_back(std::move(*network));
    }
  }
  catch (RootException const & e)
  {
    LOG(LWARNING, ("Unreadable manifest", path, e.Msg()));
    m_installed.clear();
  }
}

bool NetworkStore::SaveManifest(std::vector<InstalledNetwork> const & networks) const
{
  auto root = base::NewJSONObject();
  ToJSONObject(*root, "version", kManifestVersion);
  auto array = base::NewJSONArray();
  for (auto const & network : networks)
    json_array_append_new(array.get(), ToJson(network).release());
  ToJSONObject(*root, "networks", std::move(array));

  std::string const path = ManifestPath();
  std::string const tmpPath = path + std::string(kTmpExt);
  try
  {
    std::string const json = base::DumpToString(root, JSON_INDENT(1));
    {
      FileWriter file(tmpPath);
      file.Write(json.data(), json.size());
    }
    if (SyncToDisk(tmpPath) && base::RenameFileX(tmpPath, path))
      return true;
  }
  catch (RootException const & e)
  {
    LOG(LWARNING, ("Cannot write", tmpPath, e.Msg()));
  }
  base::DeleteFileX(tmpPath);
  return false;
}
}  // namespace timetable
