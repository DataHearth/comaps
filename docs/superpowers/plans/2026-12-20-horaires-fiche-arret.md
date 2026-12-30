# Horaires de transport — plan 3 : prochains passages dans la fiche d'arrêt

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Quand l'utilisateur touche un arrêt, une gare ou une station sur la carte Android, la fiche affiche les prochains passages théoriques des réseaux installés, une rangée par ligne et direction, hors-ligne.

**Architecture:** Le cœur gagne deux briques pures dans `libs/timetable` : la conversion entre l'heure UTC et l'heure locale d'un réseau, et un « tableau des passages » qui fusionne les départs de plusieurs réseaux à un même arrêt. `TransitNetworksManager` (`libs/map`) charge en arrière-plan les fichiers `.cmtt` installés avec leur index d'arrêts et répond au tableau d'un objet de la carte. `Framework` construit cet objet depuis la fiche courante. Android l'expose par JNI et l'affiche dans une nouvelle section de la fiche, rafraîchie toutes les 30 secondes.

**Tech Stack:** C++23 (`libs/timetable`, `libs/map`, `indexer/ftypes_matcher`), JNI, Java (fragments de la fiche, `java.util.TimeZone`), tests `UNIT_TEST` et JUnit.

**Spec:** `docs/superpowers/specs/2026-12-20-horaires-transport-design.md`, sections « Rattacher un arrêt de la carte aux arrêts GTFS » et « Les prochains passages dans la fiche ».

Les plans 1 et 2 sont faits : `GetDepartures` (`libs/timetable/departures.hpp`), `StopLocator::FindNear` / `FindForMapObject` (`libs/timetable/stop_locator.hpp`) et le magasin des réseaux installés existent. Le temps réel est le plan 4 ; ce plan n'affiche que des horaires théoriques et n'en présente aucun comme du temps réel.

## Global Constraints

- Hors-ligne : construire le tableau ne fait aucune requête réseau.
- La logique (fuseau, fusion, rattachement, statuts) est dans le cœur ; Java ne fait que formater et afficher.
- Les heures GTFS sont comptées depuis « midi moins 12 h » du jour de service, dans le fuseau `agency_timezone` du réseau (`Timetable::Timezone()`). Les attentes se calculent en UTC, jamais par différence d'heures locales.
- Horaires périmés : aucune heure affichée pour ce réseau, un message qui le dit et un bouton de mise à jour.
- Rayons de rattachement, mesurés au plan 1 (`tools/timetable_tool/timetable_tool.cpp:182-184`) : gares et stations `FindNear` 150 m ; arrêts `FindForMapObject` 30 m tous noms, 150 m même nom.
- Objets concernés : types acceptés par `ftypes::IsRailwayStationChecker` (gares, et stations de métro par troncature à deux niveaux) ou par `ftypes::IsPublicTransportStopChecker`. Le nom comparé est le nom par défaut de l'objet (`StringUtf8Multilang::kDefaultCode`), comme dans `timetable_tool match`.
- Paquet Java `app.organicmaps.*`, textes en anglais et en français, aucun texte codé en dur.
- Style `docs/CPP_STYLE.md`, `docs/JAVA_STYLE.md` ; `clang-format -i` sur les fichiers C++ touchés. Commentaires seulement là où le code ne dit pas pourquoi.
- Commits : sujet d'une ligne `[transit] …` ou `[android] …`, sans `Signed-off-by` ; `jj describe -m "…"` puis `jj new`. Jamais `git`.
- Build et tests : `tools/unix/build_omim.sh -d -p ../transit-horaires-design-build <cible>` puis `../transit-horaires-design-build/omim-build-debug/<cible>`. Android, depuis `android/` : `./gradlew -Px64 assembleFdroidDebug`, `./gradlew -Px64 :app:lintFdroidDebug`, `./gradlew -Px64 :app:testFdroidDebugUnitTest`. Après une modification du C++ appelé par JNI, vérifier que la tâche `buildCMakeDebug[x86_64]` a bien relinké `liborganicmaps.so` avant d'installer.

## Review Focus

1. Nuit du passage à l'heure d'été (28 mars 2027, Europe/Paris) : un départ à 03:10 locale, demandé à 01:50 locale, attend 20 min et non 1 h 20. Test en tâche 1.
2. Course commencée la veille et notée 24:30 dans le GTFS : elle apparaît à 00:30 avec la bonne attente. Test en tâche 2.
3. Station desservie par deux réseaux (métro Tisséo et car liO à la gare routière de Toulouse) : les rangées des deux réseaux apparaissent ensemble, triées par prochain départ. Test en tâche 2.
4. Noms liO de la forme « COMMUNE - nom » (`TOULOUSE - Aqueduc (Caousou)`) face au nom de la carte (« Aqueduc ») : l'arrêt est rattaché. Test en tâche 3.
5. Réseau supprimé ou mis à jour pendant que la fiche est ouverte : le tableau suivant reflète le changement, et aucun accès ne vise un horaire libéré. Test en tâche 3.

---

## Structure des fichiers

| Fichier | Rôle |
|---|---|
| `libs/timetable/local_time.{hpp,cpp}` | Heure locale d'un réseau, conversion jour de service + heure GTFS → UTC |
| `libs/timetable/stop_board.{hpp,cpp}` | Tableau des passages multi-réseaux |
| `libs/timetable/timetable_tests/local_time_tests.cpp`, `stop_board_tests.cpp` | Tests |
| `libs/map/transit_networks_manager.{hpp,cpp}` | Chargement des horaires installés, `GetBoard` |
| `libs/map/framework.{hpp,cpp}` | Objet de la fiche courante → arrêt de la carte |
| `android/sdk/.../transit/StopBoard.java`, `TransitDepartures.java` | Modèle Java et appels natifs |
| `android/sdk/src/main/cpp/.../transit/TransitDepartures.cpp` | JNI, fuseau via `java.util.TimeZone` |
| `android/app/.../widget/placepage/sections/PlacePageTransitFragment.java` | Section de la fiche |
| `android/app/.../widget/placepage/sections/DepartureTimesFormatter.java` | Texte d'une rangée |
| `android/app/src/main/res/layout/place_page_transit_fragment.xml`, `item_transit_departure_row.xml` | Mise en page |

---

### Task 1: Heure locale d'un réseau

**Files:**
- Create: `libs/timetable/local_time.hpp`, `libs/timetable/local_time.cpp`, `libs/timetable/timetable_tests/local_time_tests.cpp`
- Modify: `libs/timetable/CMakeLists.txt`, `libs/timetable/timetable_tests/CMakeLists.txt`

**Interfaces:**
- Produces:

```cpp
namespace timetable
{
// Offset from UTC in seconds of |timezone| (an IANA id) at |utcSec|. Implementations return the offset of the
// device for an unknown or empty id.
using UtcOffsetFn = std::function<int32_t(std::string const & timezone, int64_t utcSec)>;

struct LocalInstant
{
  Date m_date;
  uint32_t m_secOfDay;
};

LocalInstant ToLocal(int64_t utcSec, std::string const & timezone, UtcOffsetFn const & offset);
// GTFS times count from noon minus 12 h of the service day, in the network's timezone.
int64_t ServiceTimeToUtc(Date serviceDate, uint32_t secOfServiceDay, std::string const & timezone,
                         UtcOffsetFn const & offset);
}  // namespace timetable
```

- [ ] **Step 1: Écrire les tests** avec un faux fuseau « Europe/Paris » : +3600 avant `2027-03-28T01:00:00Z`, +7200 après.
  - `LocalTime_ToLocal` : `2027-03-28T00:50:00Z` → date 2027-03-28, 6 600 s (01:50) ; `2026-12-20T23:30:00Z` → 2026-12-21, 1 800 s.
  - `LocalTime_ServiceTimeToUtc` : jour 2027-03-28, 03:10 (11 400 s) → `2027-03-28T01:10:00Z` ; d'où, demandé à `2027-03-28T00:50:00Z`, une attente de 1 200 s (Review Focus 1).
  - `LocalTime_AfterMidnight` : jour 2026-12-20, 24:30 (88 200 s) → `2026-12-20T23:30:00Z`.
- [ ] **Step 2: Lancer** `timetable_tests --filter='LocalTime.*'` : échec de compilation.
- [ ] **Step 3: Implémenter.** `ServiceTimeToUtc` prend le décalage à midi local du jour de service (`serviceDate` à 12:00 UTC moins le décalage à cet instant), soustrait 12 h et ajoute `secOfServiceDay`.
- [ ] **Step 4: Lancer** les tests : 3 passent ; puis tout `timetable_tests`.
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Convert between UTC and the local time of a network" && jj new`.

---

### Task 2: Tableau des passages multi-réseaux

**Files:**
- Create: `libs/timetable/stop_board.hpp`, `libs/timetable/stop_board.cpp`, `libs/timetable/timetable_tests/stop_board_tests.cpp`
- Modify: les deux `CMakeLists.txt`

**Interfaces:**
- Consumes: `GetDepartures`, `ToLocal`, `ServiceTimeToUtc`, `UtcOffsetFn`.
- Produces:

```cpp
namespace timetable
{
struct BoardSource
{
  std::string m_networkId, m_networkName;
  Timetable const * m_timetable;
  std::vector<StopIdx> m_stops;
};

struct BoardRow
{
  std::string m_networkId;
  Route m_route;
  std::string m_headsign;
  // UTC seconds, increasing.
  std::vector<int64_t> m_departures;
  // The departures are on the next service day: nothing more today on this network.
  bool m_nextDay = false;
};

struct ExpiredNetwork
{
  std::string m_networkId, m_networkName;
  Date m_validTo;
};

struct StopBoard
{
  enum class Status
  {
    NoNetwork,    // no source
    Ok,           // at least one row departs today
    NoMoreToday,  // every row is on the next day
    NoService,    // sources serve the stop, but neither today nor tomorrow
    Expired       // every source is expired
  };
  Status m_status = Status::NoNetwork;
  // Sorted by first departure.
  std::vector<BoardRow> m_rows;
  std::vector<ExpiredNetwork> m_expired;
};

std::string DebugPrint(StopBoard::Status status);

StopBoard BuildStopBoard(std::vector<BoardSource> const & sources, int64_t nowUtc, UtcOffsetFn const & offset,
                         size_t maxPerRow = 3);
}  // namespace timetable
```

- [ ] **Step 1: Écrire les tests**, avec des réseaux faits par `TimetableBuilder` sur le modèle de `departures_tests.cpp` (`EmptyNetwork()`), fuseau « Europe/Paris » et le faux décalage de la tâche 1.
  - `StopBoard_MergesNetworks` : réseau M (ligne A, départs 08:02 et 08:09) et réseau L (car 352, départ 08:05) au même arrêt ; à 08:00 locale, 2 rangées dans l'ordre A puis 352, `m_networkId` renseigné, statut `Ok` (Review Focus 3).
  - `StopBoard_AfterMidnight` : course du jour J notée 24:30 ; à J+1 00:20 locale, rangée avec un départ à `nowUtc + 600` (Review Focus 2).
  - `StopBoard_NextDay` : plus rien après 22:00 ; à 23:00 la rangée porte `m_nextDay`, statut `NoMoreToday`. Avec un second réseau qui part encore ce soir : statut `Ok`, seule la rangée du premier porte `m_nextDay`.
  - `StopBoard_Expired` : un réseau périmé et un valide → rangées du seul réseau valide, `m_expired` contient le périmé avec sa `m_validTo`, statut `Ok`. Périmé seul → aucune rangée, statut `Expired`.
  - `StopBoard_NoSource` : `{}` → `NoNetwork`. Source sans service aujourd'hui ni demain → `NoService`.
  - `StopBoard_TerminusOnly` : arrêt qui n'est que le terminus d'une ligne → aucune rangée pour elle.
- [ ] **Step 2: Lancer** `timetable_tests --filter='StopBoard.*'` : échec de compilation.
- [ ] **Step 3: Implémenter `BuildStopBoard`.** Pour chaque source : `ToLocal(nowUtc, tt.Timezone())`, `GetDepartures` ; `Expired` alimente `m_expired` ; chaque `DepartureRow` devient une `BoardRow` dont les heures passent par `ServiceTimeToUtc(d.m_serviceDate, d.m_scheduledSec)` ; `m_nextDay` vaut vrai quand le statut de la source est `NoMoreToday`. Les rangées sont triées par premier départ, puis le statut global se déduit des règles de l'interface.
- [ ] **Step 4: Lancer** les tests : 6 passent ; puis tout `timetable_tests`.
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Build a departure board across several networks" && jj new`.

---

### Task 3: Horaires installés chargés en mémoire et tableau d'un arrêt de la carte

**Files:**
- Modify: `libs/map/transit_networks_manager.{hpp,cpp}`, `libs/map/map_tests/transit_networks_manager_tests.cpp`, `libs/timetable/timetable_tests/name_match_tests.cpp`

**Interfaces:**
- Consumes: `LoadFromFile`, `StopLocator`, `BuildStopBoard`, `NetworkStore::TimetablePath`.
- Produces, dans `TransitNetworksManager` :

```cpp
struct MapStop
{
  ms::LatLon m_pos;
  std::string m_name;
  bool m_station = false;
  storage::CountryId m_map;
};

struct Board
{
  timetable::StopBoard m_board;
  // No installed network serves the stop, and the directory lists a not installed one for m_map.
  bool m_suggestInstall = false;
};

// Gui thread. Status NoNetwork while the installed timetables are still loading; the listener fires once they are.
Board GetBoard(MapStop const & stop, int64_t nowUtc, timetable::UtcOffsetFn const & offset) const;
```

- [ ] **Step 1: Écrire les tests** dans `transit_networks_manager_tests.cpp`, avec `Workspace::Feed` (arrêts `A` à 43.600, 1.440 et `B` à 43.605, 1.445, départ quotidien 08:00 de A) et un faux décalage fixe de +3600.
  - `TransitNetworksManager_BoardAtMapStop` : après installation de `tisseo` et attente du chargement, `GetBoard({{43.6001, 1.4401}, "A", false, "HG"}, <jour valide 06:00 UTC>)` rend une rangée de la ligne « 1 » avec un départ à 07:00 UTC. Un point à 2 km rend `NoNetwork` avec `m_suggestInstall` vrai (`lio` est listé pour `HG` et pas installé).
  - `TransitNetworksManager_BoardFollowsInstalledNetworks` : après `Remove("tisseo")` et le rechargement, le même arrêt rend `NoNetwork` ; un `Board` obtenu avant la suppression reste lisible (Review Focus 5).
  - Dans `name_match_tests.cpp`, `NameMatch_CommunePrefix` : `AreNamesCompatible("TOULOUSE - Aqueduc (Caousou)", "Aqueduc")` et `AreNamesCompatible("LODEVE - GRAND SOLEIL", "Grand Soleil")` sont vrais (Review Focus 4). Si l'un échoue, corriger la normalisation dans `name_match.cpp`, pas les données.
- [ ] **Step 2: Lancer** `map_tests --filter='TransitNetworksManager.*'` et `timetable_tests --filter='NameMatch.*'` : échec.
- [ ] **Step 3: Implémenter le chargement.** Un instantané immuable `std::shared_ptr<Loaded const>`, où `Loaded` contient par réseau installé : id, nom affiché, `Timetable`, `StopLocator`. Il est construit sur `m_thread` à la construction du gestionnaire et après chaque opération réussie qui change l'ensemble installé ou un fichier, puis remis au thread gui par `PostToGui`, suivi de `Notify()`. Un réseau dont l'id et `m_installedAt` n'ont pas changé reprend l'entrée de l'instantané précédent sans relire son fichier. Un fichier illisible est journalisé et ignoré. Journaliser une fois, en `LINFO`, le nombre de réseaux, d'arrêts et la durée du chargement.
- [ ] **Step 4: Implémenter `GetBoard`.** Rayons de la section « Global Constraints » ; une `BoardSource` par réseau dont la recherche trouve au moins un arrêt ; `m_suggestInstall` quand aucune source et `m_directory.ForMaps({m_map})` contient un réseau non installé.
- [ ] **Step 5: Lancer** les tests ciblés, puis tout `map_tests --filter='TransitNetworksManager.*'` et tout `timetable_tests`.
- [ ] **Step 6: Sceller.** `jj describe -m "[transit] Load installed timetables and answer the departure board of a map stop" && jj new`.

---

### Task 4: Arrêt de la fiche courante et pont JNI

**Files:**
- Modify: `libs/map/framework.{hpp,cpp}`
- Create: `android/sdk/src/main/java/app/organicmaps/sdk/transit/StopBoard.java`, `TransitDepartures.java`, `android/sdk/src/main/cpp/app/organicmaps/sdk/transit/TransitDepartures.cpp`
- Modify: `android/sdk/src/main/cpp/CMakeLists.txt`, `android/sdk/src/main/java/app/organicmaps/sdk/transit/TransitNetworks.java`, `android/sdk/src/main/cpp/app/organicmaps/sdk/transit/TransitNetworks.cpp`, `android/app/src/main/java/app/organicmaps/settings/TransitNetworksFragment.java`

**Interfaces:**
- Consumes: `TransitNetworksManager::GetBoard`, `MapStop`.
- Produces:
  - `std::optional<TransitNetworksManager::MapStop> Framework::GetPlacePageMapStop() const` : vide sans fiche, sans objet de carte, ou si aucun type de l'objet n'est accepté par les deux tests de type.
  - Java, paquet `app.organicmaps.sdk.transit` :

```java
public final class StopBoard
{
  public static final int STATUS_NO_NETWORK = 0, STATUS_OK = 1, STATUS_NO_MORE_TODAY = 2, STATUS_NO_SERVICE = 3,
                          STATUS_EXPIRED = 4;
  public record Row(String networkId, String shortName, String longName, int color, int textColor,
                    String headsign, long[] departuresUtcSec, boolean nextDay) {}
  public record Expired(String networkId, String networkName, int validToDays) {}
  public final int status;
  public final Row[] rows;
  public final Expired[] expired;
  public final boolean suggestInstall;
}

public final class TransitDepartures
{
  /// Null when the selected object is not a stop or a station.
  @Nullable public static native StopBoard nativeGetForSelection();
}
```

  - `TransitNetworks.addListener(Listener)` / `removeListener(Listener)` remplacent l'usage direct de `nativeSetListener`. Un seul écouteur natif est posé tant qu'il reste au moins un écouteur Java ; l'écran des réseaux et la fiche peuvent écouter en même temps.
- [ ] **Step 1: Implémenter `GetPlacePageMapStop`** dans `Framework`, avec `GetCountryId()` de la fiche pour `m_map`, le nom par défaut, la position `GetLatLon()`.
- [ ] **Step 2: Implémenter le JNI.** `nativeGetForSelection` appelle `GetBoard` avec `base::SecondsSinceEpoch()` et un `UtcOffsetFn` qui interroge `java.util.TimeZone.getTimeZone(id)`. Si le `getID()` rendu diffère de `id` (identifiant inconnu, Android rend alors « GMT »), il utilise `TimeZone.getDefault()`, puis `getOffset(utcSec * 1000) / 1000`. Constructeurs Java appelés par JNI marqués `@Keep`, comme `TransitNetwork`.
- [ ] **Step 3: Remplacer `nativeSetListener`** par `addListener` / `removeListener` dans `TransitNetworksFragment`.
- [ ] **Step 4: Construire** `./gradlew -Px64 assembleFdroidDebug` et `./gradlew -Px64 :app:lintFdroidDebug` : `BUILD SUCCESSFUL`, `0 errors`.
- [ ] **Step 5: Sceller.** `jj describe -m "[android] Bridge the departure board of the selected stop to Java" && jj new`.

---

### Task 5: Section « prochains passages » de la fiche

**Files:**
- Create: `android/app/src/main/java/app/organicmaps/widget/placepage/sections/PlacePageTransitFragment.java`, `DepartureTimesFormatter.java`, `android/app/src/main/res/layout/place_page_transit_fragment.xml`, `item_transit_departure_row.xml`, `android/app/src/test/java/app/organicmaps/widget/placepage/sections/DepartureTimesFormatterTest.java`
- Modify: `android/app/src/main/java/app/organicmaps/widget/placepage/PlacePageView.java`, `android/app/src/main/res/layout/place_page_details.xml`, `android/app/src/main/res/values/strings.xml`, `android/app/src/main/res/values-fr/strings.xml`

**Interfaces:**
- Consumes: `TransitDepartures.nativeGetForSelection`, `StopBoard`, `TransitNetworks.nativeUpdate`, `TransitNetworks.addListener`, `SettingsActivity.EXTRA_OPEN_TRANSIT_NETWORKS`, `SettingsActivity.EXTRA_TRANSIT_MAP`.
- Produces: `static String DepartureTimesFormatter.format(long[] departuresUtcSec, long nowUtcSec, boolean nextDay, String minutesUnit, String tomorrow, java.text.DateFormat clock)`. Les textes sont passés en paramètres pour que le test tourne sur la JVM sans `Resources`.

Rendu d'une rangée, de gauche à droite : pastille au nom court de la ligne (nom long si le court est vide) aux couleurs de la ligne, direction, heures. Règles du texte des heures :
- attente de moins d'une heure : minutes entières, arrondies vers le bas, séparées par « · » et suivies de « min » (« 2 · 9 · 16 min ») ;
- à partir d'une heure : heure d'horloge du téléphone (« 14:05 ») ;
- les deux se suivent dans l'ordre : « 9 · 16 min · 14:05 » ;
- `nextDay` : préfixe « Demain » / « Tomorrow » et heures d'horloge seulement ;
- un départ déjà passé au moment du rafraîchissement est omis.

Messages de la section, en tête des rangées :

| Cas | Texte fr | Action |
|---|---|---|
| `NO_MORE_TODAY` | Plus de passage aujourd'hui | — |
| `NO_SERVICE` | Aucun passage prévu aujourd'hui ni demain | — |
| chaque entrée de `expired` | Horaires de %1$s périmés depuis le %2$s | « Mettre à jour » → `nativeUpdate(networkId)` |
| `NO_NETWORK` et `suggestInstall` | `transit_networks_available` (existant) | « Voir » (`transit_networks_view`) → réglages ouverts sur la carte |

La section n'existe pas quand `nativeGetForSelection` rend null, ou `NO_NETWORK` sans `suggestInstall`.

- [ ] **Step 1: Écrire `DepartureTimesFormatterTest`** (JUnit, `now` = 00:00 UTC, horloge `HH:mm` en UTC injectée, textes « min » et « Tomorrow ») : `{now+120, now+540, now+960}` → « 2 · 9 · 16 min » ; `{now+540, now+4500}` → « 9 min · 01:15 » ; `{now+22320}` avec `nextDay` → « Tomorrow 06:12 » ; `{now-30, now+300}` → « 5 min ».
- [ ] **Step 2: Lancer** `./gradlew -Px64 :app:testFdroidDebugUnitTest --tests '*DepartureTimesFormatterTest'` : échec.
- [ ] **Step 3: Implémenter `DepartureTimesFormatter`** ; relancer le test : 4 passent.
- [ ] **Step 4: Implémenter la section** sur le modèle de `PlacePageChargeSocketsFragment` : observation de `PlacePageViewModel.getMapObject()`, nouvelle requête à chaque changement d'objet, toutes les 30 s par un `Handler` entre `onStart` et `onStop`, et à chaque appel de l'écouteur des réseaux. `PlacePageView.updateTransitView()` active la section par `updateViewFragment` selon la règle ci-dessus ; son conteneur se place dans `place_page_details.xml` au-dessus de celui des horaires d'ouverture. La couleur de texte de la pastille vient de `textColor` ; si `color` et `textColor` sont égaux, utiliser le texte blanc ou noir le plus contrasté.
- [ ] **Step 5: Construire, vérifier le code, lancer les tests Java** : `assembleFdroidDebug`, `:app:lintFdroidDebug` (`0 errors`), `:app:testFdroidDebugUnitTest`.
- [ ] **Step 6: Sceller.** `jj describe -m "[android] Show the next departures in the place page of a stop" && jj new`.

---

### Task 6: Vérification sur l'émulateur et sur le Pixel

Aucun fichier modifié, sauf correction d'un défaut trouvé, scellée dans sa propre révision.

- [ ] **Step 1: Émulateur.** Installer, télécharger la Haute-Garonne, installer Tisséo et liO, puis toucher :
  - la station de métro Jean Jaurès : rangées A et B dans les deux directions, triées par prochain départ ;
  - un arrêt de bus Tisséo : ses lignes seulement ;
  - le terminus Balma-Gramont : pas de rangée vers Balma-Gramont ;
  - la gare routière de Toulouse : rangées Tisséo et liO ensemble ;
  - un arrêt liO hors de Toulouse, choisi dans `stops.txt` ;
  - un arrêt d'une carte sans réseau installé mais listé par l'annuaire : message et « Voir » ;
  - un restaurant : pas de section.

  Laisser une fiche ouverte deux minutes : les minutes décroissent. Supprimer Tisséo depuis les réglages pendant qu'une fiche Tisséo est ouverte, revenir : la section se met à jour sans plantage. Relever la ligne de journal du chargement (réseaux, arrêts, durée). Comparer deux rangées à `timetable_tool departures` sur le même fichier `.cmtt` au même instant.
- [ ] **Step 2: Pixel**, avec l'accord du demandeur : construire `./gradlew -Parm64 -PappId=io.github.datahearth.comaps.debug assembleWebRelease`, installer sur `io.github.datahearth.comaps.debug` uniquement, refaire Jean Jaurès, la gare routière et un arrêt liO ; relever la durée du chargement et la mémoire de l'app (`dumpsys meminfo io.github.datahearth.comaps.debug`) avec Tisséo et liO installés. Allonger le délai de veille de l'écran pendant le test et remettre la valeur d'origine à la fin.
- [ ] **Step 3: Rapporter** au demandeur, au format Changed / Verified / Not verified, avec les chiffres de chargement et de mémoire.

## Ce que ce plan ne fait pas

- Pas de temps réel ni de marque visuelle de temps réel : plan 4.
- Pas de section sur iOS ni sur l'application de bureau ; le cœur (`GetBoard`) leur est prêt.
- Pas de rattachement par la `ref` OSM, absente des cartes ; pas d'arrêts GTFS touchables sur la carte.
- Pas de réglage des rayons sur un autre réseau que Tisséo et liO ; les valeurs mesurées au plan 1 s'appliquent partout.
- Pas d'attribution dans la fiche : elle est déjà dans l'écran des réseaux (catalogue et licence de chaque réseau).
