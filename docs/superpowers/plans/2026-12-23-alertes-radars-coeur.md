# Alertes radars — plan 1 : position exacte, annonces, bandeau Android

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Avec un itinéraire, chaque radar est annoncé à sa vraie distance, deux fois au plus selon la vitesse, avec un bandeau sur Android.

**Architecture:** Le cœur corrige la distance des radars le long de l'itinéraire. Une petite classe sans dépendance à l'itinéraire, `SpeedCameraAnnouncer`, décide quand parler et quand biper ; le plan 3 (sans itinéraire) la réutilisera. `SpeedCameraManager` la pilote et expose le radar actif, transmis à Android par `FollowingInfo` puis `RoutingInfo`.

**Tech Stack:** C++23 (`libs/routing`, tests maison), JNI, Java Android.

**Spec:** `docs/superpowers/specs/2026-12-23-alertes-radars-design.md`. Ce plan couvre l'étape 1 de « Ordre de réalisation ». Sens du radar, sans itinéraire, Android Auto et iOS auront chacun leur plan.

## Global Constraints

- Écart entre distance calculée et distance réelle le long de la route : moins de 1 m dans les tests.
- Première annonce : distance dicible la plus proche de `vitesse × 10 s`. Rappel : la plus proche de `vitesse × 4 s`. Minimum 50 m. Rappel supprimé s'il tombe moins de 3 s après la première annonce.
- Un bip au plus par radar, seulement au-dessus de la limite.
- « Toujours avertir » par défaut ; un choix enregistré n'est pas modifié.
- Position exacte partout, France comprise. `speed_camera_prohibition.cpp` ne change pas.
- Nouvelles phrases en français et en anglais seulement ; les autres langues gardent une annonce complète avec leurs phrases actuelles.
- Style `docs/CPP_STYLE.md` et `docs/JAVA_STYLE.md`, `clang-format -i`. Commits `[routing] …` ou `[android] …`, scellés par `jj describe -m` puis `jj new`. Jamais `nix/`, `.envrc`, `CLAUDE.md`, `.claude/`.
- iOS n'est pas compilé ici. Ne pas retirer ni renommer ce que `iphone/` appelle : `GenerateNotifications`, `SetMode`, `GetMode`, `IsSpeedCamLimitExceeded`, les callbacks d'affichage et de retrait du radar.

## Préparation

- Une fois : `git submodule update --init --recursive` (le workspace n'a pas les sous-modules).
- Build : `tools/unix/build_omim.sh -d -p ../alertes-radars-build routing_tests`, noté **BUILD** plus bas. Le premier est long : le lancer en arrière-plan. Si `X11/Xlib.h` manque, ajouter les en-têtes de `libx11` et `xorgproto` à `CPATH`.
- Test : `../alertes-radars-build/routing_tests --filter='<regex>'`. Un filtre qui ne trouve rien affiche aussi « All tests passed » : vérifier les noms avec `--list_tests` et l'heure du binaire.

## Review Focus

1. Radar posé sur un point commun à deux tronçons : il figure dans les deux et serait annoncé deux fois, la seconde après son passage. Attendu : un seul radar. Test en tâche 1.
2. Langue sans les nouvelles phrases : l'annonce ne doit jamais être vide ni sans distance. Test en tâche 2.
3. GPS sans vitesse (`m_speed` = -1) ou voiture arrêtée devant un radar : pas d'annonce en boucle, pas de valeur négative. Test en tâche 3.
4. « Recalcul de l'itinéraire » prononcé au moment du seuil : l'annonce du radar est dite à la mesure suivante, pas perdue. Test en tâche 4.
5. Écran des réglages ouvert avant la mise à jour, sans rien changer : il doit montrer « Toujours avertir », comme le cœur. Vérifié en tâche 5.

---

### Task 1: Position exacte

**Files:**
- Modify: `libs/routing/speed_camera_manager.cpp` (`FindCamerasOnRouteAndCache`), `libs/routing/index_graph_loader.hpp`, `libs/routing/index_graph_loader.cpp` (`GetSpeedCameraInfo`)
- Test: create `libs/routing/routing_tests/speed_camera_manager_tests.cpp`, add it to `libs/routing/routing_tests/CMakeLists.txt`

**Interfaces:**
- Produces:
  - `std::vector<RouteSegment::SpeedCamera> GetCamerasAlongSegment(std::vector<RouteSegment::SpeedCamera> cameras, bool isForward);` dans `index_graph_loader.hpp` : radars triés dans le sens de marche, coefficients mesurés depuis l'entrée du tronçon.
  - Aide de test `std::shared_ptr<Route> MakeCameraRoute(std::vector<double> const & lons, std::map<size_t, std::vector<RouteSegment::SpeedCamera>> const & cameras)` : route sur l'équateur, premier point doublé comme dans `route_tests.cpp`, réglages voiture, un `SubrouteAttrs`. La clé est l'indice du `RouteSegment`.

- [ ] **Step 1: Write the failing tests.** `D(a, b)` est `mercator::DistanceOnEarth` entre deux longitudes sur l'équateur. Chaque test déplace la route avec `MoveIterator`, appelle `OnLocationPositionChanged`, puis lit `GetClosestCamForTests().m_distFromBeginMeters`.

```cpp
UNIT_TEST(SpeedCameraManager_FirstCheckedSegment)
// lons {0, 0.002, 0.004}, radar {coef 0.5, 80} sur le segment 1.
TEST_ALMOST_EQUAL_ABS(cam.m_distFromBeginMeters, D(0, 0.001), 1.0, ());

UNIT_TEST(SpeedCameraManager_CameraBeyondLookAhead)
// 20 tronçons de 0.003°, radar {0.25, 80} sur le segment 12 ; avancer par pas de 0.001°.
TEST_ALMOST_EQUAL_ABS(cam.m_distFromBeginMeters, D(0, 0.03375), 1.0, ());

UNIT_TEST(SpeedCameraManager_SeveralCamerasOnSegment)
// lons {0, 0.002, 0.006}, radars {0.25, 80} et {0.75, 50} sur le segment 2 ; lire le premier, le dépasser, lire le second.
TEST_ALMOST_EQUAL_ABS(first.m_distFromBeginMeters, D(0, 0.003), 1.0, ());
TEST_ALMOST_EQUAL_ABS(second.m_distFromBeginMeters, D(0, 0.005), 1.0, ());

UNIT_TEST(SpeedCameraManager_SameCameraOnTwoSegments)
// lons {0, 0.002, 0.004}, radar {1.0, sans limite} sur le segment 1 et {0.0, 80} sur le segment 2.
TEST_EQUAL(cam.m_maxSpeedKmH, 80, ());   // un seul radar, la limite connue est gardée
TEST(!manager.GetClosestCamForTests().IsValid(), ());   // une fois à la longitude 0.0025

UNIT_TEST(GetCamerasAlongSegment_Backward)
// entrée {0.2, 80}, {0.7, 50}
TEST_EQUAL(GetCamerasAlongSegment(cams, true), (Cams{{0.2, 80}, {0.7, 50}}), ());
TEST_EQUAL(GetCamerasAlongSegment(cams, false), (Cams{{0.3, 50}, {0.8, 80}}), ());
```

- [ ] **Step 2: Declare `GetCamerasAlongSegment`** en y déplaçant sans correction le tri et l'inversion actuels, puis BUILD et lancer `--filter='SpeedCameraManager_.*|GetCamerasAlongSegment.*'`. Expected: les cinq tests échouent. Noter les écarts affichés : c'est la preuve des défauts décrits par la spec.

- [ ] **Step 3: Fix `FindCamerasOnRouteAndCache`.** La distance de départ est la fin du tronçon `firstNotChecked - 1`. Chaque radar est à `début du tronçon + longueur × coef`, sans variable partagée entre radars. Un radar à moins de 1 m du dernier mis en file est fusionné avec lui : limite connue plutôt qu'inconnue, sinon la plus basse. Le dernier radar ajouté doit rester connu même s'il a déjà quitté la file (nouveau membre, remis à zéro dans `Reset`).

- [ ] **Step 4: Fix `GetCamerasAlongSegment`** : en marche arrière, `coef` devient `1 - coef`. `GetSpeedCameraInfo` l'appelle.

- [ ] **Step 5: Drop passed cameras.** Un radar dont la distance restante est négative est abandonné tout de suite (callback de retrait compris) et le suivant est examiné à la même mesure. Il n'y a plus de zone de 450 m après le radar, et un radar déjà derrière au départ n'est jamais retenu.

- [ ] **Step 6: BUILD, run.** Expected: les cinq tests passent, ainsi que `--filter='SpeedCamera.*|Route.*'`.

- [ ] **Step 7: Commit** `[routing] Fix the position of speed cameras along the route`

---

### Task 2: Phrase avec distance

**Files:**
- Modify: `libs/routing/turns_sound_settings.hpp/.cpp`, `libs/routing/turns_tts_text.hpp/.cpp`, `libs/routing/turns_notification_manager.hpp/.cpp`, `data/translations/sound-strings/fr.json/localize.json`, `data/translations/sound-strings/en.json/localize.json`
- Test: `libs/routing/routing_tests/turns_tts_text_tests.cpp`

**Interfaces:**
- Produces:
  - `VecPairDist const & GetSpeedCameraSoundedDist(measurement_utils::Units units);` Métrique : 50, 100, 150, 200, 250, 300, 350, 400, 500, avec les identifiants `in_N_meters`. Impérial : 100 à 1000 par pas de 100, puis 1500, identifiants `in_N_feet`.
  - `uint32_t GetNearestSpeedCameraDist(double distanceUnits, measurement_utils::Units units);` valeur de cette table la plus proche.
  - `std::string GetTtsText::GetSpeedCameraNotification(uint32_t distanceUnits, measurement_utils::Units units) const;` remplace la version sans argument.
  - `std::string NotificationManager::GenerateSpeedCameraText(double distanceMeters) const;` remplace la version sans argument.

La table est séparée de `GetAllSoundedDistUntilMeters` : y ajouter 150 et 350 donnerait des annonces de virage sans distance dans les langues non traduites.

- [ ] **Step 1: Write the failing tests**

```cpp
UNIT_TEST(SpeedCameraNearestDistTest)
// Metric : 0 -> 50, 139 -> 150, 361 -> 350, 368 -> 350, 900 -> 500. Imperial : 40 -> 100, 820 -> 800.

UNIT_TEST(SpeedCameraNotificationTextTest)
// JSON complet : in_100_meters "Dans cent mètres", speed_camera "radar de vitesse", unknown_camera "Radar de vitesse plus loin".
TEST_EQUAL(text.GetSpeedCameraNotification(100, Units::Metric), "Dans cent mètres, radar de vitesse", ());

UNIT_TEST(SpeedCameraNotificationTextFallbackTest)
// JSON sans speed_camera ni in_350_meters, avec in_300_meters "In 300 m", in_400_meters "In 400 m", unknown_camera "Camera ahead".
TEST_EQUAL(text.GetSpeedCameraNotification(350, Units::Metric), "In 300 m Camera ahead", ());
```

- [ ] **Step 2: BUILD.** Expected: échec de compilation, fonctions absentes.
- [ ] **Step 3: Implement.** Avec `speed_camera` : `<distance>, <speed_camera>`. Sans : `<distance> <unknown_camera>`. Une distance sans texte est remplacée par la plus proche qui en a un ; à égalité, la plus courte. `speed_camera_manager.cpp` passe sa distance restante au nouvel appel.
- [ ] **Step 4: Add the phrases** dans les deux JSON, au format `{"defaultMessage": "…"}` :

| Clé | fr | en |
|---|---|---|
| `speed_camera` | radar de vitesse | speed camera |
| `in_150_meters` | Dans cent cinquante mètres | In one hundred and fifty meters |
| `in_350_meters` | Dans trois cent cinquante mètres | In three hundred and fifty meters |

Puis `tools/unix/generate_json_strings.sh` ; `rg -c in_350_meters data/sound-strings/fr.json/localize.json` affiche 1.

- [ ] **Step 5: BUILD, run** `--filter='SpeedCamera.*|Get.*Test'`. Expected: PASS.
- [ ] **Step 6: Commit** `[routing] Say the distance to a speed camera`

---

### Task 3: Moment des annonces

**Files:**
- Create: `libs/routing/speed_camera_announcer.hpp`, `libs/routing/speed_camera_announcer.cpp` ; les ajouter à `libs/routing/CMakeLists.txt`
- Test: create `libs/routing/routing_tests/speed_camera_announcer_tests.cpp`, add it to `routing_tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `GetNearestSpeedCameraDist` (tâche 2).
- Produces:

```cpp
class SpeedCameraAnnouncer
{
public:
  struct Signals { bool m_voice = false; bool m_beep = false; };
  void Reset();  // nouveau radar
  Signals Update(double distanceM, double speedMpS, bool limitExceeded, measurement_utils::Units units);
  bool IsActive() const;  // vrai à partir de la première annonce
};
```

- [ ] **Step 1: Write the failing tests.** L'aide `Drive(kmh, startM, exceeded)` appelle `Update` une fois par seconde jusqu'au radar et rend, pour chaque voix, `GetNearestSpeedCameraDist` de la distance du moment, plus le nombre de bips.

```cpp
UNIT_TEST(SpeedCameraAnnouncer_DistancesBySpeed)
// Départ à 1000 m, puis 1005, 1010… 1035 m pour décaler les mesures GPS. Voix attendues :
// 30 -> {100, 50}, 50 -> {150, 50}, 80 -> {200, 100}, 90 -> {250, 100}, 110 -> {300, 100}, 130 -> {350, 150}

UNIT_TEST(SpeedCameraAnnouncer_FoundLate)
// 130 km/h depuis 120 m -> {100}. 50 km/h depuis 120 m -> {100, 50}.

UNIT_TEST(SpeedCameraAnnouncer_BeepOnce)
// 90 km/h : limite dépassée -> 1 bip, jamais à la même mesure qu'une voix ; non dépassée -> 0.

UNIT_TEST(SpeedCameraAnnouncer_NoSpeedOrStopped)
// Vitesse -1 ou 0, 100 mesures à 40 m -> une seule voix. À 200 m -> aucune.
```

- [ ] **Step 2: BUILD.** Expected: échec de compilation, classe absente.
- [ ] **Step 3: Implement `Update`.** Règles, dans l'ordre :
  1. Vitesse négative ramenée à 0. Distance négative : aucun signal.
  2. Seuil de `s` secondes : `GetNearestSpeedCameraDist(vitesse × s)`, ramené en mètres. Un seuil est atteint quand `distance - vitesse × 0,5 s <= seuil` : la mesure la plus proche à une mesure par seconde.
  3. Première annonce au seuil de 10 s.
  4. Rappel au seuil de 4 s, une seule fois. S'il est atteint avant d'avoir parcouru `vitesse × 3 s` depuis la première annonce, il est abandonné sans être dit. À l'arrêt, il est abandonné aussi.
  5. Bip : pas encore fait, limite dépassée, aucune voix à cette mesure, première annonce dite, et `vitesse × 3 s` parcourus depuis la dernière voix, pour ne pas la couvrir.
- [ ] **Step 4: BUILD, run** `--filter='SpeedCameraAnnouncer.*'`. Expected: PASS.
- [ ] **Step 5: Commit** `[routing] Time speed camera announcements by the speed`

---

### Task 4: Gestionnaire, modes et radar actif

**Files:**
- Modify: `libs/routing/speed_camera_manager.hpp/.cpp`, `libs/routing/following_info.hpp`, `libs/routing/routing_session.cpp` (`GetRouteFollowingInfo`)
- Modify: `libs/routing/routing_integration_tests/speed_camera_notifications_tests.cpp`
- Test: `libs/routing/routing_tests/speed_camera_manager_tests.cpp`, `libs/routing/routing_tests/routing_session_test.cpp`

**Interfaces:**
- Consumes: `SpeedCameraAnnouncer` (tâche 3), `GenerateSpeedCameraText(double distanceMeters)` (tâche 2), `MakeCameraRoute` (tâche 1).
- Produces:

```cpp
struct SpeedCameraAlert  // speed_camera.hpp
{
  double m_distanceM = 0.0;
  double m_limitMps = -1.0;  // < 0 : inconnue
  bool m_limitExceeded = false;
};
std::optional<SpeedCameraAlert> SpeedCameraManager::GetAlert() const;
std::optional<SpeedCameraAlert> FollowingInfo::m_speedCamera;
```

- [ ] **Step 1: Write the failing tests** (limite 80, sauf mention) :

```cpp
UNIT_TEST(SpeedCameraManager_DefaultModeIsAlways)   // sans clé "speed_cam_mode" enregistrée ; un Auto enregistré reste Auto
UNIT_TEST(SpeedCameraManager_AlwaysMode)            // 70 km/h : deux voix, 0 bip
UNIT_TEST(SpeedCameraManager_AutoMode)              // 70 km/h : rien, GetAlert() vide ; 100 km/h : voix, 1 bip, GetAlert() rempli
UNIT_TEST(SpeedCameraManager_AutoModeUnknownLimit)  // 70 km/h, limite inconnue : deux voix, 0 bip, m_limitMps < 0
UNIT_TEST(SpeedCameraManager_NeverMode)             // 100 km/h : ni voix, ni bip, ni GetAlert(), ni callback d'affichage
UNIT_TEST(SpeedCameraManager_AlertLifetime)         // vide avant la première annonce ; distance exacte à 1 m ensuite ; vide une fois le radar passé
UNIT_TEST(SpeedCameraManager_VoiceKeptUntilRead)    // GenerateNotifications non appelé à la mesure du seuil : dit à la suivante, avec la distance du moment
UNIT_TEST(SpeedCameraManager_CloseCameras)          // deux radars à 60 m d'écart, 90 km/h : le second est annoncé une fois, après le passage du premier
UNIT_TEST(FollowingInfoProvidesSpeedCamera)         // routing_session_test.cpp : m_speedCamera == GetAlert()
```

- [ ] **Step 2: BUILD.** Expected: échec de compilation, `GetAlert` absent.
- [ ] **Step 3: Implement.**
  - `m_mode` vaut `Always` par défaut.
  - Limite dépassée : limite connue et vitesse supérieure à elle. `IsSpeedLimitExceeded()` garde sa signature.
  - `Update` est appelé à chaque mesure en `Always` ; en `Auto`, seulement si la limite est dépassée ou inconnue ; jamais en `Never`.
  - Une voix demandée reste en attente jusqu'à `GenerateNotifications`, qui la formule avec la distance actuelle. Elle est oubliée quand le radar est passé.
  - `GetAlert()` est rempli tant que `IsActive()` et que le radar est devant.
  - Le marqueur sur la carte garde sa règle actuelle : affiché à partir de 1000 m.
  - Supprimer ce qui ne sert plus : `Interval` et `GetIntervalByDistToCam`, les fonctions `*Stat`, `IsSpeedHigh`, `SetNotificationFlags`, les compteurs et les constantes de zone et de freinage.
- [ ] **Step 4: Rewrite the integration tests** sur trois radars réels des cartes `/tmp/comaps/maps/261105` : un sur une route à double sens parcourue dans chaque sens, un sur autoroute, un hors du tracé de la route. Coordonnées relevées dans OpenStreetMap et citées par identifiant de nœud. Chaque test vérifie que le radar est trouvé et que `m_position` est à moins de 25 m du nœud. Pour la route à double sens, les deux trajets donnent la même position à 1 m près. Retirer les anciens tests de Moscou, écrits pour les zones supprimées.
- [ ] **Step 5: BUILD** `routing_tests routing_integration_tests`, puis lancer `routing_tests` en entier et `routing_integration_tests --filter='SpeedCamera.*'` avec `--data_path` et `--user_resource_path` vers les cartes. Expected: PASS. Remettre un instant `coef` au lieu de `1 - coef` : le test à double sens doit échouer.
- [ ] **Step 6: Commit** `[routing] Announce speed cameras twice and expose the active one`

---

### Task 5: Réglage Android

**Files:**
- Modify: `android/sdk/src/main/java/app/organicmaps/sdk/Framework.java`, `android/app/src/main/java/app/organicmaps/settings/VoiceInstructionsSettingsFragment.java` (`initSpeedCamerasPrefs`), `android/app/src/main/res/xml/prefs_voice_instructions.xml`

**Interfaces:**
- Consumes: JNI `nativeGetSpeedCamManagerMode`, déjà présent dans `Framework.cpp:1375`.
- Produces: `@NonNull public static SpeedCameraMode getSpeedCamerasMode()`.

- [ ] **Step 1:** Déclarer `private static native int nativeGetSpeedCamManagerMode();` et `getSpeedCamerasMode()`.
- [ ] **Step 2:** Dans le XML, `android:persistent="false"` et plus de `android:defaultValue`. Dans `initSpeedCamerasPrefs`, `setValue(Framework.getSpeedCamerasMode().name())` avant le résumé. Le cœur devient la seule source.
- [ ] **Step 3: Verify on the emulator** (`cd android && ./gradlew -Px64 installFdroidDebug`). Installer d'abord la version de `main`, ouvrir l'écran sans rien changer, puis installer celle-ci par-dessus : l'écran montre « Toujours avertir ». Choisir « Ne jamais avertir », relancer l'app : le choix est gardé.
- [ ] **Step 4: Commit** `[android] Read the speed camera mode from the core`

---

### Task 6: Bandeau Android

**Files:**
- Create: `android/sdk/src/main/java/app/organicmaps/sdk/routing/SpeedCameraInfo.java`, `android/app/src/main/java/app/organicmaps/widget/SpeedCameraBanner.java`, `android/app/src/main/res/layout/view_speed_camera_banner.xml`, `android/app/src/main/res/drawable/ic_speed_camera.xml` (d'après `data/styles/default/light/symbols/speedcam-m.svg`)
- Modify: `android/sdk/src/main/cpp/app/organicmaps/sdk/routing/RoutingInfo.hpp`, `android/sdk/src/main/java/app/organicmaps/sdk/routing/RoutingInfo.java`, `android/app/src/main/res/layout/layout_nav_top.xml`, `android/app/src/main/java/app/organicmaps/routing/NavigationController.java`

**Interfaces:**
- Consumes: `FollowingInfo::m_speedCamera` (tâche 4).
- Produces:
  - `SpeedCameraInfo(Distance distance, double limitMps, boolean limitExceeded)`, champs publics finaux de mêmes noms.
  - `@Nullable public final SpeedCameraInfo speedCamera` dans `RoutingInfo`, dernier paramètre du constructeur (Java et signature JNI ensemble).
  - `SpeedCameraBanner extends LinearLayout`, `void update(@Nullable SpeedCameraInfo info)` : `null` le cache. Les plans suivants le réutilisent hors navigation.

- [ ] **Step 1:** Transmettre le radar : `platform::Distance::CreateFormatted(m_distanceM)`, `null` sans radar actif.
- [ ] **Step 2:** Le bandeau, de gauche à droite : icône, texte existant `type_highway_speed_camera` (« Radar de vitesse », déjà traduit partout), distance par `Utils.formatDistance`, pastille `SpeedLimitView` de la limite, cachée si `limitMps < 0`. Fond `?navLanesBackgroundColor` ; `@color/dark_red` et texte blanc si `limitExceeded`. Coins de 8 dp comme `bg_nav_street`. `contentDescription` : texte, distance et limite, sans annonce automatique, car la voix parle déjà.
- [ ] **Step 3:** Dans `layout_nav_top.xml`, sous `@id/lanes`, avec les mêmes marges et contraintes horizontales, `gone` par défaut. `updateVehicle` appelle `update(info.speedCamera)` ; `updatePedestrian` appelle `update(null)`. `updateStreetView` ajoute la hauteur et la marge du bandeau visible à `setTopButtonsMarginTop`.
- [ ] **Step 4: Verify on the emulator.** Une carte française, un itinéraire qui passe un radar de limite connue, des positions simulées une fois par seconde à 90 km/h (`adb emu geo fix`, ou un GPX si la vitesse n'est pas transmise). Captures et logcat :
  - annonces vers 250 m et 100 m (texte envoyé à `TtsPlayer.speak`), un bip si la limite est dépassée ;
  - la distance du bandeau diminue, il devient rouge au-dessus de la limite, il disparaît après le radar ;
  - boutons de la carte non couverts, avec et sans voies, en thème clair et sombre, en portrait et en paysage ;
  - un radar sans limite connue : pas de pastille ;
  - tampon `crash` vide.
- [ ] **Step 5: Commit** `[android] Show the approaching speed camera while navigating`

---

### Task 7: Vérification finale

- [ ] **Step 1:** Skill `verify` sur l'ensemble : `clang-format` sans différence, `routing_tests` et `map_tests` en entier, build et lancement Android.
- [ ] **Step 2:** `rg -n 'GetIntervalByDistToCam|SpeedCameraManager::Interval' libs android iphone qt` ne trouve rien, et les fonctions citées pour iOS dans les contraintes existent toujours.
- [ ] **Step 3:** Préparer la suite : confirmer que les points `highway-speed_camera` d'une carte de `/tmp/comaps/maps/261105` se lisent avec leur position exacte, et noter le résultat dans la spec, section « Sens du radar ». Le plan 2 en dépend.
- [ ] **Step 4: Commit** `[docs] Record whether maps hold the exact camera position`
