# Alertes radars — plan 4 : Android Auto et iOS

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Le bandeau radar, avec sa distance en direct, s'affiche sur l'écran de la voiture (Android Auto) et sur iPhone, avec et sans itinéraire.

**Architecture:** Le cœur ne change pas. Android Auto dessine le `SpeedCameraBanner` existant par-dessus la carte, dans la surface où l'app dessine déjà la limite de vitesse. iOS reçoit le radar par `MWMNavigationDashboardEntity` et l'affiche dans une vue Swift, réutilisée hors navigation.

**Tech Stack:** Java Android (`androidx.car.app`), Objective-C++, Swift, UIKit et SwiftUI.

**Spec:** `docs/superpowers/specs/2026-12-23-alertes-radars-design.md`, sections « Bandeau à l'écran » et « Android Auto et iOS ». Étape 4 de « Ordre de réalisation ».

**Dépend de :** plan 1 pour les tâches 1 et 4, plan 3 pour les tâches 2 et 5. Avant de commencer, comparer les noms cités au code livré.

## Pourquoi pas l'alerte native

La documentation d'Android dit qu'une alerte affichée ne se met pas à jour : il faut en créer une autre, qui remplace la première ([Navigation, « Display in-context navigation alerts »](https://developer.android.com/training/cars/apps/navigation)). La distance y serait figée, puis fausse. Le demandeur a choisi le bandeau de l'app, dessiné sur la carte de la voiture.

## Global Constraints

- Contenu du bandeau : icône, « Radar de vitesse », distance en direct, pastille de limite si elle est connue. Rouge au-dessus de la limite.
- Il apparaît à la première annonce et disparaît dès que le radar est passé.
- Lisible en thème clair et sombre, et par un lecteur d'écran sur iPhone.
- Sans itinéraire : seulement quand la carte est à l'écran, avec le réglage du plan 3.
- La voix et le bip ne sont joués qu'une fois : avec un itinéraire, `NavigationService` (Android) et `MWMRouter` (iOS) s'en chargent déjà.
- Le bip sonne après la voix : `MediaPlayerWrapper.playbackAfterSpeech` sur Android, `playPendingWarningSound` sur iOS (écrit, jamais compilé).
- Sans itinéraire, une alerte sans nouvelle position depuis 3 s est cachée (`SpeedCameraWarner.MAX_LOCATION_AGE_MS`), et une position plus vieille est ignorée. Même règle dans la voiture et sur iPhone.
- iOS ne se compile pas sur cette machine. Aucun push sans l'accord du demandeur, donné pour ce push précis.
- Style `docs/JAVA_STYLE.md`, `OBJC_STYLE.md`, `SWIFT_STYLE.md`. Commits `[android] …` ou `[ios] …`, scellés par `jj describe -m` puis `jj new`. Jamais `nix/`, `.envrc`, `CLAUDE.md`, `.claude/`.

## Hors de ce plan

CarPlay garde son affichage actuel : une icône radar et la limite, avec un itinéraire seulement. La spec ne demande le bandeau que sur l'écran de l'iPhone.

## Review Focus

1. Voiture : ouvrir la recherche ou les favoris pendant une alerte change d'écran. Attendu : pas de seconde annonce, pas de bandeau qui clignote. Test en tâche 2.
2. Voiture : la surface est recréée (changement de thème, passage de la carte au téléphone puis retour). Attendu : le bandeau revient dans le bon état. Vérifié en tâches 1 et 2.
3. Petit écran de voiture : le bandeau ne couvre ni la vitesse, ni la position. Vérifié en tâche 3.
4. iPhone : voix coupée ou mode « sons seulement ». Attendu : le bandeau reste, la voix et le bip suivent le réglage. Test en tâche 5.
5. iPhone : fin de navigation ou app en arrière-plan devant un radar. Attendu : aucun bandeau oublié. Vérifié en tâche 6.

---

### Task 1: Android Auto avec un itinéraire

**Files:**
- Modify: `android/app/src/main/java/app/organicmaps/car/renderer/Renderer.java`, `SurfaceRenderer.java`, `SurfaceRendererLegacy.java`, `SurfaceCallback.java` (même dossier), `android/app/src/main/java/app/organicmaps/car/screens/NavigationScreen.java`, `android/app/src/main/java/app/organicmaps/widget/SpeedCameraBanner.java`

**Interfaces:**
- Consumes: `RoutingInfo.speedCamera`, `SpeedCameraBanner.update(@Nullable SpeedCameraInfo)`.
- Produces:
  - `public abstract void Renderer.setSpeedCamera(@Nullable SpeedCameraInfo info);` `null` le cache. Sans effet dans `SurfaceRendererLegacy`, comme la limite de vitesse.
  - `void SpeedCameraBanner.setNightMode(boolean night)` : couleurs explicites, car le contexte de la voiture n'a pas le thème de l'app et `?navLanesBackgroundColor` n'y existe pas.

- [ ] **Step 1:** Ajouter le bandeau à `mPillOverlay`, en haut au centre. Ce cadre suit déjà la zone visible, donc le bandeau reste hors des panneaux de la voiture. Largeur : 90 % de la zone visible, 480 dp au plus. Même échelle que la pastille de vitesse (`applyPillScale`).
- [ ] **Step 2:** `initSpeedPill` recrée les vues : garder le dernier `SpeedCameraInfo` et le remettre, comme `oldSpeedLimit`. `applyTheme` appelle `setNightMode`.
- [ ] **Step 3:** `NavigationScreen.updateTrip` appelle `setSpeedCamera(info != null ? info.speedCamera : null)` ; `onDestroy` et la fin du trajet appellent `setSpeedCamera(null)`.
- [ ] **Step 4:** `./gradlew -Px64 assembleFdroidDebug` et les tests unitaires Android. Expected: BUILD SUCCESSFUL.
- [ ] **Step 5: Commit** `[android] Show the approaching speed camera in the car`

---

### Task 2: Android Auto sans itinéraire

**Files:**
- Modify: `android/app/src/main/java/app/organicmaps/car/CarAppSession.java`, `android/app/src/main/java/app/organicmaps/car/screens/base/BaseMapScreen.java`
- Test: create `android/app/src/test/java/app/organicmaps/routing/SpeedCameraWarnerTest.java` si `SpeedCameraWarner` peut recevoir ses appels natifs par une interface ; sinon, vérification à l'écran en tâche 3

**Interfaces:**
- Consumes: `SpeedCameraWarner` (plan 3), `Renderer.setSpeedCamera` (tâche 1).

- [ ] **Step 1:** `CarAppSession` possède le `SpeedCameraWarner`, pas les écrans : chaque écran de carte s'arrête quand un autre s'ouvre, ce qui remettrait les annonces à zéro. La session écoute les positions entre `onStart` et `onStop`, seulement si `isCarDisplayUsed()` et hors navigation.
- [ ] **Step 2:** `onDisplayChangedToDevice`, `onStop` et le début d'une navigation appellent `stop()` et `setSpeedCamera(null)`.
- [ ] **Step 3:** `BaseMapScreen.onStop` appelle `nativeResetRoadSpeedLimit` à chaque changement d'écran : vérifier que cela ne coupe pas les alertes en cours (contrainte de la tâche 4 du plan 3).
- [ ] **Step 4:** `./gradlew -Px64 assembleFdroidDebug` et les tests. Expected: BUILD SUCCESSFUL.
- [ ] **Step 5: Commit** `[android] Warn about speed cameras in the car without a route`

---

### Task 3: Essai Android Auto

Le simulateur de voiture de Google (Desktop Head Unit) a besoin d'un téléphone avec Android Auto. L'image de l'émulateur local n'a pas été vérifiée pour cela.

- [ ] **Step 1:** Chercher si l'émulateur local peut faire tourner Android Auto avec le simulateur. Sinon, préparer l'APK et la liste ci-dessous pour un essai par le demandeur, sur son téléphone, voiture à l'arrêt ou au simulateur.
- [ ] **Step 2:** Vérifier, avec et sans itinéraire, positions simulées à 90 km/h :
  - bandeau visible à la première annonce, distance qui diminue, rouge au-dessus de la limite, disparition après le radar ;
  - une seule voix, même en ouvrant la recherche ou les favoris pendant l'alerte ;
  - passage de la carte au téléphone puis retour à la voiture ;
  - thème jour et nuit, petit écran (800 × 480) et grand écran, vitesse et position non couvertes.
- [ ] **Step 3:** Noter dans le rapport ce qui n'a pas pu être essayé.

---

### Task 4: Bandeau iPhone avec un itinéraire

**Files:**
- Create: `iphone/Maps/Core/Routing/MWMSpeedCameraInfo.h`, `iphone/Maps/Core/Routing/MWMSpeedCameraInfo.mm`, `iphone/Maps/Core/Routing/MWMSpeedCameraInfo+CPP.h`, `iphone/Maps/Classes/CustomViews/NavigationDashboard/Views/SpeedCameraBannerView.swift`
- Modify: `MWMNavigationDashboardEntity.h`, `MWMNavigationDashboardManager+Entity.mm`, `Views/MWMNavigationInfoView.mm` (dans `iphone/Maps/Classes/CustomViews/NavigationDashboard/`), `iphone/Maps/Bridging-Header.h` si nécessaire, `iphone/Maps/Maps.xcodeproj/project.pbxproj`
- Test: create `iphone/Maps/Tests/UI/SpeedCameraBannerViewTests.swift`

**Interfaces:**
- Consumes: `FollowingInfo::m_speedCamera` (plan 1).
- Produces:
  - `MWMSpeedCameraInfo` : `distance` et `distanceUnits` (`NSString`, par `platform::Distance::CreateFormatted`), `limitMps` (`double`, < 0 si inconnue), `limitExceeded` (`BOOL`). Suivre `MWMLaneInfo` pour la séparation entre l'en-tête Objective-C et celui en C++.
  - `@property(nonatomic, readonly, nullable) MWMSpeedCameraInfo * speedCamera;` dans `MWMNavigationDashboardEntity`.
  - `@objc(SpeedCameraBannerView) final class SpeedCameraBannerView: SolidTouchView`, `@objc func update(_ info: MWMSpeedCameraInfo?)` : `nil` le cache.

- [ ] **Step 1: Write the tests**

```swift
func testHiddenWithoutCamera()          // update(nil) -> isHidden
func testShowsDistanceAndLimit()        // "350", "m", 80 km/h -> textes affichés, pastille visible
func testHidesUnknownLimit()            // limitMps -1 -> pastille cachée
func testTurnsRedWhenSpeeding()         // limitExceeded -> fond rouge, puis retour à la couleur normale
func testAccessibilityLabel()           // type.highway.speed_camera, distance et limite dans le même texte
```

- [ ] **Step 2: Implement the view.** Même style que `NavigationLanesView` (coins de 8, fond `linkBlue`), texte `type.highway.speed_camera` déjà traduit, limite par `Measure(asSpeed:)`. Une seule zone d'accessibilité, sans annonce automatique, car la voix parle déjà.
- [ ] **Step 3: Place it.** Dans `MWMNavigationInfoView`, sous les voies, avec les mêmes contraintes horizontales, sur le modèle de `setupLanesViewIfNeeded` ; il remonte sous le nom de rue quand il n'y a pas de voies. `updateFollowingInfo` remplit `speedCamera` en voiture seulement. Les boutons de côté descendent par `sideButtonsAreaAffectDirections`, comme `NavigationStreetNameView`.
- [ ] **Step 4: Register the files** dans `project.pbxproj` : référence, groupe, fichier de compilation et phase « Sources » de la bonne cible, comme les quatre lignes de `NavigationLanesView.swift`. `rg -c` sur chaque nouveau fichier le confirme.
- [ ] **Step 5: Commit** `[ios] Show the approaching speed camera while navigating` (changé, pas encore compilé)

---

### Task 5: iPhone sans itinéraire

**Files:**
- Create: `iphone/Maps/Core/Routing/MWMSpeedCameraWarner.h`, `iphone/Maps/Core/Routing/MWMSpeedCameraWarner.mm`
- Modify: `iphone/Maps/Core/TextToSpeech/MWMTextToSpeech.h/.mm`, `iphone/Maps/Classes/MapViewController.mm`, `iphone/Maps/Model/Settings.swift`, `iphone/Maps/UI/Settings/SettingsNavigationView.swift`, `iphone/Maps/LocalizedStrings/en.lproj/Localizable.strings`, `iphone/Maps/LocalizedStrings/fr.lproj/Localizable.strings`, `project.pbxproj`
- Test: `iphone/Maps/Tests/Core/TextToSpeech/MWMTextToSpeechTests.mm`

**Interfaces:**
- Consumes: `UpdateSpeedCamerasWithoutRoute`, `StopSpeedCamerasWithoutRoute`, `AreSpeedCamerasWithoutRouteEnabled`, `EnableSpeedCamerasWithoutRoute` (plan 3), `SpeedCameraBannerView` (tâche 4).
- Produces: `- (void)playSpeedCameraVoice:(NSArray<NSString *> *)voice beep:(BOOL)beep;` dans `MWMTextToSpeech`.

- [ ] **Step 1: Voice.** `playRouteNotifications` ne dit rien hors itinéraire et `playWarningSound` relit le bip dans le cœur, qui l'a déjà rendu : d'où la nouvelle méthode. Voix si `allowsSpokenNotifications`, bip si `allowsSpeedCameraWarnings`, joué par `playPendingWarningSound`. Le code commun de la session audio est partagé, pas recopié. Test : voix coupée, rien n'est joué ; mode muet, rien n'est joué.
- [ ] **Step 2: Warner.** Un `MWMLocationObserver` qui agit seulement si la carte est visible (entre `viewDidAppear` et `viewWillDisappear`), l'app active et `[MWMRouter isRoutingActive]` faux. Sinon il appelle `StopSpeedCamerasWithoutRoute` une fois et cache le bandeau. Position convertie par la même fonction que `MWMLocationManager`. Les positions `EPredictor` sont ignorées : elles sont calculées, pas mesurées.
- [ ] **Step 3: Banner** en haut de `MapViewController`, sous la zone sûre, 480 points de large au plus.
- [ ] **Step 4: Setting.** Un `Toggle` sous le choix des radars dans `SettingsNavigationView`, désactivé si le mode est « Ne jamais avertir », lu et écrit dans le cœur par `Settings`. Même clé et mêmes textes que sur Android : `speedcams_without_route`.
- [ ] **Step 5: Commit** `[ios] Warn about speed cameras without a route` (changé, pas encore compilé)

---

### Task 6: Compilation et essai iOS

- [ ] **Step 1: Ask first.** Dire au demandeur quelle branche serait poussée, sur quel dépôt (`origin`, son fork), et ce que GitHub lancera. Attendre son accord pour ce push.
- [ ] **Step 2:** Après accord : pousser une branche dédiée, puis `gh workflow run ios-check.yaml --ref <branche>`. Expected: builds Debug et Release verts, tests compris. Chaque nouveau push pour corriger demande de le redire.
- [ ] **Step 3:** Remettre au demandeur la liste d'essai sur iPhone, avec et sans itinéraire : annonces et distance, couleur au-dessus de la limite, disparition après le radar, avec et sans voies, portrait et paysage, clair et sombre, VoiceOver, voix coupée, passage en arrière-plan devant un radar, fin de navigation devant un radar.
- [ ] **Step 4:** Rapporter ce qui est compilé, testé par GitHub, et ce qui reste à essayer sur un vrai iPhone.
