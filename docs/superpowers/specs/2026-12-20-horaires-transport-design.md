# Horaires de transport en commun : données hors-ligne et prochains passages

Document de conception, 20 décembre 2026. Couvre les deux premiers chantiers
d'un projet en trois. Le troisième (itinéraire horodaté) fera l'objet d'un
document séparé.

## Intention

Afficher dans CoMaps les horaires de métro, tram et bus, à la manière de
Google Maps : on touche un arrêt, on voit quand passent les prochains
véhicules. L'usage premier du demandeur est de consulter le prochain passage
de sa ligne à un arrêt.

L'esprit de CoMaps est conservé : tout fonctionne hors-ligne avec les horaires
théoriques. Le temps réel s'ajoute par-dessus quand le réseau est disponible.

## Objectifs

- Un utilisateur sans compétence technique ni infrastructure obtient les
  horaires de sa ville, pour toute ville qui publie un GTFS ou un NeTEx.
- Les horaires théoriques sont consultables sans réseau.
- Le temps réel corrige les horaires théoriques quand l'opérateur en publie
  et que le téléphone a du réseau.
- Aucun serveur n'est à maintenir par le projet pour que la fonction marche.

## Hors périmètre

- L'itinéraire horodaté (départ à telle heure, correspondances aux heures
  réelles). Il réutilisera les données de ce document, mais touche au routeur
  et à l'écran d'itinéraire.
- L'interface iOS. Le cœur C++ est partagé, mais iOS ne se compile pas sur la
  machine de développement.
- Les positions des véhicules sur la carte et les alertes de service.
- Le tracé des lignes sur la carte à partir du GTFS.
- Une contribution vers `comaps/comaps`. Le travail vit sur le fork.

## Ce qui ferait échouer le projet même s'il fonctionne

- Dépendre d'un service en ligne pour afficher les horaires théoriques.
- Afficher des heures fausses sans le dire : horaires périmés présentés comme
  valides, ou horaire théorique présenté comme du temps réel.
- Exiger de l'utilisateur qu'il sache ce qu'est un GTFS pour le cas courant.
- Révéler à un tiers quel arrêt l'utilisateur consulte.

## Contraintes

- Le cœur de l'app est en C++23, partagé entre Android, iOS et le desktop Qt.
  La logique (import, stockage, requêtes, temps réel) va dans le cœur ;
  seule l'interface est propre à Android.
- Les GTFS expirent vite : celui de Tisséo publié le 19 décembre 2026 se
  termine le 21 janvier 2027. Le rafraîchissement est donc mensuel au moins.
- `3party/just_gtfs` charge un flux entier en mémoire ; il ne convient pas à
  un import sur téléphone. `3party/minizip` et `3party/protobuf` sont
  disponibles. Il n'y a pas de SQLite dans le cœur.
- `nix/`, `.envrc`, `CLAUDE.md` et `.claude/` ne sont jamais committés.
- Les conditions de Transitous demandent une attribution visible vers
  `https://transitous.org/sources/`. Les licences des flux (ODbL, Licence
  Ouverte 2.0) demandent l'attribution de chaque opérateur.

## Approches envisagées

Trois façons d'amener les horaires dans le téléphone ont été comparées.

**A. Dans les cartes.** Réactiver le pipeline existant GTFS → section
`transit` des `.mwm` (`libs/transit/world_feed/`, format
`AllPublicTransport`). Réutilise le plus de code et le routeur lit déjà cette
section. Écartée : chaque mise à jour d'horaires impose de régénérer et de
distribuer les cartes, les cartes officielles n'ont pas cette section
(`TRANSIT_URL` commenté dans `map_generator.ini.prod`), et le code est décrit
comme non testé dans `docs/EXPERIMENTAL_PUBLIC_TRANSPORT_SUPPORT.md`.

**B. Un fichier d'horaires fabriqué hors du téléphone.** Un outil produit un
fichier compact par région, publié quelque part, que l'app télécharge.
Écartée par le demandeur : elle fait dépendre tous les utilisateurs de
quelqu'un qui publie ces fichiers en continu, et ne couvre que les régions que
ce quelqu'un a configurées.

**C. Le GTFS brut importé sur le téléphone. Retenue.** L'app télécharge le
zip chez l'opérateur et le convertit elle-même en un format compact. Aucune
infrastructure, toute ville avec un GTFS fonctionne. Le coût est un import
local et le traitement des données mal formées dans l'app.

Un essai jetable a levé le risque de poids, sur le GTFS Tisséo complet
(1 339 504 lignes de `stop_times`, 58 498 courses), en C++ sur un Ryzen 7
7840HS :

| Mesure | Résultat |
|---|---|
| Import complet, fichiers déjà dézippés | 757 ms |
| Mémoire maximale | 24 Mo |
| Fichier compact | 1,36 Mo |
| Prochains passages pour les 3 830 arrêts | 28 ms au total |

La compacité vient de la déduplication : 329 séquences d'arrêts et 7 367
profils d'horaires suffisent à décrire toutes les courses. L'essai ne
stockait ni les noms, ni les lignes, ni les directions, ne dézippait pas, et
ignorait les courses qui passent minuit.

## Conception

### Vue d'ensemble

```
annuaire embarqué ──► proposition des réseaux pour une carte
                              │ choix de l'utilisateur
                              ▼
opérateur ── GTFS.zip ──► import sur le téléphone ──► fichier d'horaires local
                                                              │
toucher un arrêt ──► arrêts GTFS proches ──► prochains passages théoriques
                                                              │
opérateur ── GTFS-RT ──► correction temps réel (si réseau) ──┘
```

### L'annuaire des réseaux

Un fichier livré avec l'app, sous `data/`, liste les réseaux connus. Pour
chaque réseau : un identifiant, un nom lisible, l'adresse du GTFS, les
adresses des flux temps réel de type `trip_updates`, la licence, et la liste
des cartes CoMaps concernées.

Il est produit par un script du dépôt, lancé à la main par le mainteneur
avant une version, à partir de deux sources :

- le catalogue de flux de Transitous (`feeds/<pays>.json` du dépôt
  `public-transport/transitous`), dont on reprend les adresses, les licences
  et les exclusions (`skip`) ;
- les contours des cartes dans `data/borders/*.poly`.

Le script télécharge chaque GTFS, lit `stops.txt`, et rattache le réseau à
chaque carte dont le contour contient au moins un nombre minimal de ses
arrêts. Ce seuil évite de proposer un réseau pour une carte où il n'a que
quelques arrêts frontaliers. Sur le téléphone, il n'y a donc aucun calcul
géographique : la carte donne directement sa liste de réseaux.

Le grain est celui des cartes (le département, en France). Un réseau urbain
est proposé à tout le département ; c'est accepté, puisque la proposition
n'engage que l'installation.

Les réseaux nationaux et longue distance (SNCF, cars longue distance) sont
traités comme les autres : ils sont rattachés à toutes les cartes où ils ont
assez d'arrêts, et un réseau ne s'installe qu'une fois, quel que soit le
nombre de cartes qui le proposent. Leur poids ne justifie pas un traitement
à part : le GTFS national SNCF (386 870 lignes de `stop_times`) s'importe en
464 ms et donne 1,6 Mo avec le programme d'essai.

L'annuaire ne se met à jour qu'avec l'app. Il n'y a pas de rafraîchissement
en ligne dans cette livraison : il supposerait un fichier publié et
régénéré par quelqu'un, soit la dépendance qui a fait écarter l'approche B.
Un réseau absent ou dont l'adresse a changé s'ajoute par l'adresse de son
GTFS (voir plus bas).

Chaque réseau de l'annuaire porte son format, `gtfs` ou `netex`. L'app ne
propose que les formats qu'elle sait lire.

Le catalogue est la seule source de l'annuaire : il n'y a ni liste d'ajouts,
ni liste de retraits, ni nom forcé tenus à la main. Un réseau absent du
catalogue s'ajoute par son adresse dans l'app.

Le script est générique, mais la première livraison ne l'exécute que sur le
catalogue France. Les autres pays s'ajoutent en relançant le script sur leur
fichier de catalogue.

### Installer un réseau

Quand une carte est téléchargée et que l'annuaire lui connaît des réseaux,
l'app le signale et propose de les installer. Un écran « Réseaux de
transport », accessible depuis les réglages, liste les réseaux proposés pour
les cartes présentes et ceux déjà installés, avec pour chacun la date de fin
de validité des horaires. On y installe, met à jour et supprime un réseau.
Un champ en haut de l'écran cherche une région ou un réseau, sans tenir compte
des accents, de la casse ni des tirets.

En secours, le même écran permet d'ajouter un réseau en collant l'adresse
d'un GTFS, pour les réseaux absents de l'annuaire.

### Import

L'import tourne en arrière-plan dans le cœur C++ et lit le zip en flux, sans
l'extraire sur le disque ni charger un fichier entier en mémoire. Il lit
`agency`, `routes`, `trips`, `stops`, `stop_times`, `calendar`,
`calendar_dates` et `frequencies` s'il existe.

Il tolère ce que l'essai n'a pas rencontré : `stop_times` non groupé par
course, heures manquantes sur des arrêts intermédiaires, champs entre
guillemets, marque d'ordre d'octets en tête de fichier. Un flux illisible
échoue proprement avec un message, sans toucher à la version déjà installée.

Le remplacement est atomique : le nouveau fichier est écrit à côté de
l'ancien, puis substitué.

### Import NeTEx

NeTEx est la norme européenne (CEN/TS 16614) que le règlement (UE) 2017/1926
désigne pour les portails nationaux. Des réseaux peuvent donc n'être publiés
correctement que dans ce format ; c'est déjà le choix de Transitous pour le
réseau national SNCF. L'app lit le NeTEx en plus du GTFS.

Un second import, à côté de l'import GTFS, produit le même fichier
d'horaires : tout ce qui suit (stockage, rattachement, fiche, temps réel) ne
sait pas de quel format viennent les données.

Deux fichiers réels ont été examinés le 20 décembre 2026 :

| | SNCF (profil France, export HaCon) | Finnmark, Norvège (profil nordique) |
|---|---|---|
| Archive | 25,7 Mo, un seul XML de 593 Mo | 6 Mo, 104 XML, 44 Mo au total |
| Courses | 48 418 `ServiceJourney` | 1 896 `ServiceJourney` |
| Séquences | `ServiceJourneyPattern` | `JourneyPattern` |
| Calendriers | `UicOperatingPeriod` + `ValidDayBits` | `DaysOfWeek`, `Date`, `OperatingPeriod` |
| Arrêts | dans le fichier (`StopPlace`, `Centroid`) | absents : `QuayRef` vers le registre national, publié à part |

Lire et analyser les 593 Mo en flux, sans rien garder, prend 3,1 s et 24 Mo
sur le poste de développement (expat, déjà dans `3party/`).

L'import s'appuie sur le tronc commun aux deux : `ServiceJourney`,
`TimetabledPassingTime` avec ses décalages de jour, `ScheduledStopPoint`,
`PassengerStopAssignment`, `Line`, `DestinationDisplay`, `DayType`,
`DayTypeAssignment`. Il accepte les deux formes de séquence et les deux
formes de calendrier relevées ci-dessus. Il lit l'archive en flux, un ou
plusieurs XML, sans l'extraire ni charger un fichier en mémoire.

Limite de cette livraison : l'archive doit contenir ses arrêts avec leurs
positions. Un NeTEx dont les arrêts sont publiés à part, comme en Norvège,
échoue avec un message qui le dit. Le fichier norvégien sert tout de même de
jeu d'essai pour les courses et les calendriers.

La norme est large et chaque pays en utilise un sous-ensemble. Un NeTEx
d'un pays non examiné peut donc ne pas s'importer ; il échoue alors
proprement, comme un GTFS illisible.

Le script de l'annuaire lit aussi les arrêts d'un NeTEx pour rattacher le
réseau aux cartes.

### Le fichier d'horaires

Un fichier binaire par réseau, dans le répertoire de données de l'app. Il
contient :

- les arrêts : identifiant GTFS, nom, position, arrêt parent ;
- les lignes : identifiant, nom court, nom long, couleurs, mode ;
- les séquences d'arrêts, chacune stockée une fois ;
- les profils d'horaires (écarts entre arrêts), chacun stocké une fois ;
- les courses : séquence, profil, heure de départ, service, ligne,
  direction affichée, et l'identifiant GTFS de la course ;
- les services : pour chaque service, les jours où il circule ;
- un index par arrêt vers les séquences qui le desservent ;
- la période de validité et un numéro de version du format.

Les identifiants GTFS d'origine (course, arrêt, ligne) sont conservés : ce
sont eux que le temps réel référence.

Les arrêts de tous les réseaux installés sont chargés dans un index spatial
en mémoire à l'ouverture, pour retrouver les arrêts proches d'un point.

### Rattacher un arrêt de la carte aux arrêts GTFS

Quand l'utilisateur touche un objet de la carte reconnu comme arrêt ou
station, l'app cherche les arrêts GTFS installés dans un rayon autour de lui.
Sont concernés les types couverts par `IsPublicTransportStop`, auxquels
s'ajoutent les gares et les stations de métro, que ce test ne couvre pas
aujourd'hui.

Le rayon dépend du type : court pour un arrêt de bus, plus large pour une
station, dont les quais et les arrêts de surface sont dispersés. Les arrêts
GTFS qui partagent un même parent sont pris ensemble. Aucune donnée OSM
n'identifie l'arrêt GTFS correspondant (la `ref` des arrêts est jetée à la
génération des cartes), d'où le choix de la proximité.

C'est le point le moins sûr de la conception ; voir « Risques ».

### Les prochains passages dans la fiche

La fiche de l'arrêt gagne une section, sur le modèle des sections existantes
(`android/app/src/main/java/app/organicmaps/widget/placepage/sections/`).
Elle affiche une rangée par couple ligne et direction :

```
Jean Jaurès
Station de métro · arrêt de bus
[A]  Balma-Gramont     2 · 9 · 16 min
[A]  Basso Cambo       7 · 14 min
[L1] Sept Deniers    ● 3 · 15 min
[14] Marengo-SNCF    ● 6 (+2) · 21 min
```

- La pastille reprend le nom court et la couleur de la ligne.
- Chaque rangée montre jusqu'à trois prochains départs. En dessous d'une
  heure, en minutes ; au-delà, l'heure d'horloge.
- Un départ en temps réel est distingué visuellement d'un départ théorique,
  et son écart à l'horaire prévu est indiqué quand il existe.
- Les rangées sont triées par prochain départ.
- Un terminus n'affiche pas les courses qui y finissent.
- Les courses commencées la veille et qui passent minuit sont prises en
  compte.

Cas particuliers, chacun avec un message explicite :

- aucun réseau installé pour cet arrêt : la section propose d'en installer un
  si l'annuaire en connaît pour cette carte, et n'apparaît pas sinon ;
- plus de passage aujourd'hui : la section affiche le premier du lendemain ;
- horaires périmés : la section le dit et propose la mise à jour, sans
  afficher d'heures.

### Le temps réel

Tant que la fiche d'un arrêt est ouverte, et seulement alors, l'app
télécharge le flux `trip_updates` des réseaux concernés, environ toutes les
30 secondes. Elle le décode avec `3party/protobuf` et applique les retards
aux courses par leur identifiant GTFS.

Le flux téléchargé est celui du réseau entier : l'opérateur ne peut pas
savoir quel arrêt est consulté.

Sans réseau, si le flux est absent, illisible ou trop ancien, la fiche reste
sur les horaires théoriques, sans message d'erreur. Un réglage permet de
désactiver complètement le temps réel.

Les requêtes passent par `platform::HttpClient`.

### Mises à jour des horaires

L'app vérifie périodiquement, en Wi-Fi seulement par défaut, si l'opérateur
publie un GTFS plus récent que celui installé, et le réimporte alors. Elle le
fait aussi quand la fin de validité approche. L'utilisateur peut déclencher
la mise à jour à la main depuis l'écran des réseaux.

### Attribution

L'écran « À propos » ou l'écran des réseaux renvoie vers la page de sources
de Transitous et nomme l'opérateur et la licence de chaque réseau installé.

## Vérification

- Tests unitaires dans le cœur, sur de petits GTFS fabriqués pour l'occasion :
  import, calendriers et exceptions, courses après minuit, flux mal formés,
  requête de prochains passages, application d'un flux temps réel.
- Un test de non-régression de performance sur un GTFS réel de grande taille,
  hors du jeu de tests rapide.
- Vérification manuelle sur l'émulateur Android avec Tisséo, TaM et liO :
  installation, fiche hors-ligne, fiche avec temps réel, horaires périmés.

## Risques

- **Rattachement par proximité.** Sa qualité n'est pas mesurée. À mesurer tôt
  sur la Haute-Garonne : part des arrêts de la carte qui trouvent un arrêt
  GTFS, et part des rattachements erronés (arrêt d'en face, arrêt voisin
  d'une autre ligne). Cette mesure est la première étape du plan, juste
  après l'import. Aucun seuil n'est fixé d'avance : les chiffres reviennent
  au demandeur, qui décide de continuer ou de passer au repli. Le repli,
  afficher les arrêts GTFS eux-mêmes comme objets touchables, n'est pas
  planifié ici ; s'il est retenu, il fait l'objet d'une conception à part.
- **Qualité des flux.** Seul Tisséo a été examiné, et il est propre.
- **Variété du NeTEx.** Deux profils examinés seulement. L'import est calé
  sur eux ; un troisième profil peut demander du travail.
- **Poids du NeTEx sur téléphone.** 593 Mo de XML pour la SNCF ; seul le
  temps d'analyse brut sur un poste de bureau est mesuré.
- **Temps réel partiel.** D'après la fiche du jeu de données, le flux Tisséo
  ne couvre que les bus et trams, pas le métro. Non vérifié par décodage.
- **Identifiants de course instables.** Si un opérateur change ses
  identifiants entre deux GTFS, le temps réel ne se raccroche plus tant que
  le GTFS installé n'est pas à jour.
- **Performance sur téléphone.** Les mesures viennent d'un ordinateur de
  bureau, sans dézippage.

## Décisions prises par le demandeur

- Approche C : import du GTFS brut sur le téléphone.
- Hybride : théorique hors-ligne, temps réel en surcouche.
- Cible : tout utilisateur, partout où un GTFS existe ; l'Occitanie sert de
  banc d'essai.
- Annuaire tiré de Transitous, rattachement des réseaux aux cartes par leurs
  contours, calculé à la construction de l'app.
- Fiche d'arrêt : une rangée par ligne et direction.
- Lecture du NeTEx en plus du GTFS, parce que c'est la norme européenne.
- Pas de liste d'exceptions tenue à la main dans l'annuaire.
- Android d'abord ; format binaire maison ; mises à jour automatiques en
  Wi-Fi ; avertissement sur les horaires périmés ; rattachement par
  proximité ; temps réel rafraîchi pendant que la fiche est ouverte ; réglage
  pour le couper.

## Laissé au constructeur

- Le détail du format binaire et son encodage.
- L'emplacement du code dans `libs/` et son découpage en modules.
- Les rayons de rattachement et le seuil d'arrêts par carte, à régler sur
  mesure.
- La fréquence exacte des vérifications de mise à jour.
- Le format du fichier d'annuaire et le langage du script qui le produit.
- L'habillage visuel de la section, dans le style des sections existantes.
- La structure d'index spatial pour les arrêts.
