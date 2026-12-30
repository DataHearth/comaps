# Horaires de transport : temps réel et perturbations

Complément à `2026-12-20-horaires-transport-design.md`, dont la section « Le
temps réel » est remplacée par ce document. Le reste de la conception
d'origine (import, fiche d'arrêt, annuaire, mises à jour) s'applique tel quel.

## Intention

Quand le téléphone a du réseau, la fiche d'un arrêt montre les vrais
prochains passages (retards, annulations) et les perturbations en cours, en
plus des horaires théoriques installés. Sans réseau, ou si l'opérateur ne
publie rien, la fiche reste exactement celle d'aujourd'hui.

## Objectifs

- Appliquer les flux temps réel des deux familles de normes que publient les
  opérateurs : GTFS-RT (associé au GTFS) et SIRI-Lite (associé au NeTEx), en
  XML comme en JSON.
- Afficher les messages de perturbation qui concernent l'arrêt, ses lignes ou
  tout le réseau.
- Donner accès aux flux fermés par une clé personnelle que l'utilisateur
  colle lui-même.
- Ménager les données mobiles par défaut, avec un réglage pour ne pas les
  ménager.

## Hors champ

- Position des véhicules (GTFS-RT `vehicle`, SIRI `vehicle-monitoring`).
  **À faire plus tard**, à la demande de l'utilisateur.
- Temps réel en dehors de la fiche d'arrêt (itinéraires, carte).
- Notifications de perturbation quand l'app est fermée.
- Une clé ou un serveur fournis par l'app.

## Anti-objectifs

- Un horaire théorique présenté comme du temps réel.
- Un message d'erreur parce qu'un flux temps réel manque ou échoue.
- Une liste d'exceptions par réseau ou par pays : tout se déduit de
  l'annuaire et de ce que les serveurs répondent.
- Des téléchargements quand aucune fiche d'arrêt n'est ouverte.

## Constats (relevés le 2026-12-23)

- **GTFS-RT.** 270 adresses dans l'annuaire, pour 200 des 478 réseaux. 263
  répondent sans clé ; 7 sont en erreur (204, 403, 404, 500, 502). Poids
  moyen 121 Ko, 2 flux au-dessus de 2 Mo, le plus gros 10 Mo. Sur 265 flux
  décodés : 168 portent des `trip_update`, 70 des `alert`, 43 des `vehicle` ;
  un même flux peut mélanger les trois.
- **SIRI-Lite.** 22 adresses dans le catalogue Transitous (`spec: siri`),
  ignorées par l'annuaire actuel. Types rencontrés : `estimated-timetable`,
  `stop-monitoring`, `situation-exchange`, `general-message`,
  `lines-discovery`, `stoppoints-discovery`, `check-status`,
  `vehicle-monitoring`. Le titre de la ressource ou l'adresse dit le type.
- **Flux ouverts** : SNCF (`estimated-timetable` et `situation-exchange`, XML),
  BlaBlaCar Bus (JSON), un réseau de bus et tram (JSON), Strasbourg par un
  miroir tiers (XML).
- **Flux fermés (401)**, et ce que le serveur demande :
  - `WWW-Authenticate: Basic` : Strasbourg (API officielle), Lyon ;
  - `WWW-Authenticate: Key` et corps `No API key found in request` :
    Île-de-France Mobilités ;
  - rien dans l'en-tête, paramètre `api-key=` dans l'adresse redirigée :
    Nantes.
  Les adresses du catalogue redirigent (302) vers celles de l'opérateur.
- **Flux SIRI SNCF** : 19 Mo de XML par téléchargement, sans compression
  possible (le serveur ignore `Accept-Encoding: gzip` ; 1,4 Mo une fois
  compressé), sans ETag, `cache-control: max-age=0`. 2 481 courses. Ses
  identifiants de course (`FR:VehicleJourney::<hash>:LOC`) ne correspondent
  pas à ceux du NeTEx (`FR:ServiceJourney::…`). Ses arrêts, si :
  `FR:ScheduledStopPoint::<UIC>` des deux côtés. Chaque arrêt d'une course
  porte l'heure prévue (`AimedDepartureTime`) et l'heure estimée
  (`ExpectedDepartureTime`), avec fuseau.
- **Base existante** : les identifiants de course d'origine sont conservés
  (`Timetable::TripId`) ; `3party/protobuf`, `3party/expat` et
  `3party/jansson` sont disponibles ; `NetworkInfo::m_realtimeUrls` existe
  déjà, rempli par le script avec les adresses GTFS-RT.

## Approches

- **Tout dans le cœur C++ (retenue).** Téléchargement par
  `platform::HttpClient`, décodage, association aux courses, calendrier de
  rafraîchissement, choix Wi-Fi/données mobiles : dans `libs/timetable` et
  `libs/map`. Android affiche et porte les réglages et le champ de clé. Même
  code pour iOS et le bureau, testable par `timetable_tests`, et conforme à la
  conception d'origine.
- Téléchargements côté Android, décodage dans le cœur : à refaire pour iOS,
  écartée.
- Tout côté Android : contraire à la conception d'origine, écartée.

## Ce que voit l'utilisateur

### Fiche d'un arrêt

```
⚠ Ligne B : trafic interrompu entre Jean Jaurès et Palais de Justice
⚠ Travaux gare Matabiau : voie 3 fermée            + 2 autres
[B] Borderouge          ● 2 (+1) · 6 · 10 min
[14] Marengo-SNCF       ● 6 · ~~11~~ · 21 min
Temps réel à 18:42 · Actualiser
```

- Un départ connu en temps réel est marqué (couleur et pastille) ; son écart à
  l'horaire prévu est indiqué entre parenthèses quand il n'est pas nul.
- Une course annulée est barrée.
- Un départ sans information temps réel s'affiche comme aujourd'hui.
- Les perturbations en cours s'affichent au-dessus des départs, une ligne
  chacune ; toucher une ligne déplie son texte complet ; au-delà de trois,
  « + N autres ».
- La ligne « Temps réel à HH:MM · Actualiser » n'apparaît que si un flux de
  la fiche n'est pas rafraîchi automatiquement (voir Rafraîchissement).

### Écran « Réseaux de transport »

- Interrupteur « Temps réel » (activé par défaut). Désactivé : aucun
  téléchargement temps réel, nulle part.
- Interrupteur « Économiser les données » (activé par défaut).
- Un réseau installé dont un flux temps réel demande une clé affiche « Temps
  réel : clé requise ». Le toucher ouvre un dialogue : lien vers la page du
  jeu de données (l'adresse de licence de l'annuaire), et les champs que
  demande le type d'accès (voir Clés). Une clé enregistrée peut être modifiée
  ou effacée.

## Règles

### Formats et types de flux

- GTFS-RT : le flux entier est décodé ; les entités `trip_update` et `alert`
  sont lues, `vehicle` ignorées.
- SIRI-Lite `estimated-timetable` : retards, annulations, courses en plus.
- SIRI-Lite `situation-exchange` et `general-message` : perturbations.
- SIRI-Lite `stop-monitoring` : non utilisé quand le réseau a un
  `estimated-timetable` ; sinon laissé au constructeur (il interroge un arrêt
  à la fois).
- XML et JSON sont tous deux lus pour SIRI-Lite ; le format se reconnaît au
  contenu reçu.
- L'annuaire décrit chaque flux : adresse, norme (`gtfs-rt` ou `siri`), type
  pour SIRI, et accès (`open` ou le type de clé, voir Clés). Le script le
  déduit du catalogue et d'une requête à chaque adresse au moment de la
  construction. Les types SIRI inutiles (`lines-discovery`,
  `stoppoints-discovery`, `check-status`, `vehicle-monitoring`) ne sont pas
  retenus.

### Association aux horaires installés

- GTFS-RT `trip_update` : par `trip_id` et date de service ; les
  `stop_time_update` s'appliquent par `stop_id` ou `stop_sequence` ; un retard
  se propage aux arrêts suivants tant qu'un autre ne le remplace pas, selon la
  norme. `schedule_relationship` CANCELED annule la course ; SKIPPED annule le
  passage à cet arrêt.
- SIRI `estimated-timetable` :
  1. par `DatedVehicleJourneyRef` quand il est l'identifiant d'une course
     installée ;
  2. sinon, arrêt par arrêt, par identifiant d'arrêt et heure prévue
     (`AimedDepartureTime`, ou `AimedArrivalTime` au terminus) égale à celle
     d'un passage théorique à cet arrêt ce jour-là, en préférant la même
     ligne quand le flux la donne.
  `Cancellation` annule ; un `ExtraJourney` sans correspondance n'est pas
  affiché (laissé au constructeur s'il peut l'être simplement).
- Un retard ne déplace jamais un départ dans une autre rangée ; l'ordre des
  départs dans une rangée suit l'heure estimée.
- Une course déjà partie selon le temps réel disparaît de la fiche même si
  l'horaire théorique ne l'est pas encore, et inversement.

### Perturbations

- GTFS-RT `alert` : affichée si une `informed_entity` désigne l'arrêt (ou son
  arrêt parent), une ligne qui passe à l'arrêt, ou l'agence/le réseau entier,
  et si une `active_period` contient l'instant présent (aucune période : en
  cours).
- SIRI `situation-exchange` : mêmes règles avec `Affects` (réseau, ligne,
  arrêt) et `ValidityPeriod`. `general-message` : par `InfoChannelRef`, ligne
  et arrêt quand ils sont donnés ; sinon tout le réseau.
- Texte : `header_text` / `Summary` en titre, `description_text` /
  `Description` dépliée. Langue du téléphone si présente, sinon la première.
- Les doublons (même titre et même texte) ne s'affichent qu'une fois.

### Rafraîchissement

- Rien n'est téléchargé tant qu'aucune fiche d'arrêt n'est ouverte, ou si le
  temps réel est désactivé.
- Flux concernés : ceux des réseaux qui ont fourni au moins une source à la
  fiche ouverte.
- Un flux est « lourd » si sa dernière réponse dépassait 2 Mo (taille connue
  après le premier téléchargement ; l'annuaire peut porter la taille relevée
  à la construction pour décider dès le premier).
- Économie activée :
  - flux léger : toutes les 30 s ; hors Wi-Fi, toutes les 2 min au-dessus de
    100 Ko (Tisséo et liO ensemble prenaient 3 Mo par minute) ;
  - flux lourd en Wi-Fi : toutes les 2 min ;
  - flux lourd en données mobiles : seulement quand l'utilisateur touche
    « Actualiser » ; la fiche montre l'heure de la dernière mise à jour.
- Économie désactivée : tous les flux toutes les 30 s.
- Un flux téléchargé reste en mémoire pour toutes les fiches tant qu'il est
  valable ; ouvrir une autre fiche du même réseau ne le retélécharge pas
  avant son échéance.
- Les téléchargements passent par `platform::HttpClient`, hors du fil de
  l'interface, sans bloquer l'affichage des horaires théoriques.

### Clés

- Le type d'accès se déduit de la réponse 401 au moment de la construction de
  l'annuaire :
  - `WWW-Authenticate: Basic` : identifiant et mot de passe, envoyés en
    authentification HTTP Basic ;
  - `WWW-Authenticate: Key` : une clé, envoyée dans l'en-tête `apikey` ;
  - adresse (après redirection) portant un paramètre de clé (`api-key`,
    `apikey`, `api_key`, `key`, `token`) : une clé, qui remplace la valeur de
    ce paramètre ;
  - autre cas : flux marqué fermé sans moyen connu, non proposé.
- La clé s'applique à tous les flux du réseau qui demandent le même type
  d'accès.
- Elle est stockée sur le téléphone seulement, dans les réglages privés de
  l'app, jamais journalisée, jamais envoyée ailleurs qu'à l'adresse du flux.
- Une réponse 401 ou 403 avec une clé enregistrée affiche « Temps réel : clé
  refusée » dans l'écran des réseaux ; la fiche reste sur l'horaire théorique.

### Pannes

- Flux absent, illisible, en erreur, ou dont l'horodatage a plus de 5 minutes :
  la fiche affiche l'horaire théorique de ce réseau, sans message.
- Flux daté du futur (horloge de l'exploitant en avance, ou celle du téléphone en
  retard) : il est utilisé, mais compte comme daté de son téléchargement. Il
  expire donc comme les autres.
- Un flux illisible ne fait jamais planter l'app ni ne bloque les autres
  réseaux.

## Vérification

- Tests unitaires dans le cœur, sur de petits flux fabriqués : GTFS-RT
  (retard propagé, annulation de course, passage sauté, alerte par arrêt, par
  ligne, par réseau, période inactive, langue), SIRI XML et JSON (association
  par identifiant, par arrêt et heure, annulation, perturbation), flux
  illisible, flux trop ancien, choix de la fréquence selon poids/réseau/
  réglage, construction de la requête pour chaque type de clé.
- Tests du script de l'annuaire : détection du type de flux SIRI et du type
  d'accès sur des réponses enregistrées.
- Sur le Pixel : Tisséo (GTFS-RT) à un arrêt de bus ; une gare SNCF (SIRI,
  flux lourd) en Wi-Fi, en données mobiles avec et sans économie ; un réseau
  à clé avec une clé fausse.

## Risques

- **Association par arrêt et heure.** Deux courses de lignes différentes à la
  même heure au même arrêt sont départagées par la ligne si le flux la donne,
  sinon par la destination ; un faux appariement reste possible.
- **Flux temps réel et horaires installés désynchronisés.** Si l'opérateur a
  publié de nouveaux horaires que l'utilisateur n'a pas installés, les
  identifiants ne se raccrochent plus.
- **Poids de SIRI XML.** 19 Mo à analyser en continu sur téléphone toutes les
  2 minutes en Wi-Fi ; à mesurer.
- **Clés.** Le type d'accès est déduit de quatre cas observés ; un opérateur
  qui fait autrement n'aura pas de temps réel.

## Décisions prises par le demandeur (2026-12-23)

- GTFS-RT et SIRI-Lite dans la même livraison.
- Clé personnelle collée par l'utilisateur pour les flux fermés.
- Règle selon le poids (30 s ; flux lourd 2 min en Wi-Fi, à la demande en
  données mobiles), plus un réglage pour désactiver l'économie.
- Messages de perturbation inclus.
- Position des véhicules : à faire plus tard, pas maintenant.

## Laissé au constructeur

- Le format exact de description des flux dans `transit_networks.json`
  (le numéro de version change si nécessaire).
- La structure en mémoire du temps réel et la façon dont `BuildStopBoard` la
  reçoit.
- Le style exact (couleur, pastille) du départ temps réel, dans le style de
  la fiche existante.
- L'utilisation éventuelle de `stop-monitoring` pour un réseau qui n'a que
  celui-là.
