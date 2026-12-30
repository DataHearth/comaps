#pragma once

#include "timetable/date.hpp"
#include "timetable/import_report.hpp"
#include "timetable/network_directory.hpp"
#include "timetable/timetable.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace timetable
{
struct FetchResult
{
  bool m_ok = false;
  // Change quand le fichier distant change ; vide si le serveur ne donne aucun indice.
  std::string m_signature;
  // The server answered, but not with the file: the address is wrong or the feed was withdrawn.
  bool m_refused = false;
};

class Fetcher
{
public:
  virtual ~Fetcher() = default;
  virtual FetchResult Download(std::string const & url, std::string const & toPath) = 0;
  // Asks without downloading the body.
  virtual FetchResult Probe(std::string const & url) = 0;
};

// "etag:<v>"; else "lm:<v>"; else "url:<receivedUrl>" when it differs from the requested one; else "".
std::string MakeSignature(std::string const & etag, std::string const & lastModified, std::string const & requestedUrl,
                          std::string const & receivedUrl);

// GTFS when the archive has a stops.txt where ZipGtfsSource looks for it, else NeTEx when it has an XML file, else
// MissingFile. Leaves |out| untouched unless the status is Ok. Zip errors propagate as ZipFileReader exceptions.
ImportReport ImportArchive(std::string const & zipPath, Timetable & out);

// Id under which AddCustom installs |gtfsUrl|.
std::string CustomNetworkId(std::string const & gtfsUrl);

struct InstalledNetwork
{
  NetworkInfo m_info;
  bool m_custom = false;
  std::string m_signature;
  Date m_validFrom, m_validTo;
  uint64_t m_installedAtSec = 0;
  uint64_t m_lastCheckSec = 0;
  // Given by the user; survives updates. Empty when the network keeps the name of its feed.
  std::string m_userName;
  // Of the installed timetable file.
  uint32_t m_formatVersion = 1;

  std::string const & DisplayName() const { return m_userName.empty() ? m_info.m_name : m_userName; }
};

enum class InstallStatus
{
  Ok,
  UpToDate,
  InvalidUrl,
  DownloadFailed,
  ImportFailed,
  SaveFailed,
  NotInstalled,
  FeedUnavailable
};

std::string DebugPrint(InstallStatus status);

struct InstallResult
{
  InstallStatus m_status = InstallStatus::Ok;
  // Filled in for Ok and ImportFailed. When the received file is not a readable zip, its m_status stays Ok and
  // m_detail holds the archive error.
  ImportReport m_report;
  std::string m_id;
};

// A failure leaves the timetable file and the manifest as they were before the call, with one exception: if the
// manifest cannot be written after an installed timetable file was replaced, the new file stays in place under
// the old entry.
class NetworkStore
{
public:
  // Creates |dir| if needed, reads the manifest, deletes the "*.tmp" files.
  NetworkStore(std::string dir, Fetcher & fetcher);

  std::vector<InstalledNetwork> const & Installed() const;
  InstalledNetwork const * Find(std::string_view id) const;
  // "<dir>/<id>.cmtt"
  std::string TimetablePath(std::string_view id) const;

  InstallResult Install(NetworkInfo const & info, uint64_t nowSec);
  // Network outside the directory: id "custom-" + hex CRC32 of the address, name = AgencyName() of the feed.
  InstallResult AddCustom(std::string const & gtfsUrl, uint64_t nowSec);
  // Probes; UpToDate when the signature is known and unchanged and the installed file has the current format;
  // reinstalls otherwise.
  InstallResult Update(std::string_view id, uint64_t nowSec);
  bool Remove(std::string_view id);
  // An empty or blank |name| gives the network back the name of its feed.
  bool Rename(std::string_view id, std::string name);

  // True when the last check is more than 7 days old, or more than 1 day old when the validity
  // ends within 7 days (or is already over).
  static bool IsCheckDue(InstalledNetwork const & network, uint64_t nowSec);

private:
  InstallResult Fetch(NetworkInfo info, bool custom, uint64_t nowSec);
  std::string ManifestPath() const;
  void LoadManifest();
  bool SaveManifest(std::vector<InstalledNetwork> const & networks) const;

  std::string m_dir;
  Fetcher & m_fetcher;
  std::vector<InstalledNetwork> m_installed;
};
}  // namespace timetable
