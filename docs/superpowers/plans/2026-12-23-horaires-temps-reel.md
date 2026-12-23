# Horaires de transport — plan 4 : temps réel et perturbations

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Quand le téléphone a du réseau, la fiche d'un arrêt Android montre les retards, les annulations et les perturbations publiés en GTFS-RT ou en SIRI-Lite par les réseaux installés ; sans réseau ou sans flux, elle reste celle d'aujourd'hui.

**Architecture:** L'annuaire décrit chaque flux (norme, type, accès, poids), déduit du catalogue et d'une requête par adresse. Dans `libs/timetable`, deux décodeurs (GTFS-RT par lecture directe du format binaire, SIRI par un seul lecteur d'événements alimenté par expat ou par un parcours du JSON) produisent le même modèle `RtFeed` ; `NetworkRealtime` répond, pour une course du tableau, « quel écart, annulée ou non » en cherchant dans le flux à partir des identifiants de la course affichée, et choisit les perturbations de l'arrêt. Dans `libs/map`, `TransitRealtime` télécharge hors du fil de l'interface, seulement pour les réseaux de la fiche ouverte, à la cadence que donnent le poids du flux, la connexion et les deux réglages. Android affiche, porte les réglages et les clés (SharedPreferences privées) et les pousse au cœur.

**Tech Stack:** C++23 (`libs/timetable`, `libs/map`, `platform::HttpClient`, expat par `coding/internal/xmlparser.hpp`, jansson par `cppjansson`), JNI, Java, Python 3 (bibliothèque standard), tests `UNIT_TEST`, JUnit, `unittest`.

**Spec:** `docs/superpowers/specs/2026-12-23-horaires-temps-reel-design.md`, qui remplace la section « Le temps réel » de `docs/superpowers/specs/2026-12-20-horaires-transport-design.md`. Entrées de travail : `.superpowers/sdd/2026-12-23-temps-reel/{map-core,map-map-android,map-directory,builder-check}.md`. Échantillons : `/tmp/claude-1000/s/886518855024/scratchpad/rt` (noté `RT/`).

## Questions ouvertes pour le demandeur

1. **Clés des flux fermés.** Aucun flux fermé n'a pu être lu : sans compte, on ne voit que la réponse 401.
   Constat ajouté par ce plan (observé dans `map-directory.md` §4) : les entrées SIRI d'Île-de-France Mobilités et de Lyon portent `skip: true` dans le catalogue, donc ne seront pas dans l'annuaire ; les flux fermés réellement retenus sont **Strasbourg CTS** (API officielle, `Basic`) et **Nantes Naolib** (paramètre `api-key`, type SIRI inconnu).
   - **Option A — vous fournissez une clé** (CTS d'abord, Naolib si possible) : les lecteurs SIRI et les trois formes de requête sont ajustés et vérifiés sur ce que ces serveurs envoient vraiment, y compris la correspondance de leurs identifiants avec les horaires installés. La tâche 13 gagne une vérification « clé valide ».
   - **Option B — pas de clé** : le chemin des clés est construit d'après la norme SIRI et les échantillons ouverts (SNCF et miroir CTS en XML, BlaBlaCar et TBM en JSON) et n'est vérifié qu'avec une clé fausse (401 → « clé refusée »). Un utilisateur qui colle une clé valide peut ne pas obtenir de temps réel, alors que l'écran des réseaux affiche « Temps réel : clé requise ».
   - **Recommandation : B maintenant, A dès qu'une clé CTS existe** (le miroir ouvert de CTS montre déjà que ses identifiants sont ceux du GTFS installé, donc le risque restant porte sur l'authentification et sur `general-message`, pas sur l'association).
   - **Ce que les tâches supposent : l'option B.** Tâches concernées : 5 (lecture XML de `general-message` et JSON de `situation-exchange` écrites d'après la norme, signalées « non vérifié sur flux réel »), 9 (formes de requête), 12 (dialogue de clé), 13 (clé fausse seulement).

## Constats qui calent ce plan (2026-12-23)

- `3party/protobuf` est en 3.3.0 sans `protoc` correspondant ; le sous-module est vide dans cet espace. GTFS-RT est donc lu à la main, sans dépendre de protobuf. Numéros de champ observés sur `RT/tisseo.pb` et `RT/feeds/8.pb` avec un parcours du format binaire : en-tête 1 (`timestamp` 3), entité 2 (`id` 1, `trip_update` 3, `vehicle` 4, `alert` 5) ; `trip_update` : `trip` 1 (`trip_id` 1, `schedule_relationship` 4, `route_id` 5), `stop_time_update` 2 (`stop_sequence` 1, `arrival` 2, `departure` 3 avec `time` 2, `stop_id` 4, `schedule_relationship` 5) ; `alert` : `active_period` 1 (`start` 1, `end` 2), `informed_entity` 5 (`route_id` 2), `header_text` 10, `description_text` 11 (`translation` 1 → `text` 1). Non observés dans ces deux fichiers, **à confirmer dans `gtfs-realtime.proto` officiel avant de coder** : `trip.start_time` 2, `trip.start_date` 3, `StopTimeEvent.delay` 1, `trip_update.delay` 5, `EntitySelector.agency_id` 1, `route_type` 3, `trip` 4, `stop_id` 5, `Translation.language` 2, valeurs `CANCELED` = 3, `SKIPPED` = 1, `NO_DATA` = 2.
- Identifiants SIRI et identifiants installés : SNCF `FR:ScheduledStopPoint::<UIC>` des deux côtés (observé dans le NeTEx du cache) mais UIC nu dans `situation-exchange` ; TBM enveloppe les identifiants GTFS (`bordeaux:StopPoint:BP:9829:LOC` pour `stop_id` 9829) ; le miroir CTS donne les identifiants GTFS tels quels.
- `situation-exchange` SNCF : 462 situations sur 499 visent des trains par numéro (`AffectedVehicleJourney/VehicleJourneyRef`), numéro que porte aussi `estimated-timetable` (`TrainNumbers/TrainNumberRef`).
- Android : `Utils.makeUrlSafe` masque déjà `(token|password|key)=…` dans les journaux de `HttpClient.java` ; les en-têtes ne sont pas journalisés. Les préférences partagées ne sont pas dans les règles d'inclusion de `backup_content*.xml`, contrairement à `settings.ini`.
- `ConnectionState.java` rend `NONE` pour un VPN ou l'Ethernet (inféré de sa lecture, non exécuté).
- Dans cet espace : `3party/protobuf/protobuf` est vide (`indexer` en a besoin pour `map_tests`) ; `.superpowers/` n'est pas ignoré, et la révision de travail contient déjà `.superpowers/sdd/2026-12-23-temps-reel/*.md` et ce plan (observé par `jj st`). La tâche 0 les sort du chemin avant la première révision de code.

## Global Constraints

- Aucune liste d'exceptions par réseau ou par pays, ni dans le code ni dans le script : tout se déduit du catalogue et de ce que les serveurs répondent (mémoire `feedback_transit_no_manual_overrides`). `data/transit_networks.json` n'est jamais retouché à la main.
- Android d'abord ; iOS et le bureau n'ont pas d'interface. Toute la logique (décodage, association, cadence, choix Wi-Fi/données) est dans le cœur ; Java affiche et stocke.
- Rien n'est téléchargé tant qu'aucune fiche d'arrêt n'est ouverte, ou si « Temps réel » est désactivé.
- Seuils, copiés de la spec : flux lourd au-delà de **2 Mo** ; flux léger toutes les **30 s** ; flux lourd **2 min** en Wi-Fi, à la demande en données mobiles ; économie désactivée : **30 s** pour tous ; flux dont l'horodatage a plus de **5 minutes** : horaire théorique, sans message ; perturbations : **trois** affichées puis « + N autres ».
- Un horaire théorique n'est jamais présenté comme du temps réel. Aucun message d'erreur parce qu'un flux manque ou échoue. Un flux illisible ne fait pas planter l'app et ne bloque pas les autres réseaux : les décodeurs rendent `std::nullopt`, aucun `CHECK` sur des données reçues.
- Clés : stockées dans un fichier de préférences privé d'Android, jamais dans `settings.ini` (sauvegardé dans le nuage) ; jamais journalisées (ni la clé, ni une adresse où elle a été substituée, ni un en-tête) ; envoyées seulement à l'adresse finale du flux, jamais en `http://`, jamais à l'adresse du catalogue qui redirige.
- Position des véhicules hors champ : `vehicle` et `vehicle-monitoring` sont ignorés ; le rappel est dans la dernière section.
- Types SIRI utilisés : `estimated-timetable`, `situation-exchange`, `general-message`. `stop-monitoring` n'est pas utilisé (il révélerait l'arrêt consulté).
- Textes Android en anglais et en français, aucun texte codé en dur ; paquet Java `app.organicmaps.*`.
- Style `docs/CPP_STYLE.md`, `docs/JAVA_STYLE.md` ; `clang-format -i` sur les fichiers C++ touchés ; commentaires seulement là où le code ne dit pas pourquoi.
- Révisions : une par tâche, sujet d'une ligne `[transit] …` (`[docs] …` pour la tâche 0), sans `Signed-off-by` ; `jj describe -m "…"` puis `jj new`. Jamais `git` (seule exception : les sous-modules). Jamais `nix/`, `.envrc`, `CLAUDE.md`, `.claude/`, `.superpowers/` dans une révision : la tâche 0 fait ignorer `.superpowers/` ; `jj st` avant chaque `jj describe` reste le contrôle, et une ligne `.superpowers/` qui y reparaît arrête la tâche.
- Build bureau : `CPATH=<libx11-dev>/include:<xorgproto>/include tools/unix/build_omim.sh -d -p ../transit-temps-reel-build <cibles>` ; binaires dans `../transit-temps-reel-build/omim-build-debug/`. Piège du binaire périmé : vérifier l'horodatage du binaire après le build et que `--list_tests` contient les nouveaux tests ; un filtre qui ne sélectionne rien affiche « All tests passed. ».
- Android, depuis `android/` : `./gradlew -Px64 assembleFdroidDebug`, `./gradlew -Px64 :app:testFdroidDebugUnitTest`, `./gradlew -Px64 :app:lintFdroidDebug`. Après un changement du C++ appelé par JNI, vérifier que `buildCMakeDebug[x86_64]` a relinké `liborganicmaps.so`.
- Les tâches sont exécutées l'une après l'autre dans ce seul espace de travail ; chacune part de la révision scellée par la précédente.

## Review Focus

1. Course de la veille encore en service après minuit (départ noté 24:30) et mise à jour GTFS-RT sans `start_date` : le retard s'applique à la course d'hier, pas à celle d'aujourd'hui du même identifiant. Test en tâche 7.
2. Corps reçu qui n'est pas le flux attendu (page HTML avec un code 200, protobuf coupé au milieu d'un entier ou d'une longueur qui dépasse le tampon, XML tronqué, JSON d'erreur) : pas de plantage, horaire théorique pour ce réseau, les autres réseaux gardent leur temps réel. Tests en tâches 3, 4 et 10.
3. Ligne en boucle qui passe deux fois au même arrêt : la mise à jour du second passage ne s'applique pas au premier. Test en tâche 7.
4. Passage du Wi-Fi aux données mobiles, fiche ouverte, flux lourd : le rafraîchissement automatique s'arrête et la ligne « Actualiser » apparaît ; l'inverse au retour du Wi-Fi. Test en tâche 10.
5. Clé contenant `&`, `=`, `+` ou une espace dans un accès par paramètre d'adresse : la valeur est encodée, seul ce paramètre change, les autres restent intacts. Test en tâche 9.

## Choix du planificateur

Les réponses proposées en catégorie (b) du `builder-check.md` sont **toutes adoptées comme choix du planificateur** ; le demandeur peut en renverser une sans toucher au reste. Numéros du builder-check, et tâche qui les porte :

| (b) | Choix | Tâche |
|---|---|---|
| 1, 4, 5, 6, 9 | Annuaire version 2 ; `realtime` = liste d'objets `{url, spec, kind, access, param, size}` ; 401 reconnu gardé avec son accès, 401/403 non reconnu écarté, autres erreurs gardées ouvertes ; taille seulement sur 200 ; types SIRI inutiles écartés ; type inconnu derrière un 401 gardé | 1, 2 |
| 2, 3 | Flux d'un réseau installé : ceux de l'annuaire livré s'il connaît l'identifiant, sinon ceux du manifeste ; fichier de données régénéré par le script entier sur `fr` | 2 |
| 7, 8, 11, 12, 13 | Redirection résolue sans clé, clé envoyée à l'adresse finale seulement, jamais en `http://` ; 401 sur un flux dit ouvert = panne ; « clé refusée » en mémoire ; corps dans un fichier temporaire, XML lu en flux | 9, 10 |
| 10, 17 | Une clé par (réseau, type d'accès) ; tous les flux joignables servent, le plus récent l'emporte pour une même course ; une adresse commune à plusieurs réseaux n'est téléchargée qu'une fois | 7, 10 |
| 14, 15, 16, 18 | Échec : délai doublé à chaque échec consécutif, plafonné à 5 min ; le rafraîchissement suivant part à la fin du précédent ; fil dédié ; dernier poids connu conservé sur disque | 9, 10 |
| 19 | Lecteur binaire écrit à la main | 3 |
| 21 à 26 | `frequencies.txt` : par `start_time`, sinon pas d'association ; sans `start_date` : le jour de service le plus proche ; `stop_id` dans l'ordre du parcours, `stop_sequence` seul appliqué seulement si cohérent avec des positions à partir de 0 ou de 1 ; `time` avant `delay` ; `NO_DATA` = théorique ; ADDED et autres ignorés ; horodatage absent = heure du téléchargement, futur accepté | 3, 7 |
| 27 à 32 | XML ou JSON au premier octet utile ; `Cancellation` de course et d'arrêt ; heure prévue comparée à la minute ; départage par ligne puis destination, sinon rien ; `ExtraJourney` non affiché ; canaux `Perturbation` et `Information` | 4, 5, 7 |
| 34 à 41 | Chaque départ porte heure estimée, heure prévue, marque temps réel, annulation ; couleur par départ et pastille en tête de rangée ; écart en minutes entières signées, masqué à zéro, jamais sur une annulation ; flux manuel de plus de 5 min : départs théoriques, la ligne reste ; « Actualiser » rafraîchit tous les flux non automatiques de la fiche ; arrêt en arrière-plan ; réseau périmé : ni temps réel ni perturbation ; ouverture et fermeture signalées par le fragment | 6, 8, 10, 11 |
| 42 à 46 | Tous les champs d'un sélecteur doivent tenir ; sélecteur de course seule : seulement si la course est affichée ; agence seule = tout le réseau ; ordre arrêt, ligne, réseau ; balises HTML retirées | 3, 8 |
| 47, 48, 49 | Deux interrupteurs en tête de l'écran des réseaux, en SharedPreferences, poussés au cœur ; émulateur pour le build, Pixel pour les scénarios ; coût du flux SNCF mesuré et rapporté, livré tel que conçu | 12, 13 |

Écarts et ajouts par rapport au builder-check, également choix du planificateur :

- **(b) 20 remplacé.** Pas d'index « identifiant → course » sur l'horaire : la recherche part de la course affichée (`Timetable::TripId`) vers le flux, indexé par identifiant. Seul reste un ensemble des identifiants de course partagés (`frequencies.txt`).
- **(b) 33 simplifié.** Fenêtre de retour fixe de 2 h quand un réseau a du temps réel (`Collect` examine déjà toutes les courses) ; même résultat que « le plus grand retard, plafonné à 2 h ».
- **Identifiant technique.** Deux références désignent le même objet si elles sont égales, ou si leurs identifiants techniques le sont : dernière composante non vide séparée par `:`, une composante finale `LOC` étant ignorée (forme `[fournisseur]:[type]:[sous-type]:[identifiant]:LOC` du profil SIRI/NeTEx France). Règle de norme, pas de liste par réseau.
- **Perturbations visant des trains.** Un `AffectedVehicleJourney` est un sélecteur de course ; il s'affiche si l'une de ses références (identifiant ou numéro de train) est celle d'une course affichée, connue par l'identifiant installé ou par la course `estimated-timetable` qui lui a été associée.
- **Connexion `NONE`** (VPN, Ethernet) traitée comme données mobiles pour la cadence : on tente, en ménageant.
- **Journal.** Une ligne `LINFO` par téléchargement : hôte seul, code, octets, durées. Jamais le chemin ni les paramètres.

---

## Structure des fichiers

| Fichier | Rôle |
|---|---|
| `tools/python/transit_networks/build_directory.py`, `test_build_directory.py` | Type SIRI, accès, poids de chaque flux ; annuaire version 2 |
| `libs/timetable/realtime_feed.hpp` | Description d'un flux dans l'annuaire (`RealtimeFeed`) |
| `libs/timetable/network_directory.{hpp,cpp}`, `network_store.cpp` | Lecture de la version 2, manifeste |
| `libs/timetable/realtime.{hpp,cpp}` | Modèle décodé `RtFeed`, `TechnicalId`, nettoyage des textes |
| `libs/timetable/gtfs_rt_decoder.{hpp,cpp}` | GTFS-RT → `RtFeed` |
| `libs/timetable/siri_decoder.{hpp,cpp}` | SIRI-Lite XML et JSON → `RtFeed` |
| `libs/timetable/departures.{hpp,cpp}`, `stop_board.{hpp,cpp}` | Départs et tableau avec temps réel et perturbations |
| `libs/timetable/realtime_matcher.{hpp,cpp}` | `RealtimeIndex`, `SharedTripIds`, `NetworkRealtime` |
| `libs/timetable/realtime_policy.{hpp,cpp}` | Cadence, reprise après échec, fraîcheur |
| `libs/timetable/realtime_fetcher.{hpp,cpp}` | Requête selon l'accès, `HttpRealtimeFetcher` |
| `libs/timetable/timetable_tests_support/fake_realtime_fetcher.hpp`, `realtime_bytes.hpp` | Faux téléchargeur ; fabrique d'octets GTFS-RT pour les tests |
| `libs/map/transit_realtime.{hpp,cpp}` | Téléchargements, calendrier, clés, état par flux |
| `libs/map/transit_networks_manager.{hpp,cpp}`, `framework.{hpp,cpp}` | Branchement : fiche ouverte, tableau, état des clés |
| `tools/timetable_tool/timetable_tool.cpp` | `rt-dump`, `rt-board` pour vérifier sur fichiers réels |
| `android/sdk/.../transit/*.java`, `android/sdk/src/main/cpp/.../transit/*.cpp` | Modèle Java et JNI |
| `android/app/.../placepage/sections/*`, `android/app/.../settings/*`, `res/layout`, `res/values*` | Fiche, écran des réseaux, textes |

---

### Task 0: Sceller le plan, sortir `.superpowers/` des révisions

**Files:**
- Create: `.superpowers/.gitignore` (non suivi, il s'ignore lui-même)

Aucun code. Sans cette tâche, le `jj describe` de la tâche 1 scellerait dans `[transit] Describe real-time feeds…` les notes de travail et ce plan, déjà présents dans la révision de travail.

- [ ] **Step 1: Constater.** `jj st` → `A .superpowers/sdd/2026-12-23-temps-reel/…` et `A docs/superpowers/plans/2026-12-23-horaires-temps-reel.md`, rien d'autre. Autre chose : s'arrêter et le signaler.
- [ ] **Step 2: Faire ignorer `.superpowers/`** sans toucher aux réglages du demandeur : `printf '*\n' > .superpowers/.gitignore` (le motif `*` couvre aussi ce fichier, qui n'est donc jamais suivi), puis `jj file untrack .superpowers`. Les fichiers restent sur le disque. Si `jj file untrack` refuse (« not ignored »), ne pas contourner : demander au demandeur s'il accepte une ligne `.superpowers/` dans le `.git/info/exclude` du dépôt racine (ce fichier porte ses exclusions locales), puis recommencer.
- [ ] **Step 3: Vérifier.** `jj st` → une seule ligne, `A docs/superpowers/plans/2026-12-23-horaires-temps-reel.md` ; `ls .superpowers/sdd/2026-12-23-temps-reel/` montre toujours les notes. Contre-épreuve : `touch .superpowers/essai && jj st` → toujours une seule ligne ; `rm .superpowers/essai`.
- [ ] **Step 4: Sceller le plan seul.** `jj describe -m "[docs] Plan real-time timetables"` puis `jj new`. `jj st` → aucune modification.

---

### Task 1: Script de l'annuaire — décrire chaque flux temps réel

**Files:**
- Modify: `tools/python/transit_networks/build_directory.py`, `tools/python/transit_networks/test_build_directory.py`

`data/transit_networks.json` n'est pas régénéré ici (tâche 2, avec le lecteur C++ qui le comprend).

**Interfaces:**
- Produces (fonctions pures, testées sur des réponses enregistrées en littéraux) :
  - `siri_kind(title, url, final_url, head=b"") -> str | None` : `"estimated-timetable"`, `"situation-exchange"`, `"general-message"`, `""` (type inconnu), ou `None` (type inutile, flux écarté). Cherche dans cet ordre le titre, l'adresse, l'adresse finale puis le début du contenu, sans tenir compte de la casse : `estimated-timetable` (pluriel accepté) ou `siri-et` ; `situation-exchange` ; `general-message` ; types inutiles `stop-monitoring`, `vehicle-monitoring`, `lines-discovery`, `stoppoints-discovery`, `check-status`. Dans le contenu : `EstimatedTimetableDelivery`, `SituationExchangeDelivery`, `GeneralMessageDelivery`.
  - `feed_access(status, www_authenticate, final_url) -> tuple[str, str | None] | None` : `("open", None)` pour tout sauf 401/403 ; 401 avec `WWW-Authenticate` commençant par `Basic` → `("basic", None)`, par `Key` → `("header", None)` ; sinon 401 dont l'adresse finale a un paramètre nommé exactement (casse ignorée) `api-key`, `apikey`, `api_key`, `key` ou `token` → `("query", <nom tel qu'écrit>)` ; autre 401 ou 403 → `None`.
  - `describe_realtime(source, probe) -> dict | None` où `probe = {"status": int | None, "www_authenticate": str | None, "final_url": str, "size": int | None, "head": bytes}` (`status` `None` : pas de réponse). Rend `{"url": <adresse du catalogue>, "spec": "gtfs-rt" | "siri", "kind": … (SIRI, absent si inconnu), "access": …, "param": … (accès `query`), "size": … (statut 200)}`. Un flux SIRI de type inconnu n'est gardé que si l'accès n'est pas `open`.
  - `probe_realtime(url) -> dict` : la seule fonction qui touche le réseau ; GET avec l'agent `CoMaps-transit-directory`, délai 60 s, lit le corps en flux pour le compter (plafond 64 Mio), garde les 64 premiers Kio dans `head`, rattrape `urllib.error.HTTPError` pour lire le statut, `WWW-Authenticate` et l'adresse finale.
  - `select_feeds(catalogue)` : `realtime` devient la liste des **sources** du catalogue (`spec` `gtfs-rt` ou `siri`, non `skip`) du même `name` ; `main` les sonde avec le même `ThreadPoolExecutor` et écrit `"version": 2`.

- [ ] **Step 1: Écrire les tests** (`unittest`, noms en phrases) :
  - `test_siri_kind_reads_title_then_addresses` : titre « Horaires en temps réel : API SIRI-lite estimated-timetable » → `estimated-timetable` ; titre muet et adresse finale `https://data.grandlyon.com/siri-lite/2.0/estimated-timetables.json` → `estimated-timetable` ; adresse `https://cdn.k118.de/siri-et/fr/cts/latest.xml` → `estimated-timetable` ; titre « Infos trafic : general-message » → `general-message` ; `…/sncf-siri-lite-situation-exchange` → `situation-exchange`.
  - `test_siri_kind_drops_useless_types` : `stop-monitoring`, `vehicle-monitoring`, `lines-discovery`, `stoppoints-discovery`, `check-status` → `None`.
  - `test_siri_kind_falls_back_to_content` : titre « Siri-lite », adresse `…/realtime/siri`, `head` contenant `<SituationExchangeDelivery` → `situation-exchange` ; `head` vide → `""`.
  - `test_feed_access_from_recorded_responses` : `(401, 'Basic realm=""', …cts…)` → `("basic", None)` ; `(401, "Key", …prim…)` → `("header", None)` ; `(401, None, "https://api.okina.fr/gateway/sem/realtime/siri?api-key=x")` → `("query", "api-key")` ; `(401, None, "https://h/f")` → `None` ; `(403, None, "https://h/f")` → `None` ; `(200, None, "https://h/f.json?AccountKey=abc")` → `("open", None)` ; `(401, None, "https://h/f.json?AccountKey=abc")` → `None` (`AccountKey` n'est pas un nom reconnu) ; 404, 500, 204 et `None` → `("open", None)`.
  - `test_describe_realtime` : GTFS-RT 200 de 121 000 octets → `{"url", "spec": "gtfs-rt", "access": "open", "size": 121000}` sans `kind` ni `param` ; SIRI Nantes (401, paramètre `api-key`, type inconnu) → `{"spec": "siri", "access": "query", "param": "api-key"}` sans `kind` ni `size` ; SIRI de type inconnu en 200 → `None` ; GTFS-RT en 404 → gardé `open` sans `size`.
  - `test_select_feeds_pairs_siri_by_name` : remplace l'assertion actuelle « siri ne donne rien » ; une source `siri` du même `name` qu'une source statique figure dans `realtime` ; `skip` toujours respecté ; `gbfs` toujours écarté.
- [ ] **Step 2: Lancer** `python3 -m unittest discover -s tools/python/transit_networks -p 'test_*.py'` → échecs (`ImportError` sur les nouveaux noms).
- [ ] **Step 3: Implémenter.** Un échec de sonde ne fait jamais échouer le script ; le compte rendu sur stderr donne, par statut, le nombre de flux gardés et écartés.
- [ ] **Step 4: Lancer** les tests → tous passent (25 existants plus les nouveaux). Contre-épreuve : accepter `AccountKey` dans `feed_access` → `test_feed_access_from_recorded_responses` échoue ; remettre.
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Describe real-time feeds in the network directory script"` puis `jj new`.

---

### Task 2: Annuaire version 2 dans le cœur, fichier de données régénéré

**Files:**
- Create: `libs/timetable/realtime_feed.hpp`
- Modify: `libs/timetable/network_directory.{hpp,cpp}`, `libs/timetable/network_store.cpp`, `libs/timetable/CMakeLists.txt`, `data/transit_networks.json`
- Test: `libs/timetable/timetable_tests/network_directory_tests.cpp`, `network_store_tests.cpp`, `libs/map/map_tests/transit_networks_manager_tests.cpp` (JSON d'essai en version 2)

**Interfaces:**
- Consumes: le format écrit par la tâche 1.
- Produces:

```cpp
namespace timetable
{
struct RealtimeFeed
{
  enum class Spec : uint8_t { GtfsRt, Siri };
  // Read from the content when Unknown.
  enum class Kind : uint8_t { Unknown, EstimatedTimetable, SituationExchange, GeneralMessage };
  enum class Access : uint8_t { Open, Basic, Header, Query };

  std::string m_url;
  Spec m_spec = Spec::GtfsRt;
  Kind m_kind = Kind::Unknown;
  Access m_access = Access::Open;
  // Name of the query parameter that carries the key, for Access::Query.
  std::string m_param;
  // Bytes of the answer when the directory was built; 0 when unknown.
  uint64_t m_size = 0;

  bool operator==(RealtimeFeed const &) const = default;
};
std::string DebugPrint(RealtimeFeed::Access access);
}  // namespace timetable
```
  - `NetworkInfo::m_realtimeUrls` est remplacé par `std::vector<RealtimeFeed> m_realtime;`. `kSupportedVersion = 2` ; la version 1 n'est plus lue (le fichier est livré avec l'app).
  - Manifeste du magasin (`network_store.cpp`) : `realtime` écrit en objets ; à la lecture, une chaîne (ancien manifeste) donne un flux `GtfsRt`, `Open`.

- [ ] **Step 0: Préparer l'espace.** Si `3party/protobuf/protobuf` est vide : `git submodule update --init --recursive` (exception permise). Build de `timetable_tests` et `map_tests` dans `../transit-temps-reel-build` ; les tests existants passent avant toute modification.
- [ ] **Step 1: Écrire les tests** :
  - `NetworkDirectory_ReadsRealtimeFeeds` : annuaire version 2 avec trois flux (`gtfs-rt` ouvert de `size` 121000 ; `siri` `estimated-timetable` `basic` ; `siri` sans `kind`, `query`, `param` `api-key`) → trois `RealtimeFeed` aux champs attendus.
  - `NetworkDirectory_SkipsUnusableFeeds` : `spec` inconnu, `access` inconnu, `url` absente, élément qui n'est pas un objet → ignorés un par un, le réseau reste. Accès `query` sans `param` → ignoré.
  - `NetworkDirectory_RejectsVersion1` : `Load` rend `false`.
  - `NetworkStore_ManifestKeepsRealtimeFeeds` : installer puis recharger le magasin → mêmes `m_realtime`.
  - `NetworkStore_ReadsOldRealtimeManifest` : manifeste écrit avec `"realtime": ["https://rt/a"]` → un flux `GtfsRt`, `Open`, cette adresse.
  - `NetworkDirectory_LoadsTheShippedFile` : `GetPlatform().GetReader("transit_networks.json")` → `Load` vrai, `Size() > 400` (échoue tant que le fichier livré est en version 1 ; passe après l'étape 4).
- [ ] **Step 2: Lancer** `timetable_tests --filter='NetworkDirectory_.*|NetworkStore_.*'` → échec de compilation.
- [ ] **Step 3: Implémenter**, adapter les JSON d'essai existants (`"version": 2`, `"realtime": []`).
- [ ] **Step 4: Régénérer** : `python3 tools/python/transit_networks/build_directory.py --country fr --borders data/borders --cache /tmp/claude-1000/s/886518855024/scratchpad/dircache --out data/transit_networks.json --report /tmp/claude-1000/s/886518855024/scratchpad/planner/directory.csv` (le cache évite de retélécharger les 478 archives). Attendu, à rapporter avec les chiffres : `"version": 2` ; environ 478 réseaux (la liste peut bouger avec le catalogue) ; `horaires-sncf` avec deux flux `siri` ouverts (`estimated-timetable` avec une `size` proche de 19 Mo, `situation-exchange`) ; le réseau CTS avec des flux `basic` et le miroir ouvert ; Naolib avec un flux `query` `api-key` ; aucun flux `stop-monitoring`. Vérifier par `python3 -c` qu'aucune valeur de paramètre de clé ne figure dans le fichier pour un flux `query` (l'adresse écrite est celle du catalogue).
- [ ] **Step 5: Lancer** `timetable_tests` et `map_tests --filter='TransitNetworksManager_.*'` → passent, `NetworkDirectory_LoadsTheShippedFile` compris.
- [ ] **Step 6: Sceller.** `jj describe -m "[transit] Describe real-time feeds in the directory, version 2"` puis `jj new`.

---

### Task 3: Modèle temps réel et décodeur GTFS-RT

**Files:**
- Create: `libs/timetable/realtime.{hpp,cpp}`, `libs/timetable/gtfs_rt_decoder.{hpp,cpp}`, `libs/timetable/timetable_tests_support/realtime_bytes.hpp`, `libs/timetable/timetable_tests/gtfs_rt_decoder_tests.cpp`, `realtime_tests.cpp`
- Modify: les deux `CMakeLists.txt`, `tools/timetable_tool/timetable_tool.cpp`

**Interfaces:**
- Produces:

```cpp
namespace timetable
{
struct RtStopUpdate
{
  std::string m_stopId;
  std::optional<uint32_t> m_stopSequence;
  // Departure when the feed gives one, else arrival. 0: not given.
  int64_t m_aimedUtc = 0;     // SIRI only
  int64_t m_expectedUtc = 0;
  std::optional<int32_t> m_delaySec;
  bool m_skipped = false;
  bool m_noData = false;
};

struct RtTripUpdate
{
  // GTFS-RT trip_id; SIRI DatedVehicleJourneyRef, else VehicleJourneyRef.
  std::string m_tripId;
  // Other names of the same journey: SIRI VehicleJourneyRef, train numbers.
  std::vector<std::string> m_refs;
  std::string m_routeId, m_lineName, m_destination;
  std::optional<Date> m_startDate;
  std::optional<uint32_t> m_startSec;
  bool m_cancelled = false;
  std::optional<int32_t> m_delaySec;
  std::vector<RtStopUpdate> m_stops;
};

struct RtText { std::string m_lang, m_text; };

// Every non-empty field must hold. All empty: the whole network.
struct RtSelector
{
  std::string m_routeId, m_stopId;
  std::vector<std::string> m_tripRefs;
  int32_t m_routeType = -1;
};

struct RtAlert
{
  // [start, end) in UTC seconds, 0 for an open side. No period: in force.
  std::vector<std::pair<int64_t, int64_t>> m_periods;
  std::vector<RtSelector> m_selectors;
  std::vector<RtText> m_title, m_text;
};

struct RtFeed
{
  // 0 when the feed gives none.
  int64_t m_timestampUtc = 0;
  std::vector<RtTripUpdate> m_trips;
  std::vector<RtAlert> m_alerts;
};

std::string_view TechnicalId(std::string_view ref);
bool SameRef(std::string_view a, std::string_view b);
// Strips tags, decodes &amp; &lt; &gt; &quot; &apos; &nbsp; and numeric entities, collapses blanks.
std::string CleanAlertText(std::string_view text);

std::optional<RtFeed> DecodeGtfsRt(std::string_view bytes);
}  // namespace timetable
```
  - `realtime_bytes.hpp` (namespace `timetable::tests_support`) : `std::string Varint(uint64_t)`, `std::string Field(uint32_t number, uint64_t value)`, `std::string Field(uint32_t number, std::string_view bytes)`, pour composer des flux dans les tests.
  - `timetable_tool rt-dump <gtfs-rt|siri> <fichier>` : horodatage, nombre de courses, de mises à jour d'arrêt, d'annulations, de perturbations ; « unreadable » si le décodeur rend `nullopt`. (`siri` est branché en tâche 4.)

- [ ] **Step 1: Écrire les tests** (flux composés avec `Field`) :
  - `Realtime_TechnicalId` : `FR:ScheduledStopPoint::87313437` → `87313437` ; `bordeaux:StopPoint:BP:9829:LOC` → `9829` ; `87175000` → `87175000` ; `stop_point:SP_5126` → `SP_5126` ; chaîne vide → vide. `SameRef("87175000", "FR:ScheduledStopPoint::87175000")` vrai ; `SameRef("A", "B")` faux.
  - `Realtime_CleanAlertText` : `<p>Ligne&nbsp;B : trafic <b>interrompu</b></p>\n<p>Reprise &#224; 18&nbsp;h</p>` → `Ligne B : trafic interrompu Reprise à 18 h`.
  - `GtfsRt_TripUpdate` : en-tête `timestamp` 1798051568 ; une entité avec `trip_id` "T1", `route_id` "R1", `start_date` "20261223", `start_time` "25:10:00" ; deux `stop_time_update` (`stop_id` "A", `departure.delay` 120 ; `stop_sequence` 5, `arrival.time` 1798052000 seulement) → champs attendus, `m_startSec` 90 600, second arrêt `m_expectedUtc` 1798052000 pris de l'arrivée.
  - `GtfsRt_NegativeDelay` : `delay` −60 (entier signé sur 10 octets) → −60.
  - `GtfsRt_Relationships` : course `CANCELED` → `m_cancelled` ; arrêt `SKIPPED` → `m_skipped` ; arrêt `NO_DATA` → `m_noData` ; course `ADDED` → absente du résultat ; `trip_update.delay` 90 sans arrêt → `m_delaySec` 90.
  - `GtfsRt_Alert` : deux `active_period`, sélecteurs (arrêt ; ligne ; `agency_id` seul → sélecteur vide ; `trip.trip_id` seul → `m_tripRefs` ; `route_type` 3), `header_text` en `fr` et `en`, `description_text` avec HTML → nettoyé.
  - `GtfsRt_IgnoresVehiclesAndUnknownFields` : entité `vehicle`, champ inconnu de chaque type de codage (entier, 64 bits, longueur, 32 bits) → le reste est lu.
  - `GtfsRt_Unreadable` (Review Focus 2) : `<html><body>503</body></html>` ; flux valide coupé au milieu d'un entier ; longueur annoncée plus grande que le reste ; chaîne vide → `nullopt` pour les trois premiers, `RtFeed` vide accepté pour la chaîne vide ; aucun plantage sous ASan/debug.
- [ ] **Step 2: Lancer** `timetable_tests --filter='GtfsRt_.*|Realtime_.*'` → échec de compilation.
- [ ] **Step 3: Implémenter.** Un petit lecteur sur `std::string_view` (entier variable, 64 bits, longueur, 32 bits) dont chaque lecture vérifie les bornes ; les sous-messages sont lus par tranches. Confirmer d'abord dans `gtfs-realtime.proto` officiel les numéros listés « à confirmer » dans les constats.
- [ ] **Step 4: Lancer** les tests → passent. Puis, sur fichiers réels (non livrés) : `for f in RT/tisseo.pb RT/feeds/*.pb; do timetable_tool rt-dump gtfs-rt $f; done` → aucun plantage ; rapporter combien sont lisibles (attendu : 265 décodés d'après la spec, 168 avec des courses, 70 avec des perturbations ; écart à expliquer).
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Decode GTFS-RT trip updates and alerts"` puis `jj new`.

---

### Task 4: SIRI-Lite `estimated-timetable`, XML et JSON

**Files:**
- Create: `libs/timetable/siri_decoder.{hpp,cpp}`, `libs/timetable/timetable_tests/siri_decoder_tests.cpp`
- Modify: les deux `CMakeLists.txt`, `tools/timetable_tool/timetable_tool.cpp` (`rt-dump siri`)

**Interfaces:**
- Consumes: `RtFeed` (tâche 3) ; `XmlParser` (`coding/internal/xmlparser.hpp`), `base::StringToTimestamp` (`base/timer.hpp`), `cppjansson`.
- Produces:

```cpp
namespace timetable
{
// XML or JSON, told apart by the first non-blank byte.
std::optional<RtFeed> DecodeSiri(std::string_view body);
// Streams XML in 64 KiB chunks; the file is never held as one string. JSON is loaded whole.
std::optional<RtFeed> DecodeSiriFile(std::string const & path);
// Dispatches on the spec; GTFS-RT files are read whole.
std::optional<RtFeed> DecodeFeedFile(RealtimeFeed::Spec spec, std::string const & path);
}  // namespace timetable
```

- [ ] **Step 1: Écrire les tests** :
  - `Siri_EstimatedTimetableXml` : document minimal (espace de noms par défaut, forme SNCF) avec `ResponseTimestamp` `2026-12-23T18:44:53.422Z`, un `EstimatedVehicleJourney` : `LineRef` `FR:Line::abc:`, `PublishedLineName` `K20`, `DestinationName` `Toulouse Matabiau`, `FramedVehicleJourneyRef` (`DataFrameRef` `2026-12-23`, `DatedVehicleJourneyRef` `FR:VehicleJourney::8494:LOC`), `VehicleJourneyRef` identique, `TrainNumbers/TrainNumberRef` `849418`, un `RecordedCall` et un `EstimatedCall` (`StopPointRef` `FR:ScheduledStopPoint::87611004`, `AimedDepartureTime` `2026-12-23T20:04:00+01:00`, `ExpectedDepartureTime` `2026-12-23T20:09:00+01:00`) → horodatage 1798051493 ; `m_tripId`, `m_refs` = {`849418`} (sans doublon), `m_routeId`, `m_lineName`, `m_destination`, `m_startDate` ; deux arrêts dans l'ordre du document ; `m_aimedUtc` et `m_expectedUtc` = 19:04 et 19:09 UTC.
  - `Siri_TerminusUsesArrival` : appel sans heures de départ → heures d'arrivée.
  - `Siri_NoExpectedTime` : appel avec `Aimed…` seul → `m_expectedUtc` 0 ; avec `ActualDepartureTime` seul → pris comme heure estimée.
  - `Siri_Cancellation` : `Cancellation` `true` au niveau course → `m_cancelled` ; au niveau appel → `m_skipped`.
  - `Siri_SkipsExtraJourneys` : course `ExtraJourney` `true` → absente.
  - `Siri_PrefixedXml` : le même document avec `siri:` devant chaque élément → même résultat.
  - `Siri_JsonCamelCaseWithoutWrapper` : forme BlaBlaCar (pas de `Siri`, racine = la livraison, `estimatedJourneyVersionFrame[].estimatedVehicleJourney[]`, références `{"value": …}`, noms en tableaux `[{"value", "lang"}]`, `cancellation` booléen, `recordedCalls.recordedCall[]`) → mêmes champs.
  - `Siri_JsonPascalCaseWithWrapper` : forme TBM (`Siri.ServiceDelivery.EstimatedTimetableDelivery[]`, `VehicleJourneyRef` seul, `Status` `false`) → `m_tripId` = `bordeaux:ServiceJourney:b_268435555_23:LOC`, `Status` sans effet.
  - `Siri_Unreadable` (Review Focus 2), un cas par ligne ; seul un document entier qui porte une livraison est accepté :
    - XML coupé au milieu (le document valide du premier test, tronqué à la moitié : erreur d'expat au dernier tampon) → `nullopt`, même si des courses ont déjà été lues ;
    - `<html>` non fermé → `nullopt` ;
    - JSON invalide (`{"Siri": {`) → `nullopt` ;
    - corps vide ou fait de blancs → `nullopt` ;
    - JSON bien formé sans aucune livraison, `{"error":"Unauthorized"}` → `nullopt` ; de même un XML bien formé sans livraison (`<Error/>`) ;
    - livraison présente mais sans course (`EstimatedTimetableDelivery` vide, en XML et en JSON) → `RtFeed` vide, accepté.
  - `Siri_TruncatedFileIsUnreadable` : le même XML coupé, écrit dans un fichier → `DecodeSiriFile` rend `nullopt` (la lecture par tranches ne rend pas ce qu'elle a lu avant la coupure).
  - `Siri_FileMatchesString` : le document XML écrit dans un fichier temporaire → `DecodeSiriFile` rend la même chose que `DecodeSiri`.
- [ ] **Step 2: Lancer** `timetable_tests --filter='Siri_.*'` → échec de compilation.
- [ ] **Step 3: Implémenter.** Un seul lecteur d'événements (`Push`, `AddAttr`, `Pop`, `CharData`), sur le modèle de `NetexReader` (`netex_importer.cpp`) : noms locaux (préfixe retiré), décisions prises au `Pop` d'après le nom et les parents, sans dépendre de la racine. Le résultat n'est rendu que si l'analyse est allée au bout sans erreur **et** si au moins un élément de livraison a été vu (`EstimatedTimetableDelivery`, `SituationExchangeDelivery`, `GeneralMessageDelivery`, ou, pour la forme sans enveloppe, `EstimatedJourneyVersionFrame`) ; sinon `nullopt` : un téléchargement coupé ou une réponse d'erreur ne doit pas passer pour un flux vide, qui remplacerait le temps réel déjà en mémoire (tâche 10). Le JSON y est rejoué : clé → élément au nom dont la première lettre est mise en capitale ; tableau → élément répété ; objet `{"value": x, "lang": l}` → texte `x` et attribut `xml:lang` ; booléens → `true`/`false`. Ainsi les deux dialectes JSON et le XML partagent toutes les règles.
- [ ] **Step 4: Lancer** les tests → passent. Sur fichiers réels : `timetable_tool rt-dump siri` sur `RT/sncf-et.xml` (attendu : 2 481 courses moins 41 `ExtraJourney`, 51 annulées ; relever durée et mémoire maximale avec `/usr/bin/time -v`), `RT/siri-samples/cts-et.xml` (353), `blablacar-et.body` (344), `tbm-et.body` (10).
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Decode SIRI-Lite estimated timetables in XML and JSON"` puis `jj new`.

---

### Task 5: SIRI-Lite `situation-exchange` et `general-message`

**Files:**
- Modify: `libs/timetable/siri_decoder.cpp`
- Test: `libs/timetable/timetable_tests/siri_decoder_tests.cpp`

**Interfaces:**
- Consumes: le lecteur de la tâche 4. Produces: `RtFeed::m_alerts` rempli par `DecodeSiri*`. Un même document peut porter plusieurs livraisons.

Suppose l'option B de la question ouverte : `general-message` en XML et `situation-exchange` en JSON sont écrits d'après la norme, sans flux réel pour les confronter. Les noms `Affects/Networks/AffectedNetwork` et `AffectedLine/LineRef` sont **à confirmer dans le XSD SIRI 2.0** (`siri_situationAffects`) avant de coder ; l'échantillon SNCF n'en contient pas.

- [ ] **Step 1: Écrire les tests** :
  - `Siri_SituationForAStop` : le `PtSituationElement` cité dans `map-directory.md` §7 (ascenseur de Saint-Dizier) → une perturbation ; période `2026-12-23T06:10:00+01:00`–`23:59:00+01:00` ; un sélecteur d'arrêt `87175000` ; titre `FR` « Ascenseur hors service à Saint-Dizier. », texte = `Description` (`Detail` n'est pas lu).
  - `Siri_SituationLanguages` : `Summary` en `FR` et `EN` → deux `RtText` ; la langue est gardée telle qu'écrite.
  - `Siri_SituationForJourneys` : `Affects/VehicleJourneys/AffectedVehicleJourney` avec `VehicleJourneyRef` `876366` et `TrainNumbers/TrainNumberRef` `876366`, plus un `Route/StopPoints/AffectedStopPoint` → un sélecteur dont `m_tripRefs` = {`876366`} ; l'arrêt de `Route` ne crée pas de sélecteur d'arrêt.
  - `Siri_SituationForLinesAndNetwork` : `AffectedLine/LineRef` → sélecteur de ligne ; `Affects` vide → un sélecteur vide (tout le réseau).
  - `Siri_SituationJson` : la situation d'arrêt en JSON, conventions de la tâche 4 → même résultat.
  - `Siri_GeneralMessageJson` : forme TBM (`GeneralMessageDelivery[].GeneralMessage[]`, `InfoChannelRef` `Perturbation`, `ValidUntilTime`, `Content.LineRef[]`, deux `Message` `shortMessage` et `longMessage`) → période `(0, ValidUntilTime)`, un sélecteur par ligne, titre = message court, texte = message long. Un seul message → titre seul. `StopPointRef` → sélecteur d'arrêt. Ni ligne ni arrêt → sélecteur vide.
  - `Siri_GeneralMessageXml` : `GeneralMessageDelivery/InfoMessage` avec les mêmes champs → même résultat (les deux noms `InfoMessage` et `GeneralMessage` sont acceptés).
  - `Siri_GeneralMessageChannels` : `Information` gardé ; `Commercial` écarté ; canal absent gardé.
  - `Siri_MixedDeliveries` : un document avec une livraison `EstimatedTimetable` et une `SituationExchange` → courses et perturbations.
- [ ] **Step 2: Lancer** → les nouveaux tests échouent.
- [ ] **Step 3: Implémenter.** Titres et textes passent par `CleanAlertText`.
- [ ] **Step 4: Lancer** `timetable_tests --filter='Siri_.*'` → passent. Sur fichiers réels : `rt-dump siri RT/siri-samples/sncf-sx.xml` → 499 perturbations ; `tbm-gm.body` → 66.
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Decode SIRI-Lite situations and general messages"` puis `jj new`.

---

### Task 6: Départs et tableau qui acceptent le temps réel

**Files:**
- Modify: `libs/timetable/departures.{hpp,cpp}`, `libs/timetable/stop_board.{hpp,cpp}`, `tools/timetable_tool/timetable_tool.cpp`, `android/sdk/src/main/cpp/app/organicmaps/sdk/transit/TransitDepartures.cpp` (adaptation mécanique : `ToJavaRow` copie `m_timeUtc` ; l'interface Java ne change qu'en tâche 11), `libs/map/map_tests/transit_networks_manager_tests.cpp` (adaptation mécanique : `row.m_departures[0].m_timeUtc` aux lignes 537 et 691, seuls usages de `m_departures` dans `libs/map`)
- Test: `libs/timetable/timetable_tests/departures_tests.cpp`, `stop_board_tests.cpp`

**Interfaces:**
- Produces:

```cpp
namespace timetable
{
struct RtPassage
{
  bool m_known = false;
  int32_t m_delaySec = 0;
  bool m_cancelled = false;
};

class RealtimeLookup
{
public:
  virtual ~RealtimeLookup() = default;
  virtual RtPassage Find(Date serviceDate, PatternIdx pattern, uint32_t tripInPattern, uint32_t pos) const = 0;
};

uint32_t constexpr kRealtimeLookBackSec = 2 * 60 * 60;

// Departure gains: int32_t m_delaySec = 0; bool m_realtime = false; bool m_cancelled = false; uint32_t m_pos;
// m_waitSec counts to the estimated time, or to the scheduled time of a cancelled departure.
Departures GetDepartures(Timetable const & tt, std::vector<StopIdx> const & stops, Date date, uint32_t secOfDay,
                         size_t maxPerRow = 3, Modes modes = kAllModes, RealtimeLookup const * realtime = nullptr);

struct BoardDeparture
{
  // Estimated when m_realtime, else scheduled.
  int64_t m_timeUtc = 0;
  int64_t m_scheduledUtc = 0;
  bool m_realtime = false;
  bool m_cancelled = false;
  bool operator==(BoardDeparture const &) const = default;
};
// BoardRow::m_departures becomes std::vector<BoardDeparture>, sorted by m_timeUtc (a cancelled one by m_scheduledUtc).
// BoardSource gains: RealtimeLookup const * m_realtime = nullptr;
}  // namespace timetable
```

- [ ] **Step 1: Écrire les tests** avec un `FakeLookup` (table `(date, pattern, trip, pos) → RtPassage`) et les aides de `stop_board_tests.cpp` :
  - `Departures_LateTripStays` : course prévue 10 min avant maintenant, retard 900 s → présente, `m_waitSec` 300, `m_realtime`.
  - `Departures_EarlyTripLeaves` : prévue dans 60 s, écart −120 s → absente.
  - `Departures_OrderFollowsEstimatedTime` : deux courses d'une rangée, la première retardée au-delà de la seconde → ordre inversé.
  - `Departures_CancelledKeepsItsSlot` : trois courses dont la deuxième annulée → trois départs, le deuxième `m_cancelled` à son heure prévue ; une course annulée dont l'heure prévue est passée → absente.
  - `Departures_UnknownStaysTheoretical` : `m_known` faux → identique au résultat sans temps réel ; et `realtime == nullptr` → résultats des tests existants inchangés.
  - `Departures_LookBackIsTwoHours` : course prévue 2 h 01 avant, retard 3 h → absente ; prévue 1 h 59 avant, retard 2 h 05 → présente.
  - `Departures_DelayNeverChangesRow` : deux rangées (deux directions), un retard → chaque départ reste dans sa rangée.
  - `StopBoard_CarriesRealtime` : un départ retardé de 60 s → `m_timeUtc` = prévu + 60, `m_scheduledUtc` = prévu, `m_realtime` ; un annulé → `m_cancelled`, `m_timeUtc` = prévu ; les rangées restent triées par premier départ non annulé.
- [ ] **Step 2: Lancer** `timetable_tests --filter='Departures_.*|StopBoard_.*'` → échec de compilation.
- [ ] **Step 3: Implémenter.** L'ajustement se fait dans `Collect`, avant le filtre sur l'heure, le tri et la coupe : avec un `realtime`, une course est examinée dès `prévu + kRealtimeLookBackSec >= maintenant` ; elle est gardée si son heure estimée (ou prévue, si elle est inconnue ou annulée) n'est pas passée. Adapter les tests existants à `BoardDeparture`, ceux de `map_tests` compris : `BoardRow::m_departures` change de type, et tout ce qui le lit doit compiler dans cette révision, pas en tâche 10.
- [ ] **Step 4: Lancer** `timetable_tests` → tous passent ; build de `timetable_tool` et de `map_tests`, puis `map_tests --filter='TransitNetworksManager_.*'` → passent (sans changement de comportement) ; depuis `android/`, `./gradlew -Px64 assembleFdroidDebug` → vert, `liborganicmaps.so` relinké (le JNI de `TransitDepartures.cpp` a changé). Contre-épreuve : retirer la fenêtre de retour → `Departures_LateTripStays` échoue ; remettre.
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Let departures and the stop board carry real-time estimates"` puis `jj new`.

---

### Task 7: Associer un flux aux courses installées

**Files:**
- Create: `libs/timetable/realtime_matcher.{hpp,cpp}`, `libs/timetable/timetable_tests/realtime_matcher_tests.cpp`
- Modify: les deux `CMakeLists.txt`, `tools/timetable_tool/timetable_tool.cpp`

**Interfaces:**
- Consumes: `RtFeed`, `SameRef`, `TechnicalId` (tâche 3) ; `RealtimeLookup`, `RtPassage` (tâche 6) ; `ServiceTimeToUtc`, `UtcOffsetFn`.
- Produces:

```cpp
namespace timetable
{
// A decoded feed with the lookups the board needs. Immutable; built off the gui thread.
class RealtimeIndex
{
public:
  // |fetchedAtUtc| stands in for a missing header timestamp.
  RealtimeIndex(RtFeed feed, int64_t fetchedAtUtc);
  int64_t TimestampUtc() const;
  RtFeed const & Feed() const;
  // By exact id, else by technical id when it names one journey only.
  std::vector<RtTripUpdate const *> TripsById(std::string_view tripId) const;
  struct Call { RtTripUpdate const * m_trip; RtStopUpdate const * m_stop; };
  // Calls at a stop (by technical id) whose aimed time falls in the minute of |aimedUtc|.
  std::vector<Call> CallsAt(std::string_view stopId, int64_t aimedUtc) const;
};

// Trip ids that several trips share (GTFS frequencies.txt).
class SharedTripIds
{
public:
  explicit SharedTripIds(Timetable const & tt);
  bool Contains(std::string_view tripId) const;
};

class NetworkRealtime : public RealtimeLookup
{
public:
  // |tt|, |shared| must outlive the object. |feeds| may be empty.
  NetworkRealtime(Timetable const & tt, SharedTripIds const & shared,
                  std::vector<std::shared_ptr<RealtimeIndex const>> feeds, int64_t nowUtc, UtcOffsetFn offset);
  RtPassage Find(Date serviceDate, PatternIdx pattern, uint32_t tripInPattern, uint32_t pos) const override;
  // The journey matched to a trip, to resolve alerts that name journeys. nullptr when none.
  RtTripUpdate const * MatchedTrip(Date serviceDate, PatternIdx pattern, uint32_t tripInPattern) const;
};
}  // namespace timetable
```
  - `timetable_tool rt-board <fichier.cmtt> <lat> <lon> <rayon> <gtfs-rt|siri> <flux> [<AAAA-MM-JJTHH:MM:SSZ>]` : tableau des passages à cet endroit, à l'instant donné ou à l'horodatage du flux, chaque départ suivi de `rt +N`, `annulé` ou rien ; dernière ligne : nombre de courses du flux associées sur le nombre total.

Règles d'association, dans l'ordre, pour la course `T` du jour de service `D` à la position `p` :

1. **Par identifiant.** Les mises à jour `U` de `TripsById(TripId(T))`, en écartant : celles dont `m_startDate` diffère de `D` ; si l'identifiant est partagé (`SharedTripIds`), celles dont `m_startSec` est absent ou diffère de `T.m_startSec` ; celles sans `m_startDate` pour lesquelles `D` n'est pas, parmi la veille, le jour et le lendemain où `T` circule, le jour dont l'heure prévue est la plus proche de l'heure donnée par `U` (première heure absolue d'un arrêt associé, sinon `nowUtc` comparé à l'intervalle de circulation de `T`). S'il en reste plusieurs (plusieurs flux), celle du flux à l'horodatage le plus récent.
2. **Par arrêt et heure prévue** (si rien en 1). L'association est celle de la **course entière**, pas de la position `p` : elle est cherchée une fois par (`D`, `T`) et vaut ensuite pour toutes les positions. Parcourir les positions `q` de `T` dans l'ordre du parcours ; à chacune, `CallsAt(StopId(arrêt de q), ServiceTimeToUtc(D, DepartureSec(T, q)))`, ou l'heure d'arrivée au terminus. Aucun appel à `q` (le flux ne cite pas cet arrêt) : position suivante. Un seul appel : sa course `U` est associée à `T`, la recherche s'arrête. Plusieurs : garder ceux dont la ligne correspond (`m_lineName` égal au nom court de la ligne sans tenir compte de la casse, ou `SameRef(m_routeId, Route::m_id)`), puis ceux dont `m_destination` est égale au texte de direction sans tenir compte de la casse ; s'il en reste un seul, associé ; sinon position suivante. Aucune position ne donne un appel unique : pas d'association. La course `U` trouvée passe ensuite par la règle 3, comme une course trouvée par identifiant : c'est ce qui donne un écart à un arrêt que le flux ne cite pas.
   Le résultat des règles 1 et 2 (une `U` ou « aucune ») est gardé dans un cache `mutable` de `NetworkRealtime`, par (`D`, parcours, course) : `Find` est appelé pour chaque position et `MatchedTrip` pour chaque course affichée, et ni l'un ni l'autre ne refait la recherche. L'objet est construit et lu sur un seul fil (celui du tableau), le cache n'a pas de verrou.
3. **Écart à `p`.** Les arrêts de `U` sont rattachés aux positions du parcours par `SameRef` sur l'identifiant d'arrêt, dans l'ordre du parcours (chaque arrêt de `U` prend la première position non encore dépassée) ; un arrêt donné par `stop_sequence` seul est rattaché comme position seulement si toutes les séquences de `U` sont cohérentes avec des positions à partir de 0 ou à partir de 1, sinon ignoré. Pour un arrêt rattaché : écart = heure estimée − heure prévue installée (`m_expectedUtc`), sinon `m_delaySec` ; pour SIRI, écart = `m_expectedUtc − m_aimedUtc`. À `p` : l'arrêt rattaché à `p` s'il existe (`m_skipped` → annulé ; `m_noData` ou aucune heure → inconnu) ; sinon le dernier arrêt rattaché avant `p` propage son écart (`m_noData` propage « inconnu ») ; sinon `U.m_delaySec` ; sinon inconnu. `U.m_cancelled` → annulé à toute position.

- [ ] **Step 1: Écrire les tests**, sur un horaire du `TimetableBuilder` (arrêts A, B, C, D ; ligne « 14 », direction « Marengo » ; courses T1 08:00 et T2 08:10 ; fuseau `ParisOffset`) et des `RtFeed` construits en mémoire :
  - `Matcher_GtfsRtDelayPropagates` : T1, retard 120 à B seulement → inconnu à A, 120 à B, C et D ; un second arrêt D à 0 → 120 à C, 0 à D.
  - `Matcher_GtfsRtAbsoluteTime` : `m_expectedUtc` = prévu + 180 à B → 180.
  - `Matcher_GtfsRtTripDelayOnly`, `Matcher_GtfsRtCancelledTrip`, `Matcher_GtfsRtSkippedStop` (annulé à B, écart propagé à C), `Matcher_GtfsRtNoData` (inconnu à B et après, jusqu'à un nouvel arrêt renseigné).
  - `Matcher_StartDateSelectsTheDay` : mise à jour datée d'hier → inconnue pour la course d'aujourd'hui.
  - `Matcher_NoStartDateAfterMidnight` (Review Focus 1) : course quotidienne 24:30 → 24:50, maintenant 00:35 locale, mise à jour sans date avec une heure absolue à 00:52 → 120 s pour le jour de service d'hier, inconnue pour celui d'aujourd'hui.
  - `Matcher_LoopVisitsStopTwice` (Review Focus 3) : parcours A, B, C, B, D ; mises à jour `stop_id` B (+60) puis `stop_id` B (+300) → 60 à la position 1, 300 à la position 3.
  - `Matcher_StopSequenceOnly` : séquences 1, 2, 3, 4 sur quatre arrêts → appliquées comme positions 0 à 3 ; séquences 10, 20 → ignorées.
  - `Matcher_FrequencyTripsNeedStartTime` : deux courses du même identifiant ; mise à jour avec `m_startSec` de la seconde → elle seule ; sans `m_startSec` → aucune.
  - `Matcher_NewestFeedWins` : deux index, +60 (ancien) et +240 (récent) → 240.
  - `Matcher_SiriByJourneyId` : `m_tripId` = identifiant installé ; puis `bordeaux:ServiceJourney:T1:LOC` contre `T1` → associé par identifiant technique ; arrêts `bordeaux:StopPoint:BP:B:LOC`.
  - `Matcher_SiriByStopAndAimedTime` : `m_tripId` inconnu, un seul appel dans le flux, à B, dont `m_aimedUtc` est l'heure prévue de T1 à B plus 20 s, `m_expectedUtc` +300 → pour T1 : inconnu à A (aucun arrêt rattaché avant), 300 à B, et 300 à C et à D alors que le flux n'a aucun appel à ces arrêts (la course est associée par B, puis la règle 3 propage) ; rien pour T2 à aucune position.
  - `Matcher_SiriMatchedFromALaterStop` : `m_tripId` inconnu, appels à C (+120) et D (+60) seulement → `Find` de T1 à D rend 60 et à C rend 120, la course étant trouvée par C ; `MatchedTrip(T1)` rend cette course.
  - `Matcher_SiriAmbiguousStopThenUniqueStop` : deux courses du flux à la même minute à B, sans ligne ni destination, dont une seule a un appel à C à l'heure de T1 → T1 associée par C.
  - `Matcher_MatchIsSearchedOncePerTrip` : un `RealtimeIndex` d'essai qui compte les appels à `CallsAt` (ou un compteur exposé pour le test) ; `Find` sur les quatre positions de T1 puis `MatchedTrip(T1)` → le compte n'augmente plus après le premier `Find`.
  - `Matcher_SiriTieBrokenByLineThenDestination` : deux lignes à la même minute à B ; le flux donne `m_lineName` → la bonne ; sans ligne mais avec `m_destination` → la bonne ; ni l'un ni l'autre → aucune.
  - `Matcher_SiriCancelledCall`, `Matcher_SiriNoExpectedTime` (inconnu).
  - `Matcher_MatchedTrip` : rend la course du flux pour T1, `nullptr` pour T2.
- [ ] **Step 2: Lancer** `timetable_tests --filter='Matcher_.*'` → échec de compilation.
- [ ] **Step 3: Implémenter** selon les règles ci-dessus.
- [ ] **Step 4: Lancer** les tests → passent. Contre-épreuves : rattacher les arrêts sans tenir compte de l'ordre → `Matcher_LoopVisitsStopTwice` échoue ; ne chercher l'appel qu'à la position demandée → `Matcher_SiriByStopAndAimedTime` échoue à C ; remettre.
- [ ] **Step 5: Vérifier sur fichiers réels** (rien de livré) : importer le GTFS Tisséo du cache (`timetable_tool import …/dircache/tisseo-reseau-transport-urbain-toulousain.zip <tmp>/tisseo.cmtt`), puis `rt-board` à Jean Jaurès (43.6057, 1.4490, 150) avec `RT/tisseo.pb` ; importer le NeTEx SNCF, `rt-board` à Toulouse-Matabiau (43.6113, 1.4536, 150) avec `RT/sncf-et.xml`. Rapporter le taux de courses associées de chaque flux ; un taux nul sur l'un des deux est un défaut à corriger avant de sceller (identifiants à comparer à la main sur trois courses).
- [ ] **Step 6: Sceller.** `jj describe -m "[transit] Match real-time feeds to installed trips"` puis `jj new`.

---

### Task 8: Perturbations de l'arrêt

**Files:**
- Modify: `libs/timetable/realtime_matcher.{hpp,cpp}`, `libs/timetable/stop_board.{hpp,cpp}`, `tools/timetable_tool/timetable_tool.cpp` (`rt-board` liste les perturbations)
- Test: `libs/timetable/timetable_tests/realtime_matcher_tests.cpp`, `stop_board_tests.cpp`

**Interfaces:**
- Consumes: tâches 3, 6, 7.
- Produces:

```cpp
namespace timetable
{
struct BoardAlert
{
  enum class Scope : uint8_t { Stop, Line, Network };
  std::string m_networkId;
  Scope m_scope = Scope::Network;
  std::string m_title, m_text;
};

struct BoardTrip { Date m_serviceDate; PatternIdx m_pattern; uint32_t m_tripInPattern; };

// In NetworkRealtime. Alerts in force at the |nowUtc| of the constructor; m_networkId is left empty.
std::vector<BoardAlert> Alerts(std::vector<StopIdx> const & stops, Modes modes,
                               std::vector<BoardTrip> const & shown, std::string_view lang) const;

// BoardSource gains: NetworkRealtime const * m_alertSource = nullptr;  (m_realtime keeps its type, for the fakes)
// StopBoard gains: std::vector<BoardAlert> m_alerts;  (Stop, then Line, then Network; no duplicates)
StopBoard BuildStopBoard(std::vector<BoardSource> const & sources, int64_t nowUtc, UtcOffsetFn const & offset,
                         size_t maxPerRow = 3, std::string_view lang = {});
}  // namespace timetable
```

Règles : en cours = aucune période, ou une période `[début, fin)` qui contient l'instant (0 = côté ouvert). Un sélecteur tient si tous ses champs non vides tiennent : arrêt = `SameRef` avec l'identifiant d'un des `stops` ou de son parent ; ligne = `SameRef` avec l'identifiant d'une ligne qui a un passage à l'un des `stops`, dans `modes` ; `m_routeType` = type d'une telle ligne ; course = l'une des références est, pour une course de `shown`, son identifiant (`SameRef`) ou l'un des `m_tripId`/`m_refs` de sa `MatchedTrip`. Sélecteur vide = réseau. Portée de la perturbation = la plus précise de ses sélecteurs qui tiennent (arrêt, puis ligne ou course, puis réseau). Texte : la traduction dont les deux premières lettres de la langue sont celles de `lang`, casse ignorée, sinon la première ; titre vide → le texte devient le titre ; ni l'un ni l'autre → écartée. Doublons (même titre et même texte) : un seul, tous réseaux confondus. Un réseau périmé ne donne ni temps réel ni perturbation.

- [ ] **Step 1: Écrire les tests** :
  - `Alerts_ByStop`, `Alerts_ByParentStation` (sélecteur sur la station parente d'un quai), `Alerts_ByLineAtTheStop` (ligne qui passe → affichée ; ligne du réseau qui ne passe pas à l'arrêt → non), `Alerts_ByRouteType`, `Alerts_WholeNetwork`.
  - `Alerts_AllSelectorFieldsMustHold` : sélecteur (ligne qui passe, arrêt d'ailleurs) → non affichée.
  - `Alerts_TripOnlyWhenShown` : sélecteur de course T1 → affichée si T1 est dans `shown`, sinon non ; référence `849418` contre une course dont la `MatchedTrip` porte `m_refs` {`849418`} → affichée.
  - `Alerts_Periods` : avant le début, après la fin, dans la seconde de deux périodes, sans période, fin 0.
  - `Alerts_Language` : `lang` `fr` contre `FR` → la française ; `lang` `de` absent → la première ; `lang` vide → la première.
  - `Alerts_ModesFilterLines` : perturbation d'une ligne de bus, fiche d'une station en mode métro seulement → non affichée.
  - `StopBoard_AlertsOrderAndDuplicates` : deux réseaux ; réseau, ligne, arrêt dans le désordre et un doublon entre les deux réseaux → arrêt, ligne, réseau, sans doublon, `m_networkId` rempli.
  - `StopBoard_ExpiredNetworkHasNoAlerts`.
  - `StopBoard_NoRealtimeIsUnchanged` : sources sans `m_realtime` ni `m_alertSource` → `m_alerts` vide, rangées identiques aux tests existants.
- [ ] **Step 2: Lancer** `timetable_tests --filter='Alerts_.*|StopBoard_.*'` → échec de compilation.
- [ ] **Step 3: Implémenter.** `BuildStopBoard` passe à `Alerts` les courses des départs qu'il affiche.
- [ ] **Step 4: Lancer** `timetable_tests` → tous passent. Sur fichiers réels : `rt-board` à Matabiau avec `RT/siri-samples/sncf-sx.xml` puis avec un flux d'alertes de `RT/feeds` dont le réseau est importé ; rapporter le nombre de perturbations par portée.
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Select the disruptions of a stop"` puis `jj new`.

---

### Task 9: Cadence et requêtes

**Files:**
- Create: `libs/timetable/realtime_policy.{hpp,cpp}`, `libs/timetable/realtime_fetcher.{hpp,cpp}`, `libs/timetable/timetable_tests_support/fake_realtime_fetcher.hpp`, `libs/timetable/timetable_tests/realtime_policy_tests.cpp`, `realtime_fetcher_tests.cpp`
- Modify: les deux `CMakeLists.txt`

**Interfaces:**
- Consumes: `RealtimeFeed` (tâche 2).
- Produces:

```cpp
namespace timetable
{
uint64_t constexpr kHeavyFeedBytes = 2 * 1024 * 1024;
uint32_t constexpr kLightRefreshSec = 30;
uint32_t constexpr kHeavyWifiRefreshSec = 120;
uint32_t constexpr kMaxRetrySec = 300;
int64_t constexpr kFeedMaxAgeSec = 300;

enum class Connection : uint8_t { None, Wifi, Mobile };

struct RefreshPolicy
{
  bool m_enabled = true;
  bool m_saveData = true;
  bool operator==(RefreshPolicy const &) const = default;
};

// Seconds between two automatic downloads; nullopt: only when the user asks. |sizeBytes| 0: unknown, counts as light.
std::optional<uint32_t> RefreshIntervalSec(uint64_t sizeBytes, Connection connection, RefreshPolicy policy);
// |intervalSec| doubled |doublings| times, at most kMaxRetrySec, never below |intervalSec|.
// The caller passes the consecutive failures minus one: the first retry waits the plain interval.
uint32_t RetryDelaySec(uint32_t intervalSec, uint32_t doublings);
bool IsFresh(int64_t feedTimestampUtc, int64_t nowUtc);

struct RealtimeKey
{
  // Basic only.
  std::string m_user;
  // Password or key. Empty: no key.
  std::string m_secret;
};

struct PreparedRequest
{
  std::string m_url;
  std::vector<std::pair<std::string, std::string>> m_headers;
  std::string m_user, m_password;
};
// |finalUrl| is the address after redirects. nullopt: the feed needs a key that is missing, the address is not
// https, or the query parameter is not in the address.
std::optional<PreparedRequest> PrepareRequest(std::string const & finalUrl, RealtimeFeed const & feed,
                                              RealtimeKey const & key);

struct RtResponse
{
  // 0: no answer, or no request could be made.
  int m_status = 0;
  uint64_t m_size = 0;
  bool m_keySent = false;
};

class RealtimeFetcher
{
public:
  virtual ~RealtimeFetcher() = default;
  // Blocking; call it off the gui thread. The body goes to |toPath| when the status is 200.
  virtual RtResponse Get(RealtimeFeed const & feed, RealtimeKey const & key, std::string const & toPath) = 0;
};

class HttpRealtimeFetcher : public RealtimeFetcher { /* platform::HttpClient */ };
}  // namespace timetable
```
  - `tests_support::FakeRealtimeFetcher` : `m_remotes[url] = {status, body}`, compteur `m_gets[url]`, dernière clé reçue par adresse `m_keys[url]`, `m_delayMs` facultatif ; écrit `body` dans `toPath`.

- [ ] **Step 1: Écrire les tests** :
  - `Policy_RefreshInterval` : (léger, tout, économie) → 30 ; (lourd 2 Mo + 1, Wi-Fi, économie) → 120 ; (lourd, mobile, économie) → `nullopt` ; (lourd, `None`, économie) → `nullopt` ; (lourd, mobile, sans économie) → 30 ; (exactement 2 Mo, mobile, économie) → 30 ; (taille 0, mobile, économie) → 30 ; `m_enabled` faux → `nullopt` dans tous les cas.
  - `Policy_RetryDelay` : (30, 0) → 30 ; (30, 1) → 60 ; (30, 2) → 120 ; (30, 4) → 300 ; (30, 30) → 300 sans débordement ; (120, 2) → 300.
  - `Policy_IsFresh` : âge 300 s → frais ; 301 s → non ; horodatage 20 s dans le futur → frais.
  - `Fetcher_PrepareOpen` : aucune clé, `https` ou `http` → adresse inchangée, aucun en-tête.
  - `Fetcher_PrepareBasic` : → `m_user`, `m_password` ; adresse inchangée.
  - `Fetcher_PrepareHeader` : → en-tête `apikey` = la clé.
  - `Fetcher_PrepareQuery` : `https://api.okina.fr/gateway/sem/realtime/siri?a=1&api-key=transportdatagouv&b=2`, paramètre `api-key`, clé `k1` → `…?a=1&api-key=k1&b=2`.
  - `Fetcher_PrepareQueryEncodesTheKey` (Review Focus 5) : clé `a&b=c+d e` → valeur `a%26b%3Dc%2Bd%20e`, `a=1` et `b=2` intacts, un seul `api-key`.
  - `Fetcher_PrepareRefuses` : accès fermé sans clé → `nullopt` ; clé et `http://` → `nullopt` ; `query` dont le paramètre est absent de l'adresse finale → `nullopt`.
- [ ] **Step 2: Lancer** `timetable_tests --filter='Policy_.*|Fetcher_.*'` → échec de compilation.
- [ ] **Step 3: Implémenter.** `HttpRealtimeFetcher::Get` : flux ouvert → une requête qui suit les redirections, corps dans `toPath`, délai 60 s. Flux fermé → d'abord l'adresse du catalogue **sans clé et sans suivre** les redirections, en avançant de `Location` en `Location` (5 au plus) jusqu'à une réponse qui n'en est pas une ; puis `PrepareRequest` sur cette adresse finale et une seule requête avec la clé (`SetUserAndPassword`, `SetRawHeader`), qui ne suit pas les redirections. Sans clé enregistrée : aucune seconde requête, `m_status` de la première (401). Le fichier `toPath` est supprimé si le statut n'est pas 200. Aucun `LOG` d'adresse, d'en-tête ni de clé dans ce fichier.
- [ ] **Step 4: Lancer** les tests → passent. Vérifier à la main, sans clé : un petit essai jetable (non livré) appelle `HttpRealtimeFetcher::Get` sur l'adresse Tisséo de l'annuaire → 200, taille > 0 ; sur un flux `basic` de CTS avec la clé `x`/`x` → 401, `m_keySent` vrai. `rg -n 'LOG' libs/timetable/realtime_fetcher.cpp` → aucune ligne.
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Build real-time requests and the refresh policy"` puis `jj new`.

---

### Task 10: Téléchargements pilotés par la fiche ouverte

**Files:**
- Create: `libs/map/transit_realtime.{hpp,cpp}`, `libs/map/map_tests/transit_realtime_tests.cpp`
- Modify: `libs/map/transit_networks_manager.{hpp,cpp}`, `libs/map/framework.{hpp,cpp}`, `libs/map/CMakeLists.txt`, `libs/map/map_tests/CMakeLists.txt`, `libs/map/map_tests/transit_networks_manager_tests.cpp`

**Interfaces:**
- Consumes: tâches 2 à 9.
- Produces:

```cpp
// Downloads the real-time feeds of the watched networks, off the gui thread. Public methods belong to the gui
// thread.
class TransitRealtime
{
public:
  struct Env
  {
    std::function<int64_t()> m_nowUtc;
    std::function<timetable::Connection()> m_connection;
    // Runs |task| on the gui thread after |delaySec|. The tests give a queue that the fake clock drains.
    std::function<void(uint32_t delaySec, std::function<void()> task)> m_runLater;
  };
  enum class KeyState : uint8_t { Required, Saved, Refused };
  struct Watched
  {
    std::string m_networkId;
    std::vector<timetable::RealtimeFeed> m_feeds;
  };
  struct NetworkState
  {
    // Feeds whose timestamp is at most kFeedMaxAgeSec old.
    std::vector<std::shared_ptr<timetable::RealtimeIndex const>> m_fresh;
    // A feed of the network is not refreshed automatically under the current policy and connection.
    bool m_manual = false;
    // Oldest last successful download among those feeds; 0 before the first.
    int64_t m_manualAtUtc = 0;
  };

  // |fetcher| must outlive the object. |stateDir| keeps the last known sizes (realtime_sizes.json).
  TransitRealtime(std::string stateDir, timetable::RealtimeFetcher & fetcher, Env env, std::function<void()> onChanged);
  ~TransitRealtime();

  void SetPolicy(timetable::RefreshPolicy policy);
  // An empty m_secret erases the key.
  void SetKey(std::string const & networkId, timetable::RealtimeFeed::Access access, timetable::RealtimeKey key);
  // Empty: no stop card is open, nothing is downloaded.
  void Watch(std::vector<Watched> networks);
  // Downloads now the watched feeds that are not automatic.
  void RefreshNow();
  // Starts the downloads that are due and arms the timer. Run by the timer and by every setter above.
  void Tick();

  NetworkState Get(Watched const & network) const;
  KeyState GetKeyState(std::string const & networkId, timetable::RealtimeFeed::Access access) const;
};
```
  - `TransitNetworksManager` : le constructeur gagne `timetable::RealtimeFetcher & realtimeFetcher, TransitRealtime::Env env` ; nouvelles méthodes (fil de l'interface) :

```cpp
void SetRealtimePolicy(bool enabled, bool saveData);
void SetRealtimeKey(std::string const & id, timetable::RealtimeFeed::Access access, std::string const & user,
                    std::string const & secret);
// nullopt: no stop card is open.
void WatchStop(std::optional<MapStop> const & stop);
void RefreshRealtime();
Board GetBoard(MapStop const & stop, int64_t nowUtc, timetable::UtcOffsetFn const & offset,
               std::string_view lang = {}) const;
// Board gains: bool m_manualRefresh = false; int64_t m_realtimeAtUtc = 0;
// Item gains: struct RealtimeKeyItem { timetable::RealtimeFeed::Access m_access; TransitRealtime::KeyState m_state; };
//             std::vector<RealtimeKeyItem> m_realtimeKeys;   (one per closed access type of the network's feeds)
```
  - `Framework` : membre `timetable::HttpRealtimeFetcher`, `Env` = `base::SecondsSinceEpoch`, `Platform::ConnectionStatus()` (`CONNECTION_WIFI` → `Wifi`, `CONNECTION_WWAN` → `Mobile`, sinon `None`) et, pour `m_runLater`, `GetPlatform().RunDelayedTask(Platform::Thread::Gui, …)` (`platform.hpp:315`).

Comportement de `TransitRealtime` :

- État par **adresse** de flux (une adresse commune à plusieurs réseaux n'est téléchargée qu'une fois) : dernier index, heure du dernier succès, dernier poids, échecs consécutifs, prochaine échéance, téléchargement en cours.
- `Tick` : pour chaque flux surveillé sans téléchargement en cours : intervalle = `RefreshIntervalSec(dernier poids connu, sinon taille de l'annuaire, connexion, réglages)` ; `nullopt` → rien (sauf `RefreshNow`) ; sinon téléchargement si l'échéance est passée. Un flux déjà en mémoire et non échu n'est pas retéléchargé quand une autre fiche s'ouvre.
- Un téléchargement : sur le `base::DelayedThreadPool` propre à l'objet (pas celui des installations), `Get` vers un fichier temporaire de `stateDir`, `DecodeFeedFile`, `RealtimeIndex`, suppression du fichier, puis retour sur le fil de l'interface : mise à jour de l'état, prochaine échéance comptée depuis la fin, poids enregistré, `onChanged`. Succès : échecs consécutifs remis à 0, échéance = intervalle. Échec (statut autre que 200) ou flux illisible (`DecodeFeedFile` rend `nullopt`) : échecs consécutifs `n` augmenté de 1, puis échéance = `RetryDelaySec(intervalle, n − 1)` avec `n ≥ 1` : la première reprise attend l'intervalle normal, les suivantes doublent (30, 60, 120, 240, 300 s pour un flux léger), ce que demandent ensemble `Policy_RetryDelay` et `TransitRealtime_FailureBacksOff`. Dans les deux cas d'échec le **dernier index est gardé** : il sert tant que son horodatage est frais, puis `Get` ne le rend plus ; seul un flux décodé le remplace. Statut 401 ou 403 avec `m_keySent` → `Refused` pour (réseau, accès), jusqu'à un succès ou un changement de clé. 401 sur un flux `open` : simple échec.
- Minuterie : tant qu'au moins un flux est surveillé et que `m_enabled` est vrai, **une** tâche différée est toujours armée par `Env::m_runLater`, à `min(prochaine échéance, kLightRefreshSec)` secondes ; elle rappelle `Tick`. Elle est armée **même si aucun flux n'a d'échéance** (fiche dont tous les flux sont manuels, par exemple une gare SNCF en données mobiles avec l'économie) : c'est ce battement de 30 s au plus qui relit la connexion et fait repartir un flux lourd au retour du Wi-Fi, sans rouvrir la fiche. Il ne télécharge rien par lui-même. Chaque armement porte un numéro de génération ; une tâche d'une génération dépassée ne fait rien, ce qui tient lieu d'annulation (`Watch({})`, `m_enabled` faux, réarmement). Même garde `m_alive` que le `Worker` du gestionnaire.
- `Watch`, `SetPolicy`, `SetKey` et `RefreshNow` appellent eux-mêmes `Tick` à la fin : aucun changement n'attend le battement suivant. Un flux qui devient automatique (économie désactivée, retour du Wi-Fi) et n'a jamais été téléchargé, ou dont l'échéance comptée avec le nouvel intervalle est passée, est échu tout de suite.
- `SetPolicy` avec `m_enabled` faux : plus aucun téléchargement, minuterie désarmée, index oubliés, `onChanged`.
- `SetKey` : efface `Refused`, rend le flux échu tout de suite s'il est surveillé.
- `Get` : `m_fresh` = index dont `IsFresh(TimestampUtc(), now)` ; `m_manual`/`m_manualAtUtc` selon les réglages et la connexion du moment.
- Journal : `LOG(LINFO, ("Realtime feed", <hôte seul>, <statut>, <octets>, <ms de téléchargement>, <ms de décodage>))`.

Branchement dans le gestionnaire : `LoadedTimetable` gagne un `timetable::SharedTripIds` (après `m_timetable`), construit avec lui. Les flux d'un réseau sont ceux de l'annuaire livré s'il connaît l'identifiant, sinon ceux du manifeste. `WatchStop` calcule les mêmes sources que `GetBoard` (factoriser) et surveille leurs réseaux non périmés ; il est rappelé quand les réseaux chargés changent. `GetBoard` construit un `NetworkRealtime` par source ayant des index frais, le passe dans `BoardSource::m_realtime` et `m_alertSource`, puis remplit `m_manualRefresh` (un réseau de la fiche a `m_manual`) et `m_realtimeAtUtc` (le plus ancien `m_manualAtUtc` non nul, 0 sinon). `onChanged` → `Notify()`.

- [ ] **Step 1: Écrire les tests de `TransitRealtime`** (`FakeRealtimeFetcher`, horloge et connexion injectées, boucle d'événements comme `WaitUntil` de `transit_networks_manager_tests.cpp`, flux GTFS-RT composés avec `realtime_bytes.hpp`). L'horloge d'essai tient aussi la file de `m_runLater` : `Advance(sec)` avance l'heure et exécute, dans l'ordre, les tâches arrivées à terme. **Après `Watch`, les tests n'appellent plus `Tick` eux-mêmes** (sauf `NothingWithoutWatch`) : « +30 s » veut dire `Advance(30)`, et c'est la minuterie de l'objet qui doit déclencher la requête. Un test qui appellerait `Tick` à la main passerait même sans minuterie.
  - `TransitRealtime_NothingWithoutWatch` : `Tick` sans `Watch` → 0 requête ; après `Watch` puis `Watch({})` et `Tick` → pas de nouvelle requête.
  - `TransitRealtime_DisabledDownloadsNothing`.
  - `TransitRealtime_LightFeedEvery30s` : `Watch` + `Tick` → 1 requête ; +29 s → 1 ; +30 s → 2.
  - `TransitRealtime_HeavyFeedOnWifiEvery2Min` : taille d'annuaire 3 Mo, Wi-Fi → 1 requête dès l'ouverture ; +119 s → 1 ; +120 s → 2.
  - `TransitRealtime_HeavyFeedOnMobileIsManual` : mobile, économie → 0 requête, `m_manual` vrai, `m_manualAtUtc` 0 ; `RefreshNow` → 1 requête, `m_manualAtUtc` = l'heure ; sans économie → automatique à 30 s.
  - `TransitRealtime_SizeLearnedFromTheAnswer` : flux sans taille qui répond 3 Mo → léger la première fois, lourd ensuite ; un nouvel objet sur le même `stateDir` le sait lourd d'emblée.
  - `TransitRealtime_ConnectionChangeWhileWatching` (Review Focus 4), sans aucun appel à `Tick` par le test : flux lourd seul surveillé, Wi-Fi → 1 requête ; connexion `Mobile`, `Advance(120)` puis `Advance(120)` → toujours 1 requête, `m_manual` vrai ; connexion `Wifi`, `Advance(30)` → 2 requêtes (l'échéance des 2 min est passée, le battement la voit), `m_manual` faux ; `Advance(119)` → 2 ; `Advance(1)` → 3.
  - `TransitRealtime_TimerBeatsWithOnlyManualFeeds` : flux lourd ouvert pour la première fois en `Mobile` avec économie → 0 requête et pourtant une tâche en attente dans la file, à 30 s au plus ; connexion `Wifi`, `Advance(30)` → 1 requête. `Watch({})` → `Advance(600)` n'exécute plus rien d'utile : 1 requête, aucune tâche réarmée.
  - `TransitRealtime_SettersTickThemselves` : flux lourd, `Mobile`, économie → 0 requête ; `SetPolicy({true, false})` → 1 requête sans avancer l'horloge. Flux `basic` sans clé puis `SetKey` → la requête avec clé part sans avancer l'horloge. `SetPolicy({false, …})` → `Advance(600)` : aucune requête, file vide.
  - `TransitRealtime_SharedFeedDownloadedOnce` : deux réseaux, même adresse → 1 requête, deux `Get` rendent le même index.
  - `TransitRealtime_ReopeningDoesNotRedownload` : `Watch`, succès, `Watch({})`, `Watch` 10 s après → toujours 1 requête, `m_fresh` non vide.
  - `TransitRealtime_FailureBacksOff` : statut 500 à chaque fois → la 2ᵉ requête part 30 s après la fin de la 1ʳᵉ (pas à 29 s), la 3ᵉ 60 s après la 2ᵉ (pas à 59 s), la 4ᵉ 120 s après la 3ᵉ ; puis un succès, et la requête suivante part 30 s après.
  - `TransitRealtime_FailureKeepsThePreviousIndex` : un succès (flux retardant T1), puis au rafraîchissement suivant un corps HTML en 200, et dans un second cas un statut 500 → `m_fresh` rend encore l'index du succès ; l'horloge avancée au-delà de 300 s après son horodatage → `m_fresh` vide.
  - `TransitRealtime_UnreadableFeedIsAbsent` (Review Focus 2) : corps HTML en 200 pour le réseau A, flux valide pour B → `m_fresh` vide pour A, non vide pour B, pas de plantage.
  - `TransitRealtime_StaleFeedIsNotFresh` : horodatage vieux de 301 s → `m_fresh` vide ; sans horodatage → frais pendant 300 s après le téléchargement.
  - `TransitRealtime_KeyStates` : flux `basic` sans clé → `Required`, 0 requête avec clé ; `SetKey` → `Saved` et le faux reçoit la clé ; réponse 401 → `Refused` ; `SetKey` d'une autre clé → `Saved` ; secret vide → `Required`. La clé d'un réseau n'est jamais passée pour un flux d'un autre réseau.
  - `TransitRealtime_NoOverlap` : faux téléchargeur lent (`m_delayMs`), deux `Tick` pendant le téléchargement → 1 requête.
- [ ] **Step 2: Écrire les tests du gestionnaire** :
  - `TransitNetworksManager_BoardShowsRealtime` : Tisséo d'essai installé, annuaire avec un flux, flux GTFS-RT retardant T1 de 120 s à A ; `WatchStop(kStopA)` → le tableau a un départ `m_realtime` à prévu + 120.
  - `TransitNetworksManager_NoWatchNoRealtime` : sans `WatchStop`, `GetBoard` seul → 0 requête, départs théoriques.
  - `TransitNetworksManager_WatchOnlyBoardNetworks` : Tisséo et liO installés, l'arrêt n'est desservi que par Tisséo → seul le flux Tisséo est demandé.
  - `TransitNetworksManager_BoardShowsAlerts` : alerte sur l'arrêt A → `m_board.m_alerts` d'un élément.
  - `TransitNetworksManager_ExpiredNetworkIsNotWatched`.
  - `TransitNetworksManager_ItemsListKeyStates` : réseau à flux `basic` → `m_realtimeKeys` = {(`Basic`, `Required`)} ; après `SetRealtimeKey` → `Saved` ; réseau sans flux fermé → vide.
  - `TransitNetworksManager_ManualRefreshOnBoard` : flux lourd, connexion mobile → `m_manualRefresh` vrai, `m_realtimeAtUtc` 0 ; après `RefreshRealtime` → non nul.
- [ ] **Step 3: Lancer** `map_tests --filter='TransitRealtime_.*|TransitNetworksManager_.*'` → échec de compilation.
- [ ] **Step 4: Implémenter.** `TransitRealtime` est le dernier membre du gestionnaire avant `m_thread`, ou son propre fil est déclaré en dernier dans `TransitRealtime` (joint en premier).
- [ ] **Step 5: Lancer** `map_tests --filter='Transit.*'` et `timetable_tests` → passent ; build de `desktop` pour vérifier `Framework`. Contre-épreuves : ignorer `Watch({})` → `TransitRealtime_NothingWithoutWatch` échoue ; n'armer la minuterie que s'il existe une échéance → `TransitRealtime_TimerBeatsWithOnlyManualFeeds` et `TransitRealtime_ConnectionChangeWhileWatching` échouent ; remettre. `rg -n 'LOG' libs/map/transit_realtime.cpp` : la seule ligne est celle du journal, sans adresse.
- [ ] **Step 6: Sceller.** `jj describe -m "[transit] Download real-time feeds while a stop card is open"` puis `jj new`.

---

### Task 11: Android — la fiche d'arrêt

**Files:**
- Modify: `android/sdk/src/main/cpp/app/organicmaps/sdk/transit/TransitDepartures.cpp`, `android/sdk/src/main/java/app/organicmaps/sdk/transit/StopBoard.java`, `TransitDepartures.java`, `android/app/src/main/java/app/organicmaps/widget/placepage/sections/PlacePageTransitFragment.java`, `DepartureTimesFormatter.java`, `android/app/src/main/res/layout/place_page_transit_fragment.xml`, `values/strings.xml`, `values-fr/strings.xml`
- Create: `android/app/src/main/res/layout/item_transit_alert.xml`
- Test: `android/app/src/test/java/app/organicmaps/widget/placepage/sections/DepartureTimesFormatterTest.java`, `PlacePageTransitFragmentTest.java`

**Interfaces:**
- Consumes: `GetBoard(…, lang)`, `WatchStop`, `RefreshRealtime` (tâche 10) ; `languages::GetCurrentNorm()`.
- Produces (Java, `@Keep`, signatures JNI alignées aux trois endroits : chaîne JNI, constructeur Java, tests) :
  - `StopBoard.Departure(long timeUtc, long scheduledUtc, boolean realtime, boolean cancelled)` ; `StopBoard.Row` : `long[] departures` devient `Departure[] departures`.
  - `StopBoard.Alert(String networkId, String title, String text)` ; `StopBoard` gagne `Alert[] alerts`, `boolean manualRefresh`, `long realtimeAtUtc`.
  - `TransitDepartures.nativeWatchSelection(boolean open)` (`open` : `WatchStop(GetPlacePageMapStop())` ; sinon `WatchStop(nullopt)`), `TransitDepartures.nativeRefreshRealtime()`.
  - `DepartureTimesFormatter.Piece(String text, boolean realtime, boolean cancelled)` et `static List<Piece> pieces(StopBoard.Departure[] departures, long nowUtcSec, boolean nextDay, String minutesUnit, String tomorrow, DateFormat clock)` ; le fragment en fait un texte à étendues.
  - `PlacePageTransitFragment.shownAlerts(int total, boolean expanded)` → nombre affiché (`min(total, 3)`, ou `total` une fois déplié).

Affichage :

- Rangée : les départs séparés par ` · ` comme aujourd'hui. Départ temps réel : dans la couleur `colorPrimary` du thème (choix du planificateur), suivi de ` (+N)` ou ` (−N)` quand l'écart arrondi à la minute n'est pas nul ; jamais sur un départ annulé. Départ annulé : barré, à son heure prévue. Une pastille `●` de la même couleur en tête des heures quand au moins un départ de la rangée est en temps réel. Un départ sans temps réel : inchangé.
- Perturbations : nouveau conteneur `@+id/transit_alerts` au-dessus de `transit_messages` ; une ligne par perturbation (`item_transit_alert.xml` : titre sur une ligne précédé de l'icône d'avertissement, texte masqué) ; toucher déplie ou replie le texte ; au-delà de trois, une ligne « + N autres » qui affiche tout.
- Ligne de rafraîchissement, après les rangées, seulement si `manualRefresh` : « Temps réel à HH:MM » (absent si `realtimeAtUtc` vaut 0) et le bouton « Actualiser » → `nativeRefreshRealtime()`.
- Langue des perturbations : `nativeGetForSelection` passe `languages::GetCurrentNorm()` (`platform/preferred_languages.hpp`) à `GetBoard`.
- Cycle de vie : `nativeWatchSelection(true)` dans `onStart` et à chaque changement de l'objet observé ; `nativeWatchSelection(false)` dans `onStop`. `onNetworksChanged` rafraîchit déjà la fiche.

| Nom | Anglais | Français |
|---|---|---|
| `transit_realtime_at` | Real time at %s | Temps réel à %s |
| `transit_realtime_refresh` | Refresh | Actualiser |
| `transit_alerts_more` | + %d more | + %d autres |

- [ ] **Step 1: Écrire les tests JUnit** :
  - `DepartureTimesFormatterTest` : `pieces` sur (dans 2 min, prévu dans 1 min, temps réel), (6 min, théorique), (10 min, théorique) → textes `2 (+1)`, `6`, `10 min`, marques (vrai, faux, faux) ; écart de 20 s → `2` sans parenthèses ; avance de 2 min → `(−2)` ; annulé → texte de l'heure prévue, `cancelled`, sans écart ; les cas existants (heure d'horloge au-delà du seuil, « Demain ») adaptés à `Departure`.
  - `PlacePageTransitFragmentTest` : `shownAlerts(2, false)` = 2 ; `(5, false)` = 3 ; `(5, true)` = 5 ; `hasContent` vrai pour un tableau sans rangée mais avec une perturbation ; constructions de `StopBoard` adaptées.
- [ ] **Step 2: Lancer** `./gradlew -Px64 :app:testFdroidDebugUnitTest` → échec de compilation.
- [ ] **Step 3: Implémenter** JNI, modèle, fragment, mises en page, textes.
- [ ] **Step 4: Lancer** les tests unitaires, `:app:lintFdroidDebug`, `assembleFdroidDebug` → verts ; skill `verify` sur l'émulateur : installer, ouvrir un arrêt Tisséo avec le réseau installé, pas de plantage dans `adb logcat`, la fiche s'affiche ; fermer la fiche, attendre 90 s : aucune ligne `Realtime feed` nouvelle dans `adb logcat`.
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Show real-time departures and disruptions in the stop card"` puis `jj new`.

---

### Task 12: Android — réglages et clés dans l'écran des réseaux

**Files:**
- Create: `android/app/src/main/java/app/organicmaps/settings/TransitRealtimeSettings.java`, `android/app/src/main/res/layout/item_transit_switch.xml`, `dialog_transit_key.xml`, `android/app/src/test/java/app/organicmaps/settings/TransitRealtimeSettingsTest.java`
- Modify: `android/sdk/src/main/cpp/app/organicmaps/sdk/transit/TransitNetworks.cpp`, `android/sdk/src/main/java/app/organicmaps/sdk/transit/TransitNetworks.java`, `TransitNetwork.java`, `android/app/src/main/java/app/organicmaps/settings/TransitNetworksFragment.java`, `TransitNetworksAdapter.java`, `android/app/src/main/java/app/organicmaps/MwmApplication.java`, `res/layout/item_transit_network.xml`, `values/strings.xml`, `values-fr/strings.xml`

**Interfaces:**
- Consumes: `SetRealtimePolicy`, `SetRealtimeKey`, `Item::m_realtimeKeys` (tâche 10).
- Produces:
  - `TransitNetworks.nativeSetRealtimePolicy(boolean enabled, boolean saveData)`, `nativeSetRealtimeKey(String networkId, int access, String user, String secret)`.
  - `TransitNetwork` gagne `int[] realtimeAccess`, `int[] realtimeKeyState` (ordinaux de `RealtimeFeed::Access` et de `TransitRealtime::KeyState`, constantes `ACCESS_BASIC = 1`, `ACCESS_HEADER = 2`, `ACCESS_QUERY = 3`, `KEY_REQUIRED = 0`, `KEY_SAVED = 1`, `KEY_REFUSED = 2`).
  - `TransitRealtimeSettings` : fichier de préférences privé `transit_realtime` (`Context.MODE_PRIVATE`, hors de `settings.ini`) ; `isEnabled`, `setEnabled`, `isSaveData`, `setSaveData` (vrai par défaut tous les deux) ; `getUser`, `getSecret`, `setKey(networkId, access, user, secret)`, `clearKey` ; `push(Context)` envoie au cœur les deux réglages et toutes les clés. Chaque écriture pousse aussitôt la valeur changée.
  - `TransitNetworksAdapter.realtimeStatus(int[] keyStates)` (statique, testable) → 0 si vide, sinon la chaîne du pire état : refusée, puis requise, puis enregistrée.

Écran :

- En tête de liste, deux rangées à interrupteur (`item_transit_switch.xml`, `MaterialSwitch`) : « Temps réel » et « Économiser les données », cette dernière grisée quand la première est éteinte.
- Un réseau installé dont `realtimeAccess` n'est pas vide affiche sous son statut une ligne touchable : « Temps réel : clé requise », « Temps réel : clé refusée » (couleur d'erreur) ou « Temps réel : clé enregistrée ».
- La toucher ouvre un dialogue (`MaterialAlertDialogBuilder`, `dialog_transit_key.xml`) : un lien « Obtenir une clé » vers `licenseUrl` (`Utils.openUrl`), puis un groupe de champs par type d'accès du réseau : `Basic` → identifiant et mot de passe ; `Header` et `Query` → une clé. Champs préremplis par la valeur enregistrée, mot de passe et clé masqués (`textPassword`). Boutons : Enregistrer, Annuler, et Effacer quand une clé existe. La clé n'est pas vérifiée à l'enregistrement (ce serait un téléchargement sans fiche ouverte) : « clé refusée » apparaît après la prochaine fiche.
- `MwmApplication` : `TransitRealtimeSettings.push(this)` là où le cœur est prêt (près de `TransitUpdateWork.schedule(this)`, `MwmApplication.java:160` ; vérifier que les natifs de `TransitNetworks` sont appelables à cet endroit, sinon dans le rappel de fin d'initialisation du cœur).

| Nom | Anglais | Français |
|---|---|---|
| `transit_realtime` | Real time | Temps réel |
| `transit_realtime_summary` | Delays, cancellations and disruptions when a stop is open | Retards, annulations et perturbations quand une fiche d\'arrêt est ouverte |
| `transit_realtime_save_data` | Save data | Économiser les données |
| `transit_realtime_save_data_summary` | On mobile data, heavy feeds are refreshed only on request | En données mobiles, les flux lourds ne sont actualisés qu\'à la demande |
| `transit_realtime_key_required` | Real time: key required | Temps réel : clé requise |
| `transit_realtime_key_refused` | Real time: key refused | Temps réel : clé refusée |
| `transit_realtime_key_saved` | Real time: key saved | Temps réel : clé enregistrée |
| `transit_realtime_key_title` | Real-time key for %s | Clé temps réel de %s |
| `transit_realtime_key_get` | Get a key | Obtenir une clé |
| `transit_realtime_key_user` | Username | Identifiant |
| `transit_realtime_key_password` | Password | Mot de passe |
| `transit_realtime_key_value` | Key | Clé |
| `transit_realtime_key_erase` | Erase | Effacer |

- [ ] **Step 1: Écrire les tests JUnit** : `realtimeStatus({})` = 0 ; `{KEY_SAVED, KEY_REQUIRED}` → requise ; `{KEY_REQUIRED, KEY_REFUSED}` → refusée ; `{KEY_SAVED}` → enregistrée. `TransitRealtimeSettingsTest` (sur une fausse `SharedPreferences` en mémoire, si la classe est écrite pour la recevoir par constructeur) : valeurs par défaut vraies ; `setKey` puis `getSecret` ; `clearKey` ; noms de préférence distincts pour deux réseaux et deux accès. Adapter les constructions de `TransitNetwork` des tests existants.
- [ ] **Step 2: Lancer** `./gradlew -Px64 :app:testFdroidDebugUnitTest` → échec de compilation.
- [ ] **Step 3: Implémenter.** Aucun `Logger` ne reçoit une clé, un mot de passe ni un nom de préférence qui en contient.
- [ ] **Step 4: Lancer** tests, lint, `assembleFdroidDebug` → verts. Vérifier : `rg -n 'sharedpref' android/app/src/main/res/xml/backup_content.xml android/app/src/main/res/xml/backup_content_v31.xml` → aucune ligne (les préférences restent hors sauvegarde) ; `rg -n 'Logger|Log\.' android/app/src/main/java/app/organicmaps/settings/TransitRealtimeSettings.java` → aucune ligne. Skill `verify` sur l'émulateur : l'écran des réseaux s'ouvre, les deux interrupteurs gardent leur état après redémarrage de l'app, pas de plantage.
- [ ] **Step 5: Sceller.** `jj describe -m "[transit] Add real-time settings and keys to the networks screen"` puis `jj new`.

---

### Task 13: Vérification sur le Pixel (par le contrôleur)

Aucun fichier modifié, sauf correction d'un défaut trouvé, scellée dans sa propre révision. Avec l'accord du demandeur : `./gradlew -Parm64 -PappId=io.github.datahearth.comaps.debug assembleWebRelease`, installation sur `io.github.datahearth.comaps.debug` uniquement. Allonger le délai de veille de l'écran pendant le test et le remettre à la fin. Journal suivi par `adb logcat | rg 'Realtime feed|FATAL|AndroidRuntime'`.

- [ ] **Step 1: Tisséo (GTFS-RT, flux léger).** Carte Haute-Garonne et réseau Tisséo installés, Wi-Fi. Ouvrir un arrêt de bus en service à cette heure. Vérifier exactement :
  1. les horaires théoriques apparaissent d'abord, sans attendre le réseau ;
  2. en moins de 35 s, au moins un départ passe en temps réel (couleur, pastille en tête de rangée) ;
  3. un départ en retard porte `(+N)` ; comparer deux départs à l'application ou au site Tisséo au même instant (écart d'au plus une minute) ;
  4. une ligne `Realtime feed` toutes les 30 s environ pendant deux minutes, pas plus ;
  5. pas de ligne « Actualiser » ;
  6. fermer la fiche : plus aucune ligne `Realtime feed` pendant deux minutes ; rouvrir le même arrêt dans les 30 s : pas de nouveau téléchargement avant l'échéance ;
  7. mettre l'app en arrière-plan fiche ouverte : les téléchargements cessent ; ils reprennent au retour ;
  8. une perturbation Tisséo en cours, s'il y en a une ce jour-là (sinon le noter) : une ligne au-dessus des départs, dépliée au toucher ; au-delà de trois, « + N autres ».
- [ ] **Step 2: Gare SNCF (SIRI, flux lourd).** Réseau `horaires-sncf` installé, ouvrir Toulouse-Matabiau :
  1. Wi-Fi, économie activée : premier téléchargement à l'ouverture, puis un toutes les 2 min ; des trains en temps réel, un train supprimé barré s'il y en a un (comparer deux trains à SNCF Connect) ; pas de ligne « Actualiser » ;
  2. données mobiles, économie activée : aucun téléchargement automatique ; la ligne « Temps réel à HH:MM · Actualiser » est présente ; toucher « Actualiser » : un téléchargement, l'heure se met à jour ; après 5 minutes sans actualiser, les départs redeviennent théoriques et la ligne reste ;
  3. données mobiles, économie désactivée : un téléchargement toutes les 30 s environ (ou dès la fin du précédent s'il dure plus), plus de ligne « Actualiser » ;
  4. repasser en Wi-Fi fiche ouverte : retour à 2 min sans rouvrir la fiche ;
  5. perturbations : celles de la gare et des trains affichés ; relever combien s'affichent ;
  6. **mesures** (rapportées, sans seuil) : durées de téléchargement et de décodage lues dans `Realtime feed` sur trois rafraîchissements ; `adb shell dumpsys meminfo io.github.datahearth.comaps.debug` avant l'ouverture, pendant un décodage et après ; fluidité de la carte pendant un décodage.
- [ ] **Step 3: Réseau à clé, clé fausse.** Carte du Bas-Rhin et réseau CTS installés (ou Naolib avec la Loire-Atlantique) :
  1. l'écran des réseaux affiche « Temps réel : clé requise » sous ce réseau et pas sous Tisséo ;
  2. le dialogue montre les champs du type d'accès (identifiant et mot de passe pour CTS ; une clé pour Naolib) et le lien vers la page du jeu de données ;
  3. enregistrer `comaps-test-7391` / `comaps-test-7391` : « clé enregistrée », aucun téléchargement tant qu'aucune fiche n'est ouverte ;
  4. ouvrir un arrêt du réseau : la fiche reste théorique sans message d'erreur (pour CTS, le miroir ouvert peut tout de même donner du temps réel : le noter) ; revenir à l'écran des réseaux : « Temps réel : clé refusée » ;
  5. effacer la clé : « clé requise » ;
  6. `adb logcat -d | rg -c 'comaps-test-7391'` → 0 ;
  7. `adb shell run-as io.github.datahearth.comaps.debug ls shared_prefs` montre `transit_realtime.xml` ; `settings.ini` ne contient pas `comaps-test-7391`.
  Si le demandeur a fourni une clé valide (question ouverte, option A) : la saisir, vérifier temps réel et perturbations sur un arrêt, et l'effacer à la fin.
- [ ] **Step 4: Réglage « Temps réel » éteint.** Ouvrir un arrêt Tisséo : aucune ligne `Realtime feed`, fiche théorique, « Économiser les données » grisé. Rallumer : le temps réel revient à la fiche suivante.
- [ ] **Step 5: Sans réseau.** Mode avion, ouvrir un arrêt : fiche théorique, aucun message, aucun plantage ; couper le mode avion fiche ouverte : le temps réel arrive sans rouvrir.
- [ ] **Step 6: Rapporter** au demandeur au format Changed / Verified / Not verified : chaque point ci-dessus avec son résultat, les mesures de l'étape 2, les taux d'association relevés en tâche 7, et ce qui n'a pas pu être vérifié (flux fermés avec une clé valide, selon la réponse à la question ouverte).

---

## Ce que ce plan ne fait pas

- **À FAIRE plus tard, à la demande du demandeur : position des véhicules** (GTFS-RT `vehicle`, SIRI `vehicle-monitoring`). Points d'entrée laissés prêts : le décodeur GTFS-RT saute l'entité 4 ; `siri_kind` écarte `vehicle-monitoring` ; `RtFeed` n'a pas de champ pour elles.
- Pas de temps réel hors de la fiche d'arrêt (itinéraires, carte), pas de notification quand l'app est fermée, pas de clé ni de serveur fournis par l'app.
- Pas de `stop-monitoring`, même pour un réseau qui n'a que lui.
- Pas de courses ajoutées (`ADDED`, `ExtraJourney`) : elles ne sont pas affichées.
- Pas d'interface sur iOS ni sur le bureau ; le cœur leur est prêt.
- Pas de vérification d'une clé à l'enregistrement.
- Pas de temps réel pour les réseaux ajoutés par adresse (ils n'ont pas d'entrée d'annuaire).
- Flux TBM `estimated-timetable` du catalogue : il est filtré sur une ligne et une direction par son adresse ; il est utilisé tel quel, à côté des deux flux GTFS-RT du même réseau.
