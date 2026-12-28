# Horaires de transport — plan 5 : itinéraire horodaté

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Le mode transports d'Android propose jusqu'à trois trajets avec leurs heures, calculés sur le téléphone à partir des horaires installés, et corrigés par le temps réel quand il y a du réseau.

**Architecture:** `libs/timetable` reçoit une recherche de type RAPTOR (`JourneySearch`), le choix des propositions et un planificateur (`PlanJourneys`) qui ne connaît la marche que par l'interface `WalkRouter` ; tout s'y teste sans carte. `libs/routing` donne les temps de marche vers tous les arrêts proches en une exploration. `libs/map` relie le tout : `TransitJourneys` calcule sur son propre fil, suit les flux et garde le trajet choisi ; `RoutingManager` l'essaie d'abord en mode transports et retombe sur le calcul actuel sans horaires. Android affiche.

**Tech Stack:** C++23, JNI, Java, tests `UNIT_TEST` et JUnit.

**Spec:** `docs/superpowers/specs/2026-12-24-itineraire-transport-design.md`

## Constats qui calent ce plan (2026-12-25)

- **Tisséo publie un temps de correspondance presque partout** : 9 753 lignes de type 2 dans `transfers.txt`, dont 9 682 à 180 s, et 3 830 lignes d'un arrêt vers lui-même. La règle « le temps publié l'emporte » y donne donc 3 minutes, pas une. 75 lignes de type 3 (interdit).
- **Tisséo met `timepoint` à 0 sur 1 211 554 passages sur 1 222 747**, alors que toutes les heures sont données : suivre cette colonne mettrait « ~ » partout. `timepoint` n'est donc pas lu : une heure présente dans le fichier est une heure publiée.
- **SNCF est le seul réseau NeTEx de l'annuaire** (478 réseaux), et son fichier du jour (586 Mo) ne contient aucun `ForBoarding`, `ForAlighting`, `ServiceLink` ni `posList`.
- **`CouldAddIntermediatePoint` et le mode d'ouverture des fiches** (`framework.cpp:739`, `:3783`) exigent `IsRoutingActive()`, faux quand aucun `Route` n'est dans la session (tâche 13).
- **`JavaUtcOffset`** (`TransitDepartures.cpp`) capture le `JNIEnv` du fil appelant : inutilisable depuis un autre fil. Les fils de `base/thread.cpp` sont déjà attachés à la JVM.
- **`df::GetColorConstant`** ne connaît que des couleurs nommées ; une couleur de ligne GTFS n'en a pas.
- **Cartes de test** : `~/.claude/workspaces/comaps/alertes-radars-maps/261105/France_Midi-Pyrenees_Haute-Garonne.mwm`, d'une autre session. La lire ou la copier, ne rien y écrire.

## Écarts à la conception, à valider

1. **Tracés NeTEx non lus.** Aucun fichier de l'annuaire n'en publie. Les trains SNCF sont dessinés en segments droits d'arrêt en arrêt. Les montées et descentes interdites NeTEx sont lues d'après la norme, sans fichier réel pour le vérifier.
2. **La marche se compare à la minute entière** (arrondie au-dessus), comme elle s'affiche. À la seconde, la recherche garderait des dizaines de trajets quasi identiques.
3. **« 4 transports au plus » vaut par tronçon** quand il y a des points intermédiaires.

## Global Constraints

- Limites, copiées de la spec : 4 transports ; marche 20 min à chaque bout, 40 si rien ; 10 min entre deux arrêts ; 1 min de marge ; fenêtre de 2 h étendue à 24 h ; estimation à vol d'oiseau +30 % ; trois reprises au plus ; 5 min de pénalité par correspondance, 1 min par minute de marche au-delà de 10 ; trois trajets ; « À pied » sous 30 min ou si plus rapide ; premiers trajets en moins de **2 s** sur le Pixel.
- Vitesse d'estimation : 5 km/h, celle du routeur piéton (`pedestrian_model.cpp`, valeur `eta`).
- Aucune liste d'exceptions par réseau ou par pays.
- Le départ et la destination ne quittent pas le téléphone, et n'apparaissent dans aucun journal. Rien n'est téléchargé panneau fermé.
- Aucun `CHECK` sur des données importées ou reçues. La fiche d'arrêt garde le même contenu : ses tests existants passent sans changer une assertion.
- Voiture, vélo, marche, règle et iOS inchangés. iOS n'installe aucun réseau et suit donc le chemin « sans horaires ».
- Textes en anglais et en français dans `values` et `values-fr`. Paquet Java `app.organicmaps.*`.
- `clang-format -i` sur les fichiers C++ touchés ; commentaires seulement là où le code ne dit pas pourquoi.
- Une révision par tâche, sujet d'une ligne, sans `Signed-off-by` : `jj describe -m "…"` puis `jj new`. Jamais `git`, sauf les sous-modules. Jamais `nix/`, `.envrc`, `CLAUDE.md`, `.claude/` dans une révision.
- Build bureau : `CPATH=<libx11-dev>/include:<xorgproto>/include tools/unix/build_omim.sh -d -n 8 -p ../transit-itineraire-build <cibles>`. Vérifier que `--list_tests` contient les nouveaux tests : un filtre vide affiche aussi « All tests passed ».
- Android, depuis `android/` : `./gradlew -Px64 assembleFdroidDebug`, `:app:testFdroidDebugUnitTest`, `:app:lintFdroidDebug`. Émulateur : en démarrer un à soi, ne pas toucher à ceux d'autres sessions.

## Review Focus

1. Passage de minuit et changement d'heure : à 00:20, une course de la veille notée 24:35 est proposée ; la nuit du changement d'heure, départs et arrivées restent justes. Tests en tâche 2.
2. Une course en dépasse une autre sur la même ligne (express, ou retard) : la plus tôt arrivée est trouvée. Test en tâche 2.
3. Départ et arrivée à deux pas, ou au même arrêt : la marche est proposée, pas un bus d'un arrêt, et rien ne plante. Test en tâche 10.
4. L'utilisateur change un point, l'heure ou le mode pendant un calcul : l'ancien résultat n'apparaît jamais. Test en tâche 12.
5. Un réseau est supprimé ou mis à jour pendant que ses trajets sont affichés : pas de plantage, la liste est refaite, le trajet figé garde ses heures. Test en tâche 12.

## Structure des fichiers

| Fichier | Rôle |
|---|---|
| `libs/routing/index_router.{hpp,cpp}` | `CalculateWalkTimes` |
| `libs/timetable/journey.hpp` | Types communs : `Journey`, `JourneyRide`, `JourneyWalk`, `JourneyTime` |
| `libs/timetable/stop_links.{hpp,cpp}` | Correspondances à pied entre arrêts |
| `libs/timetable/journey_search.{hpp,cpp}` | La recherche |
| `libs/timetable/journey_choice.{hpp,cpp}` | Tri et choix des trois propositions |
| `libs/timetable/journey_planner.{hpp,cpp}` | `WalkRouter`, `PlanJourneys` : accès, fenêtres, vérification, points intermédiaires |
| `libs/timetable/journey_check.{hpp,cpp}` | Revérification d'un trajet figé, perturbations |
| `libs/timetable/shape_simplifier.{hpp,cpp}` | Coupe et simplifie un tracé |
| `libs/timetable/timetable*.{hpp,cpp}`, importeurs, décodeurs | Format 2, heure d'arrivée en temps réel |
| `libs/timetable/timetable_tests_support/{journey_network,naive_journeys,fake_walk_router}.hpp` | Petits réseaux, contre-calcul, marche à vol d'oiseau |
| `libs/map/pedestrian_walk_router.{hpp,cpp}` | `WalkRouter` sur un `IndexRouter` piéton |
| `libs/map/transit_journeys.{hpp,cpp}` | Fil de calcul, état, minute, trajet figé, flux suivis |
| `libs/map/transit/journey_display.{hpp,cpp}` | Dessin d'un trajet |
| `android/sdk/.../transit/TransitJourneys.java`, `JourneysView.java`, `TransitJourneys.cpp` | Modèle Java et JNI |
| `android/app/.../routing/JourneysPanelController.java`, `JourneyFormatter.java`, `JourneyTimeDialog.java` | Panneau |

---

# Livraison 1 — Mesurer (rien de visible)

### Task 1: Temps de marche vers tous les arrêts proches

**Files:**
- Modify: `libs/routing/index_router.{hpp,cpp}`
- Test: `libs/routing/routing_integration_tests/walk_times_tests.cpp` (créer, ajouter au `CMakeLists.txt`)

**Interfaces — Produces** (membre public d'`IndexRouter`) :

```cpp
enum class WalkDirection : uint8_t { FromPoint, ToPoint };
// Walking seconds between |point| and each of |stops|, in the same order; nullopt when it takes more than |maxSec| or
// when no loaded map covers the stop. One wave for all the stops.
std::vector<std::optional<uint32_t>> CalculateWalkTimes(m2::PointD const & point, std::vector<m2::PointD> const & stops,
                                                        uint32_t maxSec, WalkDirection direction,
                                                        base::Cancellable const & cancellable);
```

- [ ] **Step 1: Écrire les tests**, sur la carte de Haute-Garonne, depuis le Capitole (43.6045, 1.4440), vers une grille de 49 points (pas de 0,003°) :
  - `WalkTimes_MatchThePedestrianRoute` : pour chaque point atteint, écart avec `CalculateRoute(...).GetTotalTimeSec()` d'au plus 30 s ou 10 %, le plus grand des deux.
  - `WalkTimes_ToPointIsTheReverseRoute` : même comparaison, `ToPoint` contre l'itinéraire du point vers le Capitole.
  - `WalkTimes_StopsBeyondTheLimit` : avec `maxSec` = 300, tout point rendu est à 300 s ou moins ; un point à 3 km rend `nullopt`.
  - `WalkTimes_Cancelled` : objet déjà annulé → que des `nullopt`, sans exception.
- [ ] **Step 2: Lancer** `routing_integration_tests --filter='WalkTimes.*'` avec un dossier de données pointant sur une copie de la carte (options exactes : `--help`) → échec de compilation.
- [ ] **Step 3: Implémenter** avec `AStarAlgorithm::PropagateWave` sur le `WorldGraph` de l'appel, depuis la fausse extrémité de `point`. La vague avance sur le poids, comme l'itinéraire ; le temps rendu est l'ETA accumulée le long des parents (`IndexGraphStarter::CalculateETA`), et un sommet dont l'ETA dépasse `maxSec` n'est pas étendu. Chaque arrêt est accroché à son segment piéton le plus proche (`FindClosestEdges`, rayon `FeaturesRoadGraph::kClosestEdgesRadiusM`), avec la part du segment et le bout hors route. `ToPoint` : même vague sur un graphe qui échange arêtes entrantes et sortantes.
- [ ] **Step 4: Lancer** → les 4 tests passent, plus `--filter='.*Pedestrian.*'` sans nouvel échec par rapport à la révision parente.
- [ ] **Step 5: Mesurer** en `RelWithDebInfo` : durée d'un appel à 20 min et à 40 min vers tous les arrêts Tisséo du disque, 10 répétitions, médiane. Noter pour la tâche 3.
- [ ] **Step 6: Sceller.** `[routing] Compute walking times to many points at once`

### Task 2: La recherche

**Files:**
- Create: `libs/timetable/journey.hpp`, `stop_links.{hpp,cpp}`, `journey_search.{hpp,cpp}`, `timetable_tests_support/journey_network.hpp`
- Test: `libs/timetable/timetable_tests/stop_links_tests.cpp`, `journey_search_tests.cpp`

**Interfaces — Produces:**

```cpp
struct StopRef { uint32_t m_network; StopIdx m_stop; auto operator<=>(StopRef const &) const = default; };
struct StopWalk { StopRef m_stop; uint32_t m_walkSec; };
struct JourneyTime { enum class Kind : uint8_t { DepartAt, ArriveBy }; Kind m_kind; int64_t m_utc; };

struct JourneyRide
{
  uint32_t m_network;
  Date m_serviceDate;
  PatternIdx m_pattern;
  uint32_t m_tripInPattern, m_boardPos, m_alightPos;
  // Estimated when the matching m_realtime* holds, else scheduled.
  int64_t m_departureUtc, m_arrivalUtc;
  int64_t m_scheduledDepartureUtc, m_scheduledArrivalUtc;
  bool m_realtimeDeparture = false, m_realtimeArrival = false;
  // The operator did not publish the time.
  bool m_approximateDeparture = false, m_approximateArrival = false;
};
struct JourneyWalk
{
  uint32_t m_sec = 0;
  double m_distanceM = 0;
  bool m_estimated = true;
  std::vector<ms::LatLon> m_path;
  std::vector<size_t> m_vias;  // Intermediate points crossed on foot.
};
struct Journey
{
  std::vector<JourneyWalk> m_walks;  // Before the first ride, between rides, after the last: one more than m_rides.
  std::vector<JourneyRide> m_rides;
  int64_t m_departureUtc = 0, m_arrivalUtc = 0;
  uint32_t WalkMinutes() const;  // Total, rounded up.
};

struct StopLink { StopRef m_to; uint32_t m_walkSec; uint32_t m_connectionSec; };  // Connection: walk plus margin.
// Real walking times found since: they replace the estimate. nullopt: no longer a link.
using WalkOverrides = std::map<std::pair<StopRef, StopRef>, std::optional<uint32_t>>;
class StopLinks
{
public:
  explicit StopLinks(std::vector<Timetable const *> const & timetables);
  std::span<StopLink const> From(StopRef stop) const;
  uint32_t SameStopSec(StopRef stop) const;
};

struct JourneySource { std::string m_networkId; Timetable const * m_timetable; RealtimeLookup const * m_realtime = nullptr; };
class JourneySearch  // Keeps the trips of each service day between two Run.
{
public:
  JourneySearch(std::vector<JourneySource> sources, StopLinks const & links, UtcOffsetFn offset,
                base::Cancellable const & cancellable);
  // The non-dominated journeys that leave in [fromUtc, toUtc) and arrive at |arriveByUtc| at the latest.
  std::vector<Journey> Run(std::vector<StopWalk> const & access, std::vector<StopWalk> const & egress, int64_t fromUtc,
                           int64_t toUtc, std::optional<int64_t> arriveByUtc = {}, WalkOverrides const & overrides = {});
};
```

**Algorithme.** Les départs possibles de la fenêtre sont traités du plus tard au plus tôt ; les étiquettes (heure d'arrivée, minutes de marche) de chaque arrêt et de chaque nombre de transports sont gardées d'un départ au suivant, si bien qu'un départ plus tôt n'apporte une étiquette que s'il fait mieux qu'un départ plus tard. Un trajet en domine un autre s'il part au même moment ou plus tard, arrive au même moment ou plus tôt, sans plus de transports ni plus de minutes de marche. « Arriver avant » est la même recherche, bornée par l'heure d'arrivée : pas de seconde recherche à l'envers. Les courses d'un jour sont rangées par parcours en files où aucune n'en dépasse une autre, sur les heures estimées. Heures en UTC par `ServiceTimeToUtc` ; jours de service de la veille du début au jour de fin.

- [ ] **Step 1: Fabriquer le réseau d'essai** (`journey_network.hpp`), fuseau fixe UTC+1, service les 14 au 18 décembre 2026 : arrêts A (43.6000, 1.4400), B (43.6100, 1.4400), C (43.6100, 1.4410), D (43.6200, 1.4410) ; ligne 1 A→B départ 08:00, arrivée 08:10 ; ligne 2 C→D départs 08:12:00 et 08:13:00, 10 min de trajet. Accès : A à 120 s ; sortie : D à 180 s. B et C sont à 80,6 m, soit 76 s de marche estimée et 136 s de correspondance.
- [ ] **Step 2: Écrire les tests** de `StopLinks` : `From(B)` contient C avec 76 et 136 ; `SameStopSec(B)` = 60 ; deux arrêts à 700 m : aucun lien ; deux arrêts de réseaux différents à 80 m : lien ; un arrêt que rien ne dessert n'est jamais une cible.
- [ ] **Step 3: Écrire les tests** de `JourneySearch` :
  - `JourneySearch_Direct` : A→B, départ 07:57:00 (120 s de marche, 60 s de marge), arrivée 08:10:00 plus la sortie.
  - `JourneySearch_TransferNeedsTheMargin` : A→D prend la course de **08:13:00**, pas celle de 08:12:00 ; arrivée 08:26:00 ; deux transports.
  - `JourneySearch_AcrossNetworks` : ligne 2 dans un second réseau, même résultat.
  - `JourneySearch_TwoTransfersAndFourRidesAtMost` : chaîne de cinq lignes ; quatre transports trouvés, cinq jamais.
  - `JourneySearch_KeepsLessWalking` : un trajet qui arrive 5 min plus tard mais marche 9 min de moins est rendu avec l'autre ; à marche égale il ne l'est pas.
  - `JourneySearch_OvertakingTrip` : deux courses du même parcours, celle partie à 08:05 arrive avant celle de 08:00 : la première arrivée est proposée.
  - `JourneySearch_AfterMidnight` : à 00:20, la course de la veille notée 24:35 est proposée, jour de service de la veille.
  - `JourneySearch_ClockChange` : décalage qui passe de 3600 à 7200 au milieu de la nuit ; départ et arrivée UTC exacts des deux côtés.
  - `JourneySearch_NoServiceDay` : le samedi 19, rien ; `JourneySearch_NoPickup` : montée interdite jamais utilisée.
  - `JourneySearch_ArriveBy` : arrivée limite 08:26:00 → ce trajet ; 08:25:59 → rien.
  - `JourneySearch_LoopPattern` : parcours A-B-A-D : descente au bon passage.
  - `JourneySearch_DelayBreaksAndMakesTransfers` (`FakeRealtimeLookup`) : ligne 1 retardée de 3 min → 08:13 manqué, rien d'autre ; ligne 2 de 08:12 retardée de 30 s → prise à 08:12:30, arrivée 08:25:30.
  - `JourneySearch_CancelledAndDeletedTrips` : jamais utilisées ; un arrêt sauté n'est ni une montée ni une descente, la course continue.
  - `JourneySearch_Overrides` : B→C forcé à 200 s → 08:13 manqué ; à `nullopt` → plus de lien.
  - `JourneySearch_Cancellable` : annulé → liste vide.
- [ ] **Step 4: Lancer** `timetable_tests --filter='(StopLinks|JourneySearch).*'` → échec de compilation.
- [ ] **Step 5: Implémenter.** `StopLinks` compte `ceil(distance × 1,3 ÷ (5000 ÷ 3600))` secondes, garde un lien jusqu'à 600 s, ajoute 60 s de marge. À égalité complète, le trajet de plus petit (réseau, parcours, course) reste : résultat stable d'un calcul à l'autre.
- [ ] **Step 6: Lancer** toute la suite `timetable_tests` → « All tests passed ». Contre-épreuve : retirer la marge → `TransferNeedsTheMargin` échoue ; ranger toutes les courses d'un parcours dans une seule file → `OvertakingTrip` échoue ; remettre.
- [ ] **Step 7: Sceller.** `[transit] Search journeys in the installed timetables`

### Task 3: Contre-calcul et porte de mesure

**Files:**
- Create: `libs/timetable/timetable_tests_support/naive_journeys.hpp`
- Modify: `tools/timetable_tool/timetable_tool.cpp`
- Test: `libs/timetable/timetable_tests/journey_search_tests.cpp`

**Interfaces — Produces:** `std::vector<Journey> NaiveJourneys(...)`, mêmes paramètres que `JourneySearch::Run` plus les sources et les liens. Pour chaque départ, il parcourt toutes les courses à chaque tour, sans rien garder d'un départ à l'autre, sans files ni élagage. Il ne partage aucun code avec la recherche hors `StopLinks` et `ServiceTimeToUtc`. Commandes : `timetable_tool journeys <a.cmtt>[,<b.cmtt>…] <lat> <lon> <lat> <lon> <YYYY-MM-DDTHH:MM:SSZ> [arrive]` (trajets et durée) et `timetable_tool journeys-check <file.cmtt> <couples> <graine> <instant>`.

- [ ] **Step 1: Écrire le test** `JourneySearch_MatchesTheNaiveOne` : 50 réseaux au hasard à graine fixe (12 arrêts, 8 lignes, 60 courses) ; mêmes ensembles (départ, arrivée, transports, minutes de marche).
- [ ] **Step 2: Lancer** → échec de compilation, puis implémenter ; corriger la recherche, jamais le contre-calcul, sauf erreur démontrée dans celui-ci.
- [ ] **Step 3: Contre-calcul réel.** Importer Tisséo (déjà dans `scratchpad/dl/tisseo`), puis `journeys-check` sur **200 couples** à 08:00 un jour ouvré et 50 à 23:30, répartis sur les cœurs : `0 difference`.
- [ ] **Step 4: Mesurer au bureau**, en `RelWithDebInfo`, Tisséo + liO + SNCF chargés, 20 couples toulousains : médiane et pire cas de la construction des jours, de la recherche sur 2 h et sur 24 h, et de `StopLinks`.
- [ ] **Step 5: Mesurer sur le Pixel**, avec l'accord du demandeur et son téléphone branché. Build : `./gradlew -Parm64 -PappId=io.github.datahearth.comaps.debug assembleWebRelease`. Une révision jetable, jamais livrée, lance au premier `nativeBuildRoute` en mode transports les tâches 1 et 2 sur les réseaux installés et écrit les durées dans le journal.
- [ ] **Step 6: Porte.** Budget sur le Pixel : 0,7 s de marche aux deux bouts, 0,8 s de recherche, 0,5 s de vérification. Au-delà, dans cet ordre, en remesurant : élaguer par la meilleure arrivée déjà connue ; réduire les départs traités quand trois trajets sont acquis ; afficher les premiers trajets avant la fin. Si le budget n'est toujours pas tenu, **s'arrêter et rapporter les chiffres au demandeur** : changer une limite de la spec est sa décision. Sans téléphone, poursuivre la livraison 2 et garder la porte ouverte avant la livraison 4.
- [ ] **Step 7: Sceller** (sans la révision jetable). `[transit] Check the journey search against a naive one`

---

# Livraison 2 — Garder ce qui manque dans les horaires

### Task 4: Format 2 du fichier d'horaires

**Files:**
- Modify: `libs/timetable/timetable.{hpp,cpp}`, `timetable_builder.{hpp,cpp}`, `timetable_serdes.{hpp,cpp}`, `network_store.{hpp,cpp}`
- Test: `timetable_serdes_tests.cpp`, `timetable_builder_tests.cpp`, `network_store_tests.cpp`

**Interfaces — Produces:**

```cpp
struct PatternStop { StopIdx m_stop; bool m_noPickup; bool m_noDropOff = false; bool m_phonePickup = false; bool m_phoneDropOff = false; };
struct ProfileStep { uint32_t m_travelSec, m_dwellSec; bool m_approximate = false; };
struct StopTime { StopIdx m_stop; uint32_t m_arrivalSec, m_departureSec; bool m_noPickup; bool m_noDropOff = false;
                  bool m_phonePickup = false; bool m_phoneDropOff = false; bool m_approximate = false; };
inline constexpr uint32_t kForbiddenTransfer = std::numeric_limits<uint32_t>::max();
struct PublishedTransfer { StopIdx m_from, m_to; uint32_t m_minSec; };
// Timetable
std::span<PublishedTransfer const> Transfers() const;                // Sorted by (from, to).
std::vector<ms::LatLon> ShapeBetween(PatternIdx pattern, uint32_t fromPos, uint32_t toPos) const;  // Empty: no shape.
// TimetableBuilder
void AddTransfer(StopIdx from, StopIdx to, uint32_t minSec);
// |stopPoints|: index in |points| of each stop of the pattern, not decreasing. The first shape of a pattern stays.
void SetPatternShape(PatternIdx pattern, std::vector<ms::LatLon> const & points, std::vector<uint32_t> const & stopPoints);
PatternIdx AddTrip(...);                                             // Same parameters; now returns the pattern.
// InstalledNetwork
uint32_t m_formatVersion = 1;                                        // Absent from an older manifest.
```

- [ ] **Step 1: Fabriquer l'ancien fichier avant tout changement** : sérialiser `ImportMiniFeed()` avec le code actuel et coller les octets dans `timetable_serdes_tests.cpp` (`kVersion1File`).
- [ ] **Step 2: Écrire les tests** : `TimetableSerdes_ReadsVersion1` (`Ok`, mêmes arrêts, courses et heures, nouveaux champs à leur défaut) ; aller-retour du format 2 avec chaque champ, deux transferts dont un interdit, un tracé de 5 points à 1e-6° près ; tracé dont un index dépasse ou décroît → `Corrupted` ; version 3 → `UnsupportedVersion` ; `NetworkStore_ReimportsAnOlderFormat` : signature inchangée et format 1 → `Update` retélécharge et rend `Ok`, puis `UpToDate` la fois suivante.
- [ ] **Step 3: Lancer** → échecs. **Implémenter** : `kTimetableFormatVersion = 2`, lecture de 1 et 2 ; marques d'un arrêt en bits du même entier (bit 0 inchangé) ; points en entiers 1e-6°, écarts successifs ; un tracé partagé n'est stocké qu'une fois.
- [ ] **Step 4: Lancer** `timetable_tests` et `map_tests --filter='Transit.*'` → verts. Contre-épreuve : forcer la lecture en version 2 seule → `ReadsVersion1` échoue ; remettre.
- [ ] **Step 5: Sceller.** `[transit] Store drop-offs, transfers and shapes in timetable files`

### Task 5: Importer restrictions, correspondances et heures non publiées

**Files:**
- Modify: `libs/timetable/gtfs_importer.cpp`, `netex_importer.cpp`
- Test: `gtfs_importer_tests.cpp`, `netex_importer_tests.cpp`, `departures_tests.cpp`

**Interfaces — Consumes:** tâche 4. **Produces:** un `Timetable` rempli.

Règles : `pickup_type` et `drop_off_type` 1 → interdit, 2 → par téléphone, 0, 3 et autres → ordinaire. `m_approximate` : heure interpolée par `FillTimes`, ou toute la course quand elle vient d'une fréquence dont `exact_times` n'est pas `1`. `transfers.txt` : type 2 avec `min_transfer_time` → `AddTransfer` ; type 3 → `kForbiddenTransfer` ; autres types et lignes nommant une course ou une ligne ignorés. Une ligne sur une gare vaut pour tous ses arrêts ; la ligne la plus précise l'emporte. NeTEx : `ForBoarding` et `ForAlighting` à `false` dans `StopPointInJourneyPattern`.

- [ ] **Step 1: Écrire les tests** : un par règle ci-dessus, valeurs exactes ; `RawStopTime` reste à 20 octets ; `Departures_PhonePickupStillShown` : la fiche montre encore un passage à réserver ; mêmes départs affichés avec et sans les nouvelles colonnes.
- [ ] **Step 2: Lancer** → échecs ; **implémenter** ; relancer → verts.
- [ ] **Step 3: Fichiers réels.** Réimporter les 12 réseaux de la spec ; compter les descentes interdites **sur le fichier brut** avec un script et comparer au compte importé, au nombre de passages écartés près. Les fichiers ont pu changer depuis la spec : c'est l'égalité brut/importé qui compte, et tout écart avec les chiffres de la spec est rapporté.
- [ ] **Step 4: Sceller.** `[transit] Import drop-off rules, transfer times and unpublished times`

### Task 6: Importer les tracés

**Files:**
- Create: `libs/timetable/shape_simplifier.{hpp,cpp}`
- Modify: `libs/timetable/gtfs_importer.cpp`
- Test: `libs/timetable/timetable_tests/shape_simplifier_tests.cpp`, `gtfs_importer_tests.cpp`

**Interfaces — Produces:**

```cpp
struct FittedShape { std::vector<ms::LatLon> m_points; std::vector<uint32_t> m_stopPoints; };
// Cuts |shape| at the projection of each stop, in order, then simplifies each piece to |toleranceM|. nullopt when a
// stop is further than 500 m from the shape: the pattern is then drawn straight.
std::optional<FittedShape> FitShape(std::span<ms::LatLon const> shape, std::span<ms::LatLon const> stops,
                                    double toleranceM = 5.0);
```

- [ ] **Step 1: Écrire les tests** : ligne droite de 100 points → 2 points par tronçon ; un écart de 4 m disparaît, un de 6 m reste ; aller-retour sur la même rue (12 arrêts, 6 à l'aller, 6 au retour) : index croissants et bons côtés ; boucle ; arrêt à 600 m → `nullopt` ; tracé d'un point → `nullopt` ; `shapes.txt` non trié par séquence ; absent → import réussi sans tracé.
- [ ] **Step 2: Lancer** → échecs ; **implémenter** : l'ordre des projections se choisit en minimisant la somme des distances sous contrainte d'ordre, pas de proche en proche (l'aller-retour le met en défaut). `shapes.txt` n'est lu que pour les tracés nommés par une course gardée.
- [ ] **Step 3: Mesurer** l'import de Tisséo avant et après : fichier, durée, mémoire de crête. Attendu : environ 60 Ko de tracés en plus. Au-delà de 150 Ko ou de 30 % de mémoire de crête, chercher la cause avant de continuer.
- [ ] **Step 4: Sceller.** `[transit] Import simplified route shapes`

### Task 7: L'heure d'arrivée en temps réel

**Files:**
- Modify: `libs/timetable/realtime.hpp`, `gtfs_rt_decoder.cpp`, `siri_decoder.cpp`, `departures.hpp`, `realtime_matcher.cpp`
- Test: `gtfs_rt_decoder_tests.cpp`, `siri_decoder_tests.cpp`, `realtime_matcher_tests.cpp`

**Interfaces — Produces:** `RtStopUpdate` gagne `m_arrivalAimedUtc`, `m_arrivalExpectedUtc`, `std::optional<int32_t> m_arrivalDelaySec` ; `RtPassage` gagne en dernier `int32_t m_arrivalDelaySec = 0`. Les champs actuels ne changent pas de sens.

- [ ] **Step 1: Écrire les tests** : arrivée +120 s et départ +300 s au même arrêt → les deux gardés, en GTFS-RT, SIRI XML et SIRI JSON ; départ seul → l'arrivée prend le retard du départ ; arrivée seule → comme aujourd'hui pour le départ ; arrêt sans mise à jour → le dernier retard connu vaut pour les deux.
- [ ] **Step 2: Lancer** → échecs ; **implémenter** ; relancer toute la suite → verte, tests de la fiche d'arrêt inchangés.
- [ ] **Step 3: Vérifier sur les 270 flux** de `scratchpad/rt` avec `rt-dump` : mêmes comptes qu'avant.
- [ ] **Step 4: Sceller.** `[transit] Keep real-time arrivals apart from departures`

### Task 8: La recherche applique ces règles

**Files:**
- Modify: `libs/timetable/stop_links.cpp`, `journey_search.cpp`, `timetable_tests_support/naive_journeys.hpp`
- Test: `stop_links_tests.cpp`, `journey_search_tests.cpp`

- [ ] **Step 1: Écrire les tests** : descente interdite → on descend à l'arrêt suivant ou pas du tout ; passage par téléphone jamais utilisé, à la montée comme à la descente ; temps publié B→C de 60 s → 08:12:00 pris (arrivée 08:10, 76 s ignorées, aucune marge ajoutée) ; de 240 s → 08:13 manqué ; interdit → aucun lien ; publié pour un couple à 900 m → lien ; même arrêt publié à 180 s → `SameStopSec` = 180 ; une substitution (`WalkOverrides`) ne remplace jamais un temps publié ; arrivée en retard de 3 min et départ à l'heure au même arrêt → la correspondance se juge sur l'arrivée ; heures approximatives portées jusqu'au `JourneyRide`.
- [ ] **Step 2: Lancer** → échecs ; **implémenter** dans la recherche et le contre-calcul ; relancer → verts.
- [ ] **Step 3:** `journeys-check` sur 200 couples, Tisséo réimporté au format 2 : `0 difference`.
- [ ] **Step 4: Sceller.** `[transit] Honour drop-off rules and transfer times in journeys`

---

# Livraison 3 — Construire les propositions

### Task 9: Choisir les trois trajets

**Files:**
- Create: `libs/timetable/journey_choice.{hpp,cpp}`
- Test: `libs/timetable/timetable_tests/journey_choice_tests.cpp`

**Interfaces — Produces:** `std::vector<Journey> ChooseJourneys(std::vector<Journey> candidates, JourneyTime::Kind kind, std::vector<JourneySource> const & sources, size_t count = 3);`

Note en secondes, la plus basse d'abord : `arrivée + 300 × (transports − 1) + 60 × max(0, minutes de marche − 10)` ; en « arriver avant », `−départ` remplace `arrivée`. Même proposition : même suite (réseau, ligne, arrêt de montée, arrêt de descente).

- [ ] **Step 1: Écrire les tests** : candidat dominé écarté ; arrivée la plus tôt toujours présente, même mal notée ; 08:30 avec une correspondance contre 08:34 direct → le direct passe devant pour la deuxième place ; 14 min de marche coûtent 240 s ; quatre passages du même métro et deux autres trajets → les trois différents ; un seul trajet possible → ses trois passages ; tri par heure de départ ; « arriver avant » → départ le plus tardif présent ; liste vide → vide.
- [ ] **Step 2: Lancer** → échec ; **implémenter** ; relancer → vert.
- [ ] **Step 3: Sceller.** `[transit] Choose which journeys to offer`

### Task 10: Le planificateur

**Files:**
- Create: `libs/timetable/journey_planner.{hpp,cpp}`, `timetable_tests_support/fake_walk_router.hpp`
- Test: `libs/timetable/timetable_tests/journey_planner_tests.cpp`

**Interfaces — Produces:**

```cpp
class WalkRouter
{
public:
  enum class Direction : uint8_t { FromPoint, ToPoint };
  struct Path { uint32_t m_sec; double m_distanceM; std::vector<ms::LatLon> m_points; };
  virtual ~WalkRouter() = default;
  virtual std::vector<std::optional<uint32_t>> WalkTimes(ms::LatLon const & point, std::vector<ms::LatLon> const & stops,
                                                         uint32_t maxSec, Direction direction,
                                                         base::Cancellable const & cancellable) = 0;
  // nullopt when no loaded map covers the way.
  virtual std::optional<Path> Route(ms::LatLon const & from, ms::LatLon const & to, base::Cancellable const & cancellable) = 0;
};
struct PlanNetwork { JourneySource m_source; StopLocator const * m_locator; std::string m_name; };
struct PlanRequest { std::vector<ms::LatLon> m_points; JourneyTime m_time; };  // At least two points.
struct PlanResult
{
  enum class Status : uint8_t { Ok, NoTimetable, NoJourney, Cancelled };
  Status m_status = Status::NoTimetable;
  std::vector<Journey> m_journeys;               // Every walk routed, or estimated outside the maps.
  std::optional<WalkRouter::Path> m_walkOnly;
  std::vector<ExpiredNetwork> m_expired;
};
PlanResult PlanJourneys(PlanRequest const & request, std::vector<PlanNetwork> const & networks, StopLinks const & links,
                        WalkRouter & walk, UtcOffsetFn const & offset, base::Cancellable const & cancellable);
```

Règles : fenêtres successives de 2 h, 6 h puis 16 h (24 h en tout), arrêt dès trois trajets ; en « arriver avant », les mêmes en remontant. Un réseau dont la validité finit avant la date demandée est ignoré, et listé dans `m_expired` s'il a un arrêt dans le rayon d'accès. `NoTimetable` seulement si le départ ou l'arrivée finale n'a aucun arrêt à 40 min ; un premier tri à vol d'oiseau (3 334 m) le dit sans carte quand rien n'est proche. Tronçon intermédiaire sans arrêt : à pied s'il fait 40 min ou moins. `Route` recalcule chaque marche des trajets choisis ; un trajet est remplacé en relançant la recherche avec la vraie durée, trois fois au plus. « À pied » n'est calculé que si le vol d'oiseau à 5 km/h passe sous 30 min ou sous la première arrivée.

- [ ] **Step 1: Écrire les tests** avec `FakeWalkRouter` (vol d'oiseau à 5 km/h, durées forçables par couple, compteur d'appels) :
  - accès à 18 min trouvé ; à 25 min trouvé au second essai ; à 45 min → `NoTimetable`.
  - vraie marche B→C de 200 s → le trajet passe à la course suivante, correcte à l'arrivée ; quatre marches fausses de suite → le trajet n'est pas montré.
  - `Route` absent pour une correspondance → trajet gardé, `m_estimated` vrai, chemin droit.
  - deux trajets dans les 2 h, un troisième à 5 h → trois ; premier départ à 20 h → `Ok` ; rien en 24 h → `NoJourney`.
  - réseau périmé la veille → ignoré et listé ; loin du départ et de l'arrivée → pas listé.
  - un point intermédiaire : le second tronçon part après l'arrivée du premier, `m_vias` = {0}, marches jointes ; en « arriver avant », l'heure limite tient pour l'arrivée finale.
  - départ et arrivée à 90 m, au même arrêt → `m_walkOnly` présent, aucun trajet qui arrive après la marche sans marcher moins ; départ égal à l'arrivée → pas de plantage.
  - marche de 25 min → `m_walkOnly` ; de 50 min plus lente que le premier trajet → absent, et `Route` pas appelé pour elle.
  - annulé en cours → `Cancelled`.
- [ ] **Step 2: Lancer** → échec ; **implémenter** ; relancer → vert.
- [ ] **Step 3: Sceller.** `[transit] Plan door-to-door journeys`

### Task 11: Revérifier un trajet figé, et ses perturbations

**Files:**
- Create: `libs/timetable/journey_check.{hpp,cpp}`
- Modify: `libs/timetable/realtime_matcher.{hpp,cpp}`
- Test: `libs/timetable/timetable_tests/journey_check_tests.cpp`, `realtime_matcher_tests.cpp`

**Interfaces — Produces:**

```cpp
enum class JourneyBreak : uint8_t { None, MissedConnection, Cancelled };
// Refreshes the times and marks of |journey|, and says whether it still holds. Cancelled wins over MissedConnection.
JourneyBreak RecheckJourney(Journey & journey, std::vector<JourneySource> const & sources, StopLinks const & links);
// NetworkRealtime: like Alerts, for the given lines instead of all those that call at |stops|.
std::vector<BoardAlert> AlertsFor(std::vector<StopIdx> const & stops, std::vector<RouteIdx> const & routes,
                                  std::vector<BoardTrip> const & shown, std::string_view lang) const;
```

- [ ] **Step 1: Écrire les tests** : retard de 2 min sans conséquence → heures mises à jour, `None` ; retard de 5 min à l'arrivée → `MissedConnection` ; course annulée, supprimée, ou arrêt de montée sauté → `Cancelled` ; le temps réel disparaît → heures théoriques, marques retirées ; `AlertsFor` : perturbation de la ligne prise → présente ; d'une autre ligne du même arrêt → absente ; de l'arrêt de descente → présente ; `Alerts` inchangé.
- [ ] **Step 2: Lancer** → échec ; **implémenter** (`Alerts` calcule ses lignes puis appelle `AlertsFor`) ; relancer → vert.
- [ ] **Step 3: Sceller.** `[transit] Recheck a chosen journey against real time`

---

# Livraison 4 — Dans l'app

### Task 12: Le contrôleur des trajets

**Files:**
- Create: `libs/map/pedestrian_walk_router.{hpp,cpp}`, `libs/map/transit_journeys.{hpp,cpp}`
- Modify: `libs/map/transit_networks_manager.{hpp,cpp}`, `libs/map/CMakeLists.txt`
- Test: `libs/map/map_tests/transit_journeys_tests.cpp`, `transit_networks_manager_tests.cpp`

**Interfaces — Produces:**

```cpp
// TransitNetworksManager. LoadedTimetable becomes public.
struct JourneyNetwork { std::string m_id, m_name; std::shared_ptr<LoadedTimetable const> m_timetable;
                        std::vector<std::shared_ptr<timetable::RealtimeIndex const>> m_feeds; };
std::vector<JourneyNetwork> GetJourneyNetworks(int64_t nowUtc) const;
// Feeds followed on top of those of the open stop card. Empty: none.
void WatchNetworks(std::vector<std::string> ids);

class TransitJourneys  // Gui thread, except the search itself.
{
public:
  enum class Status : uint8_t { Idle, Searching, Ready, NoTimetable, NoJourney, MissingMaps };
  struct Env
  {
    std::function<int64_t()> m_nowUtc;
    std::function<void(uint32_t delaySec, std::function<void()> task)> m_runLater;
    timetable::UtcOffsetFn m_offset;                                           // Called on the search thread.
    std::function<std::unique_ptr<timetable::WalkRouter>()> m_makeWalkRouter;  // Same.
    std::function<std::string(ms::LatLon const &)> m_mapAt;
    std::function<bool(std::string const & map)> m_hasMap;
  };
  struct Shown
  {
    timetable::Journey m_journey;
    timetable::JourneyBreak m_break = timetable::JourneyBreak::None;
    std::vector<timetable::BoardAlert> m_alerts;
  };
  struct View
  {
    Status m_status = Status::Idle;
    timetable::JourneyTime m_time;
    bool m_now = true;
    std::vector<Shown> m_journeys;
    size_t m_selected = 0;
    std::optional<timetable::WalkRouter::Path> m_walkOnly;
    std::vector<timetable::ExpiredNetwork> m_expired;
    std::vector<std::string> m_missingMaps, m_mapsWithSuggestions;
    bool m_manualRefresh = false;
    int64_t m_realtimeAtUtc = 0;
    std::vector<TransitNetworksManager::JourneyNetwork> m_networks;  // Index space of JourneyRide::m_network.
  };
  TransitJourneys(TransitNetworksManager & networks, Env env);
  void Start(std::vector<ms::LatLon> points);
  void Stop();                                              // Forgets the time chosen by the user.
  void SetTime(std::optional<timetable::JourneyTime> time); // nullopt: leave now.
  void ShowNext();                                          // Later, or earlier with ArriveBy.
  void Select(size_t index);                                // By the user: freezes the journey.
  void SetPanelOpen(bool open);
  View const & Get() const;
  void SetListener(std::function<void()> listener);
};
```

Règles : un seul calcul à la fois ; toute demande annule la précédente, et un numéro de demande écarte un résultat périmé. Chaque minute en « partir maintenant », et à chaque flux reçu : nouveau calcul, puis `RecheckJourney` du trajet figé, qui reste dans la liste jusqu'à son heure d'arrivée. Pendant un nouveau calcul, l'ancienne liste reste affichée. `ShowNext` cherche à partir du premier trajet utile laissé de côté entre le premier et le dernier affichés, sinon du dernier départ affiché plus une seconde (en « arriver avant », la même chose à partir des arrivées, en remontant), et fixe l'heure ; la liste qui suit est dans l'ordre, sans préférence pour d'autres lignes. `MissingMaps` : cartes des points demandés seulement, et seulement si le tri à vol d'oiseau trouve des arrêts aux deux bouts ; sinon `NoTimetable`, et le calcul actuel réclame ses cartes comme aujourd'hui. Un trajet sélectionné d'office mais jamais touché n'est pas figé : après chaque calcul, le premier de la liste est sélectionné. Suivis : réseaux des trajets affichés, panneau ouvert. Les horaires encore en chargement au démarrage de l'app comptent comme `Searching`, pas comme `NoTimetable`. Le journal donne durées et nombres, jamais de position.

- [ ] **Step 1: Écrire les tests** (faux réseaux, `FakeWalkRouter`, horloge et file de tâches à la main) : `Start` → `Searching` puis `Ready`, trajet 0 sélectionné ; aucun réseau → `NoTimetable` ; carte absente → `MissingMaps` avec son nom ; demande changée pendant un calcul → seul le second résultat apparaît ; minute suivante → trajet parti retiré, sauf le figé, retiré après son arrivée ; trajet jamais touché → la sélection suit la liste ; retard reçu → heures et `m_break` à jour ; panneau fermé → aucun flux suivi, fiche d'arrêt ouverte en même temps → ses flux restent ; réseau supprimé pendant l'affichage → nouvelle liste, trajet figé conservé ; `ShowNext` dans les deux sens ; destruction pendant un calcul → pas de blocage ni d'appel tardif.
- [ ] **Step 2: Lancer** `map_tests --filter='Transit.*'` → échec ; **implémenter**. `PedestrianWalkRouter` possède son `IndexRouter` piéton, construit et utilisé sur le fil de calcul ; `RoutingManager::MakeIndexRouter(VehicleType)`, extrait de `SetRouterImpl`, le fabrique. Un trajet figé garde ses `JourneyNetwork` par `shared_ptr`.
- [ ] **Step 3: Relancer** → vert ; une passe de ces tests avec l'option CMake `USE_TSAN` (dossier de build à part) ; si la cible ne se construit pas ainsi, le dire.
- [ ] **Step 4: Sceller.** `[transit] Compute journeys off the gui thread`

### Task 13: Brancher le mode transports

**Files:**
- Modify: `libs/map/routing_manager.{hpp,cpp}`, `libs/map/framework.{hpp,cpp}`, `android/sdk/src/main/cpp/app/organicmaps/sdk/Framework.cpp`, `transit/TransitDepartures.cpp`
- Test: `libs/map/map_tests/transit_journeys_tests.cpp`

**Interfaces — Consumes:** `TransitJourneys`. **Produces:** `RoutingManager::SetTransitJourneys(TransitJourneys *)`, `bool RoutingManager::AreJourneysShown() const`, `TransitJourneys & Framework::GetTransitJourneys()`, `void Framework::SetUtcOffset(timetable::UtcOffsetFn)`.

En mode transports, `BuildRoute` appelle `Start` au lieu de `m_routingSession.BuildRoute`. À la réponse : `Ready` et `NoJourney` → `CallRouteBuilded(NoError)`, une fois par `BuildRoute` ; `MissingMaps` → `NeedMoreMaps` avec ces cartes ; `NoTimetable` → `m_routingSession.BuildRoute`, comme aujourd'hui. `CloseRouting` et `SetRouter` appellent `Stop`. `AreJourneysShown()` s'ajoute à `IsRoutingActive()` dans `BuildRoute`, `CouldAddIntermediatePoint`, `SetDrapeEngine`, `framework.cpp:739`, `framework.cpp:3783` et `nativeIsRoutingActive` ; pas dans le suivi de position, qui n'a pas de `Route`.

- [ ] **Step 1: Écrire les tests** du passage d'un état à un code de résultat, extrait en fonction libre `std::optional<RouterResultCode> ResultOf(TransitJourneys::Status)` : `Searching` et `NoTimetable` → `nullopt`.
- [ ] **Step 2: Implémenter.** `JavaUtcOffset` prend `jni::GetEnv()` à chaque appel, passe dans un en-tête partagé et sert aussi à `SetUtcOffset`.
- [ ] **Step 3: Vérifier** : `map_tests --filter='(Transit|Routing).*'` verts ; skill `verify` sur émulateur, carte de Haute-Garonne : sans réseau installé, l'itinéraire métro s'affiche comme avant ; avec Tisséo, le journal montre un calcul et ses durées ; ajouter un point intermédiaire fonctionne ; changer de mode pendant le calcul ne plante pas.
- [ ] **Step 4: Reprendre la porte de la tâche 3** si elle est restée ouverte. L'interface ne commence pas avant.
- [ ] **Step 5: Garder l'app utilisable** : tant que la tâche 15 n'est pas livrée, `SetTransitJourneys` n'est appelé que si le réglage caché `TransitJourneysPreview` vaut vrai ; la tâche 15 retire ce réglage.
- [ ] **Step 6: Sceller.** `[transit] Try the installed timetables first in transit mode`

### Task 14: Dessiner le trajet choisi

**Files:**
- Create: `libs/map/transit/journey_display.{hpp,cpp}`
- Modify: `libs/map/transit/transit_display.{hpp,cpp}`, `libs/map/routing_manager.cpp`, `libs/drape_frontend/color_constants.{hpp,cpp}`
- Test: `libs/map/map_tests/journey_display_tests.cpp`

**Interfaces — Produces:** `df::ColorConstant df::GetRgbColorName(uint32_t rgb)` (`"rgb_e2001a"`, que `GetColorConstant` sait relire) ; `JourneyDrawing BuildJourneyDrawing(timetable::Journey const &, std::vector<TransitNetworksManager::JourneyNetwork> const &)` avec `std::vector<df::Subroute> m_subroutes; std::vector<TransitMarkInfo> m_marks; m2::RectD m_rect;` ; `CreateTransitMarks(marks, bmManager, symbolSizes, maxSubrouteWidth)`, sortie de `TransitRouteDisplay` sans changer son résultat.

- [ ] **Step 1: Écrire les tests** de `BuildJourneyDrawing` : marche → pointillé `RoutePattern(4.0, 2.0)` sur son chemin ; trajet avec tracé → points de `ShapeBetween` ; sans tracé → un segment par arrêt ; montée et descente nommées, arrêts intermédiaires sans nom, correspondance au même arrêt marquée une fois ; ligne blanche (`0xFFFFFF`, la valeur par défaut) → gris `0x606060` ; `GetColorConstant(GetRgbColorName(0xE2001A))` rend cette couleur opaque.
- [ ] **Step 2: Lancer** → échec ; **implémenter** ; sélectionner un trajet redessine sans recalcul ni recadrage, la vue ne se cadre qu'au premier affichage ; `RemoveRoute` efface aussi ce dessin ; la recréation du moteur de dessin le remet. Sans trajet mais avec « À pied », c'est cette marche qui est dessinée.
- [ ] **Step 3: Vérifier** sur émulateur, captures à l'appui : métro et bus de couleurs différentes, marche pointillée, mode nuit, rotation de l'écran ; un itinéraire métro d'OpenStreetMap est identique à avant.
- [ ] **Step 4: Sceller.** `[transit] Draw timetable journeys on the map`

### Task 15: Android — la liste des trajets

**Files:**
- Create: `android/sdk/src/main/java/app/organicmaps/sdk/transit/{TransitJourneys,JourneysView}.java`, `android/sdk/src/main/cpp/app/organicmaps/sdk/transit/TransitJourneys.cpp`, `android/app/src/main/java/app/organicmaps/routing/{JourneysPanelController,JourneyFormatter}.java`, `res/layout/{routing_journeys,item_journey}.xml`
- Modify: `routing_bottom_panel_transit.xml`, `RoutingBottomMenuController.java`, `RoutingPlanController.java`, `MwmActivity.java`, les deux `strings.xml`
- Test: `android/app/src/test/java/app/organicmaps/routing/JourneyFormatterTest.java`

**Interfaces — Produces:** `TransitJourneys` : `nativeGet()`, `nativeSelect(int)`, `nativeShowNext()`, `nativeSetTime(int kind, long utc)` avec `KIND_NOW`, `KIND_DEPART`, `KIND_ARRIVE`, `nativeSetPanelOpen(boolean)`, `nativeSetListener(Listener)`. `JourneysView` : le contenu de `View`, avec pour chaque trajet une liste d'étapes `Walk(minutes, meters, estimated)` et `Ride(networkId, line, color, textColor, headsign, from, to, stops, departureUtc, scheduledDepartureUtc, arrivalUtc, realtime, approximateDeparture, approximateArrival)`. `JourneyFormatter` est du Java pur, avec l'horloge passée en paramètre.

- [ ] **Step 1: Écrire les tests JUnit** : « 14:07 → 14:41 » et « 34 min » ; « 1 h 05 min » au-delà d'une heure ; « ~14:12 » ; « 14:14 (+2) » et « 14:10 (−2) » ; départ demain → « Demain 06:12 » ; premier départ à 2 h 01 de l'heure demandée → « Pas de trajet avant 16:40 » avant la liste, à 2 h 00 → rien ; résumé « marche 4 · [B] 14:12 ● · [41] 14:27 », marche de moins d'une minute omise ; ligne sans nom court → nom long.
- [ ] **Step 2: Lancer** → échec de compilation ; **implémenter** l'écran de la spec : trois rangées au plus, la sélectionnée mise en évidence, « Plus tard » ou « Plus tôt », « À pied : 22 min ». Le panneau actuel reste pour `NoTimetable`. `nativeSetPanelOpen` suit `onStart` et `onStop` de l'activité et la visibilité du panneau. Description parlée de chaque rangée pour TalkBack.
- [ ] **Step 3: Retirer** le réglage caché de la tâche 13.
- [ ] **Step 4: Vérifier** : tests, lint, `verify` sur émulateur : liste affichée, toucher un trajet le dessine, « Plus tard » deux fois, retour arrière, rotation, app en arrière-plan puis revenue, thèmes clair et sombre, police à 200 %.
- [ ] **Step 5: Sceller.** `[android] List timetable journeys in transit mode`

| Nom | Anglais | Français |
|---|---|---|
| `transit_journey_later` / `_earlier` | Later / Earlier | Plus tard / Plus tôt |
| `transit_journey_walk_only` | On foot: %s | À pied : %s |
| `transit_journey_none` | No journey found | Aucun trajet trouvé |
| `transit_journey_none_before` | No journey before %s | Pas de trajet avant %s |
| `transit_journey_walk` | walk %d | marche %d |

### Task 16: Android — le détail et le choix de l'heure

**Files:**
- Create: `android/app/src/main/java/app/organicmaps/routing/JourneyTimeDialog.java`, `res/layout/item_journey_step.xml`
- Modify: `JourneysPanelController.java`, `JourneyFormatter.java`, `routing_journeys.xml`, les deux `strings.xml`
- Test: `JourneyFormatterTest.java`

- [ ] **Step 1: Écrire les tests JUnit** : étapes de l'exemple de la spec, ligne à ligne ; « 1 arrêt » et « 5 arrêts » ; marche estimée « ~4 min » ; dernier jour proposé = fin de validité la plus lointaine des réseaux installés, aujourd'hui au moins ; date et heure choisies → UTC dans le fuseau du téléphone, y compris une heure sautée au changement d'heure.
- [ ] **Step 2: Lancer** → échec ; **implémenter** : second toucher sur le trajet sélectionné → détail déplié ou replié ; « Partir maintenant ▾ » → trois choix, puis `MaterialDatePicker` et `MaterialTimePicker`. Le choix revient à « maintenant » à la fermeture de l'itinéraire, pas quand on change un point.
- [ ] **Step 3: Vérifier** sur émulateur : « Arriver avant » demain 09:00 donne des trajets qui arrivent à 09:00 ou avant ; détail long défilable sans masquer la carte entière.
- [ ] **Step 4: Sceller.** `[android] Show journey steps and choose the time`

| Nom | Anglais | Français |
|---|---|---|
| `transit_journey_now` | Leave now | Partir maintenant |
| `transit_journey_depart_at` | Leave at… | Partir à… |
| `transit_journey_arrive_by` | Arrive by… | Arriver avant… |
| `transit_journey_step_walk` | Walk %1$s (%2$s) | Marcher %1$s (%2$s) |
| `transit_journey_step_direction` | %1$s → towards %2$s | %1$s → direction %2$s |
| `transit_journey_step_alight` | Get off at %s | Descendre à %s |
| `transit_journey_step_arrival` | Arrival | Arrivée |

### Task 17: Android — temps réel et messages

**Files:**
- Modify: `JourneysPanelController.java`, `JourneyFormatter.java`, `PlacePageTransitFragment.java`, `routing_journeys.xml`, les deux `strings.xml`
- Create: `android/app/src/main/java/app/organicmaps/widget/TransitAlertsView.java` (sorti de `PlacePageTransitFragment`, même rendu), `android/app/src/main/java/app/organicmaps/routing/JourneySuggestions.java`
- Test: `JourneyFormatterTest.java`, `JourneySuggestionsTest.java`

- [ ] **Step 1: Écrire les tests JUnit** : `JourneySuggestions` (sur une fausse `SharedPreferences`) : fermée pour une carte → plus proposée pour elle, toujours pour une autre ; jamais fermable sans horaires près du départ ou de l'arrivée ; trajet cassé → « Correspondance manquée » ou « Course annulée » dans la rangée.
- [ ] **Step 2: Lancer** → échec ; **implémenter** : « Des horaires existent ici · Voir » → écran des réseaux filtré sur la carte (comme `openTransitNetworks`) ; réseau périmé → texte et bouton de la fiche d'arrêt (`transit_departures_expired`, `transit_network_update`) ; « Actualiser » et son heure quand `manualRefresh` (par `RefreshRealtime`, déjà utilisé par la fiche) ; perturbations dans le détail, trois puis « + N autres » ; « Temps réel » dans les réglages : la description mentionne aussi les itinéraires.
- [ ] **Step 3: Vérifier** sur émulateur : fiche d'arrêt identique à avant (captures comparées) ; mode avion pendant l'affichage → heures théoriques, pas de message.
- [ ] **Step 4: Sceller.** `[android] Show delays, disruptions and missing networks in journeys`

| Nom | Anglais | Français |
|---|---|---|
| `transit_journey_missed` | Missed connection | Correspondance manquée |
| `transit_journey_cancelled` | Trip cancelled | Course annulée |
| `transit_journey_suggest` | Timetables exist here | Des horaires existent ici |
| `transit_realtime_summary` (modifié) | Delays, cancellations and disruptions when a stop or a journey is open | Retards, annulations et perturbations quand une fiche d\'arrêt ou un itinéraire est ouvert |

### Task 18: Vérification d'ensemble

Aucun fichier modifié, sauf défaut trouvé, corrigé dans sa propre révision avec un test.

- [ ] **Step 1: Bureau, en parallèle** : `timetable_tests`, `map_tests`, `routing_tests`, `run_tests.sh -s smoke` ; `journeys-check` sur 200 couples ; les 12 réseaux importés ; un fichier du format 1 chargé.
- [ ] **Step 2: Pixel**, avec l'accord du demandeur, même build qu'en tâche 3, installé sur `io.github.datahearth.comaps.debug` seulement :
  1. trois trajets à Toulouse, choisis avec lui, comparés au calculateur de Tisséo à la même heure : mêmes lignes ou écart expliqué, arrivée à 3 min près ;
  2. les mêmes en mode avion ;
  3. durée du premier affichage sur dix recherches, Tisséo, liO et SNCF installés : moins de 2 s ;
  4. un trajet Toulouse–Paris sans carte intermédiaire : aucune carte réclamée ;
  5. un trajet figé suivi jusqu'à son arrivée, avec le temps réel ;
  6. journal : aucun téléchargement panneau fermé, aucune coordonnée ;
  7. la réimportation d'un réseau déjà installé au format 1.
- [ ] **Step 3: Rapporter** : Changé / Vérifié / Pas vérifié, avec les mesures et tout écart avec Tisséo.

## Ce que ce plan ne fait pas

- Rien de la section « Hors champ » de la spec : guidage, notifications, prix, vélo ou voiture combinés, fauteuil, exclusion d'un mode, transport à réserver, interface iOS.
- Pas de regroupement de deux réseaux qui publient la même course (risque noté dans la spec).
- Pas de tracés NeTEx (écart 1) ni de règles de correspondance propres à une ligne ou à une course.
