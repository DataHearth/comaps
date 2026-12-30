# Horaires de transport — plan 2 : annuaire et installation des réseaux

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Depuis les réglages Android, l'utilisateur voit les réseaux de transport proposés pour ses cartes, en installe un, le met à jour et le supprime ; l'app tient les horaires à jour seule.

**Architecture:** Un script Python du dépôt fabrique `data/transit_networks.json` à partir du catalogue Transitous et des contours `data/borders/*.poly`. Dans le cœur, `libs/timetable` gagne un lecteur d'annuaire et un magasin de réseaux installés (téléchargement, import, manifeste), synchrone et testable avec un téléchargeur injecté. `libs/map` l'enveloppe dans un gestionnaire asynchrone tenu par `Framework`. Android l'expose par JNI dans un écran « Réseaux de transport ».

**Tech Stack:** Python 3 (bibliothèque standard seule), C++23, `cppjansson`, `platform::HttpClient`, JNI, Java (RecyclerView, WorkManager, androidx.preference).

**Spec:** `docs/superpowers/specs/2026-12-20-horaires-transport-design.md`

Ce plan est le deuxième de cinq. Il s'appuie sur le plan 1 (`2026-12-20-horaires-coeur.md`) : `ImportGtfs`, `ZipGtfsSource`, `SaveAtomically`, `LoadFromFile`, `Timetable`. Les suivants : section de la fiche d'arrêt sur Android ; temps réel ; import NeTEx.

## Global Constraints

- Aucun serveur du projet : l'annuaire est livré dans l'app et ne se rafraîchit pas en ligne ; le téléphone télécharge chaque GTFS chez l'opérateur.
- Un réseau ne s'installe qu'une fois, quel que soit le nombre de cartes qui le proposent.
- Un téléchargement ou un import qui échoue ne touche ni au fichier d'horaires déjà installé ni au manifeste.
- Mises à jour automatiques en Wi-Fi seulement par défaut.
- Attribution visible : lien vers `https://transitous.org/sources/`, et pour chaque réseau installé son nom et sa licence.
- Aucune requête de l'app ne porte d'information sur l'utilisateur ; le script utilise l'agent `CoMaps-transit-directory` sans adresse de contact.
- Le script ne s'exécute que sur le catalogue France dans cette livraison ; il reste générique (`--country`).
- La logique va dans le cœur C++23 ; seul l'écran est propre à Android. Pas d'interface iOS.
- `nix/`, `.envrc`, `CLAUDE.md` et `.claude/` ne sont jamais committés.
- Style : `docs/CPP_STYLE.md`, `docs/JAVA_STYLE.md` ; `clang-format -i` sur chaque fichier C++ touché.
- Commits : sujet d'une ligne préfixé `[transit]` ou `[android]`, scellé par `jj describe -m "…"` puis `jj new`. Jamais `git`.
- Build et tests du cœur : `tools/unix/build_omim.sh -d -p ../transit-horaires-design-build <cible>` puis `../transit-horaires-design-build/omim-build-debug/<cible>`. Ne pas utiliser `../omim-build-debug`.
- Android : depuis `android/`, `./gradlew -Px64 assembleFdroidDebug`, puis la compétence `verify` pour l'émulateur.

## Review Focus

1. Le serveur répond 200 avec une page HTML ou un fichier qui n'est pas un zip : l'installation échoue avec `ImportFailed`, sans exception non rattrapée, et la version installée reste lisible. Test en tâche 4.
2. Mise à jour dont le nouveau GTFS ne s'importe pas (`NoTrips`) : l'ancien fichier d'horaires et l'ancienne entrée du manifeste sont inchangés. Test en tâche 4.
3. App tuée pendant une installation : au démarrage suivant, les fichiers temporaires sont supprimés et le réseau apparaît dans son état d'avant. Test en tâche 4.
4. Manifeste absent ou illisible alors que des fichiers d'horaires existent : le magasin démarre avec une liste vide, sans planter ; une réinstallation écrase le fichier. Test en tâche 4.
5. Adresse collée qui n'est pas `http://` ou `https://`, ou déjà installée sous une autre forme : refus avec `InvalidUrl`, ou mise à jour du réseau existant, jamais deux entrées. Test en tâche 4.

---

## Structure des fichiers

| Fichier | Rôle |
|---|---|
| `tools/python/transit_networks/build_directory.py` | Fabrique l'annuaire |
| `tools/python/transit_networks/test_build_directory.py` | Tests `unittest` du script |
| `data/transit_networks.json` | L'annuaire livré |
| `android/sdk/src/main/assets/transit_networks.json` | Lien symbolique vers le précédent |
| `libs/timetable/network_directory.{hpp,cpp}` | Lecture de l'annuaire |
| `libs/timetable/network_store.{hpp,cpp}` | Réseaux installés : installer, mettre à jour, supprimer |
| `libs/timetable/http_fetcher.{hpp,cpp}` | Téléchargeur réel sur `platform::HttpClient` |
| `libs/map/transit_networks_manager.{hpp,cpp}` | Enveloppe asynchrone, tenue par `Framework` |
| `android/sdk/src/main/cpp/app/organicmaps/sdk/transit/TransitNetworks.cpp` | JNI |
| `android/sdk/src/main/java/app/organicmaps/sdk/transit/*.java` | `TransitNetworks`, `TransitNetwork` |
| `android/app/src/main/java/app/organicmaps/settings/TransitNetworks{Fragment,Adapter}.java` | L'écran |
| `android/app/src/main/java/app/organicmaps/background/TransitUpdateWork.java` | Mise à jour périodique |

---

### Task 1: Script de l'annuaire

**Files:**
- Create: `tools/python/transit_networks/build_directory.py`, `test_build_directory.py`

**Interfaces:**
- Produces: `python3 tools/python/transit_networks/build_directory.py --country fr --borders data/borders --cache <dir> --out data/transit_networks.json [--min-stops 10] [--report <csv>]`
- Produces le format de l'annuaire, lu en tâche 3 :

```json
{
  "version": 1,
  "networks": [
    {
      "id": "tisseo-reseau-transport-urbain-toulousain",
      "name": "Tisséo",
      "format": "gtfs",
      "url": "https://www.data.gouv.fr/api/1/datasets/r/64318177-f5b5-4144-a6be-2d0f22d26c77",
      "realtime": ["https://…/trip_updates.pb"],
      "license": "ODbL-1.0",
      "license_url": "https://transport.data.gouv.fr/datasets/tisseo-reseau-transport-urbain-toulousain",
      "maps": ["France_Midi-Pyrenees_Haute-Garonne"]
    }
  ]
}
```

Décisions que le script applique :

- Source : `https://raw.githubusercontent.com/public-transport/transitous/main/feeds/<pays>.json`, champ `sources`.
- Un GTFS statique est une entrée `"type": "http"` sans `spec` ou avec `"spec": "gtfs"`. Les entrées `"skip": true` sont écartées.
- Les flux temps réel d'un réseau sont les entrées `"spec": "gtfs-rt"`, non écartées, qui portent le même `name`. Toutes leurs adresses sont gardées dans l'ordre du catalogue.
- `format` vaut toujours `gtfs` dans ce plan ; le champ existe pour que le plan NeTEx ajoute des entrées `netex` sans changer le fichier. `url` est l'adresse du flux, quel que soit le format.
- `id` = le `name` du catalogue. `license` = `license.spdx-identifier` (chaîne vide si absent), `license_url` = `license.url`.
- `name` affiché, dans l'ordre : `agency_name` si `agency.txt` n'a qu'une agence ; préfixe commun aux noms d'agences, débarrassé des espaces et de la ponctuation aux bords, s'il fait au moins 3 caractères (`.liO 09`, `.liO 11` → `liO`) ; `feed_publisher_name` de `feed_info.txt` ; l'`id` avec les tirets remplacés par des espaces.
- Rattachement : un réseau est rattaché à une carte si le contour de la carte contient au moins `--min-stops` de ses arrêts (`location_type` vide ou 0), ou au moins la moitié d'entre eux. Un réseau rattaché à aucune carte est omis.
- Contours : format `.poly` (nom, puis anneaux `numéro` / lignes `lon lat` / `END`, puis `END` final). Un anneau dont le numéro commence par `!` est un trou. Le nom de la carte est le nom du fichier sans extension.
- Point dans un polygone en Python pur : rectangle englobant d'abord, puis lancer de rayon sur les arêtes rangées par bandes de latitude, pour que 12 000 arrêts contre un contour de 50 000 sommets restent sous la seconde.
- Le catalogue est la seule source : le script n'a ni liste d'ajouts, ni liste de retraits, ni nom forcé. Un réseau que Transitous écarte ou ne publie pas en GTFS est absent de l'annuaire ; l'utilisateur l'ajoute par son adresse (tâche 8). C'est le cas du réseau national SNCF, que Transitous prend en NeTEx (`skip-reason` : « netex is better »).
- Téléchargements dans `--cache`, un fichier par `id`, réutilisé s'il existe. Un flux injoignable ou illisible est noté dans le rapport et omis ; le script continue.
- Sortie triée par `id`, cartes triées, JSON indenté de 1 espace, pour des diffs lisibles.
- `--report` écrit un CSV `id,name,stops,map,stops_in_map,attached` pour régler le seuil.

- [ ] **Step 1: Écrire les tests qui échouent**

Dans `test_build_directory.py`, avec `unittest` et des données fabriquées en mémoire :

```python
def test_parse_poly_reads_rings_and_holes(self):
    poly = parse_poly("X\n1\n 0 0\n 4 0\n 4 4\n 0 4\nEND\n!2\n 1 1\n 2 1\n 2 2\n 1 2\nEND\nEND\n")
    self.assertTrue(poly.contains(3.0, 3.0))
    self.assertFalse(poly.contains(1.5, 1.5))
    self.assertFalse(poly.contains(5.0, 1.0))

def test_static_and_realtime_are_paired_by_name(self):
    nets = select_feeds(CATALOGUE)   # 1 statique "a", 1 gtfs-rt "a", 1 statique "b" skip, 1 gbfs "a"
    self.assertEqual([n["id"] for n in nets], ["a"])
    self.assertEqual(nets[0]["realtime"], ["https://rt/a"])

def test_display_name_rules(self):
    self.assertEqual(display_name("x", ["Tisséo"], None), "Tisséo")
    self.assertEqual(display_name("x", [".liO 09", ".liO 11"], "Occitanie"), "liO")
    self.assertEqual(display_name("x", ["CFF", "SNCF VOYAGEURS"], "SNCF"), "SNCF")
    self.assertEqual(display_name("mon-reseau", ["A", "B"], None), "mon reseau")

def test_attachment_threshold(self):
    # 12 arrêts dans la carte A, 3 dans B sur 15 : A seulement.
    self.assertEqual(attach(STOPS_12_3, {"A": POLY_A, "B": POLY_B}, min_stops=10), ["A"])
    # 4 arrêts en tout, 3 dans B : B par la règle de la moitié.
    self.assertEqual(attach(STOPS_1_3, {"A": POLY_A, "B": POLY_B}, min_stops=10), ["B"])

def test_stops_reader_skips_stations_and_bad_rows(self):
    # location_type 1, coordonnées vides, BOM en tête, colonnes dans un autre ordre.
    self.assertEqual(read_stops(ZIP_BYTES), [(1.44, 43.60)])
```

- [ ] **Step 2: Lancer et constater l'échec**

Run: `python3 -m unittest discover -s tools/python/transit_networks -p 'test_*.py'`
Expected: erreurs d'import, `build_directory` n'existe pas.

- [ ] **Step 3: Écrire `build_directory.py`**

Fonctions `parse_poly(text) -> Polygon` (`contains(lon, lat)`), `select_feeds(catalogue) -> list[dict]`, `read_stops(zip_bytes) -> list[(lon, lat)]`, `read_names(zip_bytes) -> (agency_names, publisher)`, `display_name(id, agency_names, publisher) -> str`, `attach(stops, polys, min_stops) -> list[str]`, `main()`. `stops.txt` peut être dans un sous-dossier du zip, comme dans `ZipGtfsSource`.

- [ ] **Step 4: Lancer les tests**

Run: `python3 -m unittest discover -s tools/python/transit_networks -p 'test_*.py'`
Expected: `OK`, 5 tests.

- [ ] **Step 5: Sceller**

`jj describe -m "[transit] Add the script that builds the transit network directory"` puis `jj new`.

---

### Task 2: Annuaire France et réglage du seuil

**Files:**
- Create: `data/transit_networks.json`, `android/sdk/src/main/assets/transit_networks.json` (lien vers `../../../../../data/transit_networks.json`, comme `countries.txt`)

**Interfaces:**
- Consumes: le script de la tâche 1.
- Produces: `data/transit_networks.json`, lu par les tâches 3, 5 et 6.

- [ ] **Step 1: Générer**

Run: `python3 tools/python/transit_networks/build_directory.py --country fr --borders data/borders --cache <scratch>/gtfs-cache --out data/transit_networks.json --report <scratch>/report.csv`
Le cache se place hors du dépôt. Compter plusieurs centaines de téléchargements.

- [ ] **Step 2: Contrôler sur la Haute-Garonne**

Run: `python3 -c "import json;d=json.load(open('data/transit_networks.json'));print(sorted(n['id'] for n in d['networks'] if 'France_Midi-Pyrenees_Haute-Garonne' in n['maps']))"`
Expected: la liste contient `tisseo-reseau-transport-urbain-toulousain`, `reseau-lio-occitanie`, et pas `horaires-sncf`. Tisséo n'est rattaché à aucune autre carte que la Haute-Garonne et ses voisines immédiates.

- [ ] **Step 3: Régler le seuil et rendre compte**

À partir de `report.csv`, relever : nombre de réseaux retenus et omis, nombre de flux en échec avec leur cause, réseaux rattachés à plus de 20 cartes, réseaux de moins de 10 arrêts. Si un réseau urbain apparaît sur une carte où il n'a que des arrêts frontaliers, ou si un petit réseau disparaît, ajuster `--min-stops` et régénérer. Consigner dans le message de fin de tâche la valeur retenue et ces chiffres ; ils reviennent au demandeur.

- [ ] **Step 4: Vérifier le lien et sceller**

Run: `test -L android/sdk/src/main/assets/transit_networks.json && python3 -c "import json;json.load(open('android/sdk/src/main/assets/transit_networks.json'))"`
Expected: code de sortie 0.

`jj describe -m "[transit] Add the transit network directory for France"` puis `jj new`.

---

### Task 3: Lecture de l'annuaire dans le cœur

**Files:**
- Create: `libs/timetable/network_directory.hpp`, `network_directory.cpp`, `timetable_tests/network_directory_tests.cpp`
- Modify: `libs/timetable/CMakeLists.txt` (sources ; `cppjansson` en `PRIVATE`), `libs/timetable/timetable_tests/CMakeLists.txt`

**Interfaces:**
- Produces:

```cpp
namespace timetable
{
struct NetworkInfo
{
  std::string m_id, m_name, m_format, m_url, m_license, m_licenseUrl;
  std::vector<std::string> m_realtimeUrls;
  std::vector<std::string> m_maps;

  bool operator==(NetworkInfo const &) const = default;
};

class NetworkDirectory
{
public:
  // false si le JSON est illisible ou d'une version inconnue ; l'annuaire reste alors vide.
  bool Load(std::string const & json);
  size_t Size() const;
  NetworkInfo const * Find(std::string_view id) const;
  // Réseaux d'au moins une des cartes, chacun une fois, triés par nom.
  std::vector<NetworkInfo const *> ForMaps(std::vector<std::string> const & mapNames) const;
};
}  // namespace timetable
```

- [ ] **Step 1: Écrire les tests qui échouent**

```cpp
UNIT_TEST(NetworkDirectory_LoadsAndFinds)
{
  NetworkDirectory dir;
  TEST(dir.Load(kTwoNetworksJson), ());   // "tisseo" sur HG ; "lio" sur HG et Tarn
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
  TEST_EQUAL(both[0]->m_id, "lio", ());      // tri par nom : "liO" avant "Tisséo"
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
  // Une entrée sans "id", sans "url", ou d'un format autre que "gtfs" est ignorée, les autres sont gardées.
  TEST(dir.Load(kOneGoodOneBrokenJson), ());
  TEST_EQUAL(dir.Size(), 1, ());
}
```

- [ ] **Step 2: Constater l'échec** — Run: `tools/unix/build_omim.sh -d -p ../transit-horaires-design-build timetable_tests`. Expected: erreur de compilation, `network_directory.hpp` introuvable.

- [ ] **Step 3: Implémenter** avec `cppjansson` (`base::Json`, `FromJSONObject`, `FromJSONObjectOptionalField`, comme `libs/storage/country_tree.cpp`). Le tri par nom ignore la casse.

- [ ] **Step 4: Lancer** — Run: `../transit-horaires-design-build/omim-build-debug/timetable_tests --filter=NetworkDirectory`. Expected: 3 `OK`, « All tests passed. ».

- [ ] **Step 5: Sceller** — `jj describe -m "[transit] Read the transit network directory"` puis `jj new`.

---

### Task 4: Magasin des réseaux installés

**Files:**
- Create: `libs/timetable/network_store.hpp`, `network_store.cpp`, `timetable_tests/network_store_tests.cpp`
- Modify: les deux `CMakeLists.txt`

**Interfaces:**
- Consumes: `NetworkInfo` (tâche 3) ; `ZipGtfsSource`, `ImportGtfs`, `ImportReport`, `SaveAtomically`, `Timetable::ValidFrom/ValidTo/AgencyName`, `Date` (plan 1).
- Produces:

```cpp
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
std::string MakeSignature(std::string const & etag, std::string const & lastModified,
                          std::string const & requestedUrl, std::string const & receivedUrl);

struct InstalledNetwork
{
  NetworkInfo m_info;
  bool m_custom = false;
  std::string m_signature;
  Date m_validFrom, m_validTo;
  uint64_t m_installedAtSec = 0;
  uint64_t m_lastCheckSec = 0;
};

enum class InstallStatus { Ok, UpToDate, InvalidUrl, DownloadFailed, ImportFailed, SaveFailed, NotInstalled };
std::string DebugPrint(InstallStatus status);

struct InstallResult
{
  InstallStatus m_status = InstallStatus::Ok;
  // Renseigné pour Ok et ImportFailed.
  ImportReport m_report;
  std::string m_id;
};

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
};
}  // namespace timetable
```

Décisions :

- Fichiers : `<dir>/<id>.cmtt`, `<dir>/installed.json` (manifeste, écrit par fichier temporaire puis renommage), `<dir>/<id>.zip.tmp` pendant un téléchargement.
- Une adresse valide commence par `http://` ou `https://`, sans espace.
- `Install` : téléchargement vers `.zip.tmp`, import, `SaveAtomically`, mise à jour du manifeste, suppression du zip. L'ordre garantit que le manifeste ne décrit jamais un fichier absent. Les exceptions de `ZipFileReader` sont rattrapées et donnent `ImportFailed`.
- `Install` aiguille sur `m_info.m_format` : `gtfs` appelle `ImportGtfs` ; tout autre format donne `ImportFailed`. Le plan NeTEx y branchera son import. `AddCustom` suppose `gtfs`.
- `AddCustom` d'une adresse déjà installée (même `id`) se comporte comme `Update`. `m_info.m_maps` reste vide ; licence vide.
- `Update` met `m_lastCheckSec` à jour même quand rien ne change, et l'écrit dans le manifeste.
- Le manifeste garde toute la `NetworkInfo` : un réseau installé reste utilisable si l'annuaire d'une version suivante ne le liste plus.

- [ ] **Step 1: Écrire les tests qui échouent**

Un `FakeFetcher` de test copie un zip local vers `toPath` selon une table `adresse → (fichier, signature)` et compte les appels. Les zips de test sont fabriqués avec `CreateZipFromFiles`, comme dans `gtfs_importer_tests.cpp` ; le dossier de travail est `GetPlatform().TmpPathForFile("network_store_tests/")`, supprimé en fin de test.

```cpp
UNIT_TEST(NetworkStore_MakeSignature)
{
  TEST_EQUAL(MakeSignature("\"abc\"", "Sat, 19 Dec 2026", "u", "u"), "etag:\"abc\"", ());
  TEST_EQUAL(MakeSignature("", "Sat, 19 Dec 2026", "u", "v"), "lm:Sat, 19 Dec 2026", ());
  TEST_EQUAL(MakeSignature("", "", "u", "v"), "url:v", ());
  TEST_EQUAL(MakeSignature("", "", "u", "u"), "", ());
}

UNIT_TEST(NetworkStore_InstallThenReload)
{
  // Install -> Ok ; TimetablePath existe et LoadFromFile réussit ; Installed().size() == 1 ;
  // m_validTo == celui du flux ; aucun "*.tmp" ne reste.
  // Un second NetworkStore sur le même dossier retrouve la même entrée, signature comprise.
}

UNIT_TEST(NetworkStore_NotAZipLeavesInstalledVersion)       // Review Focus 1
{
  // Installé en v1. Le fetcher sert ensuite "<html>erreur</html>" avec m_ok = true.
  // Update -> ImportFailed ; LoadFromFile(TimetablePath) réussit toujours ; m_signature inchangée.
}

UNIT_TEST(NetworkStore_BrokenFeedLeavesInstalledVersion)    // Review Focus 2
{
  // v2 = zip GTFS valide mais sans course. Update -> ImportFailed, m_report.m_status == NoTrips ;
  // m_validTo et le contenu du fichier sont ceux de v1.
}

UNIT_TEST(NetworkStore_CleansLeftoversOnStart)              // Review Focus 3
{
  // "a.zip.tmp" et "installed.json.tmp" déposés à la main : absents après construction ;
  // Installed() inchangé.
}

UNIT_TEST(NetworkStore_UnreadableManifest)                  // Review Focus 4
{
  // installed.json = "{" avec un "a.cmtt" présent : Installed().empty(), pas d'exception ;
  // Install("a") -> Ok et Installed().size() == 1.
}

UNIT_TEST(NetworkStore_CustomUrl)                           // Review Focus 5
{
  // AddCustom("ftp://x") et AddCustom("pas une adresse") -> InvalidUrl, rien d'écrit.
  // AddCustom(url) -> Ok, m_custom, m_info.m_name == agence du flux, id commence par "custom-".
  // AddCustom(url) une seconde fois -> UpToDate ou Ok, et Installed().size() == 1.
}

UNIT_TEST(NetworkStore_UpdateUsesSignature)
{
  // Signature identique -> UpToDate, aucun Download, m_lastCheckSec == nowSec.
  // Signature différente -> Ok, un Download, nouvelle signature enregistrée.
  // Signature vide -> Ok, un Download.
  // Probe en échec -> DownloadFailed, m_lastCheckSec inchangé.
  // Update("absent") -> NotInstalled.
}

UNIT_TEST(NetworkStore_RemoveDeletesFileAndEntry)
{
  // Remove -> true, fichier absent, Installed().empty() ; Remove à nouveau -> false.
}

UNIT_TEST(NetworkStore_IsCheckDue)
{
  // validTo dans 30 jours : dû à 8 jours de la dernière vérification, pas à 6.
  // validTo dans 5 jours ou passé : dû à 2 jours, pas à 12 heures.
}
```

- [ ] **Step 2: Constater l'échec** — build de `timetable_tests`. Expected: `network_store.hpp` introuvable.

- [ ] **Step 3: Implémenter** `network_store.cpp`. Manifeste en JSON avec `cppjansson` ; dates au format `YYYYMMDD`.

- [ ] **Step 4: Lancer** — Run: `../transit-horaires-design-build/omim-build-debug/timetable_tests --filter=NetworkStore`. Expected: 10 `OK`. Puis la suite entière : « All tests passed. ».

- [ ] **Step 5: Sceller** — `jj describe -m "[transit] Install, update and remove transit networks"` puis `jj new`.

---

### Task 5: Téléchargeur réel et sous-commandes de l'outil

**Files:**
- Create: `libs/timetable/http_fetcher.hpp`, `http_fetcher.cpp`
- Modify: `libs/timetable/CMakeLists.txt` (`platform` en `PUBLIC`), `tools/timetable_tool/timetable_tool.cpp`, `tools/timetable_tool/CMakeLists.txt`

**Interfaces:**
- Consumes: `Fetcher`, `MakeSignature`, `NetworkStore`, `NetworkDirectory`.
- Produces:

```cpp
namespace timetable
{
// Bloquant ; à appeler hors du fil d'interface.
class HttpFetcher : public Fetcher
{
public:
  FetchResult Download(std::string const & url, std::string const & toPath) override;
  FetchResult Probe(std::string const & url) override;
};
}  // namespace timetable
```

- Produces les sous-commandes :
  - `timetable_tool networks <annuaire.json> <carte>` : une ligne `id<TAB>nom<TAB>licence` par réseau.
  - `timetable_tool probe <adresse>` : affiche la signature.
  - `timetable_tool install <dossier> <annuaire.json> <id>` : installe ou met à jour, affiche le statut, la validité et la signature.
  - `timetable_tool add <dossier> <adresse>` : même chose pour un réseau hors annuaire (`AddCustom`).

Décisions : `platform::HttpClient` avec `SetFollowRedirects(true)`, `LoadHeaders(true)`, délai de 60 s pour `Probe` et 600 s pour `Download` ; `Download` écrit par `SetReceivedFile` ; `Probe` utilise `SetHttpMethod("HEAD")`. Succès = `RunHttpRequest()` vrai et `ErrorCode() == 200`. Les noms d'en-têtes se comparent sans tenir compte de la casse. Aucun en-tête propre n'est ajouté.

- [ ] **Step 1: Implémenter** `HttpFetcher` et les quatre sous-commandes.

- [ ] **Step 2: Construire** — Run: `CPATH=<libx11-dev>/include:<xorgproto>/include tools/unix/build_omim.sh -r -p ../transit-horaires-design-build timetable_tool`. Expected: l'édition de liens réussit.

- [ ] **Step 3: Vérifier sur les trois réseaux réels**

Depuis la racine du dépôt, avec `T=../transit-horaires-design-build/omim-build-release/timetable_tool` :

Run: `$T networks data/transit_networks.json France_Midi-Pyrenees_Haute-Garonne`
Expected: Tisséo et liO figurent dans la liste.

Run, pour Tisséo, liO et l'adresse du GTFS SNCF (`https://eu.ftp.opendatasoft.com/sncf/plandata/Export_OpenData_SNCF_GTFS_NewTripId.zip`) : `$T probe <adresse du GTFS>` deux fois de suite.
Expected: signature non vide et identique aux deux appels. Attendu d'après les en-têtes relevés le 20 décembre 2026 : SNCF `etag:…`, liO `etag:…`, Tisséo `url:https://data.toulouse-metropole.fr/…/files/<empreinte>/download/`.

Run, pour Tisséo et liO : `$T install <scratch>/store data/transit_networks.json <id>`, puis une seconde fois. Pour la SNCF : `$T add <scratch>/store <adresse>`, deux fois.
Expected: premier appel `Ok` avec la validité ; second appel `UpToDate` sans téléchargement. Si un réseau redonne `Ok`, sa signature de téléchargement diffère de celle de l'interrogation : le noter, c'est un téléchargement hebdomadaire inutile pour ce réseau.

- [ ] **Step 4: Sceller** — `jj describe -m "[transit] Download transit feeds over HTTP and expose it in timetable_tool"` puis `jj new`.

---

### Task 6: Gestionnaire asynchrone dans `Framework`

**Files:**
- Create: `libs/map/transit_networks_manager.hpp`, `transit_networks_manager.cpp`, `libs/map/map_tests/transit_networks_manager_tests.cpp`
- Modify: `libs/map/CMakeLists.txt` (sources ; `timetable` en `PUBLIC`), `libs/map/map_tests/CMakeLists.txt`, `libs/map/framework.hpp`, `libs/map/framework.cpp`

**Interfaces:**
- Consumes: `NetworkDirectory`, `NetworkStore`, `HttpFetcher`, `storage::Storage::GetLocalMaps`.
- Produces:

```cpp
class TransitNetworksManager
{
public:
  enum class State : uint8_t { NotInstalled, Queued, Working, Installed, Failed };

  struct Item
  {
    timetable::NetworkInfo m_info;
    State m_state = State::NotInstalled;
    bool m_custom = false;
    // Vrai si l'annuaire le propose pour une carte présente.
    bool m_suggested = false;
    // Non renseignées tant que le réseau n'est pas installé.
    timetable::Date m_validFrom, m_validTo;
    bool m_expired = false;
    // Statut de la dernière opération, pour le message d'erreur.
    timetable::InstallStatus m_lastStatus = timetable::InstallStatus::Ok;
  };

  using Listener = std::function<void()>;
  using LocalMapsFn = std::function<std::vector<std::string>()>;

  // |fetcher| vit plus longtemps que le gestionnaire.
  TransitNetworksManager(std::string storeDir, std::string const & directoryJson, timetable::Fetcher & fetcher,
                         LocalMapsFn localMaps);

  // Installés d'abord, puis proposés, chacun trié par nom. Fil d'interface.
  std::vector<Item> GetItems() const;
  bool HasSuggestionsFor(std::string const & mapName) const;

  void Install(std::string const & id);
  void Update(std::string const & id);
  void Remove(std::string const & id);
  void AddCustom(std::string const & gtfsUrl);
  // Bloquant, pour la tâche de fond : met à jour chaque réseau dont la vérification est due.
  // Renvoie le nombre de réseaux réinstallés.
  size_t CheckUpdatesSync();

  // Appelé sur le fil d'interface après chaque changement d'état.
  void SetListener(Listener listener);
};
```

- `Framework` : membre `m_transitNetworks`, accesseur `TransitNetworksManager & GetTransitNetworks();`.

Décisions :

- Dossier du magasin : `GetPlatform().WritableDir() + "timetables/"`. Annuaire lu par `GetPlatform().GetReader("transit_networks.json")` ; absent ou illisible, l'annuaire est vide et seuls les réseaux par adresse fonctionnent.
- Une seule opération à la fois : les demandes sont mises en file et exécutées sur `Platform::Thread::Background` ; les états et le rappel repassent par `Platform::Thread::Gui`.
- `HttpClient` ne donne pas de progression : l'état `Working` est sans pourcentage.
- Les cartes présentes viennent de `m_storage.GetLocalMaps`, par `LocalCountryFile::GetCountryName()`.
- `m_expired` : `m_validTo` antérieure à la date du jour.
- Une demande sur un réseau déjà `Queued` ou `Working` est ignorée. `Remove` d'un réseau en cours est ignoré.

- [ ] **Step 1: Écrire les tests qui échouent**

Avec le `FakeFetcher` de la tâche 4 (le déplacer dans un en-tête partagé `libs/timetable/timetable_tests_support/fake_fetcher.hpp`) et un annuaire de deux réseaux. Les tests attendent les rappels du fil d'interface avec `testing::RunEventLoop()` et `testing::StopEventLoop()`, comme `libs/storage/storage_tests/storage_tests.cpp` ; `map_tests` est déjà déclaré avec `REQUIRE_QT`.

```cpp
UNIT_TEST(TransitNetworksManager_ListsSuggestionsForLocalMaps)
{
  // Cartes locales {"HG"} : GetItems() == tisseo et lio, m_suggested, NotInstalled.
  // Cartes locales {} : GetItems().empty(). HasSuggestionsFor("HG") vrai, ("Ailleurs") faux.
}

UNIT_TEST(TransitNetworksManager_InstallReportsStates)
{
  // Install("tisseo") : le rappel voit Queued ou Working puis Installed ;
  // l'élément a m_validTo renseignée et passe en tête de liste.
}

UNIT_TEST(TransitNetworksManager_FailureKeepsItemAndStatus)
{
  // Fetcher en échec : état Failed, m_lastStatus == DownloadFailed ; un nouvel Install repart.
}

UNIT_TEST(TransitNetworksManager_InstalledNetworkStaysWhenMapIsGone)
{
  // Installé, puis cartes locales {} : l'élément reste, Installed, m_suggested faux.
}

UNIT_TEST(TransitNetworksManager_CheckUpdatesSync)
{
  // Un réseau dû avec signature changée, un réseau non dû : renvoie 1, un seul Download.
}
```

- [ ] **Step 2: Constater l'échec** — Run: `tools/unix/build_omim.sh -d -p ../transit-horaires-design-build map_tests`. Expected: en-tête introuvable.

- [ ] **Step 3: Implémenter** le gestionnaire, puis le brancher dans `Framework` (construit après `m_storage`, avec un `timetable::HttpFetcher` membre de `Framework`).

- [ ] **Step 4: Lancer** — Run: `../transit-horaires-design-build/omim-build-debug/map_tests --filter=TransitNetworksManager`. Expected: 5 `OK`.

- [ ] **Step 5: Sceller** — `jj describe -m "[transit] Manage transit networks from the framework"` puis `jj new`.

---

### Task 7: Pont JNI

**Files:**
- Create: `android/sdk/src/main/cpp/app/organicmaps/sdk/transit/TransitNetworks.cpp`
- Create: `android/sdk/src/main/java/app/organicmaps/sdk/transit/TransitNetworks.java`, `TransitNetwork.java`
- Modify: `android/sdk/src/main/cpp/CMakeLists.txt` (ajouter la source, à côté de `isolines/IsolinesManager.cpp`)

**Interfaces:**
- Consumes: `Framework::GetTransitNetworks()`.
- Produces:

```java
package app.organicmaps.sdk.transit;

public final class TransitNetwork
{
  public static final int STATE_NOT_INSTALLED = 0, STATE_QUEUED = 1, STATE_WORKING = 2,
                          STATE_INSTALLED = 3, STATE_FAILED = 4;
  @NonNull public final String id, name, license, licenseUrl;
  public final int state;
  public final boolean custom, suggested, expired;
  // Jours depuis le 1er janvier 1970 ; -1 si le réseau n'est pas installé.
  public final int validToDays;
  // Ordinal de timetable::InstallStatus pour la dernière opération.
  public final int lastStatus;
}

public final class TransitNetworks
{
  public interface Listener { @Keep void onNetworksChanged(); }

  @NonNull public static native TransitNetwork[] nativeGetNetworks();
  public static native boolean nativeHasSuggestionsFor(@NonNull String countryId);
  public static native void nativeInstall(@NonNull String id);
  public static native void nativeUpdate(@NonNull String id);
  public static native void nativeRemove(@NonNull String id);
  public static native void nativeAddCustom(@NonNull String gtfsUrl);
  public static native int nativeCheckUpdatesSync();
  public static native void nativeSetListener(@Nullable Listener listener);
}
```

- [ ] **Step 1: Écrire** le JNI sur le modèle de `isolines/IsolinesManager.cpp` (référence globale sur l'écouteur, `jni::GetEnv()`, `CHECK(g_framework, …)`), et les deux classes Java. Le constructeur de `TransitNetwork` est appelé depuis le JNI : `@Keep`.

- [ ] **Step 2: Construire** — Run depuis `android/` : `./gradlew -Px64 assembleFdroidDebug`. Expected: `BUILD SUCCESSFUL`.

- [ ] **Step 3: Sceller** — `jj describe -m "[android] Bridge transit networks to Java"` puis `jj new`.

La vérification à l'exécution vient avec l'écran, en tâche 8.

---

### Task 8: Écran « Réseaux de transport »

**Files:**
- Create: `android/app/src/main/java/app/organicmaps/settings/TransitNetworksFragment.java`, `TransitNetworksAdapter.java`
- Create: `android/app/src/main/res/layout/fragment_transit_networks.xml`, `item_transit_network.xml`
- Modify: `android/app/src/main/res/xml/prefs_main.xml`, `android/app/src/main/res/values/strings.xml`, `android/app/src/main/res/values-fr/strings.xml`

**Interfaces:**
- Consumes: `TransitNetworks`, `TransitNetwork` (tâche 7).
- Produces: la classe `app.organicmaps.settings.TransitNetworksFragment`, ouverte en tâche 9.

L'écran :

```
Réseaux de transport
────────────────────────────────────────────
INSTALLÉS
Tisséo                                   [⋮]
Horaires valides jusqu'au 14 janv. 2027
ODbL-1.0

PROPOSÉS POUR VOS CARTES
liO                              [Installer]

[ Ajouter un réseau par son adresse… ]

Catalogue des réseaux : Transitous
```

- Entrée dans `prefs_main.xml`, après « Gestion des données » : `PreferenceScreen` avec `android:key="pref_screen_transit_networks"`, `app:fragment="app.organicmaps.settings.TransitNetworksFragment"`, `app:icon="@drawable/ic_layers_subway"`. `SettingsActivity.onPreferenceStartFragment` empile n'importe quel `Fragment`.
- Le fragment hérite de `BaseSettingsFragment`, s'abonne par `nativeSetListener` dans `onStart`, se désabonne dans `onStop`, et recharge `nativeGetNetworks()` à chaque rappel.
- Rangée installée : nom, ligne de validité, licence (touchable si `licenseUrl` non vide), menu « Mettre à jour » et « Supprimer ». Suppression après confirmation.
- Rangée proposée : nom et bouton « Installer ».
- `STATE_QUEUED` et `STATE_WORKING` : indicateur de progression indéterminé à la place du bouton ou du menu.
- `STATE_FAILED` : message selon `lastStatus`, et bouton « Réessayer ».
- `expired` : la ligne de validité devient « Horaires périmés depuis le … » dans la couleur d'erreur du thème.
- « Ajouter un réseau par son adresse… » ouvre un dialogue à un champ de saisie d'adresse ; « Ajouter » appelle `nativeAddCustom`.
- Pied : « Catalogue des réseaux : Transitous », qui ouvre `https://transitous.org/sources/`.
- Aucun réseau installé ni proposé : texte `transit_networks_empty` au-dessus du bouton d'ajout.

Chaînes (anglais / français) :

| Clé | en | fr |
|---|---|---|
| `transit_networks` | Transit networks | Réseaux de transport |
| `transit_networks_summary` | Timetables for metro, tram, bus and train | Horaires de métro, tram, bus et train |
| `transit_networks_installed` | Installed | Installés |
| `transit_networks_suggested` | Suggested for your maps | Proposés pour vos cartes |
| `transit_networks_empty` | No network is known for your maps. Download a map, or add a network by its address. | Aucun réseau connu pour vos cartes. Téléchargez une carte, ou ajoutez un réseau par son adresse. |
| `transit_network_install` | Install | Installer |
| `transit_network_update` | Update | Mettre à jour |
| `transit_network_remove` | Remove | Supprimer |
| `transit_network_remove_confirm` | Remove the timetables of %s? | Supprimer les horaires de %s ? |
| `transit_network_retry` | Retry | Réessayer |
| `transit_network_valid_until` | Timetables valid until %s | Horaires valides jusqu'au %s |
| `transit_network_expired_since` | Timetables expired since %s | Horaires périmés depuis le %s |
| `transit_network_working` | Downloading and importing… | Téléchargement et import… |
| `transit_network_error_download` | Download failed. Check your connection. | Téléchargement impossible. Vérifiez votre connexion. |
| `transit_network_error_import` | This file is not a usable GTFS feed. | Ce fichier n'est pas un GTFS utilisable. |
| `transit_network_error_save` | Not enough storage to save the timetables. | Espace insuffisant pour enregistrer les horaires. |
| `transit_network_error_url` | Enter an address starting with http:// or https:// | Saisissez une adresse commençant par http:// ou https:// |
| `transit_network_add_custom` | Add a network by its address… | Ajouter un réseau par son adresse… |
| `transit_network_add_custom_hint` | Address of the GTFS file | Adresse du fichier GTFS |
| `transit_network_add` | Add | Ajouter |
| `transit_networks_catalogue` | Network catalogue: Transitous | Catalogue des réseaux : Transitous |

La date se formate avec `DateFormat.getMediumDateFormat` dans la langue du téléphone.

- [ ] **Step 1: Écrire** le fragment, l'adaptateur, les deux mises en page, l'entrée de réglages et les chaînes.

- [ ] **Step 2: Construire** — Run depuis `android/` : `./gradlew -Px64 assembleFdroidDebug`. Expected: `BUILD SUCCESSFUL`.

- [ ] **Step 3: Vérifier sur l'émulateur** avec la compétence `verify`, carte Haute-Garonne présente :

1. Réglages → « Réseaux de transport » : Tisséo et liO sous « Proposés pour vos cartes ».
2. « Installer » sur Tisséo : indicateur, puis Tisséo sous « Installés » avec une date de fin de validité. Capture d'écran.
3. Fermer et relancer l'app : Tisséo toujours installé.
4. Menu → « Mettre à jour » : retour à l'état installé sans erreur.
5. Mode avion, « Installer » sur liO : message de téléchargement impossible et « Réessayer ».
6. Ajouter par adresse `ftp://exemple` : message d'adresse invalide. Ajouter l'adresse du GTFS SNCF : un réseau personnalisé nommé d'après le flux.
7. « Supprimer » sur Tisséo, confirmer : retour sous « Proposés ».
8. `adb logcat` : aucune ligne `FATAL` ni trace d'exception de l'app pendant le parcours.

- [ ] **Step 4: Sceller** — `jj describe -m "[android] Add the transit networks settings screen"` puis `jj new`.

---

### Task 9: Proposition après téléchargement d'une carte et mises à jour automatiques

**Files:**
- Create: `android/app/src/main/java/app/organicmaps/background/TransitUpdateWork.java`
- Modify: `android/app/src/main/java/app/organicmaps/downloader/OnmapDownloader.java` ou l'endroit où `MwmActivity` reçoit `onStatusChanged` (à choisir à la lecture : celui qui vit tant que la carte est affichée), `android/app/src/main/java/app/organicmaps/MwmApplication.java`, `android/app/src/main/res/xml/prefs_data_management.xml`, `DataManagementSettingsFragment.java`, `values/donottranslate.xml`, les deux `strings.xml`

**Interfaces:**
- Consumes: `TransitNetworks.nativeHasSuggestionsFor`, `nativeCheckUpdatesSync`, `TransitNetworksFragment`.

Décisions :

- Quand une carte feuille passe à l'état téléchargé et que `nativeHasSuggestionsFor(countryId)` est vrai, l'activité de la carte affiche un bandeau `Snackbar` : « Des horaires de transport existent pour cette carte » avec l'action « Voir », qui ouvre `SettingsActivity` sur `TransitNetworksFragment`. Un bandeau par carte téléchargée, pas de rappel ensuite.
- `TransitUpdateWork` : `PeriodicWorkRequest` de 24 heures, travail unique nommé `TransitUpdate`, `ExistingPeriodicWorkPolicy.UPDATE`, contrainte `NetworkType.UNMETERED`, ou `CONNECTED` si le réglage ci-dessous est activé. Planifié au démarrage de l'application et à chaque changement du réglage. `doWork` suit `OsmUploadWork` : `Result.failure()` si le cœur n'est pas initialisé, sinon `nativeCheckUpdatesSync()` puis `Result.success()`. La fréquence réelle par réseau est celle de `NetworkStore::IsCheckDue`.
- Réglage dans « Gestion des données » : `SwitchPreferenceCompat`, clé `pref_transit_update_mobile` (valeur `TransitUpdateOnMobileData` dans `donottranslate.xml`), désactivé par défaut.

Chaînes :

| Clé | en | fr |
|---|---|---|
| `transit_networks_available` | Transit timetables exist for this map | Des horaires de transport existent pour cette carte |
| `transit_networks_view` | View | Voir |
| `transit_update_mobile` | Update timetables on mobile data | Mettre à jour les horaires en données mobiles |
| `transit_update_mobile_summary` | By default, timetables are updated on Wi-Fi only | Par défaut, les horaires ne se mettent à jour qu'en Wi-Fi |

- [ ] **Step 1: Écrire** le bandeau, la tâche de fond et le réglage.

- [ ] **Step 2: Construire** — `./gradlew -Px64 assembleFdroidDebug`. Expected: `BUILD SUCCESSFUL`.

- [ ] **Step 3: Vérifier sur l'émulateur**

1. Supprimer la carte Haute-Garonne, la retélécharger : le bandeau apparaît ; « Voir » ouvre l'écran des réseaux.
2. Télécharger une carte sans réseau connu (hors de France) : pas de bandeau.
3. Run: `adb shell dumpsys jobscheduler | rg -i 'app.comaps.fdroid.debug'` ou l'inspecteur WorkManager. Expected: un travail périodique `TransitUpdate` avec contrainte de réseau non mesuré ; après activation du réglage, contrainte de réseau connecté.
4. Forcer une exécution (`adb shell cmd jobscheduler run -f app.comaps.fdroid.debug <id>`) avec Tisséo installé : `adb logcat` montre la vérification, sans plantage.

- [ ] **Step 4: Sceller** — `jj describe -m "[android] Suggest transit networks after a map download and keep them updated"` puis `jj new`.

---

## Ce que ce plan ne fait pas

- Aucun affichage d'horaires : la fiche d'arrêt est le plan 3. Après ce plan, un réseau installé est un fichier `.cmtt` valide sur le téléphone, vérifiable par l'écran et par `timetable_tool departures`.
- Pas de barre de progression en pourcentage pendant le téléchargement.
- Pas de notification système quand des horaires approchent de leur fin : l'écran et, au plan 3, la fiche le disent.
- Les autres pays que la France : relancer le script avec `--country`, hors de cette livraison.
