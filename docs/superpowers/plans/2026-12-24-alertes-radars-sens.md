# Alertes radars — plan 2 : sens du radar et radars manquants

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Chaque radar est annoncé sur les bonnes chaussées, y compris ceux que la carte rattache mal ou pas du tout.

**Architecture:** L'app lit les points radar affichés sur la carte et choisit elle-même leurs routes. Une fonction pure applique la règle ; une seconde lit la carte et rend la même table que `ReadSpeedCamsFromMwm`. Le calcul d'itinéraire et le mode sans itinéraire l'utilisent tous les deux.

**Tech Stack:** C++23 (`libs/routing`).

**Spec:** `docs/superpowers/specs/2026-12-23-alertes-radars-design.md`, section « Sens du radar ». Étape 2 de « Ordre de réalisation ».

**Dépend de :** plans 1 et 3 livrés (`GetCamerasAlongSegment`, `MwmRoadData::GetCameras`).

## Global Constraints

- Route à double sens : les deux sens. Chaussées séparées, radar au bord : cette chaussée seulement. Radar entre les deux : les deux.
- Un radar posé sur un point de la route (moins de 0,5 m) garde le rattachement de la carte.
- Aucun radar perdu : une entrée de la carte sans point radar à moins de 30 m est gardée telle quelle.
- La limite vient de l'entrée de la carte pour ce radar. Sans entrée, elle est inconnue ; ne pas la déduire de la route.
- Aucun radar dans les pays où `AreSpeedCamerasProhibited` est vrai.
- Le format des cartes et le générateur ne changent pas.
- Style `docs/CPP_STYLE.md`, `clang-format -i`. Commits `[routing] …`, scellés par `jj describe -m` puis `jj new`. Jamais `nix/`, `.envrc`, `CLAUDE.md`, `.claude/`.

## Préparation

Build et tests comme dans le plan 1. Cartes : `/home/datahearth/.claude/workspaces/comaps/alertes-radars-maps/261105`, en lecture seule.

## Review Focus

1. Route qui passe au-dessus ou en dessous (pont, tunnel) : le radar de l'autoroute ne doit pas aller à la rue du dessus. Test en tâche 1.
2. Bretelle entre le radar et l'autoroute : le radar reste sur la route la plus proche, comme aujourd'hui. Test en tâche 1.
3. Chaussée coupée en plusieurs morceaux à la hauteur du radar : une seule annonce. Test en tâche 2.
4. Carte ancienne sans point radar : même résultat qu'avant. Test en tâche 2.
5. Conduite à gauche : la règle ne dépend que de la position du radar entre les chaussées. Test en tâche 1.

---

### Task 1: Choisir les routes d'un radar

**Files:**
- Create: `libs/routing/speed_camera_matcher.hpp`, `libs/routing/speed_camera_matcher.cpp` ; les ajouter à `libs/routing/CMakeLists.txt` et à `xcode/routing/routing.xcodeproj/project.pbxproj`
- Test: create `libs/routing/routing_tests/speed_camera_matcher_tests.cpp`, add it to `routing_tests/CMakeLists.txt`

**Interfaces:**
- Produces:

```cpp
struct RoadNearCamera
{
  SegmentCoord m_segment;
  double m_coef = 0.0;       // depuis le début du tronçon
  double m_distanceM = 0.0;  // du radar à la route
  m2::PointD m_projection;
  m2::PointD m_direction;    // unitaire, dans le sens du tronçon
  bool m_isOneWay = false;
  bool m_isMinor = false;    // highway-track ou highway-service
  int m_layer = 0;
  HighwayType m_type;
};

// Indices dans |roads| des routes où annoncer le radar.
std::vector<size_t> ChooseCameraRoads(m2::PointD const & camera, std::vector<RoadNearCamera> const & roads);
```

- [ ] **Step 1: Write the failing tests**

```cpp
UNIT_TEST(ChooseCameraRoads_TwoWay)              // double sens à 5 m -> elle seule
UNIT_TEST(ChooseCameraRoads_BetweenCarriageways) // chaussées opposées à 5 et 8 m, de part et d'autre -> les deux ; idem en miroir (conduite à gauche)
UNIT_TEST(ChooseCameraRoads_OuterEdge)           // chaussée à 4 m, opposée à 18 m du même côté -> la première seule
UNIT_TEST(ChooseCameraRoads_SameDirection)       // deux sens uniques parallèles de même direction, radar entre les deux -> la plus proche seule
UNIT_TEST(ChooseCameraRoads_OtherClass)          // autoroute et bretelle opposée, radar entre les deux -> la plus proche seule
UNIT_TEST(ChooseCameraRoads_SkipsMinor)          // chemin à 10 m, autoroute à 20 m -> autoroute
UNIT_TEST(ChooseCameraRoads_OnlyMinor)           // voie de service à 5 m, rien d'autre à moins de 30 m -> voie de service
UNIT_TEST(ChooseCameraRoads_Slip)                // bretelle à 6 m, autoroute à 15 m -> bretelle
UNIT_TEST(ChooseCameraRoads_OtherLayer)          // autoroute à 8 m, route opposée d'un autre niveau de l'autre côté -> autoroute seule
UNIT_TEST(ChooseCameraRoads_TooFar)              // seule route à 31 m -> vide
```

- [ ] **Step 2: BUILD** `routing_tests`. Expected: échec de compilation, `ChooseCameraRoads` absent.
- [ ] **Step 3: Implement**, dans cet ordre :
  1. Garder les routes à 30 m au plus.
  2. Prendre la plus proche qui n'est pas `m_isMinor`, sinon la plus proche.
  3. Si elle est à sens unique, ajouter la plus proche des autres qui est à sens unique, de direction opposée (produit scalaire sous -0,8), de même `HighwayType` et de même niveau, et dont la projection est de l'autre côté du radar.
- [ ] **Step 4: BUILD, run** `--filter='ChooseCameraRoads.*'`. Expected: PASS.
- [ ] **Step 5: Commit** `[routing] Choose the roads a speed camera covers`

---

### Task 2: Lire les radars d'une carte

**Files:**
- Modify: `libs/routing/speed_camera_matcher.hpp/.cpp`, `libs/routing/index_graph_loader.cpp` (`ReceiveSpeedCamsFromMwm`), `libs/routing/mwm_road_data.cpp` (`GetCameras`)
- Test: `libs/routing/routing_integration_tests/speed_camera_notifications_tests.cpp`

**Interfaces:**
- Consumes: `ChooseCameraRoads`, `ReadSpeedCamsFromMwm`.
- Produces: `SpeedCamerasMapT LoadSpeedCameras(DataSource const & dataSource, MwmSet::MwmId const & mwmId, m2::RectD const & rect);` Radars dont le point est dans `rect`, avec les entrées de la carte qui n'ont pas de point.

- [ ] **Step 1: Write the failing tests** sur les vraies cartes, positions relevées dans la carte 261105 et citées dans le test :

```cpp
UNIT_TEST(SpeedCameraNotification_BetweenCarriageways) // A 620, nœud 1133526390 : annoncé dans les deux sens, à 1 m près
UNIT_TEST(SpeedCameraNotification_FarFromRoad)         // A 63, 43.7119513, -1.2283431, à 11 m : annoncé sur la chaussée proche, pas sur l'autre
UNIT_TEST(SpeedCameraNotification_BehindTrack)         // A 35, 48.5041884, 7.5759383, chemin à 10,7 m, autoroute à 20,7 m : annoncé sur l'autoroute
UNIT_TEST(SpeedCameraNotification_OuterEdge)           // un radar au bord extérieur : rien dans l'autre sens
```

- [ ] **Step 2: BUILD, run.** Expected: les trois premiers échouent, `OuterEdge` passe déjà.
- [ ] **Step 3: Implement.** Les points `highway-speed_camera` se lisent au niveau de zoom 13, le premier où ils existent ; au niveau maximal, la lecture d'une carte entière est environ 7 fois plus lente. Les routes voisines se lisent par `ForEachInRect` au niveau maximal, autour de chaque point seulement, avec `IsCarRoad`.
- [ ] **Step 4: Plug in.** Itinéraire : une lecture par carte, sur le fil du calcul, gardée dans `m_cachedCameras`. Sans itinéraire : carré de 2 km autour de la voiture, relu quand elle s'approche à 700 m du bord, car ce code tourne sur le fil de l'interface.
- [ ] **Step 5: BUILD** `routing_tests routing_integration_tests map_tests`, lancer les deux séries en entier et `--filter='(SpeedCameraNotification|SpeedCameraTracker).*'`. Expected: PASS.
- [ ] **Step 6: Commit** `[routing] Attach speed cameras to the right roads`

---

### Task 3: Mesure sur toute la France

- [ ] **Step 1: Count**, avec un outil jetable hors du dépôt, sur les 94 cartes : radars sans changement, avec une route ajoutée, avec une route remplacée, sans route. Ordre de grandeur attendu, d'après une simulation de la règle sans les niveaux : 3 292 inchangés, 425 avec une route ajoutée, 167 remplacés, 4 sans route. Un écart de plus de 10 % s'explique avant de continuer.
- [ ] **Step 2: Read by hand** 20 radars ajoutés et 20 remplacés, tirés avec une graine fixe, sur OpenStreetMap. Noter chaque erreur. Au-delà de 2 erreurs sur 40, corriger la règle et recommencer avec un autre tirage.
- [ ] **Step 3: Measure the cost** en build release : temps ajouté au calcul d'un itinéraire Toulouse-Paris, et durée maximale d'une relecture sans itinéraire. Au-delà de 10 % ou de 10 ms sur cette machine, le signaler avant d'aller plus loin.
- [ ] **Step 4: Repeat** `SpeedCameraTracker_AgainstRoutes` (plan 3) et donner les quatre nombres avant et après.

---

### Task 4: Vérification finale

- [ ] **Step 1:** Skill `verify` : `clang-format` sans différence, `routing_tests` et `map_tests` en entier, tests d'intégration des radars, build et lancement Android sur l'AVD `comaps-radars` seulement.
- [ ] **Step 2:** Sur l'émulateur, passer le radar de l'A 620 dans les deux sens, avec puis sans itinéraire : voix et bandeau dans les quatre cas.
