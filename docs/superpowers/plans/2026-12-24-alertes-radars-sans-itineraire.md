# Alertes radars — plan 3 : sans itinéraire

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Carte à l'écran et sans itinéraire, le conducteur reçoit les mêmes annonces et le même bandeau pour les radars de la route qu'il suit.

**Architecture:** Le cœur accroche chaque position GPS à une route, suit cette route sur 600 m et donne le premier radar trouvé à `SpeedCameraManager`, qui garde seul les réglages, la voix, le bip et le radar actif. L'interface appelle une seule fonction à chaque position et affiche ce qu'elle rend. Rien ne tourne quand la carte n'est pas à l'écran.

**Tech Stack:** C++23 (`libs/routing`, `libs/map`), JNI, Java Android.

**Spec:** `docs/superpowers/specs/2026-12-23-alertes-radars-design.md`, sections « Sans itinéraire », « Annonces », « Réglage » et « Bandeau à l'écran ». Étape 3 de « Ordre de réalisation ».

**Dépend de :** plan 1 livré (`SpeedCameraAnnouncer`, `SpeedCameraAlert`, `GetAlert()`, `GetCamerasAlongSegment`, `SpeedCameraInfo`, `SpeedCameraBanner`). Noms comparés au code livré le 24 décembre 2026, voir « Code livré par le plan 1 ». Le plan 2 (sens du radar) n'est pas nécessaire pour compiler, mais sans lui les radars de l'autre chaussée proches de la route restent annoncés comme avec un itinéraire. Sa règle se branchera dans `MwmRoadData::GetCameras`.

## Code livré par le plan 1

Ce qui diffère de ce que ce plan supposait :

- La voix et le bip se décident dans `SpeedCameraManager::GenerateNotifications`, pas à l'arrivée de la position. `OnLocationPositionChanged` note seulement la vitesse, `m_positionTimer` et `m_hasNewPosition`. `OnCameraAhead` fait de même, puis `UpdateSpeedCamerasWithoutRoute` appelle `GenerateNotifications` du gestionnaire, jamais celui de `RoutingSession`.
- `GetDistanceToClosestCameraM` lit `m_route.lock()`. Sans itinéraire, `m_route` est vide : la distance vient de `CameraAhead`, et aucun chemin ne doit lire la route.
- Le bip se lit une seule fois par `ShouldPlayBeepSignal`. Côté Android, c'est `Framework.nativeShouldPlaySpeedCamBeep`, réservé à `NavigationService`. Sans itinéraire, il est lu dans `UpdateSpeedCamerasWithoutRoute` et rendu dans `m_beep`.
- `GetAlert()` se remplit quand la première annonce est produite.
- `SpeedCameraInfo` se construit par `ToJavaSpeedCameraInfo`, dans `RoutingInfo.hpp`. La réutiliser.

## Global Constraints

- Mêmes annonces, même bandeau, mêmes réglages qu'avec un itinéraire.
- Actif quand la carte est à l'écran et que la vitesse dépasse 20 km/h.
- À une intersection : même route (même nom ou numéro), sinon tout droit. Si le choix n'est pas clair, attendre.
- Réglage « Alertes sans itinéraire », activé par défaut, enregistré dans le cœur.
- Écart entre distance calculée et distance réelle le long de la route : moins de 1 m dans les tests.
- Aucun radar dans les pays où `AreSpeedCamerasProhibited` est vrai.
- Inactif dès qu'un itinéraire est affiché ou suivi (`IsRoutingActive()`), pour que deux sources ne pilotent jamais le même gestionnaire.
- Style `docs/CPP_STYLE.md` et `docs/JAVA_STYLE.md`, `clang-format -i`. Commits `[routing] …`, `[map] …` ou `[android] …`, scellés par `jj describe -m` puis `jj new`. Jamais `nix/`, `.envrc`, `CLAUDE.md`, `.claude/`.

## Préparation

Build et tests comme dans le plan 1 : `tools/unix/build_omim.sh -d -p ../alertes-radars-build <cibles>`, noté **BUILD**, puis `../alertes-radars-build/<cible> --filter='<regex>'`. Vérifier les noms avec `--list_tests` et l'heure du binaire : un filtre sans résultat affiche aussi « All tests passed ».

## Review Focus

1. Feu rouge juste avant un radar déjà annoncé : la vitesse passe sous 20 km/h et le cap GPS disparaît. Attendu : le bandeau reste, et le radar n'est pas annoncé une seconde fois au redémarrage. Tests en tâches 3 et 4.
2. Contre-allée ou bretelle parallèle à moins de 25 m : l'accrochage ne doit pas sauter d'une route à l'autre à chaque mesure. Test en tâche 3.
3. Virage serré : le cap GPS est en retard sur la route. Attendu : la route suivie est gardée. Test en tâche 3.
4. Carte du pays mise à jour ou supprimée pendant que la carte est à l'écran : ni plantage, ni ancienne carte gardée ouverte. Test en tâche 4.
5. Itinéraire lancé puis arrêté devant un radar : une seule source à la fois, pas de bandeau oublié à l'écran. Vérifié en tâche 6.

---

### Task 1: Accès aux routes d'une carte

**Files:**
- Create: `libs/routing/mwm_road_data.hpp`, `libs/routing/mwm_road_data.cpp`, `libs/routing/road_ahead.hpp`, `libs/routing/road_ahead.cpp` ; les ajouter à `libs/routing/CMakeLists.txt`
- Modify: `libs/map/routing_manager.hpp`, `libs/map/routing_manager.cpp` (`RoadSpeedLimitState`, `GetRoadSpeedLimitMps`)
- Test: create `libs/routing/routing_tests/road_ahead_tests.cpp`, add it to `routing_tests/CMakeLists.txt`

**Interfaces:**
- Produces:

```cpp
// road_ahead.hpp
struct RoadTraits
{
  std::string m_name;
  std::string m_ref;
  bool m_onRoundabout = false;
};
using RoadTraitsFn = std::function<RoadTraits(FeatureID const &)>;

// Route la plus proche à moins de 25 m, dans l'axe du cap (14°).
std::optional<IRoadGraph::EdgeProjectionT> MatchRoad(IRoadGraph const & graph, m2::PointD const & point,
                                                     double bearingDeg);

// mwm_road_data.hpp
class MwmRoadData
{
public:
  MwmRoadData(DataSource & dataSource, CountryParentNameGetterFn const & parentGetter);
  IRoadGraph const & GetGraph() const;
  RoadTraits GetTraits(FeatureID const & id);
  // Triés dans le sens de l'arête, coefficients depuis son début. Vide dans un pays interdit.
  std::vector<RouteSegment::SpeedCamera> GetCameras(Edge const & edge);
  SpeedInUnits GetMaxspeed(Edge const & edge);
  bool IsAlive() const;  // faux si une carte déjà lue a été retirée ou remplacée
};
```

- [ ] **Step 1: Write the failing tests** avec `RoadGraphMockSource`, sur l'équateur. Le graphe de test ignore les sens uniques (`Mode::IgnoreOnewayTag`) : en dériver une classe qui rend `ObeyOnewayTag`.

```cpp
UNIT_TEST(MatchRoad_PicksRoadAlongBearing)
// Deux routes qui se croisent, position à 5 m du croisement. Cap 90° -> route est-ouest, cap 0° -> route nord-sud.
UNIT_TEST(MatchRoad_OnewayAgainstBearing)
// Sens unique vers l'est, cap 270° -> std::nullopt.
UNIT_TEST(MatchRoad_TooFar)
// Position à 40 m de la seule route -> std::nullopt.
```

- [ ] **Step 2: BUILD** `routing_tests`. Expected: échec de compilation, `MatchRoad` absent.
- [ ] **Step 3: Implement.** Déplacer dans `MatchRoad` et `MwmRoadData` le code de `RoadSpeedLimitState` et de `GetRoadSpeedLimitMps`, sans changer leur résultat. `GetTraits` lit `GetRef()`, `GetName(kDefaultNameIndex)` et `IsRoundAboutChecker`, comme `DirectionsEngine::LoadPathAttributes`. `GetCameras` lit chaque carte une fois avec `ReadSpeedCamsFromMwm`, enlève les doublons comme `GetSpeedCameraInfo`, puis appelle `GetCamerasAlongSegment`.
- [ ] **Step 4: BUILD** `routing_tests map_tests`, run `--filter='MatchRoad.*'`. Expected: PASS. `GetRoadSpeedLimitMps` garde sa signature : Android Auto l'appelle déjà.
- [ ] **Step 5: Commit** `[routing] Share the road matching used without a route`

---

### Task 2: Suivre la route devant la voiture

**Files:**
- Modify: `libs/routing/road_ahead.hpp`, `libs/routing/road_ahead.cpp`
- Test: `libs/routing/routing_tests/road_ahead_tests.cpp`

**Interfaces:**
- Consumes: `RoadTraitsFn` (tâche 1).
- Produces: `std::vector<Edge> FollowRoad(IRoadGraph const & graph, RoadTraitsFn const & traits, Edge const & start, double lengthM);` La première arête est `start`. S'arrête à `lengthM` au-delà de la fin de `start`, ou au premier choix qui n'est pas clair.

- [ ] **Step 1: Write the failing tests.** Chaque test compare la liste des `FeatureID` suivis.

```cpp
UNIT_TEST(FollowRoad_SameRefThroughJunction)   // D10 continue avec un angle de 40°, une rue sans nom part tout droit -> D10
UNIT_TEST(FollowRoad_SameNameWithoutRef)       // « Rue A » continue, « Rue B » croise -> Rue A
UNIT_TEST(FollowRoad_OneOfSeveralRefs)         // "D10;D20" puis "D20" -> suivi
UNIT_TEST(FollowRoad_StraightWhenUnnamed)      // sorties à 5° et 90° -> celle à 5°
UNIT_TEST(FollowRoad_StopsAtFork)              // sans nom, sorties à -15° et +15° -> s'arrête
UNIT_TEST(FollowRoad_StopsAtRoundabout)        // sortie sur un rond-point -> s'arrête avant
UNIT_TEST(FollowRoad_MotorwayExit)             // A6 continue, bretelle sans numéro à 10° -> A6
UNIT_TEST(FollowRoad_DeadEndAndUTurn)          // impasse à double sens -> s'arrête, pas de demi-tour
UNIT_TEST(FollowRoad_Length)                   // arêtes de 100 m, lengthM 250 -> start + 3 arêtes
```

- [ ] **Step 2: BUILD.** Expected: échec de compilation, `FollowRoad` absent.
- [ ] **Step 3: Implement.** À la fin de chaque arête, dans cet ordre :
  1. Retirer l'arête inverse de celle d'où l'on vient. Plus rien : arrêt. Une seule : continuer.
  2. Une des sorties, ou la route actuelle, est un rond-point : arrêt.
  3. Sorties qui partagent un numéro avec la route actuelle (numéros séparés par `;`), ou son nom si elle n'a pas de numéro, avec un angle de 60° au plus. Une seule : la prendre.
  4. Sinon, parmi toutes les sorties, la plus droite, si son angle est de 30° au plus et que la suivante est au moins 30° plus loin.
  5. Sinon : arrêt.
- [ ] **Step 4: BUILD, run** `--filter='FollowRoad.*'`. Expected: PASS.
- [ ] **Step 5: Commit** `[routing] Follow the road ahead without a route`

---

### Task 3: Trouver le prochain radar

**Files:**
- Create: `libs/routing/speed_camera_tracker.hpp`, `libs/routing/speed_camera_tracker.cpp` ; les ajouter à `libs/routing/CMakeLists.txt`
- Test: create `libs/routing/routing_tests/speed_camera_tracker_tests.cpp`, add it to `routing_tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `MatchRoad`, `FollowRoad`, `RoadTraitsFn`.
- Produces:

```cpp
struct CameraAhead
{
  double m_distanceM = 0.0;
  uint8_t m_maxSpeedKmH = SpeedCameraOnRoute::kNoSpeedInfo;
  m2::PointD m_position;
};

class SpeedCameraTracker
{
public:
  using CamerasFn = std::function<std::vector<RouteSegment::SpeedCamera>(Edge const &)>;
  SpeedCameraTracker(IRoadGraph const & graph, RoadTraitsFn traits, CamerasFn cameras);
  std::optional<CameraAhead> Update(location::GpsInfo const & info);
  void Reset();
};
```

- [ ] **Step 1: Write the failing tests**

```cpp
UNIT_TEST(SpeedCameraTracker_Distance)            // radar à 480 m sur la 3e arête, avancer par pas de 10 m : distance exacte à 1 m près
UNIT_TEST(SpeedCameraTracker_BeyondLookAhead)     // radar à 700 m -> nullopt, puis trouvé à 600 m
UNIT_TEST(SpeedCameraTracker_DropsPassedCamera)   // passé, puis GPS 5 m en arrière : pas retrouvé ; le radar suivant est rendu aussitôt
UNIT_TEST(SpeedCameraTracker_SharedPoint)         // même radar sur la fin d'une arête et le début de la suivante : un seul, la limite connue gagne
UNIT_TEST(SpeedCameraTracker_BehindAmbiguousTurn) // radar 50 m après une fourche : nullopt avant, trouvé une fois la branche prise
UNIT_TEST(SpeedCameraTracker_ParallelRoad)        // contre-allée à 12 m, GPS bruité de ±8 m : la route suivie ne change jamais
UNIT_TEST(SpeedCameraTracker_LateBearingInBend)   // virage de 90°, cap en retard de 40° : la route est gardée
UNIT_TEST(SpeedCameraTracker_StoppedWithoutBearing) // arrêt sans cap pendant 60 s : même radar, même distance
UNIT_TEST(SpeedCameraTracker_LostMatch)           // 2 s hors route : distance réduite du chemin parcouru ; 4 s : nullopt
```

- [ ] **Step 2: BUILD.** Expected: échec de compilation, classe absente.
- [ ] **Step 3: Implement `Update`.**
  1. Sans cap valide ou à l'arrêt : rendre le même résultat que la fois précédente.
  2. La voiture reste sur le chemin déjà suivi si elle est à moins de 25 m d'une de ses arêtes, avec un cap à 45° au plus. Sinon `MatchRoad`. Une route différente n'est prise qu'à la deuxième mesure de suite.
  3. Aucune route : garder le radar pendant 3 s, avec sa distance diminuée de `vitesse × temps`, puis l'oublier.
  4. `FollowRoad` sur 600 m, puis le premier radar devant la projection de la voiture. Deux radars à moins de 1 m n'en font qu'un, avec la règle de limite du plan 1.
  5. Un radar passé est ignoré tant que la voiture est à moins de 100 m de lui.
- [ ] **Step 4: BUILD, run** `--filter='SpeedCameraTracker.*'`. Expected: PASS.
- [ ] **Step 5: Commit** `[routing] Find the next speed camera without a route`

---

### Task 4: Une seule source d'alertes dans le cœur

**Files:**
- Modify: `libs/routing/speed_camera_manager.hpp/.cpp`, `libs/map/routing_manager.hpp/.cpp`
- Test: `libs/routing/routing_tests/speed_camera_manager_tests.cpp`

**Interfaces:**
- Consumes: `SpeedCameraTracker`, `MwmRoadData`, `SpeedCameraAlert`.
- Produces:

```cpp
void SpeedCameraManager::OnCameraAhead(std::optional<CameraAhead> const & camera, double speedMpS);

struct SpeedCameraWarnings  // routing_manager.hpp
{
  std::optional<routing::SpeedCameraAlert> m_alert;
  std::vector<std::string> m_voice;
  bool m_beep = false;
};
SpeedCameraWarnings RoutingManager::UpdateSpeedCamerasWithoutRoute(location::GpsInfo const & info);
void RoutingManager::StopSpeedCamerasWithoutRoute();
bool RoutingManager::AreSpeedCamerasWithoutRouteEnabled() const;  // clé "SpeedCamerasWithoutRoute", vrai par défaut
void RoutingManager::EnableSpeedCamerasWithoutRoute(bool enable);
```

- [ ] **Step 1: Write the failing tests**

```cpp
UNIT_TEST(SpeedCameraManager_AheadSameAsRoute)     // même radar, même trajet à 90 km/h : mêmes voix et bips que par OnLocationPositionChanged
UNIT_TEST(SpeedCameraManager_AheadBelow20)         // 15 km/h depuis 200 m : rien, GetAlert() vide
UNIT_TEST(SpeedCameraManager_AheadStopAndGo)       // annoncé à 50 km/h, arrêt 30 s à 60 m, redémarrage : GetAlert() toujours rempli, pas de première annonce en double
UNIT_TEST(SpeedCameraManager_AheadModes)           // Auto sous la limite : rien ; Never : rien
UNIT_TEST(SpeedCameraManager_AheadLost)            // camera == nullopt : GetAlert() vide, callback de retrait appelé une fois
```

- [ ] **Step 2: BUILD.** Expected: échec de compilation, `OnCameraAhead` absent.
- [ ] **Step 3: Implement in the manager.** Sortir de `OnLocationPositionChanged` la partie qui vient après le choix du radar (réglage, annonces, bip, radar actif, marqueur) et l'appeler depuis les deux entrées. Un radar est « le même » si sa position est à moins de 1 m. Sous 20 km/h, un radar dont l'alerte n'est pas active est ignoré.
- [ ] **Step 4: Implement in `RoutingManager`.** `UpdateSpeedCamerasWithoutRoute` rend un résultat vide et oublie son état si le réglage est coupé, si le mode est `Never` ou si `IsRoutingActive()`. Si `MwmRoadData::IsAlive()` est faux, tout est recréé. `StopSpeedCamerasWithoutRoute` libère les cartes ouvertes et retire le marqueur. Le cache de la limite de vitesse et celui-ci sont le même objet : `ResetRoadSpeedLimitCache` ne doit pas couper des alertes en cours.
- [ ] **Step 5: BUILD** `routing_tests map_tests`, les lancer en entier. Expected: PASS.
- [ ] **Step 6: Commit** `[map] Warn about speed cameras without a route`

---

### Task 5: Mesure sur de vraies cartes

**Files:**
- Create: `libs/routing/routing_integration_tests/speed_camera_tracker_tests.cpp`, add it to its `CMakeLists.txt`

**Interfaces:**
- Consumes: `MwmRoadData`, `SpeedCameraTracker`, les trois radars réels du plan 1.

- [ ] **Step 1: Write the tests.** Une position toutes les 0,5 s (le rythme de l'app Android) :

```cpp
UNIT_TEST(SpeedCameraTracker_RealCameras)   // les trois radars du plan 1, départ 600 m avant : trouvé à 150 m au plus tard, distance à 25 m près du nœud OSM
UNIT_TEST(SpeedCameraTracker_AgainstRoutes) // compare avec les radars d'itinéraires calculés sur les mêmes cartes
```

`AgainstRoutes` calcule 40 itinéraires de 20 à 60 km (villes, départementales, autoroutes, points fixes dans le test), rejoue leur tracé avec un bruit GPS de 5 m à graine fixe, et affiche : radars de l'itinéraire trouvés à temps pour la première annonce, trouvés plus tard, manqués, et radars annoncés qui ne sont pas sur l'itinéraire. Il doit tenir en une minute environ.

- [ ] **Step 2: Run** avec `--data_path` et `--user_resource_path` vers `/home/datahearth/.claude/workspaces/comaps/alertes-radars-maps/261105`. Expected: `RealCameras` passe ; noter les quatre nombres d'`AgainstRoutes` et relire à la main chaque radar manqué ou en trop. Corriger ce qui est un défaut de règle, pas ce qui est un vrai choix ambigu.
- [ ] **Step 3: Measure the cost.** Durée moyenne et maximale d'`Update`, en build release. Il tourne sur le fil de l'interface : si la moyenne dépasse 10 ms sur cette machine, le signaler avant d'aller plus loin.
- [ ] **Step 4: Commit** `[routing] Test speed cameras without a route on real maps`

---

### Task 6: Android

**Files:**
- Create: `android/sdk/src/main/java/app/organicmaps/sdk/routing/SpeedCameraWarnings.java`, `android/app/src/main/java/app/organicmaps/routing/SpeedCameraWarner.java`
- Modify: `android/sdk/src/main/cpp/app/organicmaps/sdk/Framework.cpp`, `android/sdk/src/main/java/app/organicmaps/sdk/Framework.java`, `android/app/src/main/java/app/organicmaps/MwmActivity.java`, `android/app/src/main/res/layout/activity_map.xml`, `android/app/src/main/java/app/organicmaps/settings/VoiceInstructionsSettingsFragment.java`, `android/app/src/main/res/xml/prefs_voice_instructions.xml`, `values/strings.xml`, `values-fr/strings.xml`, `values/donottranslate.xml`

**Interfaces:**
- Consumes: les quatre fonctions de `RoutingManager` (tâche 4), `SpeedCameraBanner.update` et `SpeedCameraInfo` (plan 1).
- Produces:
  - `SpeedCameraWarnings(@Nullable SpeedCameraInfo camera, @NonNull String[] voice, boolean beep)`.
  - `SpeedCameraWarner(@NonNull Context context)`, `@Nullable SpeedCameraInfo onLocation(@NonNull Location location)`, `void stop()`. Il joue la voix par `TtsPlayer.playTurnNotifications` et le bip `R.raw.speed_cams_beep`, et rend ce que le bandeau doit montrer. Le plan 4 le réutilise dans la voiture.

- [ ] **Step 1: JNI.** Quatre fonctions dans `Framework`, mêmes conversions de position que `LocationHelper.nativeLocationUpdated`. Une vitesse ou un cap absent côté Java reste « invalide » côté cœur, pas 0.
- [ ] **Step 2: Map screen.** Dans `MwmActivity.onLocationUpdated`, hors navigation : `banner.update(warner.onLocation(location))`. Dans `onStop` et au début d'une navigation : `stop()` et `update(null)`.
- [ ] **Step 3: Layout.** Un `SpeedCameraBanner` dans `activity_map.xml`, en haut, sous la barre d'état et l'encoche, `gone` par défaut, 480 dp de large au plus. `setTopButtonsMarginTop` descend le bouton du haut sous le bandeau, puis lui rend sa marge d'origine : la valeur -1 est ignorée par `updateTopButtonsMargin`, elle ne remet donc rien en place.
- [ ] **Step 4: Setting.** Un interrupteur sous le choix des radars, `persistent="false"`, lu et écrit dans le cœur, grisé si le mode est « Ne jamais avertir ». Chaîne `speedcams_without_route` : « Alerts without a route », « Alertes sans itinéraire ».
- [ ] **Step 5: Two banner defects left by plan 1**, dans `NavigationController` : vider le bandeau quand la navigation se termine (`show(false)`), sinon l'ancien réapparaît un instant à la navigation suivante ; ajouter la marge système au côté où sont les boutons aussi dans les langues qui s'écrivent de droite à gauche.
- [ ] **Step 6: Verify on the emulator**, positions simulées à 90 puis 50 km/h devant un radar réel, captures et logcat :
  - voix vers 250 m et 100 m, distance du bandeau qui diminue, rouge au-dessus de la limite, disparition après le radar ;
  - arrêt à 60 m puis redémarrage : pas de seconde première annonce ;
  - réglage coupé, puis mode « Ne jamais avertir » : rien ;
  - app en arrière-plan ou écran des réglages ouvert : rien, puis reprise au retour ;
  - itinéraire lancé puis arrêté devant le radar : un seul bandeau à la fois, aucun oublié ;
  - thème clair et sombre, portrait et paysage, bouton d'enregistrement de trace non couvert ;
  - tampon `crash` vide.
- [ ] **Step 7: Commit** `[android] Warn about speed cameras without a route`

---

### Task 7: Vérification finale

- [ ] **Step 1:** Skill `verify` sur l'ensemble : `clang-format` sans différence, `routing_tests` et `map_tests` en entier, tests d'intégration des radars, build et lancement Android.
- [ ] **Step 2:** Refaire l'essai du plan 1 avec un itinéraire : mêmes annonces et même bandeau qu'avant ce plan.
- [ ] **Step 3:** Rapporter au demandeur les quatre nombres de la tâche 5 : c'est lui qui juge si le taux de radars manqués est acceptable.
