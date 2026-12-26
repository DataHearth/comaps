# Alertes radars : position exacte et annonce à distance

Document de conception, 23 décembre 2026.

## Intention

En voiture, prévenir le conducteur de chaque radar fixe devant lui, avec sa
position exacte et la distance restante : « Dans cent mètres, radar de
vitesse ». Les alertes marchent avec ou sans itinéraire. Le cœur de la demande
est l'exactitude de la position.

## État actuel

L'app avertit déjà des radars présents dans OpenStreetMap, mais :

- la distance est fausse dans trois cas (voir « Position exacte ») ;
- la voix dit « Radar de vitesse plus loin », sans distance ;
- par défaut, un radar dont la limite est connue n'est annoncé que si le
  conducteur roule trop vite.

## Hors périmètre

- Police, radars mobiles et signalements en direct : ils demandent un serveur
  et feront l'objet d'une autre spec. Rien n'est préparé ici pour eux.
- Alertes sans itinéraire quand la carte n'est pas à l'écran.
- Radars tronçons traités comme une zone : ils restent des points.

## Ce qui ferait échouer le projet même s'il fonctionne

- Annoncer une distance fausse.
- Annoncer trop tôt, au point que le conducteur oublie, ou trop tard pour
  ralentir sans freiner brusquement.
- Annoncer les radars de l'autre chaussée d'une route à chaussées séparées.
- Rater un radar qui peut viser les deux sens.

## Approches

- **A. Corriger le cœur C++ et transmettre le radar à Android (retenue).** Le
  cœur connaît l'itinéraire, donc la vraie distance par la route. Toutes les
  plateformes profitent de la correction.
- **B. Calculer la distance dans Android depuis le marqueur du radar.** Moins
  de code partagé, mais une distance à vol d'oiseau, fausse en virage.
- **C. Remplacer les données par la liste officielle du ministère de
  l'Intérieur.** Propre à la France, sans sens de contrôle, et à rattacher aux
  routes. Une erreur de position se corrige plutôt dans OpenStreetMap.

## Position exacte

Trois défauts à corriger. Ils ont été lus dans le code ; un test qui échoue
doit reproduire chacun avant sa correction.

1. **Décalage d'un tronçon** (`speed_camera_manager.cpp:190`) : la distance de
   départ est celle de la fin du premier tronçon examiné, pas de son début. Le
   radar paraît plus loin qu'il ne l'est.
2. **Plusieurs radars sur un tronçon** (`speed_camera_manager.cpp:209`) : les
   coefficients se multiplient entre eux, donc seul le premier radar est bien
   placé.
3. **Tronçon parcouru à l'envers** (`index_graph_loader.cpp:135`) : l'ordre des
   radars est inversé, mais pas leur position, qui doit devenir `1 - coef`.

Exigence : dans les tests, l'écart entre la distance calculée et la distance
réelle le long de la route est inférieur à 1 m. Sur la route s'ajoutent
l'erreur du GPS et celle du point saisi dans OpenStreetMap, hors de portée de
l'app.

La position exacte est donnée partout, France comprise : choix du demandeur,
informé que l'article R413-15 du Code de la route pourrait viser cet usage
(texte non vérifié sur Légifrance). Les pays où l'app bloque déjà les radars
(`speed_camera_prohibition.cpp`) ne changent pas.

## Annonces

Pour chaque radar, au plus deux annonces vocales. Les deux dépendent de la
vitesse : la première environ 10 s avant le radar, le rappel environ 4 s avant.

| Vitesse | Première annonce | Rappel |
|---|---|---|
| 30 km/h | 100 m | 50 m |
| 50 km/h | 150 m | 50 m |
| 80 km/h | 200 m | 100 m |
| 90 km/h | 250 m | 100 m |
| 110 km/h | 300 m | 100 m |
| 130 km/h | 350 m | 150 m |

- La distance dite est la distance dicible la plus proche de `vitesse × 10 s`
  ou de `vitesse × 4 s`, avec un minimum de 50 m. « Cent cinquante mètres » et
  « trois cent cinquante mètres » n'existent pas encore et sont ajoutées. En
  unités impériales, même calcul avec les distances en pieds.
- L'annonce part à la mesure GPS la plus proche du seuil. À une mesure par
  seconde, l'écart reste sous 20 m à 130 km/h.
- Un radar découvert après le premier seuil (départ, recalcul, virage, radar
  précédent à peine passé) est annoncé tout de suite, avec la distance dicible
  la plus proche. Si le rappel tombe moins de 3 s après, il n'est pas dit.
- Le bip reste limité à un par radar, quand la vitesse dépasse la limite. Il
  sonne dès que la voix a fini, ou tout de suite si elle se tait.

Ces 10 s suffisent pour ralentir en douceur : de 130 à 110 km/h, il faut
environ 200 m, réaction comprise (3 s, puis freinage à 2 m/s²) ; de 90 à
50 km/h, environ 185 m.

Texte : une nouvelle phrase « radar de vitesse » et les deux distances sont
ajoutées en français et en anglais. Les autres langues utilisent leur distance
la plus proche suivie de leur phrase actuelle, jusqu'à leur traduction.

## Sens du radar

Les cartes n'indiquent pas le sens de contrôle, et celui saisi dans
OpenStreetMap est jugé peu fiable par les auteurs du générateur. La règle se
fonde donc sur la forme de la route :

| Situation | Alerte |
|---|---|
| Route à double sens, sans séparation | dans les deux sens |
| Chaussées séparées, radar au bord d'une chaussée | cette chaussée seulement |
| Chaussées séparées, radar entre les deux | dans les deux sens |

- Une chaussée séparée est une route à sens unique avec, à côté, une route à
  sens unique de direction opposée.
- Un radar est « entre les deux » quand il se trouve entre les deux chaussées.
  La carte ne le rattache aujourd'hui qu'à la plus proche ; l'app ajoute l'autre
  à partir de la position du point radar affiché sur la carte.
- La chaussée opposée doit être la première route parallèle de l'autre côté du
  radar. Si une autre route passe entre les deux, elle n'est pas ajoutée : le
  radar d'une autoroute ne sonne pas sur celle d'à côté.
- Si la chaussée opposée a déjà son propre radar à moins de 50 m, l'autre n'y est
  pas ajouté : le conducteur entendrait deux radars, avec la limite de l'autre
  sens.
- Une quatre voies sans séparation est dessinée comme une route à double sens.
  Elle est donc annoncée dans les deux sens, par prudence.

Les cartes déjà publiées contiennent ce point (`highway-speed_camera`), donc la
troisième ligne ne demande pas de les régénérer. Mesuré sur la version 261105 :
les 65 points de `France_Midi-Pyrenees_Haute-Garonne.mwm` sont tous à moins de
0,2 m d'un nœud radar d'OpenStreetMap au 5 novembre 2026, y compris le nœud
1133526390, placé entre les deux chaussées de l'A 620.

La carte rattache un radar posé à côté de la route à une seule route, la plus
proche. Un radar au bord de la chaussée opposée n'est donc déjà pas annoncé. Le
défaut est inverse : des radars manquent. Mesuré sur les 3 888 radars des cartes
françaises 261105 :

| Cas | Radars | Aujourd'hui |
|---|---|---|
| Entre deux chaussées | 343 | muet dans un sens |
| Rattaché à aucune route, tous à plus de 10 m de la plus proche | 116 | jamais annoncé |
| Rattaché à un chemin ou une voie de service, avec une vraie route à moins de 30 m | 115 | jamais annoncé sur la vraie route |

L'app refait donc ce rattachement elle-même, sans attendre de nouvelles cartes.
Quand plusieurs routes sont presque aussi proches (5 m d'écart au plus), le radar
va sur la plus importante : une autoroute plutôt que le chemin qui la longe, une
route plutôt que sa bretelle. Une bretelle ne remplace jamais une route. Comparé
aux routes de la liste officielle de 2018, pour les 445 radars où le choix se
pose, le rattachement est juste pour 432 au lieu de 401, sans en dégrader aucun.
Un radar posé sur un point de la route garde le rattachement de la carte.

## Sans itinéraire

- L'app retrouve la route et le sens de marche à partir du GPS, comme elle le
  fait déjà pour la limite de vitesse sans itinéraire
  (`RoutingManager::GetRoadSpeedLimitMps`).
- Elle suit la route devant la voiture. À une intersection, elle continue sur
  la même route (même nom ou numéro, sinon tout droit). Si le choix n'est pas
  clair, elle attend de savoir où va la voiture : un radar placé juste après un
  virage peut donc être annoncé plus tard.
- Mêmes annonces, même bandeau, mêmes réglages qu'avec un itinéraire.
- Actif quand la carte est à l'écran et que la vitesse dépasse 20 km/h.
- Nouveau réglage « Alertes sans itinéraire », activé par défaut.

## Réglage

Les trois choix restent. « Toujours avertir » devient le choix par défaut. Il
s'applique à ceux qui n'ont jamais modifié le réglage ; un choix enregistré
n'est pas touché. L'écran Android lit la valeur du cœur au lieu de sa propre
valeur par défaut, pour ne pas afficher « Avertir si trop vite » à tort.

- **Toujours avertir** : toutes les annonces ci-dessus.
- **Avertir si trop vite** : mêmes seuils, seulement au-dessus de la limite ou
  si la limite est inconnue.
- **Ne jamais avertir** : ni voix, ni bip, ni bandeau.

## Bandeau à l'écran

Le bandeau est une bande affichée par-dessus la carte à l'approche d'un radar.
Il apparaît à la première annonce et disparaît dès que le radar est passé.

    +--------------------------------------+
    |  [radar]   Radar     350 m     (80)  |
    +--------------------------------------+

- La distance diminue à chaque mise à jour, au format du reste de l'app.
- La pastille de limite est absente si la limite est inconnue.
- Le bandeau devient rouge quand la vitesse dépasse la limite.
- Avec un itinéraire, il est sous le nom de la rue et sous les voies. Sans
  itinéraire, il est en haut de la carte.
- Les boutons de la carte descendent pour ne pas être couverts.
- Il est lisible par un lecteur d'écran, en thème clair et sombre.

Le cœur transmet la distance et la limite du radar à l'interface.

## Android Auto et iOS

- **Android Auto** : le même bandeau, dessiné sur la carte de la voiture, où
  l'app affiche déjà la limite de vitesse. L'alerte native
  (`AppManager.showAlert`) est écartée : une fois affichée, elle ne se met pas
  à jour, donc sa distance resterait figée.
- **iOS** : la voix et le bip viennent du cœur partagé. Le même bandeau est
  ajouté à l'écran de navigation. Il ne se compile que par la vérification iOS
  du fork sur GitHub (`.github/workflows/ios-check.yaml`), donc après un push
  accepté par le demandeur. L'affichage et les alertes sans itinéraire restent
  à essayer sur un iPhone.

## Ordre de réalisation

1. Position exacte, annonces, réglage par défaut, bandeau Android.
2. Sens du radar.
3. Alertes sans itinéraire.
4. Android Auto, puis iOS.

Chaque étape est utilisable seule.

## Vérification

- Tests unitaires sur des itinéraires synthétiques : les trois défauts, le
  tableau des annonces, les trois réglages, deux radars proches, limite
  inconnue, recalcul.
- Tests unitaires du sens : les trois situations, plus un radar au bord
  extérieur de la chaussée opposée, en conduite à droite et à gauche.
- Tests unitaires sans itinéraire : suivi de la route, intersection claire,
  intersection ambiguë, vitesse sous 20 km/h.
- Tests d'intégration existants des radars, adaptés aux nouveaux seuils.
- Sur des cartes françaises réelles : un radar de bord de route, un radar sur
  autoroute et un radar entre deux chaussées, comparés à OpenStreetMap.
- Émulateur Android avec positions simulées : bandeau, voix, bip et réglages.

## Laissé à l'implémentation

Noms des fonctions et des champs, dimensions et couleurs exactes du bandeau
dans le style existant, découpage des commits.
