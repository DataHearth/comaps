# Horaires de transport — plan 1 : bibliothèque du cœur et mesure du rattachement

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Une bibliothèque C++ qui importe un GTFS zippé vers un fichier d'horaires compact et répond à « prochains passages à ces arrêts », plus un outil en ligne de commande qui mesure la qualité du rattachement arrêts de la carte ↔ arrêts GTFS.

**Architecture:** Nouvelle bibliothèque `libs/timetable`, sans dépendance vers `indexer` ni `transit`. L'import lit le zip en flux (`ZipFileReader::UnzipFile` avec un `Delegate`), déduplique les séquences d'arrêts et les profils d'horaires, et produit un `Timetable` sérialisable. Les requêtes travaillent sur ce `Timetable` en mémoire. Un outil `timetable_tool` expose import, requête et mesure.

**Tech Stack:** C++23, CMake (`omim_add_library`, `omim_add_test`, `omim_add_executable`), `libs/coding` (zip, `Reader`/`Writer`, varints), `libs/geometry`, cadre de test maison (`UNIT_TEST`, `TEST_EQUAL`).

**Spec:** `docs/superpowers/specs/2026-12-20-horaires-transport-design.md`

Ce plan est le premier de quatre. Il s'arrête à une décision du demandeur (tâche 8). Les suivants, à écrire après cette décision : annuaire et installation des réseaux ; section de la fiche d'arrêt sur Android ; temps réel.

## Global Constraints

- La logique va dans le cœur C++23 ; rien de propre à Android dans ce plan.
- Pas de SQLite, pas de `3party/just_gtfs` : le zip est lu en flux, jamais extrait sur le disque ni chargé en entier en mémoire.
- Les identifiants GTFS d'origine (course, arrêt, ligne) sont conservés dans le fichier.
- Un flux illisible échoue avec un message, sans toucher au fichier déjà installé ; le remplacement est atomique.
- Budget sur le GTFS Tisséo complet, en build release sur le poste de développement : import sous 5 s, mémoire maximale sous 150 Mo, fichier sous 5 Mo.
- `nix/`, `.envrc`, `CLAUDE.md` et `.claude/` ne sont jamais committés.
- Style : `docs/CPP_STYLE.md` ; `clang-format -i` sur chaque fichier touché.
- Commits : sujet d'une ligne préfixé `[transit]`, scellé par `jj describe -m "…"` puis `jj new`. Jamais `git`.
- Build et tests : `tools/unix/build_omim.sh -d <cible>` puis `../omim-build-debug/<cible>`.

## Review Focus

1. Zip dont les fichiers GTFS sont dans un sous-dossier (`export/stops.txt`) : l'import doit les trouver. Test en tâche 4.
2. Lignes de `stop_times` qui référencent une course ou un arrêt inconnu : la ligne est ignorée et comptée, l'import réussit. Test en tâche 4.
3. Ligne en boucle, où une même séquence passe deux fois par le même arrêt : les deux passages donnent des départs. Test en tâche 6.
4. Arrêt où la montée est interdite (`pickup_type` = 1) : aucun départ n'y est proposé. Test en tâche 6.
5. Requête à une date hors de la période du fichier : statut `Expired`, aucune heure renvoyée. Test en tâche 6.

---

## Structure des fichiers

| Fichier | Rôle |
|---|---|
| `libs/timetable/CMakeLists.txt` | Bibliothèque `timetable`, dépend de `base`, `coding`, `geometry` |
| `libs/timetable/csv_stream.{hpp,cpp}` | Découpe un flux d'octets CSV en lignes et champs |
| `libs/timetable/date.{hpp,cpp}` | `Date`, analyse des dates et heures GTFS |
| `libs/timetable/timetable.{hpp,cpp}` | Types de données et conteneur `Timetable` |
| `libs/timetable/timetable_builder.{hpp,cpp}` | Construction avec déduplication |
| `libs/timetable/gtfs_importer.{hpp,cpp}` | GTFS → `Timetable` |
| `libs/timetable/timetable_serdes.{hpp,cpp}` | Lecture, écriture, sauvegarde atomique |
| `libs/timetable/departures.{hpp,cpp}` | Requête de prochains passages |
| `libs/timetable/stop_locator.{hpp,cpp}` | Arrêts proches d'un point |
| `libs/timetable/timetable_tests/*` | Tests unitaires |
| `tools/timetable_tool/*` | Outil `import`, `departures`, `match` |

Tout le code est dans l'espace de noms `timetable`.

---

### Task 1: Bibliothèque vide et lecteur CSV en flux

**Files:**
- Create: `libs/timetable/CMakeLists.txt`, `libs/timetable/csv_stream.hpp`, `libs/timetable/csv_stream.cpp`
- Create: `libs/timetable/timetable_tests/CMakeLists.txt`, `libs/timetable/timetable_tests/csv_stream_tests.cpp`
- Modify: `libs/CMakeLists.txt` (ajouter `add_subdirectory(timetable)` après `transit`)

**Interfaces:**
- Produces:

```cpp
class CsvStream
{
public:
  // Appelé une fois par ligne de données ; |fields| est indexé comme l'en-tête.
  using RowFn = std::function<void(std::vector<std::string_view> const & fields)>;

  explicit CsvStream(RowFn onRow);
  void Feed(char const * data, size_t size);
  void Finish();
  // -1 si la colonne est absente. Valide dès la première ligne de données.
  int ColumnIndex(std::string_view name) const;
  size_t RowCount() const;
};
```

- [ ] **Step 1: Écrire les tests** dans `csv_stream_tests.cpp`. Une aide `Parse(std::string const & text, size_t chunkSize)` alimente `Feed` par blocs de `chunkSize` octets et renvoie les lignes sous forme de `std::vector<std::vector<std::string>>`.

```cpp
UNIT_TEST(CsvStream_Basic)
{
  auto const rows = Parse("a,b\n1,2\n3,4\n", 1024);
  TEST_EQUAL(rows.size(), 2, ());
  TEST_EQUAL(rows[1][1], "4", ());
}

UNIT_TEST(CsvStream_QuotesBomCrlfAndMissingFinalNewline)
{
  auto const rows = Parse("\xEF\xBB\xBF" "id,name\r\n1,\"Rue A, quai 2\"\r\n2,\"Dit \"\"B\"\"\"", 1024);
  TEST_EQUAL(rows.size(), 2, ());
  TEST_EQUAL(rows[0][1], "Rue A, quai 2", ());
  TEST_EQUAL(rows[1][1], "Dit \"B\"", ());
}

UNIT_TEST(CsvStream_ChunkBoundaries)
{
  std::string const text = "id,name\n1,\"a,b\"\n22,cc\n";
  for (size_t chunk = 1; chunk <= text.size(); ++chunk)
    TEST_EQUAL(Parse(text, chunk), Parse(text, 1024), (chunk));
}

UNIT_TEST(CsvStream_ShortRowAndEmptyLines)
{
  auto const rows = Parse("a,b,c\n1\n\n4,5,6\n", 1024);
  TEST_EQUAL(rows.size(), 2, ());
  TEST_EQUAL(rows[0].size(), 3, ());
  TEST_EQUAL(rows[0][2], "", ());
}

UNIT_TEST(CsvStream_ColumnIndex)
{
  CsvStream csv([](auto const &) {});
  std::string const text = "stop_id, stop_name\nx,y\n";
  csv.Feed(text.data(), text.size());
  csv.Finish();
  TEST_EQUAL(csv.ColumnIndex("stop_name"), 1, ());
  TEST_EQUAL(csv.ColumnIndex("absent"), -1, ());
}
```

- [ ] **Step 2: Lancer et constater l'échec.** `tools/unix/build_omim.sh -d timetable_tests` : échec de compilation, `csv_stream.hpp` introuvable.

- [ ] **Step 3: Écrire les `CMakeLists.txt` et implémenter `CsvStream`.** La bibliothèque suit `libs/transit/CMakeLists.txt` (`omim_add_library`, `omim_add_test_subdirectory(timetable_tests)`). Les lignes courtes sont complétées par des champs vides jusqu'à la largeur de l'en-tête ; les lignes vides sont ignorées ; les noms de colonnes sont débarrassés des espaces et de la marque d'ordre d'octets. Les `string_view` passés à `onRow` ne sont valides que pendant l'appel.

- [ ] **Step 4: Lancer et constater la réussite.** `tools/unix/build_omim.sh -d timetable_tests && ../omim-build-debug/timetable_tests --filter='CsvStream.*'` : 5 tests passent.

- [ ] **Step 5: Sceller.** `clang-format -i libs/timetable/*.{hpp,cpp} libs/timetable/timetable_tests/*.cpp`, puis `jj describe -m "[transit] Add timetable library with a streaming CSV reader" && jj new`.

---

### Task 2: Dates et heures GTFS

**Files:**
- Create: `libs/timetable/date.hpp`, `libs/timetable/date.cpp`, `libs/timetable/timetable_tests/date_tests.cpp`
- Modify: les deux `CMakeLists.txt` de la tâche 1

**Interfaces:**
- Produces:

```cpp
struct Date
{
  uint16_t m_year = 0;
  uint8_t m_month = 0;
  uint8_t m_day = 0;

  // Jours depuis le 1970-01-01.
  int32_t ToDays() const;
  static Date FromDays(int32_t days);
  // 0 = lundi … 6 = dimanche.
  uint8_t Weekday() const;
  auto operator<=>(Date const &) const = default;
};

// "20261219" → Date. nullopt si le texte n'est pas une date valide.
std::optional<Date> ParseGtfsDate(std::string_view s);
// "7:05:00", "25:10:00" → secondes depuis le début du jour de service. nullopt si vide ou invalide.
std::optional<uint32_t> ParseGtfsTime(std::string_view s);
```

- [ ] **Step 1: Écrire les tests.**

```cpp
UNIT_TEST(Date_RoundTripAndWeekday)
{
  Date const d{2026, 12, 19};
  TEST_EQUAL(Date::FromDays(d.ToDays()), d, ());
  TEST_EQUAL(d.Weekday(), 5, ());                      // samedi
  TEST_EQUAL((Date{2027, 1, 1}).ToDays() - (Date{2026, 12, 31}).ToDays(), 1, ());
  TEST_EQUAL((Date{2028, 3, 1}).ToDays() - (Date{2028, 2, 28}).ToDays(), 2, ());
}

UNIT_TEST(Date_ParseGtfsDate)
{
  TEST_EQUAL(*ParseGtfsDate("20261219"), (Date{2026, 12, 19}), ());
  TEST(!ParseGtfsDate("2026-12-19"), ());
  TEST(!ParseGtfsDate("20261340"), ());
  TEST(!ParseGtfsDate(""), ());
}

UNIT_TEST(Date_ParseGtfsTime)
{
  TEST_EQUAL(*ParseGtfsTime("07:05:00"), 25500, ());
  TEST_EQUAL(*ParseGtfsTime("7:05:00"), 25500, ());
  TEST_EQUAL(*ParseGtfsTime("25:10:30"), 90630, ());
  TEST(!ParseGtfsTime(""), ());
  TEST(!ParseGtfsTime("07:61:00"), ());
  TEST(!ParseGtfsTime("abc"), ());
}
```

- [ ] **Step 2: Lancer et constater l'échec** de compilation.
- [ ] **Step 3: Implémenter** avec `std::chrono::year_month_day` et `sys_days`.
- [ ] **Step 4: Lancer** `../omim-build-debug/timetable_tests --filter='Date_.*'` : 3 tests passent.
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Parse GTFS dates and times" && jj new`.

---

### Task 3: Modèle `Timetable` et constructeur avec déduplication

**Files:**
- Create: `libs/timetable/timetable.{hpp,cpp}`, `libs/timetable/timetable_builder.{hpp,cpp}`, `libs/timetable/timetable_tests/timetable_builder_tests.cpp`

**Interfaces:**
- Consumes: `Date` (tâche 2).
- Produces:

```cpp
using StopIdx = uint32_t;
using RouteIdx = uint32_t;
using PatternIdx = uint32_t;
using ProfileIdx = uint32_t;
using ServiceIdx = uint32_t;
using TripIdx = uint32_t;
inline constexpr uint32_t kInvalidIdx = std::numeric_limits<uint32_t>::max();

struct Stop
{
  std::string m_id, m_name;
  ms::LatLon m_pos;
  StopIdx m_parent = kInvalidIdx;
};

struct Route
{
  std::string m_id, m_shortName, m_longName;
  uint32_t m_color = 0xFFFFFF, m_textColor = 0x000000;
  uint16_t m_type = 3;
};

struct PatternStop
{
  StopIdx m_stop;
  bool m_noPickup;
  auto operator<=>(PatternStop const &) const = default;
};

// Écarts en secondes, par position : arrivée depuis le départ précédent, puis temps d'arrêt.
struct ProfileStep
{
  uint32_t m_travelSec, m_dwellSec;
  auto operator<=>(ProfileStep const &) const = default;
};

struct Trip
{
  std::string m_id, m_headsign;
  PatternIdx m_pattern;
  ProfileIdx m_profile;
  uint32_t m_startSec;
  ServiceIdx m_service;
  RouteIdx m_route;
};

struct StopVisit { PatternIdx m_pattern; uint32_t m_pos; };

class Timetable
{
public:
  std::string const & AgencyName() const;
  std::string const & Timezone() const;
  Date ValidFrom() const;
  Date ValidTo() const;               // inclus
  std::vector<Stop> const & Stops() const;
  std::vector<Route> const & Routes() const;
  std::vector<PatternStop> const & Pattern(PatternIdx) const;
  std::vector<ProfileStep> const & Profile(ProfileIdx) const;
  size_t PatternCount() const;
  // Courses d'une séquence, triées par m_startSec.
  std::span<Trip const> TripsOf(PatternIdx) const;
  std::span<StopVisit const> VisitsOf(StopIdx) const;
  bool IsActive(ServiceIdx, Date) const;
  // Heure de départ de |trip| à la position |pos| de sa séquence, en secondes du jour de service.
  uint32_t DepartureSec(Trip const & trip, uint32_t pos) const;
};

struct StopTime { StopIdx m_stop; uint32_t m_arrivalSec, m_departureSec; bool m_noPickup; };

class TimetableBuilder
{
public:
  void SetAgency(std::string name, std::string timezone);
  StopIdx AddStop(Stop stop);
  RouteIdx AddRoute(Route route);
  ServiceIdx AddService(std::string const & id);
  void AddServiceDate(ServiceIdx, Date);
  void RemoveServiceDate(ServiceIdx, Date);
  // |stopTimes| est dans l'ordre de passage et contient au moins deux arrêts.
  void AddTrip(std::string id, std::string headsign, RouteIdx, ServiceIdx, std::vector<StopTime> const & stopTimes);
  // Trie, indexe, fixe ValidFrom/ValidTo aux dates extrêmes des services utilisés.
  Timetable Build();
};
```

`Timetable` est ami de `TimetableBuilder` et, en tâche 5, des fonctions de sérialisation.

- [ ] **Step 1: Écrire les tests.** Une aide `MakeTwoLineNetwork()` renvoie un `TimetableBuilder` avec 4 arrêts `S0…S3`, une ligne `L1`, un service `WEEK` actif du 2026-12-14 au 2026-12-18.

```cpp
UNIT_TEST(TimetableBuilder_DeduplicatesPatternsAndProfiles)
{
  auto b = MakeTwoLineNetwork();
  // Trois courses, mêmes arrêts, mêmes écarts, départs 08:00, 08:10, 08:20.
  for (uint32_t start : {28800u, 29400u, 30000u})
    b.AddTrip("t" + std::to_string(start), "S3", 0, 0,
              {{0, start, start, false}, {1, start + 120, start + 150, false}, {3, start + 400, start + 400, false}});
  Timetable const tt = b.Build();
  TEST_EQUAL(tt.PatternCount(), 1, ());
  TEST_EQUAL(tt.TripsOf(0).size(), 3, ());
  TEST_EQUAL(tt.TripsOf(0)[0].m_profile, tt.TripsOf(0)[2].m_profile, ());
  TEST_EQUAL(tt.DepartureSec(tt.TripsOf(0)[1], 1), 29400 + 150, ());
  TEST_EQUAL(tt.DepartureSec(tt.TripsOf(0)[1], 2), 29400 + 400, ());
}

UNIT_TEST(TimetableBuilder_TripsSortedAndStopVisits)
{
  auto b = MakeTwoLineNetwork();
  b.AddTrip("late", "S3", 0, 0, {{0, 30000, 30000, false}, {3, 30400, 30400, false}});
  b.AddTrip("early", "S3", 0, 0, {{0, 28800, 28800, false}, {3, 29200, 29200, false}});
  Timetable const tt = b.Build();
  TEST_EQUAL(tt.TripsOf(0)[0].m_id, "early", ());
  TEST_EQUAL(tt.VisitsOf(3).size(), 1, ());
  TEST_EQUAL(tt.VisitsOf(3)[0].m_pos, 1, ());
  TEST_EQUAL(tt.VisitsOf(2).size(), 0, ());
}

UNIT_TEST(TimetableBuilder_ServiceCalendarAndValidity)
{
  auto b = MakeTwoLineNetwork();
  b.RemoveServiceDate(0, Date{2026, 12, 16});
  b.AddTrip("t", "S3", 0, 0, {{0, 28800, 28800, false}, {3, 29200, 29200, false}});
  Timetable const tt = b.Build();
  TEST(tt.IsActive(0, Date{2026, 12, 15}), ());
  TEST(!tt.IsActive(0, Date{2026, 12, 16}), ());
  TEST(!tt.IsActive(0, Date{2026, 12, 19}), ());
  TEST(!tt.IsActive(0, Date{2030, 1, 1}), ());
  TEST_EQUAL(tt.ValidFrom(), (Date{2026, 12, 14}), ());
  TEST_EQUAL(tt.ValidTo(), (Date{2026, 12, 18}), ());
}
```

- [ ] **Step 2: Lancer et constater l'échec** de compilation.
- [ ] **Step 3: Implémenter.** Le calendrier d'un service est un champ de bits indexé par jour depuis `ValidFrom`. Une séquence est identifiée par son vecteur de `PatternStop`, un profil par son vecteur de `ProfileStep` ; les deux sont internés par table de hachage.
- [ ] **Step 4: Lancer** `../omim-build-debug/timetable_tests --filter='TimetableBuilder.*'` : 3 tests passent.
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Add the timetable model and its deduplicating builder" && jj new`.

---

### Task 4: Import GTFS

**Files:**
- Create: `libs/timetable/gtfs_importer.{hpp,cpp}`, `libs/timetable/timetable_tests/gtfs_importer_tests.cpp`

**Interfaces:**
- Consumes: `CsvStream` (tâche 1), `ParseGtfsDate`, `ParseGtfsTime` (tâche 2), `TimetableBuilder` (tâche 3).
- Produces:

```cpp
class GtfsSource
{
public:
  virtual ~GtfsSource() = default;
  // Envoie le contenu de |file| ("stops.txt") par blocs. false si le fichier est absent.
  virtual bool Read(std::string const & file, std::function<void(char const *, size_t)> const & onBlock) = 0;
};

// Lit dans un zip ; trouve les fichiers à la racine ou dans un unique sous-dossier.
class ZipGtfsSource : public GtfsSource
{
public:
  explicit ZipGtfsSource(std::string zipPath);
  bool Read(std::string const & file, std::function<void(char const *, size_t)> const & onBlock) override;
};

struct ImportReport
{
  enum class Status { Ok, MissingFile, MissingColumn, NoTrips };
  Status m_status = Status::Ok;
  std::string m_detail;               // nom du fichier ou de la colonne en cause
  size_t m_skippedStopTimes = 0;      // course ou arrêt inconnu, heure invalide
  size_t m_skippedTrips = 0;          // moins de deux arrêts, ligne ou service inconnu
  bool m_stopTimesWereUngrouped = false;
};

ImportReport ImportGtfs(GtfsSource & source, Timetable & out);
```

Règles que les tests fixent :

- Fichiers requis : `stops.txt`, `routes.txt`, `trips.txt`, `stop_times.txt`, et au moins un de `calendar.txt` / `calendar_dates.txt`. `agency.txt` et `frequencies.txt` sont facultatifs.
- `calendar.txt` active le service les jours de semaine cochés entre `start_date` et `end_date` ; `calendar_dates.txt` ajoute (`exception_type` 1) ou retire (2) un jour.
- Direction affichée : `trip_headsign` ; s'il est vide, le nom du dernier arrêt de la course.
- Heure manquante sur un arrêt intermédiaire : interpolation linéaire, par nombre d'arrêts, entre les deux arrêts horodatés qui l'encadrent. Une course dont le premier ou le dernier arrêt n'a pas d'heure est ignorée.
- `stop_times.txt` est lu en supposant les lignes groupées par course. Si un `trip_id` réapparaît après un autre, l'import recommence la lecture de ce fichier en mode de repli : toutes les lignes sont chargées dans un tableau compact, triées par (course, `stop_sequence`), puis traitées.
- `frequencies.txt` : chaque intervalle est développé en courses concrètes, de `start_time` inclus à `end_time` exclu, tous les `headway_secs`, avec le profil de la course modèle. La course modèle elle-même n'est pas conservée.
- Couleurs : six chiffres hexadécimaux ; valeur absente ou invalide → valeur par défaut de `Route`.

- [ ] **Step 1: Écrire les tests.** Une aide `MemoryGtfsSource` (dans le fichier de test) implémente `GtfsSource` sur une `std::map<std::string, std::string>`. Une aide `MiniFeed()` renvoie cette carte pour le réseau suivant : arrêts `A`, `B`, `C` ; ligne `R1` (nom court `1`, couleur `FF0000`) ; service `WK` du lundi au vendredi du 20261214 au 20261225 dans `calendar.txt` ; course `T1` desservant A 08:00:00, B 08:05:00, C 08:12:00, `trip_headsign` vide. Les colonnes de `trips.txt` sont dans l'ordre `route_id,service_id,trip_id,trip_headsign`, celles de `stop_times.txt` dans l'ordre `trip_id,arrival_time,departure_time,stop_id,stop_sequence`, et chaque fichier finit par un saut de ligne.

```cpp
UNIT_TEST(GtfsImporter_MiniFeed)
{
  MemoryGtfsSource src(MiniFeed());
  Timetable tt;
  auto const report = ImportGtfs(src, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, (report.m_detail));
  TEST_EQUAL(tt.Stops().size(), 3, ());
  TEST_EQUAL(tt.Routes()[0].m_color, 0xFF0000, ());
  TEST_EQUAL(tt.TripsOf(0).size(), 1, ());
  TEST_EQUAL(tt.TripsOf(0)[0].m_headsign, "C", ());
  TEST_EQUAL(tt.DepartureSec(tt.TripsOf(0)[0], 1), 29100, ());
  TEST(tt.IsActive(0, Date{2026, 12, 21}), ());
  TEST(!tt.IsActive(0, Date{2026, 12, 20}), ());        // dimanche
}

UNIT_TEST(GtfsImporter_CalendarDatesOnly)
{
  auto files = MiniFeed();
  files.erase("calendar.txt");
  files["calendar_dates.txt"] = "service_id,date,exception_type\nWK,20261221,1\nWK,20261222,2\n";
  MemoryGtfsSource src(files);
  Timetable tt;
  TEST_EQUAL(ImportGtfs(src, tt).m_status, ImportReport::Status::Ok, ());
  TEST(tt.IsActive(0, Date{2026, 12, 21}), ());
  TEST(!tt.IsActive(0, Date{2026, 12, 22}), ());
}

UNIT_TEST(GtfsImporter_UngroupedStopTimes)
{
  auto files = MiniFeed();
  files["trips.txt"] += "R1,WK,T2,\n";
  files["stop_times.txt"] =
      "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
      "T1,08:12:00,08:12:00,C,3\nT2,09:00:00,09:00:00,A,1\nT1,08:00:00,08:00:00,A,1\n"
      "T2,09:12:00,09:12:00,C,3\nT1,08:05:00,08:05:00,B,2\nT2,09:05:00,09:05:00,B,2\n";
  MemoryGtfsSource src(files);
  Timetable tt;
  auto const report = ImportGtfs(src, tt);
  TEST(report.m_stopTimesWereUngrouped, ());
  TEST_EQUAL(tt.PatternCount(), 1, ());
  TEST_EQUAL(tt.TripsOf(0).size(), 2, ());
  TEST_EQUAL(tt.DepartureSec(tt.TripsOf(0)[1], 2), 33120, ());
}

UNIT_TEST(GtfsImporter_InterpolatesMissingTimes)
{
  auto files = MiniFeed();
  files["stop_times.txt"] =
      "trip_id,arrival_time,departure_time,stop_id,stop_sequence\n"
      "T1,08:00:00,08:00:00,A,1\nT1,,,B,2\nT1,08:10:00,08:10:00,C,3\n";
  MemoryGtfsSource src(files);
  Timetable tt;
  TEST_EQUAL(ImportGtfs(src, tt).m_status, ImportReport::Status::Ok, ());
  TEST_EQUAL(tt.DepartureSec(tt.TripsOf(0)[0], 1), 29100, ());   // 08:05:00
}

UNIT_TEST(GtfsImporter_SkipsUnknownReferences)
{
  auto files = MiniFeed();
  files["stop_times.txt"] += "T1,08:20:00,08:20:00,NOWHERE,4\nGHOST,08:00:00,08:00:00,A,1\n";
  MemoryGtfsSource src(files);
  Timetable tt;
  auto const report = ImportGtfs(src, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::Ok, ());
  TEST_EQUAL(report.m_skippedStopTimes, 2, ());
  TEST_EQUAL(tt.Pattern(0).size(), 3, ());
}

UNIT_TEST(GtfsImporter_Frequencies)
{
  auto files = MiniFeed();
  files["frequencies.txt"] = "trip_id,start_time,end_time,headway_secs\nT1,10:00:00,10:30:00,600\n";
  MemoryGtfsSource src(files);
  Timetable tt;
  TEST_EQUAL(ImportGtfs(src, tt).m_status, ImportReport::Status::Ok, ());
  TEST_EQUAL(tt.TripsOf(0).size(), 3, ());
  TEST_EQUAL(tt.TripsOf(0)[2].m_startSec, 37200, ());            // 10:20:00
}

UNIT_TEST(GtfsImporter_Errors)
{
  Timetable tt;
  auto files = MiniFeed();
  files.erase("stop_times.txt");
  MemoryGtfsSource missing(files);
  auto report = ImportGtfs(missing, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::MissingFile, ());
  TEST_EQUAL(report.m_detail, "stop_times.txt", ());

  files = MiniFeed();
  files["stops.txt"] = "stop_id,stop_name\nA,A\n";
  MemoryGtfsSource noColumn(files);
  report = ImportGtfs(noColumn, tt);
  TEST_EQUAL(report.m_status, ImportReport::Status::MissingColumn, ());
  TEST_EQUAL(report.m_detail, "stops.txt:stop_lat", ());

  files = MiniFeed();
  files["stop_times.txt"] = "";
  MemoryGtfsSource empty(files);
  TEST_EQUAL(ImportGtfs(empty, tt).m_status, ImportReport::Status::NoTrips, ());
}

UNIT_TEST(GtfsImporter_ZipWithSubfolder)
{
  // Écrit les fichiers de MiniFeed() dans un dossier temporaire, les zippe sous "export/<nom>"
  // avec CreateZipFromFiles (libs/coding/zip_creator.hpp), puis importe le zip.
  std::string const zipPath = MakeZip(MiniFeed(), "export/");
  ZipGtfsSource src(zipPath);
  Timetable tt;
  TEST_EQUAL(ImportGtfs(src, tt).m_status, ImportReport::Status::Ok, ());
  TEST_EQUAL(tt.Stops().size(), 3, ());
}
```

- [ ] **Step 2: Lancer et constater l'échec** de compilation.
- [ ] **Step 3: Implémenter `ImportGtfs` et `ZipGtfsSource`.** `ZipGtfsSource` liste le zip une fois avec `ZipFileReader::FilesList`, puis lit avec `ZipFileReader::UnzipFile(zip, fichier, delegate)`. Ordre de lecture : `agency`, `stops`, `routes`, calendriers, `trips`, `frequencies`, `stop_times`. Le tableau du mode de repli tient en 20 octets par ligne.
- [ ] **Step 4: Lancer** `../omim-build-debug/timetable_tests --filter='GtfsImporter.*'` : 8 tests passent.
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Import GTFS feeds into the timetable model" && jj new`.

---

### Task 5: Sérialisation et sauvegarde atomique

**Files:**
- Create: `libs/timetable/timetable_serdes.{hpp,cpp}`, `libs/timetable/timetable_tests/timetable_serdes_tests.cpp`

**Interfaces:**
- Consumes: `Timetable` (tâche 3).
- Produces:

```cpp
inline constexpr uint32_t kTimetableFormatVersion = 1;

void Serialize(Timetable const & tt, Writer & writer);
enum class LoadStatus { Ok, BadMagic, UnsupportedVersion, Corrupted };
LoadStatus Deserialize(Reader const & reader, Timetable & out);

// Écrit dans "<path>.tmp" puis renomme sur |path|. false en cas d'échec ; |path| est alors intact.
bool SaveAtomically(Timetable const & tt, std::string const & path);
LoadStatus LoadFromFile(std::string const & path, Timetable & out);
```

Le fichier commence par les 4 octets `CMTT`, puis la version sur 4 octets petit-boutistes, puis les données, puis un CRC32 de tout ce qui précède.

- [ ] **Step 1: Écrire les tests.** L'aide `ImportMiniFeed()` renvoie le `Timetable` de la tâche 4 ; `Bytes(tt)` le sérialise dans un `std::vector<uint8_t>` par `MemWriter`.

```cpp
UNIT_TEST(TimetableSerdes_RoundTrip)
{
  Timetable const tt = ImportMiniFeed();
  auto const bytes = Bytes(tt);
  Timetable loaded;
  TEST_EQUAL(Deserialize(MemReader(bytes.data(), bytes.size()), loaded), LoadStatus::Ok, ());
  TEST_EQUAL(loaded.Stops()[1].m_id, "B", ());
  TEST_EQUAL(loaded.Stops()[1].m_name, tt.Stops()[1].m_name, ());
  TEST_EQUAL(loaded.Routes()[0].m_color, 0xFF0000, ());
  TEST_EQUAL(loaded.TripsOf(0)[0].m_id, "T1", ());
  TEST_EQUAL(loaded.DepartureSec(loaded.TripsOf(0)[0], 2), 29520, ());
  TEST_EQUAL(loaded.ValidTo(), tt.ValidTo(), ());
  TEST(loaded.IsActive(0, Date{2026, 12, 21}), ());
  TEST_EQUAL(Bytes(loaded), bytes, ());
}

UNIT_TEST(TimetableSerdes_RejectsBadInput)
{
  auto bytes = Bytes(ImportMiniFeed());
  Timetable out;
  auto corrupted = bytes;
  corrupted[bytes.size() / 2] ^= 0xFF;
  TEST_EQUAL(Deserialize(MemReader(corrupted.data(), corrupted.size()), out), LoadStatus::Corrupted, ());
  TEST_EQUAL(Deserialize(MemReader(bytes.data(), bytes.size() / 2), out), LoadStatus::Corrupted, ());
  auto badMagic = bytes;
  badMagic[0] = 'X';
  TEST_EQUAL(Deserialize(MemReader(badMagic.data(), badMagic.size()), out), LoadStatus::BadMagic, ());
  auto newer = bytes;
  newer[4] = 99;
  TEST_EQUAL(Deserialize(MemReader(newer.data(), newer.size()), out), LoadStatus::UnsupportedVersion, ());
}

UNIT_TEST(TimetableSerdes_SaveAtomically)
{
  std::string const path = GetPlatform().TmpPathForFile("timetable_test", ".cmtt");
  SCOPE_GUARD(cleanup, [&] { base::DeleteFileX(path); });
  TEST(SaveAtomically(ImportMiniFeed(), path), ());
  Timetable loaded;
  TEST_EQUAL(LoadFromFile(path, loaded), LoadStatus::Ok, ());
  TEST(!Platform::IsFileExistsByFullPath(path + ".tmp"), ());
  TEST(!SaveAtomically(ImportMiniFeed(), "/nonexistent-dir/x.cmtt"), ());
}
```

- [ ] **Step 2: Lancer et constater l'échec** de compilation.
- [ ] **Step 3: Implémenter.** Entiers en varints (`libs/coding/varint.hpp`), chaînes préfixées par leur longueur. Les courses sont écrites triées par séquence puis heure de départ, l'heure de départ en écart avec la précédente. Le calendrier des services est écrit en champs de bits bruts. L'index par arrêt n'est pas écrit : il est reconstruit au chargement.
- [ ] **Step 4: Lancer** `../omim-build-debug/timetable_tests --filter='TimetableSerdes.*'` : 3 tests passent.
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Serialize timetables to a compact binary file" && jj new`.

---

### Task 6: Prochains passages

**Files:**
- Create: `libs/timetable/departures.{hpp,cpp}`, `libs/timetable/timetable_tests/departures_tests.cpp`

**Interfaces:**
- Consumes: `Timetable`, `TimetableBuilder` (tâche 3).
- Produces:

```cpp
struct Departure
{
  Date m_serviceDate;        // jour de service de la course
  uint32_t m_scheduledSec;   // secondes depuis le début de ce jour de service
  uint32_t m_waitSec;        // attente depuis l'instant de la requête
  PatternIdx m_pattern;
  uint32_t m_tripInPattern;  // indice dans Timetable::TripsOf(m_pattern)
};

struct DepartureRow
{
  RouteIdx m_route;
  std::string m_headsign;
  std::vector<Departure> m_departures;   // triés par m_waitSec
};

struct Departures
{
  enum class Status { Ok, NoMoreToday, NoService, Expired };
  Status m_status = Status::Ok;
  std::vector<DepartureRow> m_rows;       // triées par premier départ
};

// |date| et |secOfDay| sont l'instant courant dans le fuseau du réseau.
Departures GetDepartures(Timetable const & tt, std::vector<StopIdx> const & stops, Date date, uint32_t secOfDay,
                         size_t maxPerRow = 3);
```

Règles que les tests fixent :

- Une rangée par couple (ligne, direction affichée), tous arrêts de `stops` confondus.
- Une même course n'apparaît qu'une fois par rangée : au premier des arrêts demandés où elle passe encore. Deux arrêts voisins d'une même ligne ne doublent donc pas les départs.
- Sont candidats les départs du jour de service `date` et ceux du jour de service précédent dont l'heure dépasse 24 h.
- Une course ne donne pas de départ à la dernière position de sa séquence, ni à une position marquée `m_noPickup`.
- `Expired` si `date` est après `ValidTo()` ou avant `ValidFrom()` ; `m_rows` est alors vide.
- `NoMoreToday` s'il n'y a plus de départ pour le jour courant mais qu'il y en a le jour de service suivant : `m_rows` contient ces départs-là.
- `NoService` s'il n'y en a ni aujourd'hui ni demain.

- [ ] **Step 1: Écrire les tests.** Aide `Network()` : arrêts `A`=0, `B`=1, `C`=2 ; lignes `1`=0 et `2`=1 ; service `WK`=0 actif du lundi 2026-12-14 au vendredi 2026-12-18. Courses, toutes sur le service 0 :
  - ligne 0, direction « C », A→B→C, départs de A à 08:00, 08:10, 08:20, 08:30, B à +5 min, C à +12 min ;
  - ligne 0, direction « A », C→B→A, départ de C à 08:02, B à +7 min ;
  - ligne 1, direction « C », A→C, départ de A à 23:50 et à 24:20 (noté 24:20:00), C à +10 min.

```cpp
UNIT_TEST(Departures_RowsPerRouteAndHeadsign)
{
  auto const d = GetDepartures(Network(), {1 /* B */}, Date{2026, 12, 15}, 8 * 3600);
  TEST_EQUAL(d.m_status, Departures::Status::Ok, ());
  TEST_EQUAL(d.m_rows.size(), 2, ());
  TEST_EQUAL(d.m_rows[0].m_headsign, "C", ());
  TEST_EQUAL(d.m_rows[0].m_departures.size(), 3, ());
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_waitSec, 300, ());
  TEST_EQUAL(d.m_rows[0].m_departures[2].m_waitSec, 1500, ());
  TEST_EQUAL(d.m_rows[1].m_headsign, "A", ());
  TEST_EQUAL(d.m_rows[1].m_departures[0].m_waitSec, 540, ());
}

UNIT_TEST(Departures_TerminusHasNoDepartures)
{
  auto const d = GetDepartures(Network(), {2 /* C */}, Date{2026, 12, 15}, 8 * 3600);
  TEST_EQUAL(d.m_rows.size(), 1, ());
  TEST_EQUAL(d.m_rows[0].m_headsign, "A", ());
}

UNIT_TEST(Departures_AfterMidnightBelongsToPreviousServiceDay)
{
  // Mercredi 00:05 : la course de 24:20 du mardi part dans 15 minutes.
  auto const d = GetDepartures(Network(), {0 /* A */}, Date{2026, 12, 16}, 300, 1);
  TEST_EQUAL(d.m_rows[0].m_route, 1, ());
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_waitSec, 900, ());
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_serviceDate, (Date{2026, 12, 15}), ());
  // Lundi 00:05 : pas de service la veille (dimanche), donc pas cette course.
  auto const monday = GetDepartures(Network(), {0}, Date{2026, 12, 14}, 300, 1);
  TEST_EQUAL(monday.m_rows[0].m_departures[0].m_waitSec, 8 * 3600 - 300, ());
}

UNIT_TEST(Departures_NoMoreTodayThenNoServiceThenExpired)
{
  // Mardi 23:55, arrêt B : plus rien aujourd'hui, premier départ mercredi 08:05.
  auto d = GetDepartures(Network(), {1}, Date{2026, 12, 15}, 23 * 3600 + 55 * 60, 1);
  TEST_EQUAL(d.m_status, Departures::Status::NoMoreToday, ());
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_serviceDate, (Date{2026, 12, 16}), ());
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_waitSec, 5 * 60 + 8 * 3600 + 5 * 60, ());
  // Vendredi 23:55 : rien samedi.
  d = GetDepartures(Network(), {1}, Date{2026, 12, 18}, 23 * 3600 + 55 * 60);
  TEST_EQUAL(d.m_status, Departures::Status::NoService, ());
  d = GetDepartures(Network(), {1}, Date{2026, 12, 19}, 8 * 3600);
  TEST_EQUAL(d.m_status, Departures::Status::Expired, ());
  TEST(d.m_rows.empty(), ());
  d = GetDepartures(Network(), {1}, Date{2026, 12, 1}, 8 * 3600);
  TEST_EQUAL(d.m_status, Departures::Status::Expired, ());
}

UNIT_TEST(Departures_NoPickupAndLoop)
{
  TimetableBuilder b = EmptyNetwork();          // mêmes arrêts, lignes et service que Network(), sans course
  // Boucle A→B→A→C ; la montée est interdite au second passage en A.
  b.AddTrip("loop", "C", 0, 0,
            {{0, 28800, 28800, false}, {1, 29100, 29100, false}, {0, 29400, 29400, true}, {2, 29700, 29700, false}});
  auto d = GetDepartures(b.Build(), {0}, Date{2026, 12, 15}, 8 * 3600 - 60);
  TEST_EQUAL(d.m_rows[0].m_departures.size(), 1, ());
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_waitSec, 60, ());

  TimetableBuilder b2 = EmptyNetwork();
  b2.AddTrip("loop", "C", 0, 0,
             {{0, 28800, 28800, false}, {1, 29100, 29100, false}, {0, 29400, 29400, false}, {2, 29700, 29700, false}});
  d = GetDepartures(b2.Build(), {0}, Date{2026, 12, 15}, 8 * 3600 - 60);
  TEST_EQUAL(d.m_rows[0].m_departures.size(), 2, ());
  TEST_EQUAL(d.m_rows[0].m_departures[1].m_waitSec, 660, ());
}

UNIT_TEST(Departures_SeveralStopsMergeIntoOneRow)
{
  auto const d = GetDepartures(Network(), {0, 1}, Date{2026, 12, 15}, 8 * 3600 - 60, 2);
  // Ligne 0 direction C : la course de 08:00 compte une fois (en A), puis celle de 08:10.
  TEST_EQUAL(d.m_rows[0].m_departures[0].m_waitSec, 60, ());
  TEST_EQUAL(d.m_rows[0].m_departures[1].m_waitSec, 660, ());
  // À 08:02, la course de 08:00 a quitté A mais passe encore en B à 08:05.
  auto const later = GetDepartures(Network(), {0, 1}, Date{2026, 12, 15}, 8 * 3600 + 120, 2);
  TEST_EQUAL(later.m_rows[0].m_departures[0].m_waitSec, 180, ());
  TEST_EQUAL(later.m_rows[0].m_departures[1].m_waitSec, 480, ());
}
```

- [ ] **Step 2: Lancer et constater l'échec** de compilation.
- [ ] **Step 3: Implémenter `GetDepartures`.** Pour chaque visite de chaque arrêt, parcourir les courses de la séquence ; dans une séquence les courses sont triées par heure de départ, mais pas forcément par heure de passage à la position demandée, donc toutes sont examinées.
- [ ] **Step 4: Lancer** `../omim-build-debug/timetable_tests --filter='Departures.*'` : 6 tests passent.
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Query next departures at a set of stops" && jj new`.

---

### Task 7: Arrêts proches et outil en ligne de commande

**Files:**
- Create: `libs/timetable/stop_locator.{hpp,cpp}`, `libs/timetable/timetable_tests/stop_locator_tests.cpp`
- Create: `tools/timetable_tool/CMakeLists.txt`, `tools/timetable_tool/timetable_tool.cpp`
- Modify: `tools/CMakeLists.txt` (ajouter `omim_add_tool_subdirectory(timetable_tool)`)

**Interfaces:**
- Consumes: tout ce qui précède.
- Produces:

```cpp
class StopLocator
{
public:
  explicit StopLocator(Timetable const & tt);
  // Arrêts à moins de |radiusM| mètres, étendus à tous les arrêts partageant le même parent
  // (et au parent lui-même), sans doublon, triés par distance croissante.
  std::vector<StopIdx> FindNear(ms::LatLon const & point, double radiusM) const;
};
```

Outil :

```
timetable_tool import <gtfs.zip> <sortie.cmtt>
timetable_tool departures <fichier.cmtt> <lat> <lon> <rayon_m> <AAAAMMJJ> <HH:MM>
```

`import` affiche le `ImportReport`, le nombre d'arrêts, de lignes, de séquences et de courses, la période de validité, la taille du fichier, la durée et la mémoire maximale (`getrusage`). `departures` affiche une ligne par rangée : nom court de la ligne, direction, attentes en minutes.

- [ ] **Step 1: Écrire les tests de `StopLocator`.**

```cpp
UNIT_TEST(StopLocator_RadiusAndParentExpansion)
{
  TimetableBuilder b;
  // Station (parent) et ses deux quais à ~30 m et ~400 m ; un arrêt isolé à ~2 km.
  StopIdx const station = b.AddStop({"ST", "Station", {43.6000, 1.4400}, kInvalidIdx});
  StopIdx const near = b.AddStop({"Q1", "Quai 1", {43.6002, 1.4402}, station});
  StopIdx const far = b.AddStop({"Q2", "Quai 2", {43.6036, 1.4400}, station});
  StopIdx const other = b.AddStop({"X", "Ailleurs", {43.6180, 1.4400}, kInvalidIdx});
  Timetable const tt = b.Build();
  StopLocator const locator(tt);

  auto const found = locator.FindNear({43.6001, 1.4401}, 100.0);
  TEST_EQUAL(found.size(), 3, ());
  TEST(base::IsExist(found, far), ());
  TEST(!base::IsExist(found, other), ());
  TEST(locator.FindNear({43.7000, 1.4400}, 100.0).empty(), ());
}
```

- [ ] **Step 2: Lancer et constater l'échec** de compilation.
- [ ] **Step 3: Implémenter `StopLocator`** avec une grille régulière en degrés, et `ms::DistanceOnEarth` pour le filtrage exact. `TimetableBuilder::Build()` doit accepter un réseau sans course.
- [ ] **Step 4: Lancer** `../omim-build-debug/timetable_tests --filter='StopLocator.*'` : 1 test passe.
- [ ] **Step 5: Écrire `timetable_tool`** sur le modèle de `tools/feature_list/CMakeLists.txt` (`omim_add_executable`), lié à `timetable`, `platform`, `base`, `coding`, `geometry`.
- [ ] **Step 6: Vérifier sur le GTFS Tisséo réel.** Télécharger `https://data.toulouse-metropole.fr/explore/dataset/tisseo-gtfs/files/fc1dda89077cf37e4f7521760e0ef4e9/download/` dans `/tmp/comaps/tisseo/gtfs.zip`, construire en release (`tools/unix/build_omim.sh -r timetable_tool`), puis :

```
../omim-build-release/timetable_tool import /tmp/comaps/tisseo/gtfs.zip /tmp/comaps/tisseo/tisseo.cmtt
../omim-build-release/timetable_tool departures /tmp/comaps/tisseo/tisseo.cmtt 43.6059 1.4490 150 <un jour ouvré de la période> 08:00
```

Attendu : statut `Ok`, environ 58 000 courses et 330 séquences, import sous 5 s, mémoire sous 150 Mo, fichier sous 5 Mo ; la requête, faite près de la station Jean Jaurès, liste les lignes A et B dans leurs deux directions. Si un budget est dépassé, le signaler avant de continuer.

- [ ] **Step 7: Sceller.** `jj describe -m "[transit] Add a stop locator and the timetable_tool CLI" && jj new`.

---

### Task 8: Mesure du rattachement arrêts de la carte ↔ arrêts GTFS

**Files:**
- Modify: `tools/timetable_tool/timetable_tool.cpp`, `tools/timetable_tool/CMakeLists.txt` (lier `indexer`, `storage`)

**Interfaces:**
- Consumes: `StopLocator`, `LoadFromFile`.
- Produces: la sous-commande

```
timetable_tool match <dossier_des_mwm> <nom_de_carte> <fichier.cmtt> <sortie.csv>
```

Elle parcourt les objets de la carte dont le type satisfait `ftypes::IsPublicTransportStopChecker`, `ftypes::IsRailwayStationChecker` ou `ftypes::IsSubwayStationChecker`. Pour chacun elle cherche les arrêts GTFS avec un rayon de 50 m pour les arrêts de bus et de tram, 150 m pour les gares et stations. Elle écrit une ligne CSV par objet : type, nom de la carte, latitude, longitude, nombre d'arrêts GTFS trouvés, distance et nom du plus proche. Elle affiche un résumé par type : nombre d'objets, part avec au moins un arrêt GTFS, part dont le nom du plus proche diffère du nom de la carte après mise en minuscules et suppression des accents et de la ponctuation, distance médiane. Elle affiche aussi le nombre d'arrêts GTFS que personne n'a atteint.

- [ ] **Step 1: Implémenter `match`.** L'ouverture de la carte et le parcours des objets suivent `tools/feature_list/feature_list.cpp` (initialisation de la plate-forme, du classificateur, puis parcours des objets d'un `.mwm`).
- [ ] **Step 2: Lancer sur la Haute-Garonne.** La carte `France_Midi-Pyrenees_Haute-Garonne.mwm` doit être présente ; si elle ne l'est pas, le demander au demandeur plutôt que la télécharger. Avec le fichier Tisséo de la tâche 7 :

```
../omim-build-release/timetable_tool match <dossier> France_Midi-Pyrenees_Haute-Garonne /tmp/comaps/tisseo/tisseo.cmtt /tmp/comaps/tisseo/match.csv
```

Attendu : un résumé chiffré par type et un CSV non vide. Tisséo ne couvre que l'agglomération : la part d'objets rattachés sur tout le département sera basse, et c'est normal. Le chiffre utile est la part rattachée parmi les objets situés dans l'emprise des arrêts Tisséo ; l'outil la calcule en ne comptant que les objets à moins de 1 km d'un arrêt GTFS.

- [ ] **Step 3: Contrôler à la main 30 lignes du CSV** tirées au hasard parmi les objets rattachés (`shuf -n 30`), en comparant le nom de la carte et le nom GTFS. Noter le nombre de rattachements manifestement faux.
- [ ] **Step 4: Sceller.** `jj describe -m "[transit] Measure map stop to GTFS stop matching in timetable_tool" && jj new`.
- [ ] **Step 5: Rendre les chiffres au demandeur et s'arrêter.** Rapporter le résumé par type, le résultat du contrôle manuel, et le nombre d'arrêts GTFS jamais atteints. La suite (plan de la fiche d'arrêt, ou conception du repli où les arrêts GTFS deviennent eux-mêmes touchables) dépend de sa décision ; aucun seuil n'est fixé d'avance.
