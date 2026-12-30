# Horaires de transport — plan 5 : import NeTEx

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** L'app lit un réseau publié en NeTEx comme un GTFS : même fichier d'horaires `.cmtt`, même fiche d'arrêt, et l'annuaire propose les réseaux NeTEx du catalogue Transitous.

**Architecture:** Un second import, `ImportNetex`, à côté d'`ImportGtfs` dans `libs/timetable`. Il lit en flux un ou plusieurs XML d'une archive avec l'analyseur expat de `libs/coding` (`XmlParser`), interne chaque identifiant NeTEx en entier dès sa première vue (définition ou référence, car les références peuvent précéder leur cible), puis résout tout à la fin et alimente le `TimetableBuilder` existant. `NetworkStore` choisit l'import d'après le contenu de l'archive. Le script de l'annuaire retient les sources `spec: netex` et lit leurs arrêts et opérateurs.

**Tech Stack:** C++23, `libs/coding` (`ZipFileReader::UnzipFile` + `Delegate`, `coding/internal/xmlparser.hpp`), `TimetableBuilder`, cadre de test maison ; Python 3 `xml.etree.ElementTree.iterparse` pour le script.

**Spec:** `docs/superpowers/specs/2026-12-20-horaires-transport-design.md`, section « Import NeTEx » (complément `yktuvurw`, approuvé le 2026-12-23).

## Constats du 2026-12-23 qui calent ce plan

- Les 170 fichiers pays du catalogue Transitous ne contiennent qu'**une** source NeTEx : `horaires-sncf` (`fr.json`, `type: http`, `spec: netex`, `https://mirror.traines.eu/french-netex/sncf-netex.fixed.zip`). La Norvège passe par du GTFS dans le catalogue. Le profil nordique ne sert donc qu'aux réseaux ajoutés à la main et au jeu d'essai.
- Archive SNCF du jour : 26,5 Mo, un XML de 575 Mo, espace de noms par défaut `http://www.netex.org.uk/netex` sans préfixe. 45 140 `ServiceJourney` (55 `cancellation`, 62 `extraJourney`), 8 975 `ServiceJourneyPattern`, 3 410 `ScheduledStopPoint` chacun avec sa `Location`, 3 410 `StopPlace` avec `Centroid`, 0 `Quay`. Un seul `DayTypeRef` par course ; 11 158 `UicOperatingPeriod` avec `ValidDayBits`. `ArrivalDayOffset`/`DepartureDayOffset` valent toujours 1. Fuseau : `<Locale><TimeZone>CET</TimeZone>` sur chaque `StopPlace` ; `FrameDefaults` n'a que `TimeZoneOffset`. Modes : `rail`, `coach`, et `unknown` sur 28 `Line` (leurs courses portent `rail` ou `coach`). Pas de `ForBoarding`/`ForAlighting`.
- Finnmark (profil nordique) : `https://storage.googleapis.com/marduk-production/outbound/netex/rb_fin-aggregated-netex.zip`, 6,28 Mo ; arrêts absents (`QuayRef` vers le registre national).

## Global Constraints

- Même sortie que le GTFS : un `Timetable` du `TimetableBuilder`, format `.cmtt` v1 inchangé. Rien en aval ne sait d'où viennent les données.
- Lecture en flux : l'archive n'est jamais extraite, aucun XML n'est chargé en entier en mémoire.
- Une archive sans arrêts positionnés échoue avec `ImportReport::Status::MissingStops` et un détail qui le dit ; un XML invalide échoue avec `InvalidXml`. Le fichier déjà installé n'est pas touché (comportement existant de `NetworkStore`).
- Pas de liste d'exceptions par pays ou par réseau, ni dans le code ni dans le script (mémoire `feedback_transit_no_manual_overrides`).
- Fuseau : le texte de `TimeZone` est gardé tel quel (`CET` est un identifiant de la base tz). Aucune table de correspondance.
- Style `docs/CPP_STYLE.md`, `clang-format -i` ; commits `[transit] …` scellés par `jj describe -m` puis `jj new`. Jamais `nix/`, `.envrc`, `CLAUDE.md`, `.claude/`.
- Build : `tools/unix/build_omim.sh -d -p ../transit-horaires-design-build <cibles>`, avec dans cet espace `CPATH=<libx11-dev>/include:<xorgproto>/include` tant que le devShell n'expose pas Xlib.h. Vérifier l'horodatage des binaires et `--list_tests` : un filtre vide affiche « All tests passed. ».

## Review Focus

1. Course qui passe minuit (`DayOffset` 1) : l'heure du service doit valoir 24 h + l'heure lue, sinon le train de nuit part « hier ». Test en tâche 1.
2. Référence vue avant sa définition, y compris d'un XML à l'autre de l'archive : elle doit se résoudre. Test en tâche 2.
3. Course `ServiceAlteration` = `cancellation` : elle ne doit jamais apparaître au tableau. Test en tâche 1.
4. Élément préfixé (`<netex:ServiceJourney>`) : même lecture que sans préfixe. Test en tâche 2.
5. `Line` en mode `unknown` : le type de ligne vient alors de la première course qui la référence, pour que le filtre par mode de la fiche ne la perde pas. Test en tâche 1.

---

### Task 1: Import NeTEx, profil France

**Files:**
- Create: `libs/timetable/netex_importer.hpp`, `libs/timetable/netex_importer.cpp`
- Modify: `libs/timetable/gtfs_importer.hpp` (statuts), `libs/timetable/gtfs_importer.cpp` (`DebugPrint`), `libs/timetable/CMakeLists.txt`
- Test: `libs/timetable/timetable_tests/netex_importer_tests.cpp`, `libs/timetable/timetable_tests/CMakeLists.txt`

**Interfaces:**
- Produces:
  - `ImportReport::Status` gagne `MissingStops` et `InvalidXml` (à la fin de l'enum).
  - `class NetexSource { virtual std::vector<std::string> XmlFiles() = 0; virtual void Read(std::string const & file, std::function<void(char const *, size_t)> const & onBlock) = 0; }`
  - `class ZipNetexSource : public NetexSource` (`explicit ZipNetexSource(std::string zipPath)`) : `XmlFiles()` rend les membres en `.xml` (casse ignorée), dans l'ordre de l'archive.
  - `ImportReport ImportNetex(NetexSource & source, Timetable & out);` laisse `out` intact si le statut n'est pas `Ok`.

- [ ] **Step 1: Write the failing tests** with a `MemoryNetexSource` (fichiers XML en chaînes), on a minimal France-profile document: two `ScheduledStopPoint` with `Location`, one `Line` (`PublicCode` "K", `Name`, `TransportMode` `rail`), one `DestinationDisplay` (`FrontText` "Toulouse"), one `ServiceJourneyPattern` (`DestinationDisplayRef`, two `StopPointInJourneyPattern` with `order`), one `UicOperatingPeriod` (`FromDate` 2026-12-22T00:00:00, `ValidDayBits` "101"), `DayType`, `DayTypeAssignment`, and `ServiceJourney`s with `TimetabledPassingTime`.
  - `NetexImport_FranceProfile` : status `Ok`; 2 stops with their positions and names; route short name "K", type 2; trip headsign "Toulouse"; active on 2026-12-22 and 2026-12-24, not on 2026-12-23 (`IsActive`).
  - `NetexImport_DayOffsetCrossesMidnight` : passing time `23:50:00`, next `00:10:00` with `ArrivalDayOffset` 1 → arrival second 87 000.
  - `NetexImport_SkipsCancelledJourneys` : a second journey with `<ServiceAlteration>cancellation</ServiceAlteration>` → one trip only, `m_skippedTrips` = 1.
  - `NetexImport_UnknownLineModeTakesJourneyMode` : `Line` `TransportMode` `unknown`, journey `coach` → route type 200; `coach` maps to 200, `bus` 3, `tram` 0, `metro` 1, `rail` 2, `water` 4, `cableway`/`telecabin` 6, `funicular` 7, `air` 1100, other → 3.
  - `NetexImport_StopPositionFromStopPlace` : a `ScheduledStopPoint` without `Location`, assigned by `PassengerStopAssignment` to a `StopPlace` whose `Centroid/Location` holds the position → that position. Stop name: `ScheduledStopPoint/Name`, else the `StopPlace` name.
  - `NetexImport_TimezoneFromStopPlaceLocale` : `StopPlace/Locale/TimeZone` "CET" → `out.Timezone() == "CET"`; agency name = first `Operator/Name`.
  - `NetexImport_MissingStops` : journeys whose stop points have no position, direct or through an assignment → `MissingStops`, `m_detail` names the first unresolved `ScheduledStopPoint` id.

- [ ] **Step 2: Run** `timetable_tests --filter='NetexImport_.*'` → fails to build (`netex_importer.hpp` missing).

- [ ] **Step 3: Implement** in `netex_importer.cpp`. A dispatcher for `XmlParser` keeps the element path (local names: the prefix up to `:` is dropped) and the current text. Each id and ref is interned into a `uint32_t` per kind on first sight (`std::unordered_map<std::string, uint32_t>`), so 385 000 passing times keep 4-byte refs, not strings. Collected per kind: stop point (name, position, assigned stop place), stop place (name, centroid, timezone), line (code, name, mode), destination display, pattern (display, ordered stop points), day type → operating periods (`UicOperatingPeriod`: from-date + bits), journey (pattern, line, day type, mode, alteration, display, passing times as (point-in-pattern, arrival, departure, offsets)). At the end of the last file: resolve, one `AddService` per day type with its active dates, one `AddRoute` per line used, `AddTrip` per non-cancelled journey; journeys with fewer than two resolved stops are skipped and counted. `TimetabledPassingTime` without arrival uses its departure and the reverse.

- [ ] **Step 4: Run** the tests → pass. Break test: drop the cancellation check → `NetexImport_SkipsCancelledJourneys` fails; put it back.

- [ ] **Step 5: Commit** `jj describe -m "[transit] Import NeTEx timetables in the French profile"` then `jj new`.

### Task 2: Profil nordique, archives à plusieurs fichiers, erreurs

**Files:**
- Modify: `libs/timetable/netex_importer.cpp`
- Test: `libs/timetable/timetable_tests/netex_importer_tests.cpp`

**Interfaces:**
- Consumes: Task 1.

- [ ] **Step 1: Write the failing tests:**
  - `NetexImport_NordicJourneyPattern` : `JourneyPattern` (not `ServiceJourneyPattern`) is read the same way.
  - `NetexImport_NordicCalendar` : `DayType` with `properties/PropertyOfDay/DaysOfWeek` "Monday Wednesday", `DayTypeAssignment` → `OperatingPeriodRef` to an `OperatingPeriod` 2026-12-21..2026-12-27 → active 21 and 23 only; a `DayTypeAssignment` with `Date` 2026-12-25 adds that day; one with `Date` 2026-12-23 and `isAvailable` false removes it.
  - `NetexImport_ReferencesAcrossFiles` : stops in `shared.xml`, journeys in `line.xml`, journeys file listed first → `Ok`.
  - `NetexImport_PrefixedElements` : the France document of Task 1 with every element written `netex:…` and `xmlns:netex` → same result.
  - `NetexImport_InvalidXml` : truncated document → `InvalidXml`, `out` unchanged.
  - `NetexImport_NoXml` : source without XML files → `MissingFile`, detail `*.xml`.

- [ ] **Step 2: Run** → the new tests fail.

- [ ] **Step 3: Implement** the nordic calendar (days of week over an operating period, `Date` assignments, `isAvailable` false → `RemoveServiceDate`), `JourneyPattern`, parse errors from `XmlParser` mapped to `InvalidXml`.

- [ ] **Step 4: Run** `timetable_tests` → all pass.

- [ ] **Step 5: Commit** `[transit] Read the Nordic NeTEx calendar and multi-file archives`.

### Task 3: Import selon le contenu, annuaire, outil

**Files:**
- Modify: `libs/timetable/network_store.cpp` (`Import`), `libs/timetable/network_directory.cpp` (`ForMaps`), `tools/timetable_tool/timetable_tool.cpp` (`Import`)
- Test: `libs/timetable/timetable_tests/network_store_tests.cpp`, `network_directory_tests.cpp`

**Interfaces:**
- Produces: `bool IsReadableFormat(std::string_view format)` in `network_directory.hpp` (true for `gtfs` and `netex`).

- [ ] **Step 1: Write the failing tests:**
  - `NetworkStore_InstallsNetexArchive` : the fake fetcher serves a zip with one France-profile XML (built in the test with `ZipFileWriter` or the helper used by the existing GTFS store tests), network format `netex` → installed, departures found.
  - `NetworkStore_ManualAddDetectsNetex` : the manual add (format recorded `gtfs`) of a NeTEx zip → installed. Rule: `stops.txt` present → GTFS, else at least one `.xml` → NeTEx, else `MissingFile`.
  - `NetworkDirectory_SkipsUnknownFormats` : a directory with `gtfs`, `netex` and `siri` networks on one map → `ForMaps` returns the first two.

- [ ] **Step 2: Run** → fail.

- [ ] **Step 3: Implement.** `Import` picks the importer from the archive content, not from `m_format`. `timetable_tool import` does the same (usage line: `import <gtfs-or-netex.zip> <output.cmtt>`).

- [ ] **Step 4: Run** `timetable_tests` and `map_tests --filter='Transit.*'` → pass.

- [ ] **Step 5: Commit** `[transit] Install NeTEx networks`.

### Task 4: Annuaire — sources NeTEx du catalogue

**Files:**
- Modify: `tools/python/transit_networks/build_directory.py`, `tools/python/transit_networks/test_build_directory.py`, `data/transit_networks.json`

- [ ] **Step 1: Write the failing tests** (`unittest`, archives fabriquées en mémoire):
  - `test_select_feeds_keeps_netex` : a source `{type: http, spec: netex}` → network with `format: "netex"`; `gbfs`/`siri` still dropped.
  - `test_read_stops_netex` : `ScheduledStopPoint/Location`, else `StopPlace/Centroid/Location`, in one or several XML members, prefixed or not → list of `(lon, lat)`.
  - `test_read_names_netex` : `Operator/Name` values and line count per operator (`Line/OperatorRef`) → the same triple as `read_names` for GTFS.
- [ ] **Step 2: Run** `python3 -m unittest tools/python/transit_networks/test_build_directory.py` → fail.
- [ ] **Step 3: Implement** with `ElementTree.iterparse` (clear elements as they end); `load_feed` dispatches on `network["format"]`.
- [ ] **Step 4: Run** the tests → pass; then regenerate: `python3 tools/python/transit_networks/build_directory.py --country fr --borders data/borders --cache <cache> --out <tmp.json> --report <csv>` and merge only the `horaires-sncf` entry into `data/transit_networks.json` if other countries are present there; check that it is attached to the French maps it crosses (report CSV).
- [ ] **Step 5: Commit** `[transit] List NeTEx networks in the directory`.

### Task 5: Mesures sur fichiers réels et sur le téléphone

- [ ] **Step 1:** Release build of `timetable_tool`; `timetable_tool import` on the SNCF archive and on Finnmark. Expected: SNCF `Ok`, ~45 085 trips, duration and peak memory printed and reported; Finnmark `MissingStops` with its message. If SNCF peak memory exceeds 400 MB, stop and report before Task 5 step 2.
- [ ] **Step 2:** `timetable_tool departures` on the SNCF `.cmtt` at Toulouse-Matabiau (43.6113, 1.4536, 150 m) for today and a night train after midnight; compare 3 departures with the SNCF website (sncf-connect) or the Transitous site.
- [ ] **Step 3:** Pixel (`io.github.datahearth.comaps.debug`): install `horaires-sncf` from the networks screen; record import time and native heap (`mem.sh`); Matabiau train station shows trains, Toulouse metro stations don't.
- [ ] **Step 4:** Report: Changed / Verified / Not verified; seal anything changed.
