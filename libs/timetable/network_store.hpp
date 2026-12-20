#pragma once

#include "timetable/date.hpp"
#include "timetable/gtfs_importer.hpp"
#include "timetable/network_directory.hpp"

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
};

class Fetcher
{
public:
  virtual ~Fetcher() = default;
  virtual FetchResult Download(std::string const & url, std::string const & toPath) = 0;
  // Interroge sans télécharger le corps.
  virtual FetchResult Probe(std::string const & url) = 0;
};

// "etag:<v>" ; sinon "lm:<v>" ; sinon "url:<urlReçue>" si elle diffère de la demandée ; sinon "".
std::string MakeSignature(std::string const & etag, std::string const & lastModified, std::string const & requestedUrl,
                          std::string const & receivedUrl);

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
};

enum class InstallStatus
{
  Ok,
  UpToDate,
  InvalidUrl,
  DownloadFailed,
  ImportFailed,
  SaveFailed,
  NotInstalled
};

std::string DebugPrint(InstallStatus status);

struct InstallResult
{
  InstallStatus m_status = InstallStatus::Ok;
  // Renseigné pour Ok et ImportFailed. Quand le fichier reçu n'est pas un zip lisible, m_status y reste Ok et
  // m_detail porte l'erreur de l'archive.
  ImportReport m_report;
  std::string m_id;
};

// Un échec laisse le fichier d'horaires et le manifeste tels qu'avant l'appel, à une exception près : si le
// manifeste ne peut être écrit après le remplacement d'un fichier d'horaires déjà installé, le nouveau fichier
// reste en place sous l'ancienne entrée.
class NetworkStore
{
public:
  // Crée |dir| au besoin, lit le manifeste, supprime les fichiers "*.tmp".
  NetworkStore(std::string dir, Fetcher & fetcher);

  std::vector<InstalledNetwork> const & Installed() const;
  InstalledNetwork const * Find(std::string_view id) const;
  // "<dir>/<id>.cmtt"
  std::string TimetablePath(std::string_view id) const;

  InstallResult Install(NetworkInfo const & info, uint64_t nowSec);
  // Réseau hors annuaire : id "custom-" + CRC32 hexadécimal de l'adresse, nom = AgencyName() du flux.
  InstallResult AddCustom(std::string const & gtfsUrl, uint64_t nowSec);
  // Interroge ; UpToDate si la signature est connue et inchangée ; sinon réinstalle.
  InstallResult Update(std::string_view id, uint64_t nowSec);
  bool Remove(std::string_view id);

  // Vrai si la dernière vérification a plus de 7 jours, ou plus de 1 jour quand la validité
  // s'achève dans 7 jours ou moins (ou est déjà passée).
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
