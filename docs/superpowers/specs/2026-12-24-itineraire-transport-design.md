# Itinéraire en transports, avec horaires et temps réel

Suite de `2026-12-20-horaires-transport-design.md` et de
`2026-12-23-horaires-temps-reel-design.md`. Ce document couvre ce que le
premier laissait à part, l'itinéraire horodaté, et remplace dans le second la
règle « aucun téléchargement quand aucune fiche d'arrêt n'est ouverte ».

## Intention

L'app sait dire quand passe le prochain bus à un arrêt, mais pas comment aller
d'un point à un autre avec. Le but est qu'elle réponde « prends le métro B à
14 h 12, puis le bus 41 à 14 h 27, tu arrives à 14 h 41 », avec les horaires
installés sur le téléphone, et les retards réels quand il a du réseau.

## Objectifs

- Calculer des trajets à pied et en transports à partir des horaires de tous
  les réseaux installés, y compris en passant d'un réseau à l'autre.
- Proposer plusieurs trajets au choix, avec leurs heures.
- Partir maintenant, partir à une heure donnée, ou arriver avant une heure
  donnée.
- Marcher sans réseau. Avec du réseau, tenir compte des retards et des
  annulations.
- Ne rien enlever là où aucun horaire n'est installé.

## Hors champ

- Guidage en route (« descends au prochain arrêt »), notifications.
- Prix et billets.
- Trajets combinant transports et vélo ou voiture.
- Accessibilité en fauteuil, préférence ou exclusion d'un mode.
- Transport à la demande (à réserver). Ces passages ne sont pas proposés.
- Interface iOS. Le cœur est commun, mais iOS n'a pas d'écran pour installer
  des réseaux : il garde le calcul actuel.

## Anti-objectifs

- Un trajet impossible : descente interdite, correspondance trop courte,
  course annulée ou qui ne circule pas ce jour-là.
- Une heure théorique présentée comme du temps réel, ou une heure estimée par
  l'app présentée comme un horaire.
- L'envoi du départ ou de la destination à un serveur.
- Une liste d'exceptions par réseau ou par pays.

## Constats (relevés le 2026-12-24)

- **Calcul actuel.** Le mode transports utilise le métro et les trains
  d'OpenStreetMap, sans bus. L'attente est une moyenne par ligne. Il n'y a
  aucune heure de passage et un seul trajet est proposé.
- **Descentes interdites.** L'import garde les montées interdites mais pas
  les descentes interdites. Sur 12 réseaux français, 6 en déclarent : TCL à
  Lyon (15 769 passages sur les 700 001 premiers), STAR (28 757 sur 700 001),
  Eurostar (9 908 sur 38 497), Bibus (1 611), TCL à Limoges (954) et liO
  (215). L'import
  NeTEx ne garde ni l'un ni l'autre.
- **Passages à réserver.** Bibus (4 315), TaM (22 376) et liO (757 à
  réserver par téléphone, plus de 3 100 à demander au conducteur) en
  déclarent. L'app les traite aujourd'hui comme des passages ordinaires.
- **Tracés.** 13 réseaux sur 14 regardés publient `shapes.txt` ; Tisséo, vu à
  part, aussi. Chez Tisséo : 357 tracés, 206 795 points ; 36 113 points après
  simplification à 5 m près, soit 61 Ko compressés, pour un fichier
  d'horaires de 1,36 Mo.
- **Correspondances.** TCL et Tisséo publient `transfers.txt`. Les 5 267
  lignes de TCL donnent toutes un temps minimal. La plupart des réseaux n'en
  publient pas.
- **Densité.** Chez Tisséo, un arrêt a en moyenne 10 quais à moins de 500 m,
  32 au plus ; 181 à moins de 1 500 m du Capitole.
- **Format du fichier d'horaires.** Une seule version existe. Un fichier d'une
  autre version n'est pas chargé : le réseau disparaît jusqu'à sa
  réinstallation.
- **Heures non publiées.** L'import calcule les heures manquantes entre deux
  arrêts, et transforme une fréquence (« toutes les 6 minutes ») en départs
  précis. Il n'en garde aucune trace.
- **Retard à l'arrivée.** Le temps réel ne garde qu'une heure par arrêt, celle
  du départ s'il y en a une. Juger une correspondance demande aussi celle de
  l'arrivée.
- **Fuseau.** Les fiches d'arrêt affichent les heures dans le fuseau du
  téléphone ; celui du réseau ne sert qu'au calcul.
- **Annuaire.** Il connaît 3 réseaux pour la Haute-Garonne, 20 pour le Rhône,
  29 pour l'Oise, sans la position de leurs arrêts.
- **Cartes manquantes.** Entre deux régions, l'app réclame aujourd'hui les
  cartes du chemin par la route.
- **Marche.** Le moteur sait déjà explorer le graphe piéton de proche en
  proche depuis un point (`PropagateWave`), ce qui donne en une fois les
  temps de marche vers tous les arrêts proches.

## Approches

- **A. Une recherche propre aux horaires, sur le téléphone (retenue).** Un
  nouveau calcul parcourt les horaires installés ligne par ligne et retient,
  pour chaque nombre de correspondances, l'arrivée la plus tôt (algorithme
  RAPTOR). La marche vient du routeur piéton existant. Donne naturellement
  plusieurs trajets, fonctionne sans réseau, prend les retards en compte. Le
  coût : un nouveau calcul à écrire et à tester.
- **B. Injecter les horaires dans le calcul actuel.** Le calcul actuel
  cherche en partant des deux bouts à la fois ; avec des heures de passage,
  l'heure à laquelle on atteint un arrêt n'est pas connue en partant de la
  destination. Il ne rend aussi qu'un trajet. Il faudrait le changer en
  profondeur, avec un risque pour la voiture, le vélo et la marche. Écartée.
- **C. Demander le trajet à un serveur** (Transitous). Le moins de travail,
  et la meilleure couverture. Mais rien sans réseau, et le départ et la
  destination partent chez un tiers. Contraire à l'app. Écartée.

## Ce que voit l'utilisateur

### Le panneau du mode transports

```
[ Partir maintenant ▾ ]
────────────────────────────────────────────
14:07 → 14:41                          34 min
marche 4 · [B] 14:12 ● · [41] 14:27
────────────────────────────────────────────
14:14 → 14:46                          32 min
marche 9 · [L1] 14:24
────────────────────────────────────────────
14:17 → 14:52                          35 min
marche 4 · [B] 14:22 ● · [41] 14:39
────────────────────────────────────────────
Plus tard
```

- Jusqu'à trois trajets. Le premier est sélectionné et dessiné sur la carte ;
  toucher un autre le sélectionne à sa place, sans recalcul.
- Une heure en temps réel porte la même pastille que sur la fiche d'arrêt.
- L'heure de départ d'un trajet est le moment où il faut se mettre à marcher
  pour arriver à l'arrêt une minute avant le premier passage, pas l'heure de
  la recherche.
- « Plus tard » remplace la liste par les six trajets suivants, dans l'ordre où
  ils partent, sans préférer d'autres lignes. En « arriver avant », le bouton
  devient « Plus tôt » et la liste remonte depuis l'arrivée la plus tardive.
  La suite repart du premier trajet utile qui n'a pas été montré, pas du
  dernier affiché : un trajet déjà vu peut donc revenir.
- Quand marcher tout du long prend moins de 30 minutes, ou arrive avant tous
  les trajets proposés, une ligne « À pied : 22 min » s'ajoute sous la liste,
  jusqu'à 2 heures de marche. Elle est aussi là quand il n'y a aucun trajet.

### Le détail

Toucher le trajet déjà sélectionné déplie ses étapes :

```
14:07  Marcher 4 min (280 m)
14:12  [B] Jean Jaurès → direction Ramonville ●
       5 arrêts, 9 min
14:21  Descendre à Université Paul Sabatier
       Marcher 3 min (190 m)
14:27  [41] Faculté de Pharmacie → direction Lespinet
       7 arrêts, 11 min
14:38  Descendre à Montaudran
       Marcher 3 min (210 m)
14:41  Arrivée
```

Un départ en retard montre son écart, « 14:14 (+2) », comme sur la fiche.

Une heure que l'opérateur n'a pas publiée (calculée entre deux arrêts, ou
tirée d'une fréquence que le réseau ne dit pas exacte) s'affiche « ~14:12 ».

### Le choix de l'heure

« Partir maintenant » ouvre un choix : partir maintenant, partir à, arriver
avant, avec un jour et une heure. Les jours proposés s'arrêtent à la fin de
validité la plus lointaine des réseaux installés. Le choix revient à « partir
maintenant » quand on ferme l'itinéraire. Il est gardé avec les points quand
Android ferme l'application, sauf si l'heure est passée entre-temps.

Les heures sont affichées et choisies dans le fuseau du téléphone, comme sur
les fiches d'arrêt.

### Sur la carte

- Les transports : trait plein, couleur de la ligne, en suivant le tracé
  publié. Sans tracé, segments droits d'arrêt en arrêt.
- La marche : le trait pointillé actuel, sur les vraies rues.
- Les arrêts de montée, de descente et de correspondance sont marqués et
  nommés ; les arrêts intermédiaires sont de simples points, dont la fiche
  donne le nom quand on les touche.
- Une couleur de ligne que le fond de carte cacherait est remplacée : blanc la
  nuit pour une ligne presque noire, noir le jour pour une ligne presque
  blanche ou sans couleur. Les pastilles des listes gardent la vraie couleur.

### Avec un lecteur d'écran

- Un arrêt par trajet, par étape et par ligne de la fiche d'arrêt, avec un
  texte complet : ligne, direction, heures, temps réel, annulation.
- Une vue dont le contenu n'a pas changé reste en place d'une mise à jour à
  l'autre, pour que le lecteur garde sa position.
- Une nouvelle heure de recherche est annoncée. Après « Plus tard », la lecture
  reprend au titre de la liste.

### Quand il n'y a pas d'horaires

- Aucun réseau installé n'a d'arrêt accessible à pied près du départ, ou près
  de l'arrivée : calcul actuel, affichage actuel, sans heures. Si l'annuaire
  connaît des réseaux pour la carte du départ ou de l'arrivée, une ligne
  « Des horaires existent ici · Voir » mène à l'écran des réseaux.
- Premier trajet à plus de deux heures : la liste est précédée de « Pas de
  trajet avant 16:40 ». Rien dans les 24 heures : « Aucun trajet trouvé ».
- Trajets trouvés, mais l'annuaire connaît d'autres réseaux non installés pour
  la carte du départ ou de l'arrivée : la même ligne « Des horaires existent
  ici · Voir » s'affiche sous la liste, avec une croix. Fermée, elle ne revient
  plus pour cette carte.
- Réseau périmé à la date demandée : il est ignoré, et une ligne le dit et
  propose la mise à jour.

## Règles

### Recherche

- Un trajet est une suite marche, transport, marche… avec au plus 4
  transports.
- Marche jusqu'au premier arrêt et depuis le dernier : 20 minutes au plus
  chacune, calculée sur le graphe piéton. Si rien n'est accessible en
  20 minutes, 40 minutes.
- Correspondance à pied : 10 minutes au plus.
- La recherche porte sur les départs des deux heures qui suivent l'heure
  demandée. Si elle trouve moins de trois trajets, elle s'étend jusqu'à
  24 heures.
- Les courses commencées la veille et qui passent minuit comptent.
- Un passage interdit à la montée ou à la descente n'est utilisé que dans le
  sens permis. Un passage à réserver par téléphone n'est pas utilisé. Un
  passage à demander au conducteur est utilisé normalement.
- La recherche compare trois choses à la fois : l'heure d'arrivée, le nombre
  de correspondances et le temps de marche. Un trajet qui arrive un peu plus
  tard mais fait beaucoup moins marcher n'est donc pas perdu en route.
- Les cartes du départ, de l'arrivée et des points intermédiaires sont
  nécessaires, comme aujourd'hui. Celles traversées en train ou en bus ne le
  sont pas et ne sont pas réclamées. Une correspondance dans une région sans
  carte garde sa marche estimée, affichée « ~4 min » et dessinée en ligne
  droite.
- Points intermédiaires : chaque tronçon part à l'arrivée du précédent ; les
  propositions portent sur le trajet entier. En « arriver avant », même
  règle en partant de la fin.

### Correspondances

- Si le réseau publie un temps minimal pour ce couple d'arrêts, c'est lui qui
  compte, même si les rues donnent un autre temps : il connaît les couloirs.
  S'il interdit la correspondance, elle n'est pas proposée.
- Sinon : le temps de marche plus une minute. Au même arrêt : une minute.
- Pendant la recherche, la marche entre deux arrêts est estimée à partir de
  la distance à vol d'oiseau, majorée de 30 %, à la vitesse du routeur
  piéton. Avant d'afficher un trajet, chaque marche ainsi estimée est
  recalculée sur les vraies rues. Si une correspondance ne tient plus, la vraie
  durée remplace l'estimation et la recherche recommence, trois fois au plus ;
  un trajet qui ne tient toujours pas n'est pas montré.

### Choix des trajets proposés

- Un trajet est écarté si un autre part au même moment ou plus tard, arrive
  au même moment ou plus tôt, n'a pas plus de correspondances, et ne fait pas
  marcher plus.
- Il l'est aussi si un autre part au plus tôt en même temps, arrive au plus
  tard en même temps et coûte moins : durée, plus 5 minutes par transport, plus
  une minute par minute de marche.
- Parmi ceux qui restent, on montre celui qui arrive le plus tôt, puis les
  meilleurs suivants selon : heure d'arrivée, plus 5 minutes par
  correspondance, plus une minute par minute de marche au-delà de 10.
- Deux trajets qui prennent les mêmes lignes dans le même ordre, même à des
  arrêts voisins, ne comptent comme deux propositions que s'il n'y a pas trois
  trajets différents, ou si le troisième arriverait plus de 30 minutes après le
  meilleur. La suite d'une liste (« Plus tard », « Plus tôt ») ne
  suit pas cette règle.
- La liste est triée par heure de départ. En « arriver avant », c'est l'heure
  de départ la plus tardive qui compte à la place de l'arrivée la plus tôt.

### Temps réel

- Tant que le panneau du mode transports est ouvert, les flux des réseaux
  empruntés par les trajets affichés sont suivis comme pour une fiche d'arrêt :
  mêmes fréquences, même réglage d'économie, même bouton « Actualiser » pour
  les flux lourds. Rien n'est téléchargé panneau fermé.
- Les horaires théoriques s'affichent tout de suite. Quand un flux arrive, la
  recherche est refaite avec les retards et les annulations.
- Un trajet que l'utilisateur a touché est figé : il reste sélectionné jusqu'à
  son heure d'arrivée, même quand son heure de départ est passée. Seuls ses
  retards, ses annulations et ses correspondances sont revérifiés. Un passage
  déjà fait garde son dernier retard connu quand le flux n'en dit plus rien.
  S'il casse, il reste affiché, marqué « Correspondance manquée » ou « Course
  annulée », à côté des nouvelles propositions. La course en cause porte la
  même mention dans le détail, et son heure est barrée. Choisir une autre heure,
  « Partir maintenant » compris, le libère ; « Plus tard » et « Plus tôt » le
  gardent.
- Les autres propositions suivent l'heure : en « partir maintenant », la liste
  est refaite chaque minute, avec ou sans réseau, depuis le même point de
  départ. Un trajet sélectionné d'office mais jamais touché suit la liste.
- Les perturbations en cours qui touchent une ligne ou un arrêt du trajet
  s'affichent dans son détail, avec la présentation de la fiche d'arrêt.
- Un retard n'est appliqué qu'aux courses que le flux nomme. Les autres
  restent à l'horaire théorique, sans pastille.
- Le temps réel garde l'heure d'arrivée en plus de l'heure de départ à chaque
  arrêt ; les correspondances se jugent sur l'arrivée.

### Fichier d'horaires et import

- L'import garde en plus : les descentes interdites, les passages à réserver
  (à la montée et à la descente), les tracés simplifiés à 5 m près, les temps
  minimaux de correspondance entre arrêts, et la marque des heures que
  l'opérateur n'a pas publiées.
- NeTEx : montées et descentes interdites, et tracés s'il y en a.
- Les règles de correspondance propres à une course ou à une ligne ne sont
  pas lues.
- Les fichiers déjà installés restent lisibles : fiches d'arrêt et itinéraires
  fonctionnent sans les nouvelles informations. L'app réimporte ces réseaux à
  la prochaine vérification, même si l'opérateur n'a rien publié de nouveau.
- La fiche d'arrêt ne change pas.

### Performance

- Premiers trajets affichés en moins de 2 secondes sur le Pixel, avec Tisséo,
  liO et SNCF installés, pour un trajet urbain.
- Le calcul ne bloque jamais l'interface et s'interrompt quand on change un
  point, l'heure ou le mode.

## Vérification

- **Tests du cœur**, sur de petits réseaux fabriqués : trajet direct, une et
  deux correspondances, changement de réseau, montée et descente interdites,
  passage à réserver, passage de minuit, jour sans service, réseau périmé,
  arriver avant, retard qui casse une correspondance, retard qui en rend une
  possible, course annulée, points intermédiaires, choix des trois trajets.
- **Contre-calcul.** Sur les horaires réels de Tisséo, un calcul naïf et lent,
  écrit pour le test, donne les mêmes trajets que la recherche (arrivée,
  correspondances, marche) sur au moins 200 couples de points tirés au hasard.
- **Fichiers réels.** Les 12 réseaux relevés plus haut s'importent, et les
  nombres de descentes interdites correspondent aux constats.
- **Ancien format.** Un fichier d'horaires fabriqué par la version actuelle se
  charge encore.
- **Sur le Pixel** : trois trajets à Toulouse comparés au calculateur de
  Tisséo, avec et sans réseau, et mesure du temps de calcul.

## Risques

- **Marche autour des stations.** Le point GTFS d'une station de métro n'est
  pas son entrée. Les temps de marche peuvent être faux de une à deux minutes.
- **Temps de calcul.** L'exploration du graphe piéton n'a pas été mesurée sur
  téléphone, ni la recherche avec plusieurs réseaux. Comparer aussi la marche
  coûte plus cher que chercher la seule arrivée la plus tôt. À mesurer en
  premier.
- **Noms de ligne en double.** Deux réseaux peuvent publier la même course
  (liO et SNCF, par exemple) : elle peut apparaître deux fois.
- **Horaires incomplets.** Avec le train installé mais pas le réseau urbain,
  l'app propose des trajets qui ignorent le métro. La ligne « Des horaires
  existent ici » le signale, sans pouvoir dire si le réseau manquant aiderait.

## Décisions du demandeur

- Plusieurs trajets au choix (2026-12-24).

## Choix proposés, à valider

- L'approche A.
- Au plus 4 transports, 20 minutes de marche à chaque bout, 10 minutes entre
  deux arrêts, une minute de marge.
- L'ordre des propositions : 5 minutes de pénalité par correspondance.
- Les passages à réserver sont ignorés.
- iOS garde le calcul actuel.
- Un trajet touché est figé jusqu'à l'arrivée, ou jusqu'au choix d'une autre
  heure.
- Les heures non publiées sont utilisées, et marquées « ~ ».
- Aucune carte réclamée pour les régions seulement traversées.
- La ligne « Des horaires existent ici » se ferme définitivement, carte par
  carte. Fermée, elle reste cachée à côté des trajets ; sans aucun horaire près
  d'un des deux bouts, elle revient, sans croix.

## Laissé au constructeur

- La place du nouveau calcul dans le code et son lien avec la session
  d'itinéraire existante.
- Le format exact des nouvelles sections du fichier d'horaires.
- Le style du panneau, dans celui des écrans existants.
- Le découpage en livraisons, à condition que chacune laisse l'app utilisable.
