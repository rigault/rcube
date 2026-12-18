# RCube — Journal des évolutions techniques 2026

**Moteur de routage C · Acquisition GRIB · API HTTP · Client Web · GPS/AIS · Outils Python**

*Version enrichie à partir des échanges de développement retrouvés jusqu'au 18 décembre 2026.*

## 1. Acquisition et gestion des données GRIB

### 1.1 Évolution de `r3gribget`

- Introduction d'un mode automatique de téléchargement des GRIB NOAA GFS.
- Adaptation à la disponibilité des cycles GFS.
- Révision des traitements ARPEGE à la suite des évolutions de la distribution Météo-France.
- Gestion des téléchargements incomplets et des erreurs de récupération.
- Amélioration des codes de retour et de l'exploitation par les scripts shell.
- Gestion des mises à jour automatiques et prévention des exécutions concurrentes.

### 1.2 Corrections ARPEGE

- Adaptation à l'hébergement des données sur le stockage objet OVH de Météo-France.
- Prise en compte des cycles de production et des délais de disponibilité.
- Correction de l'assemblage des blocs GRIB pour éviter d'inclure des fichiers absents ou incomplets.

### 1.3 Acquisition des courants RTOFS

Création d'un script Python pour acquérir les prévisions de courants océaniques via Saildocs.

- Envoi des demandes de prévisions.
- Récupération des réponses par messagerie.
- Extraction des pièces jointes GRIB.
- Exploitation des composantes vectorielles des courants.
- Intégration dans les données disponibles pour le routage.

### 1.4 Exploitation automatisée des téléchargements

Travaux antérieurs concernant l'ordonnancement des acquisitions GFS :

- Ajustement des horaires cron aux heures de disponibilité des cycles.
- Étude de l'utilisation de `CRON_TZ=UTC` pour éviter les décalages saisonniers.
- Vérification des chemins d'exécution et de l'environnement des tâches cron.
- Amélioration de la journalisation des erreurs.

*Historique associé : octobre 2025, puis évolutions de novembre 2026.*

---

## 2. API météorologique RCube

### 2.1 Extension de `type=2`

La requête de consultation météorologique permet désormais :

- La sélection d'une position géographique.
- La consultation à partir d'une date arbitraire (`epochStart`).
- La définition du nombre de valeurs (`n`).
- Le paramétrage du pas temporel (`timeStep`).
- L'accès aux composantes U/V du vent.
- L'accès à la vitesse TWS et à la direction TWD.
- La consultation des courants.
- La sélection d'un fichier GRIB.

Cette évolution transforme `type=2` en véritable service de consultation météorologique.

### 2.2 Mode Virtual Regatta

Introduction des paramètres :

| Paramètre | Description |
|---|---|
| `VR` | Activation du mode Virtual Regatta |
| `alphaVR` | Coefficient de mélange entre deux générations GFS |
| `gribVRold` | Identification du GRIB antérieur utilisé |

Le serveur conserve le comportement classique lorsque `VR=false`.

### 2.3 Évolution du JSON

Enrichissement des réponses avec les paramètres effectivement utilisés et les fichiers météorologiques sélectionnés.

Objectifs :

- Vérifier le fonctionnement du mode VR.
- Identifier précisément les générations GFS.
- Faciliter les diagnostics côté client.
- Rendre les traitements Python plus autonomes.

### 2.4 Étude de l'export des grilles GRIB complètes

*Décembre 2025 — développement étudié, réalisation à confirmer.*

Étude d'un mécanisme permettant d'exporter vers JavaScript les données d'une grille GRIB chargée par le serveur.

- Utilisation des structures C `Zone` et `FlowP`.
- Export des métadonnées : dimensions, dates, coordonnées et paramètres.
- Étude d'un format binaire compact à base de `Float32`.
- Organisation envisagée : temps → latitude → longitude → composantes.
- Proposition d'un paramètre `dumpGrib=true` dans l'API.

L'objectif était de permettre une exploitation locale des grilles par le client JavaScript, sans multiplier les requêtes ponctuelles.

---

## 3. Serveur C et gestion des modèles météorologiques

### 3.1 Coexistence des générations GFS

Adaptation du serveur pour conserver et exploiter simultanément :

- Le GFS le plus récent.
- Le GFS du cycle précédent.

Cette évolution est nécessaire pour le fonctionnement du mode Virtual Regatta.

### 3.2 Évolution de `findWindGrib`

- Prise en compte de `VR`.
- Prise en compte de `alphaVR`.
- Recherche des données dans les deux générations GFS.
- Mélange des données météorologiques.
- Transmission des informations utilisées dans la réponse JSON.

### 3.3 Adaptation du traitement des requêtes

- Lecture des nouveaux paramètres HTTP.
- Transmission des paramètres au moteur météo.
- Extension de la consultation temporelle.
- Intégration des données de courants.
- Adaptation de la sérialisation JSON.

### 3.4 Surveillance de la consommation mémoire

*Mars 2025 — incident technique antérieur, conservé comme historique.*

Identification d'un risque de saturation mémoire lors du chargement simultané de très gros fichiers GRIB par les deux serveurs RCube.

Les allocations réalisées par `readGribAll()` pouvaient atteindre plusieurs gigaoctets, notamment pour AROME.

Points étudiés :

- Dimensionnement de l'allocation `FlowP`.
- Contrôle des retours de `calloc()`.
- Consommation mémoire cumulée des serveurs 8080 et 8081.
- Diagnostic du mécanisme Linux OOM Killer.

Aucune correction définitive n'est attestée dans les échanges retrouvés.

---

## 4. Scripts Python

### 4.1 `simplemeteo.py`

Script de consultation d'un point météo via l'API RCube.

- Utilisation de `requests`.
- Consultation de `type=2`.
- Décodage du JSON.
- Extraction de TWD et TWS.
- Sortie compacte exploitable depuis un shell.
- Gestion des exceptions et des codes de retour.
- Séparation de `stdout` et `stderr`.

### 4.2 `pointsmeteo.py`

Script d'acquisition de données météorologiques sur plusieurs points.

- Interrogations successives de l'API.
- Constitution d'un ensemble de mesures.
- Génération d'un fichier CSV.
- Exploitation pour les comparaisons et analyses météorologiques.

### 4.3 Acquisition RTOFS

Script Python indépendant destiné à automatiser l'obtention des prévisions de courants depuis Saildocs.

---

## 5. Outils de diagnostic météorologique du client Web

### 5.1 « Compare Wind »

Introduction d'un outil dans le menu développeur.

- Sélection d'un GRIB.
- Interrogation automatisée de points de référence.
- Consultation des données Windy.
- Consultation des données RCube.
- Comparaison des composantes U/V et des vitesses.
- Calcul des écarts.

Les comparaisons ont été réalisées sur plusieurs positions de l'Atlantique et plusieurs échéances.

### 5.2 Validation des valeurs GFS

Contrôles croisés entre :

- Le fichier GRIB lu directement par ecCodes.
- Le serveur RCube.
- Le service Windy.

Un test sur un nœud exact de la grille GFS a confirmé la concordance des composantes U/V entre ecCodes et RCube.

Les différences avec Windy restent à approfondir.

### 5.3 Consultation ponctuelle du vent

Création d'une fenêtre SweetAlert2 permettant de saisir :

- Latitude et longitude.
- Date et heure locale.
- Fichier GRIB.
- Mode VR.
- Coefficient `alphaVR`.

Affichage de TWD, TWS et des fichiers GRIB utilisés.

Objectif : comparer manuellement RCube aux conditions météorologiques de Virtual Regatta.

### 5.4 Conversions géographiques

Révision des fonctions de conversion DMS/décimal :

- Gestion des coordonnées négatives.
- Reconnaissance des directions cardinales.
- Traitement des secondes.
- Prise en compte des caractères Unicode.

Une correction a notamment été proposée dans `getCoord()` côté C pour reconnaître le symbole Unicode `″`.

---

## 6. Virtual Regatta dans le client Web

### 6.1 Nouveau mode de lancement

- Introduction d'un lancement spécifique VR.
- Limitation du modèle météorologique au GFS.
- Choix du coefficient `alphaVR`.
- Transmission des paramètres au serveur C.

### 6.2 Proposition automatique de `alphaVR`

Création d'une fonction JavaScript destinée à estimer une valeur de mélange adaptée.

Cette valeur peut ensuite être proposée à l'utilisateur lors du lancement d'une route VR.

---

## 7. Calcul des polaires et meilleures VMG

### 7.1 Refactorisation de `bestVmg`

Fusion des fonctions `bestVmg` et `bestVmgBack`.

- Introduction d'un paramètre supplémentaire.
- Suppression des calculs redondants.
- Centralisation de la recherche de meilleure VMG.

### 7.2 Extension de l'API `type=4`

Introduction d'un tableau de meilleures VMG dans la réponse de consultation des polaires. La requête renvoie également le champ `cogRangeReco` depuis la mise à jour de décembre (voir section 8.7).

Objectif : mettre les résultats et recommandations à disposition du client et documenter les caractéristiques de la polaire.

---

## 8. Refonte et validation du moteur de routage (15–18 décembre 2026)

### 8.1. Objectifs et bilan général

Les travaux de ces derniers jours ont porté sur la convergence du routage, la qualité des routes calculées, le coût de calcul et la lisibilité du moteur. Ils ont conduit à séparer clairement trois opérations : génération des candidats à partir de chaque point de l'isochrone précédente, classification spatiale, puis sélection des meilleurs candidats à conserver.

La méthode reste celle des isochrones discrètes, avec élagage des états. Il s'agit d'une recherche approchée de la route de temps minimal, et non d'une preuve d'optimalité globale. Les essais théoriques, synthétiques et sur GRIB réels sont néanmoins suffisamment encourageants pour stabiliser la version courante.

### 8.2. Convergence, classification et critères de sélection

- Suppression du réglage historique par `jFactor` et `kFactor`, dans le moteur, le fichier de paramètres, l'API et le client Web. Suppression des descripteurs `isoDesc` et de la requête `isodesc` ; le nombre de points est géré par `isocSize`.
- Conservation systématique du candidat de distance minimale à la destination (ou au waypoint courant) lors de chaque optimisation : il est ajouté en fin d'isochrone s'il n'est pas déjà retenu. Cette mesure améliore la robustesse de la progression vers le but, sans garantir une décroissance monotone de la distance dans toutes les situations météo.
- Distinction entre deux critères de classement : les algorithmes impairs maximisent la distance radiale à l'origine de l'étape (en pratique son carré) ; les algorithmes pairs maximisent la projection longitudinale de cette distance suivant l'axe origine–destination (VMC cumulée, exprimée en milles marins, non une vitesse instantanée).
- Introduction des bandes parallèles, inspirées de la méthode des isochrones modifiée de Hagiwara (1989), en complément des secteurs angulaires. La classification change, mais pas le principe ni la fonction de sélection. Les bandes sont orientées suivant l'axe origine–destination ; elles ont une largeur constante pour une étape, contrairement aux secteurs angulaires qui s'élargissent avec la distance à l'origine.
- Pour chaque secteur ou bande, conservation du meilleur candidat tribord et du meilleur candidat bâbord lorsqu'ils existent. L'amure précédente influe sur le coût du prochain mouvement ; supprimer l'une des deux familles pourrait donc éliminer une route intéressante, notamment lorsque les pénalités de virement ou d'empannage sont non nulles. Le choix de voile antérieur est également conservé dans le point, mais n'est pas une dimension supplémentaire de classement.

Dans le moteur, avec D la distance origine–destination, r la distance origine–candidat et α l'écart de relèvement entre le candidat et l'axe de l'étape :

- Critère radial : r².
- Critère VMC : r × cos(α).
- Classification en bandes : coordonnée latérale r × sin(α), largeur max(0,01 NM ; 2D / nSectors), indice arrondi puis borné aux bandes extrêmes.
- Classification angulaire : secteurs d'ouverture 360° / nSectors centrés autour de l'origine de l'étape.

### 8.3. Algorithmes retenus

| Algo | Génération des caps | Classification | Critère de sélection |
|---:|---|---|---|
| 1 | Balayage régulier des caps | Secteurs angulaires | Radial |
| 2 | Balayage régulier des caps | Secteurs angulaires | VMC |
| 3 | Meilleures VMG au près/portant sur les deux amures + cap direct | Secteurs angulaires | Radial |
| 4 | Meilleures VMG au près/portant sur les deux amures + cap direct | Secteurs angulaires | VMC |
| 7 | Balayage régulier des caps | Bandes parallèles | Radial |
| 8 | Balayage régulier des caps | Bandes parallèles | VMC |

Le balayage régulier est réalisé autour du cap direct du point parent vers le but : de −`cogRange` à +`cogRange`, au pas `cogStep`. Pour les algorithmes 3 et 4, au plus cinq caps sont générés **par point parent**, avec élimination des quasi-doublons à moins de 0,5°. Le balayage régulier reste utilisé lorsque le moteur est déclenché. Les algorithmes hybrides 5 et 6, testés mais jugés peu intéressants au regard de leur coût, ont été supprimés ; leurs identifiants ne sont pas réattribués. L'API rejette les algorithmes non pris en charge.

### 8.4. Manœuvres et arrivée

Factorisation du calcul des pénalités de manœuvre : changement d'amure (virement ou empannage selon le TWA de la nouvelle allure), changement de voile ; pas de pénalité de manœuvre sous moteur dans ce modèle. Pour les pas réguliers, la pénalité est retranchée du temps de déplacement propulsé. Elle est désormais aussi incluse dans l'estimation de la durée du dernier pas, pour rejoindre une destination ou un waypoint.

Le moteur examine la possibilité de rejoindre directement le but depuis les points réels de l'isochrone et choisit le dernier segment le plus rapide parmi ceux qui tiennent dans le pas imparti. La correction concerne la durée de ce segment, sans extrapolation de l'enveloppe d'isochrone. Limite actuelle : le courant n'est pas intégré dans `simpleGoalP()` pour le dernier pas.

Contrôle de cohérence à la réception de la requête : les pénalités sont positives ou nulles, et pour le routage le pas doit vérifier strictement

```
timeStep > max(penalty0, penalty1) + penalty2
```

Toutes ces valeurs sont en secondes. Le moteur exige également un pas d'au moins 900 s (15 min). Le client affiche l'erreur retournée par le serveur. Ce contrôle évite un déplacement propulsé de durée nulle ou négative.

### 8.5. Mémoire, simplification du C et affichage Web

- Réduction initiale de la structure `Pp` à 48 octets (puis passage à 56 octets en fin de journée, voir section 8.9), en conservant les coordonnées, la distance à la destination, le score, les identifiants du point et de son père, la classe spatiale, la voile, le waypoint, l'amure et l'indicateur moteur. Les mesures de distance et de score restent en double précision.
- Passage de `MAX_N_SECTORS` à 7200 ; un isochrone optimisé contient au maximum 2 × nSectors + 1 points (deux amures et le candidat le plus proche). La taille maximale allouée par isochrone est 14401 points. Ce plafond n'est pas une recommandation pour tous les routages.
- Suppression de `findFirst()` et des anciens descripteurs d'affichage ; simplification de `forwardSectorOptimize()` : la table alternée de structures `Sector` est remplacée par une simple table d'occupation et les scores des points retenus. Simplification de la génération des caps, des signatures de fonctions internes et du score radial.
- Arrêt de l'évolution de la version GTK4 (figée séparément) : suppression des paramètres d'affichage exclusivement GTK4 dans `Par` et dans la lecture/écriture des paramètres. Le formatage des coordonnées textuelles est conservé. Maintien de `capi.c` et de la possibilité d'un portage iOS.
- Le serveur prépare les isochrones pour l'affichage dans `common.c` : la première conserve l'ordre de génération ; pour les suivantes, sélection d'un seul meilleur point par classe spatiale, toutes amures confondues, uniquement pour le JSON. Pour les secteurs angulaires, le premier point est choisi après le plus grand écart entre voisins ; pour les bandes parallèles, l'ordre des indices est conservé. En l'absence de waypoint intermédiaire, les points situés derrière l'origine peuvent être écartés du JSON des isochrones suivantes. Aucun de ces filtres ne modifie les isochrones internes ni la route calculée.
- Les points JSON suivent le format `[lat, lon, id, father, k, amure]` (k : ordre d'affichage, amure 0 : tribord, 1 : bâbord). Le client trace les points dans l'ordre reçu ; l'affichage n'est pas une enveloppe géométrique continue garantie. Les irrégularités visibles, surtout avec une sélection VMG à peu de caps, ne suffisent pas à diagnostiquer une erreur de routage.
- Peu de modifications sont nécessaires côté JavaScript : suppression des réglages et rapports descripteurs obsolètes, actualisation de l'onglet *Technical*, ajout du bouton *Recommended parameters*, alignement des champs. Le diagnostic d'arrivée `lastPointInfo` est conservé, indépendamment des descripteurs supprimés.

### 8.6. Campagnes de validation

La comparaison a porté sur des vents constants, des polaires et des champs GRIB synthétiques permettant de tester des situations contrôlées, puis des GRIB GFS réels. Les campagnes F0 à F9 ont exploré notamment la direction du vent, la distance, le pas temporel, la largeur de recherche et le nombre de classes spatiales. Les durées et temps de calcul, l'atteinte de la destination, les distances résiduelles et les changements d'amure ont été comparés. Les tests G1/G2 complètent l'étude sur une polaire multivoiles Class40 et un GRIB réel.

**Illustration : campagne G1**, GRIB `GFS_20261217_12Z_384.grb2`, pas de 30 min, cogRange 140°, 3600 classes. Valeurs mesurées le 17 décembre 2026 :

| Algo | Durée de navigation (s) | Temps de calcul (s) |
|---:|---:|---:|
| 1 | 200 601 | 27,96 |
| 2 | 200 667 | 28,56 |
| 7 | 200 523 | 9,15 |
| 8 | 200 547 | 8,99 |

Les quatre routes atteignent la destination. Dans ce cas précis, les bandes parallèles réduisent le temps de calcul d'environ un facteur 3 pour des durées de navigation très voisines. Elles ne sont pas systématiquement meilleures : le classement des solutions dépend du cas et de la résolution.

**Convergence et coût de l'algo 8**, même campagne, pas de 30 min :

| nSectors | Durée (s) | Temps de calcul (s) |
|---:|---:|---:|
| 1800 | 200 811 | 4,32 |
| 3600 | 200 547 | 8,99 |
| 7200 | 200 474 | 18,70 |

Le passage de 3600 à 7200 améliore ici la durée de navigation de 73 s pour un temps de calcul environ doublé. Dans G2, le pas de 3 h donne parfois une durée encore inférieure (199 544 s à 3600 bandes), mais cela ne démontre pas une meilleure solution : la discrétisation temporelle plus grossière modifie l'échantillonnage et les trajectoires. Il faut privilégier la cohérence du modèle et la convergence, et non la plus petite durée isolée.

Une première phase de nettoyage du 18 décembre a été testée en environnement synthétique : 36 routages sur les six modes, avec mêmes durées et identifiants des points sélectionnés que la version précédente ; 200 cas de sélection sectorielle donnent également les mêmes résultats. Taille de `Pp` vérifiée à 48 octets à ce stade. Ces tests de non-régression utilisent des interfaces météo simulées. Les évolutions et validations ultérieures de la soirée sont décrites en section 8.9.

### 8.7. Recommandations provisoires de paramétrage

| Paramètre | Recommandation |
|---|---|
| `algo` | 8 en première intention ; comparer avec 2 ou 7 si nécessaire |
| `timeStep` | 1800 s (30 min) comme référence ; 900 s sur des cas exigeant une vérification plus fine |
| `nSectors` | 3600 comme compromis de référence ; 1800 pour les essais rapides, 7200 pour des vérifications ciblées |
| `cogStep` | 1° |
| `cogRange` | Demi-ouverture recommandée calculée à partir de la polaire |

L'analyse des VMG fournit une heuristique de choix de `cogRange`. Pour chaque TWS de la polaire strictement positif, on retient les angles de meilleure VMG au près et au portant valides (VMG positive). On note A le maximum de l'angle au près et de l'écart à 180° de l'angle au portant, sur toutes les colonnes exploitables. La recommandation vaut 2A + 5°, arrondie au multiple de 5° supérieur et plafonnée à 180°. Ce calcul n'est pas une garantie de couvrir tous les détours nécessaires.

L'API `type=4` renvoie `cogRangeReco` en degrés (ou `null` en l'absence de VMG exploitable), en complément de `bestVmg`. Valeurs vérifiées : 120° pour `first260.pol`, 135° pour `class40-2021.json`. Le bouton *Recommended parameters* utilise la polaire sélectionnée via la variable globale `polarName`, propose `algo=8`, `nSectors=3600`, `cogStep=1°` et la demi-ouverture calculée ; en cas d'échec, il annonce et utilise un repli à 140°. Le bouton ne change pas le pas temporel, à choisir séparément dans la boîte de lancement.

Les algorithmes 1 et 2 restent des références utiles ; 7 et 8 constituent une autre classification à comparer, 8 étant notre choix de départ. Les algorithmes 3 et 4 restent intéressants comme références économiques de recherche au près ou au portant, mais leur ensemble restreint de caps peut manquer des trajectoires utiles en météo variable, avec contraintes, courants ou manœuvres. Les hybrides 5 et 6 n'ont pas apporté de gain suffisamment régulier dans les campagnes pour justifier leur coût et leur complexité.

La confiance acquise est empirique : la route dépend de la polaire, des données météo, des contraintes et des discrétisations spatiale, angulaire et temporelle. Il convient de conserver les campagnes reproductibles comme tests de non-régression. Les contraintes côtières, les cas de manœuvres pénalisées, les waypoints multiples et le courant du dernier pas méritent des validations ciblées.

### 8.8. Références bibliographiques

Les références suivantes situent RCube dans les méthodes de routage par isochrones. Les choix propres à RCube (score, deux amures, conservation du plus proche, recommandation empirique) ne sont pas présentés comme des résultats démontrés par ces publications.

1. James, R. W. (1957). [Application of Wave Forecasts to Marine Navigation.](https://trid.trb.org/View/388400) U.S. Navy Hydrographic Office. Méthode historique de recherche de routes à temps de parcours minimal à partir des prévisions.
2. Hagiwara, H. (1989). [Weather Routing of (Sail-Assisted) Motor Vessels.](https://repository.tudelft.nl/file/File_6395e12e-fc79-40cc-a626-d0f2c8fb6405) Thèse de doctorat, TU Delft. Méthode des isochrones modifiée et partition du domaine de recherche.
3. Guillou, G., Lemarchand, L. et Babau, J.-P. (2019). [Sailboat Routing with Multiple Objectives for Sailing Races.](https://onepetro.org/SNAMECSYS/proceedings-abstract/CSYS19/CSYS19/D023S003R003/3501) 23rd Chesapeake Sailing Yacht Symposium, SNAME-CSYS-2019-011. Application au voilier et limites de l’optimalité des isochrones.
4. Zis, T. P. V., Psaraftis, H. N. et Ding, L. (2020). [Ship Weather Routing: A Taxonomy and Survey.](https://doi.org/10.1016/j.oceaneng.2020.107697) Ocean Engineering, 213, 107697. Panorama des méthodes de routage et intérêt de benchmarks reproductibles.
5. Chen, Y., Tian, W. et Mao, W. (2024). [Strategies to Improve the Isochrone Algorithm for Ship Voyage Optimisation.](https://doi.org/10.1080/17445302.2024.2329011) Ships and Offshore Structures, 19(12), 2137–2149. Discussion des bandes parallèles de Hagiwara et de stratégies d’amélioration de la convergence.

### 8.9. Consolidation finale du moteur et du serveur (soirée du 18 décembre 2026)

#### Simplification des structures et du périmètre C

Une dernière revue des champs de structures a distingué les paramètres effectivement exploités de ceux qui n'étaient plus que lus et réécrits dans le fichier de configuration. Après la décision de figer GTK4, les vestiges inutiles ont été supprimés dans les structures et dans les fonctions associées.

Le serveur n'a plus à calculer simultanément pour plusieurs compétiteurs : le client JavaScript organise les routages de plusieurs bateaux en émettant une requête indépendante pour chacun. Le serveur traite donc un bateau par requête.

- Suppression de `Competitor`, `CompetitorsList`, de la variable globale `competitors`, de `MAX_N_COMPETITORS` et de `route.competitorIndex`.
- Remplacement du tableau de bateaux de `ClientRequest` par un bateau unique et un indicateur de présence. Le nom du bateau courant est conservé dans `par.boatName`.
- Le format HTTP existant `boat=nom,latitude,longitude;` et le nom du bateau dans la réponse JSON sont conservés. Une requête contenant plusieurs bateaux est refusée explicitement ; le client effectue autant de requêtes que nécessaire.
- Dans `Par`, renommage de `opt` en `algo`, cohérent avec le paramètre de l'API. Le mot-clé YAML `ALGO` remplace `OPT`. Le champ historique `opt` dans le JSON de résultat est conservé pour la compatibilité client.
- Dans le fichier YAML, `BOAT_NAME` et `POR` remplacent la liste `COMPETITORS`. La version de transition livrée sait lire les anciennes listes en ne retenant que le premier bateau ; ne plus utiliser ce format dans les nouvelles configurations. La requête de consultation des paramètres bruts (7) reflète la configuration simplifiée.
- Suppression des champs inutilisés dans `WayPointList`, `SailPoint` et `SailRoute` (distances et statistiques intermédiaires, noms de fichiers dupliqués, etc.).
- Maintien de `capi.c` et de ses points d'entrée publics, en prévision du portage iOS. Une recompilation des consommateurs C/Swift reste nécessaire à la suite des modifications de structures.

Mesures effectuées sur les versions intermédiaires puis finales, sur une architecture 64 bits :

| Structure | Avant nettoyage (octets) | Après nettoyage, identifiants 32 bits | Après passage à 64 bits |
|---|---:|---:|---:|
| `Par` | 24 776 | 9 064 | 9 080 |
| `ClientRequest` | 4 512 | 3 792 | 3 792 |
| `WayPointList` | 504 | 168 | 168 |
| `SailPoint` | 144 | 120 | 128 |
| `SailRoute` | 1 304 | 728 | 728 |
| `Pp` | 48 | 48 | 56 |

La structure `Par` passe de 90 à 61 champs lors du nettoyage. Ces tailles mesurées dépendent de l'ABI ; elles ne définissent pas un format binaire de communication.

Corrections connexes : protection de l'accès au dernier waypoint dans la requête 17 lorsqu'aucun waypoint n'est fourni, respect des longueurs de lecture des paramètres SMTP et harmonisation du prototype de `fPointLoss()`.

#### Analyse statique et documentation des paramètres

Revue ciblée avec `cppcheck` (catégories warning, performance, portability, style et unusedFunction), en distinguant les problèmes fonctionnels des simples suggestions de style. Suppression de fonctions mortes, notamment `logReport()`, et simplification des liaisons externes : `storeRoute()`, `getRemoteDir()`, `checkGet()`, `downLoad()`, `checkGribInfoToStr()` et `readSecret()` deviennent privées à leur module (`static`). Les déclarations externes correspondantes sont retirées des en-têtes. Certains points d'entrée ou fonctions inutilisés dans le programme serveur sont conservés volontairement pour mémoire ou pour le futur portage.

`par.logFileName` est conservé car il est utilisé par `logRequest()`. De même, `DMS_DISP` reste utile au formatage des coordonnées dans le C.

Le fichier `docpar.txt` est mis à jour en confrontant sa liste aux clés effectivement lues et écrites dans `readParam()` et `writeParam()`. Il passe de 102 à 60 paramètres documentés (50 retraits et 8 ajouts : `BOAT_NAME`, `ALGO`, `MARKS` et les cinq paramètres AIS). Les unités, les valeurs booléennes, la demi-ouverture `RANGE_COG`, les six algorithmes valides et la condition sur le pas de temps et les pénalités sont clarifiés. Attention : `T_STEP` est exprimé en heures dans le YAML, contrairement au paramètre HTTP `timeStep`, exprimé en secondes.

#### Identifiants des points en 64 bits

Le compteur `pId` était un entier signé de 32 bits incrémenté pour les candidats générés avant optimisation, y compris ceux qui sont ensuite éliminés. À 7 200 secteurs, une isochrone peut contenir 14 401 points ; avec un balayage régulier de 361 caps et des pas de 30 minutes sur 16 jours, la borne théorique cumulée approche 4 milliards de candidats, au-delà de `INT_MAX`.

La solution retenue privilégie la simplicité et la conservation de la logique de calcul :

- `id`, `father` et `pId` passent en `int64_t` ; adaptation de `SailPoint`, de `findFather()`, des variables intermédiaires et des formats C/JSON (`PRId64`).
- Les identifiants réservés à l'origine et à la destination (−1 et 0) sont conservés. Aucun changement de structure du JSON des routes et isochrones, ni de code JavaScript n'est nécessaire : les identifiants restent très inférieurs à la limite des entiers exacts JavaScript (2^53 − 1).
- La taille de `Pp` passe de 48 à 56 octets (+16,7 %), vérifiée par assertion statique. La taille maximale théorique de `tempList` passe d'environ 238 à 278 Mio, sans augmentation des plafonds de résolution. Il n'est pas proposé de modifier immédiatement les allocations pour les rendre dépendantes de la résolution effective.

**Non-régression F9**, même configuration sur le Zenbook : distance de référence 400 NM, TWS 15 kn, TWD 80°, pas de 3600 s, 7200 bandes, algo 8.

| Indicateur | 17 décembre : Pp 48 octets | 18 décembre : Pp 56 octets |
|---|---:|---:|
| Durée du routage (s) | 279 622 | 279 622 |
| Distance parcourue (NM) | 417,82 | 417,82 |
| Destination atteinte | Oui | Oui |
| Changements d'amure | 0 | 0 |
| Temps de calcul (s) | 13,2741 | 13,6437 |

Résultat de navigation inchangé. Le temps de calcul mesuré augmente de 0,3696 s (+2,78 %) sur cette comparaison ponctuelle ; cet écart ne constitue pas une mesure statistiquement établie du surcoût. Le passage à 56 octets est retenu.

Commande pour reproduire le test depuis `simul` :

```bash
DISTANCES=400 TWDS=80 STEPS=3600 SECTORS=7200 \
OUT=results/F9_pp56 ./benchmarkF9.sh
```

#### Filiation, waypoints et durée de vie des allocations

Revue finale de `engine.c` :

- En l'absence de vent, `replicate()` copie les points de l'isochrone précédente en attribuant à chacun un nouvel identifiant via `pId++` et en conservant l'identifiant du point source comme père. L'ancienne méthode (`idSrc + len`) pouvait produire des identifiants non uniques. Le même principe assure une filiation correcte au premier pas sans vent d'un routage ou d'une étape.
- Au passage d'un waypoint, l'origine de l'étape suivante peut pointer vers `isocArray`. Les anciens `realloc()` successifs risquaient d'invalider ce pointeur. `isocArray`, `isocSize` et `route.t` sont désormais alloués une seule fois pour l'ensemble du routage, toutes étapes confondues.
- `initRouting()` libère les trois allocations du routage précédent avant de réinitialiser leurs références. Cette correction évite la perte de ces allocations à chaque nouvelle requête dans un même processus serveur.
- Contrôles de capacité avant création d'une isochrone ou insertion d'un waypoint, gestion des échecs d'allocation et initialisation du point intermédiaire avant utilisation.

#### Validation finale et décision de stabilisation

- Compilation du serveur et de `capi` dans l'environnement de test avec le lecteur GRIB alternatif (sans ecCodes) ; compilations habituelles sur le poste de développement confirmées par l'utilisateur.
- À chaque étape principale (gestion du bateau unique, passage à 64 bits, corrections de filiation et d'allocation), 36 routages en environnement synthétique couvrant les six algorithmes : réponses JSON identiques hors temps de calcul et exports GPX identiques octet pour octet dans les cas de référence.
- Test spécifique de franchissement de `INT_MAX` : 36 routages supplémentaires avec compteur artificiellement initialisé à 2 147 483 640, filiation et JSON vérifiés après compensation du décalage d'identifiants.
- Tests ciblés de pétole au départ, de pétole après waypoint et de réplication d'identifiants non consécutifs : unicité des identifiants, cohérence des filiations, stabilité de l'adresse du tableau d'isochrones.
- AddressSanitizer et UndefinedBehaviorSanitizer : absence d'erreur détectée sur les tests synthétiques réalisés après les dernières corrections. LeakSanitizer n'a pas pu s'exécuter dans l'environnement de test ; il ne s'agit pas d'une certification exhaustive d'absence de fuite mémoire.
- Compilation et essais Web confirmés sur le Zenbook. Surveillance de la mémoire du serveur avec `watch -n 1 'ps -C r3server -o pid,rss,vsz,etime'` : ordre de grandeur observé de 491 Mio résidents (RSS) et 1,15 Gio virtuels (VSZ), avec stabilité jugée satisfaisante par l'utilisateur lors des routages répétés. La mémoire virtuelle ne correspond pas à la mémoire physique occupée.

**Conclusion : le moteur est considéré comme suffisamment stabilisé pour constituer la nouvelle référence de développement.** Les algorithmes, critères de sélection et conservation des deux amures sont maintenus. Les campagnes F/G sont à conserver comme base de non-régression ; la version de référence doit être sauvegardée. Des validations ponctuelles complémentaires resteront utiles pour des cas réels particuliers, sans engager une nouvelle refonte ou optimisation mémoire systématique.

---

## 9. Portage de RCube vers iOS

*Décembre 2025 – janvier 2026.*

### 9.1 Intégration du moteur C

Travaux sur l'utilisation du moteur de routage C depuis une application iOS.

Architecture étudiée :

`JavaScript → Swift → moteur C`

Fonctions concernées :

- `rcube_init()`
- `computeRoutingJsonFromForm()`
- `initContext()`

### 9.2 Gestion des ressources embarquées

Identification d'un problème de structure des ressources dans le bundle iOS.

Fichiers concernés :

- Polaires bateau, notamment `first260.pol`.
- Polaires de vagues, notamment `polwave.csv`.
- Paramètres de routage, notamment `routing.par` et `routing.yaml`.
- Ressources géographiques et météorologiques.

Solutions étudiées :

- Copie des ressources vers `Documents/rcube/`.
- Préservation de l'arborescence des sous-répertoires.
- Initialisation du moteur avec un répertoire de travail approprié.
- Vérification des fichiers avant le lancement du calcul.

### 9.3 Interface de diagnostic iOS

Travaux sur une interface de test permettant :

- D'envoyer une requête de routage.
- De récupérer le JSON produit par le moteur.
- D'afficher la réponse dans une zone défilante.
- De copier le JSON pour diagnostic.

*L'intégration complète et le fonctionnement final sur iOS restent à confirmer.*

---

## 10. Infrastructure serveur et distribution des données

### 10.1 Architecture Nginx

Le serveur Nginx assure l'accès HTTPS et le reverse proxy vers les serveurs C.

Architecture :

- Serveur C sur le port 8080.
- Second serveur C sur le port 8081.
- API exposée sous `/post-api/`.
- Fichiers statiques sous `/home/rr/rcube/www`.

### 10.2 Accès HTTP aux fichiers météorologiques

*Octobre 2025.*

Mise en place d'accès aux répertoires :

- `grib`
- `pol`
- `wavepol`
- `currentgrib`

Utilisation d'alias Nginx et de l'indexation des fichiers en lecture seule.

### 10.3 Interface de téléchargement

Travaux sur une page Web utilisable notamment sur iPhone pour consulter et télécharger les fichiers disponibles.

- Liste des fichiers par catégorie.
- Exploitation de l'indexation Nginx.
- Filtrage des extensions.
- Tri des fichiers.
- Liens de téléchargement.

### 10.4 Séparation du service La Baule Autrement

*Septembre 2026 — évolution d'infrastructure connexe.*

Le service Web « La Baule Autrement », initialement hébergé dans l'environnement RCube, a été séparé du serveur C.

Nouvelle architecture :

- Pages statiques sous `/lba/`.
- API Flask/Python.
- Gunicorn et service systemd dédié.
- Reverse proxy Nginx.
- Conservation de `/post-api/` pour RCube.

Cette séparation réduit le couplage entre le moteur de routage et les autres services Web hébergés sur la même machine.

---

## 11. Tests et maintenance du client Web

### 11.1 Initialisation JavaScript

*Janvier 2026 — diagnostic.*

Étude d'un problème d'initialisation de la carte lié à `initMap()` et aux promesses JavaScript.

Pistes de correction :

- Exposition de `initMap` dans le bon contexte.
- Gestion des promesses rejetées.
- Prévention des doubles initialisations.

Correction définitive non confirmée.

### 11.2 Interface mobile de diagnostic

*Janvier 2026.*

Travaux sur une interface simplifiée de consultation de l'API RCube depuis un navigateur mobile.

- Envoi de requêtes HTTP POST.
- Affichage des réponses JSON.
- Présentation de type terminal.
- Défilement horizontal pour les résultats longs.

---

## 12. Intégration du GPS et de l'AIS

*25–27 novembre 2026.*

### 12.1 Serveur C — Acquisition NMEA

Intégration directe de l'acquisition GPS et AIS dans `r3server`, via `nmea.c` et `nmea.h`, sans serveur auxiliaire ni dépendance à `gpsd`.

- Configuration de plusieurs ports série dans `routing.yaml` par les entrées `NMEA:`.
- Un thread d'acquisition par port, contrôle des sommes de vérification NMEA et reconnexion automatique en cas de débranchement.
- Protection des données partagées par mutex.
- Fonctionnement autonome à bord, en mode LOCAL, sans Internet ni Nginx.
- Validation de l'acquisition GPS avec un récepteur USB u-blox 7.
- Préparation de l'acquisition AIS avec le récepteur USB double canal Matsutec AR-10.

Exemple de configuration sous Linux :

```yaml
NMEA:
  - [/dev/ttyACM0, 13]
  - [/dev/ttyUSB0, 15]
```

Les valeurs 13 et 15 correspondent respectivement à B9600 et B38400. Les noms des périphériques sont à adapter à la machine. L'absence d'entrée NMEA désactive l'acquisition.

### 12.2 Serveur C — Décodage et gestion des données

GPS :

- Décodage des trames RMC (`GPRMC`, `GNRMC`).
- Position, date UTC, vitesse et route fond ; contrôle de la validité et de la fraîcheur du dernier point.

AIS :

- Décodage des messages de position de types 1, 2, 3, 18 et 19.
- Décodage des informations statiques des types 5, 19 et 24A/24B : nom, indicatif radio, dimensions et, selon le type, destination et tirant d'eau.
- Réassemblage des messages NMEA AIS multifragments, notamment pour le type 5.
- Fusion des informations statiques et dynamiques par MMSI.
- Table statique de 1 024 navires, recherche linéaire dans `aisUpdateTarget()` : MMSI existant, premier emplacement libre (`mmsi == 0`), ou recyclage du navire le moins récemment entendu si la table est pleine.
- Conservation séparée des dates de réception statique et dynamique. Les positions de plus de 600 secondes sont exclues du JSON, mais les informations restent en mémoire jusqu'au recyclage de l'emplacement.
- Aucune allocation dynamique par navire ni tâche de purge périodique.

### 12.3 Serveur C — Extension de l'API HTTP

| Requête | Fonction | Données principales |
|---|---|---|
| `type=18` | Consultation GPS | Activation, validité, position, date, SOG, COG, âge |
| `type=19` | Consultation AIS | Activation, tableau `targets`, nombre de cibles, indicateur `truncated` |

La réponse AIS fournit notamment le MMSI, le type de message de position, les coordonnées, le SOG, le COG, le cap vrai, l'âge de la position et les informations statiques disponibles. Les valeurs inconnues sont signalées par des valeurs sentinelles, des zéros ou des chaînes vides selon le champ.

### 12.4 Client Web — Affichage GPS et AIS

- Intégration dans `aisgps.js`, avec activation et périodes d'interrogation définies dans `r3param.js` (`gpsActivated`, `aisActivated`, `gpsTimer`, `aisTimer`).
- Interrogation périodique de l'API depuis l'initialisation du client ; périodes recommandées de 2 secondes pour le GPS et 5 secondes pour l'AIS.
- Affichage de la position GPS et, initialement, de la trace du bateau côté navigateur (remplacée le 29 novembre par le module Track serveur).
- Gestion des marqueurs AIS Leaflet par MMSI : création, actualisation et retrait des cibles.
- Popup détaillée au clic sur un navire.
- Fonction `aisDump()` : tableau SweetAlert2 des navires, une ligne par MMSI, avec les informations disponibles.

Conventions graphiques retenues :

| Critère | Affichage |
|---|---|
| AIS classe A | Vert (`#008844`) |
| AIS classe B | Bleu (`#2266CC`) |
| Position de plus de 60 secondes | Gris (`#888888`) |
| Orientation connue | Triangle orienté selon le cap vrai, à défaut selon le COG si le navire se déplace |
| Orientation inexploitable | Cercle |
| Position de plus de 600 secondes | Disparition lors de la prochaine réponse complète |

Les labels permanents et les vecteurs de déplacement ont été écartés pour ne pas surcharger la carte.

### 12.5 Outil de simulation AIS sous Linux

Création d'un dispositif de test indépendant de la réception radio, fondé sur `socat` et le fichier `ais-test.txt` V2.

- Création de deux ports série virtuels reliés (`/tmp/ais-in` et `/tmp/ais-out`).
- Configuration de `r3server` pour lire le port virtuel de sortie.
- Injection unique ou périodique de trames AIS sur le port d'entrée.
- Jeu de cinq navires fictifs de classes A et B, avec messages dynamiques, statiques et multifragments.
- Contrôle de l'API avec `curl`, puis de l'affichage dans le navigateur.
- Possibilité de tester le vieillissement des cibles en interrompant les injections.

La simulation a confirmé le décodage des cinq navires, de leurs positions, noms et dimensions, ainsi que l'actualisation sans doublons. L'affichage cartographique des cibles a également été testé. La validation finale de `aisDump()` et de l'ensemble des enrichissements graphiques dans le navigateur reste à confirmer.

### 12.6 Documentation et état de validation

- Mise à jour de `r3ServerTechDoc.html` : acquisition NMEA, API GPS/AIS, gestion des cibles et simulation.
- Mise à jour de `r3ClientTechDoc.html` : configuration, fonctions JavaScript et conventions graphiques.
- Création de `Simulation_AIS.md` : mode opératoire détaillé, quatre terminaux et navigateur, commandes et retour au matériel réel.

*GPS USB opérationnel et chaîne AIS simulée validée. La réception radio réelle du Matsutec AR-10 à bord reste à valider. L'AIS constitue une aide à la veille, et ne la remplace pas.*

---

### 12.7 Surveillance des collisions et symbole GPS (28 novembre 2026)

- Calcul CPA/TCPA dans `nmea.c` à chaque appel de `aisToJson()`, à partir des positions, COG et SOG GPS/AIS, avec correction de l’âge des positions. Pas de nouvelle API ni de thread.
- Paramètres YAML dans `Par`, `readParam()` et `writeParam()` : `AIS_CPA_WARNING` (0,5 NM), `AIS_TCPA_WARNING` (1800 s), `AIS_CPA_ALARM` (0,3 NM), `AIS_TCPA_ALARM` (900 s), `AIS_MAX_CPA_AGE` (60 s). GPS valide au plus 5 s. Alerte de proximité également prévue.
- JSON type 19 enrichi : `distance`, `cpa`, `tcpa`, `risk` (-1, 0, 1, 2), `collisionValid`. Valeurs indisponibles : null.
- Client `aisgps.js` : halo orange fixe ou rouge clignotant, popup et dump enrichis, tri par priorité puis TCPA. Les couleurs de classe AIS sont conservées.
- Symbole GPS SVG bleu de 44 pixels, orienté selon le COG, avec contour blanc et cercle de localisation ; point si COG indisponible.
- OSM : URL canonique des tuiles et attribution cliquable ; accès local HTTP testé avec `http://localhost:8080/`.
- Simulation sans Python : injection périodique de RMC fictives avec les trames AIS existantes. Test rouge : ATLANTIC STAR et PENELOPE ; test orange : ATLANTIC STAR seul. Nouveau symbole GPS accepté par l’utilisateur.

Les tests de perte GPS, de données périmées, des valeurs numériques et des cas limites restent à compléter. Les prédictions supposent des routes et vitesses constantes ; elles ne remplacent pas la veille maritime.

---

### 12.8 Enregistrement des traces GPS — Track (29 novembre 2026)

**Serveur C**

- Nouveau module `track.c` / `track.h`, initialisé avant les threads NMEA ; les positions GPS valides alimentent `trackUpdate()`.
- Enregistrement autonome, même navigateur fermé. Une seule trace active, fichier CSV synchronisé sur disque, colonnes `time,lat,lon,cog,sog,segment`.
- Paramètres YAML `TRACK_DIR: track/` et `TRACK_INTERVAL: 10` (secondes). Horloge monotone pour l'échantillonnage, date GPS pour les points.
- Requête `REQ_TRACK` (20) : `start`, `status`, `pause`, `resume`, `stop`, `points`, `rename`, `delete`. Listage via `type=6&dir=track`. Lecture paginée avec `from`, `next`, `more` (2000 points maximum par page).
- Pause, reprise d'un fichier arrêté et récupération au redémarrage via `.active`. Nouveau segment après reprise ou interruption GPS ; aucune distance cumulée entre segments. Stop ferme le fichier déjà sauvegardé.
- Statistiques : nombre de points, dates du premier et dernier point, distance en NM, SOG moyen et maximal, état et erreur.
- Réutilisation de `orthoDist()` pour le cumul des distances, au lieu d'une formule géographique dupliquée.

**Client Web**

- `track.js` remplace l'accumulation locale de la trace GPS dans `aisgps.js` et l'ancien `trace.js`. `REQ.TRACK = 20` dans `r3.js`, chargement et bouton Track dans `index.html`, appel de `trackInit()` dans `init.js`.
- Interrogation toutes les cinq secondes, récupération automatique de la trace active après rechargement, lecture incrémentale, tracés orange de 2 pixels et respect des segments. Plusieurs fichiers peuvent être affichés simultanément.
- Tableau de bord SweetAlert2 : état, nom, distance, durée, points, SOG moyen/maximal, intervalle ; commandes Start/Pause/Resume/Stop ; liste des CSV avec affichage, reprise, renommage et suppression confirmée.
- Présentation du tableau de bord améliorée, styles regroupés dans `r3.css`.

**Filtrage des déplacements faibles**

Décision du 29 novembre : constante `TRACK_MIN_DIST` de 5 mètres dans `track.c`, sans nouveau paramètre YAML. Après le premier point d'un segment, l'intervalle minimal et le déplacement minimal depuis le dernier point enregistré doivent être atteints. `orthoDist()` fournit la distance en NM, convertie en mètres par multiplication par 1852. La dernière réception GPS valide (`lastFixMono`) doit être distinguée du dernier enregistrement (`lastMono`) pour éviter une segmentation artificielle à quai. La durée affichée correspond aux dates des points retenus ; le SOG moyen est une moyenne des échantillons, non une moyenne temporelle. Le bruit GPS peut encore provoquer des enregistrements à quai.

**Validation et documentation**

Les actions serveur et le tableau de bord ont été testés avec un GPS simulé. Le filtrage à 5 m est une évolution convenue dont la validation reste à effectuer, notamment à quai pendant une nuit. Essais en mer et sur smartphone à compléter. Export GPX et statistiques historiques dédiées restent des pistes d'évolution. Mise à jour de la documentation serveur, client et de `Simulation_AIS.md`, avec simulateur Python RMC à date UTC et checksum dynamiques, déplacement à 5 nœuds vers le nord et mode immobile ou départ différé.

---

### 12.9 Durcissement de RCube (1–2 décembre 2026)

- Serveur C : écoute loopback derrière Nginx, contrôle des niveaux d'accès et des en-têtes HTTP ; restriction des opérations administratives et des listes de répertoires.
- Ressources : introduction de `buildSafeRootName()` dans `r3util.c`, confinement des chemins GRIB et polaires après canonicalisation, contrôle du type fichier régulier.
- API : réception bornée à 16 Kio, contrôle de Content-Length et délais d'attente ; validation des coordonnées et de plusieurs paramètres numériques ; limitation des feedbacks à un par minute et par processus.
- Client : suppression des identifiants en dur dans `r3param.js`, centralisation de Basic Auth dans le wrapper `fetch` de `r3util.js`, uniquement pour l'API HTTPS de production ; correction de `handleRequest()`.
- Secrets : remplacement du mot de passe mail en configuration par `MAIL_PW_FILE` et `readSecret()` ; lecture d'un fichier privé par Saildocs et LBA.
- Hébergement : API POST uniquement, protection du fichier htpasswd, réduction de l'exposition réseau, mises à jour système et sauvegardes ciblées. Les détails d'administration sont conservés dans le document d'audit privé.

Les tests fonctionnels globaux ont réussi. Les cas HTTP malformés, limites numériques extrêmes, refus de `REQ_KILL`, liste finale des répertoires autorisés et activation conditionnelle de Track restent à vérifier dans le code ou par des tests ciblés.

---

## 12 bis. Synchronisation des GRIB depuis le serveur de référence (4 décembre 2026)

### Objectif et architecture

Permettre au RCube local, notamment à bord, de récupérer les prévisions déjà acquises sur le serveur de référence plutôt que de reproduire les acquisitions auprès des fournisseurs. Séparation entre le pilotage C, la logique réseau et fichiers en Python et l'interface JavaScript. Le transfert s'effectue directement entre les deux serveurs par HTTPS, sans transit des GRIB par le navigateur.

### Outil Python `r3gribsync.py`

- Inventaire distant via API 6 (`grib`, `currentgrib`) et téléchargement via `/files/`.
- Modèles GFS, ARPEGE, ECMWF et RTOFS ; choix du cycle le plus récent puis de l'horizon le plus long.
- Conservation des fichiers locaux valides identiques (nom et taille) ou plus récents ; pas de purge des anciens fichiers.
- Verrou `flock`, fichier temporaire `.part`, contrôle de taille et de structure GRIB, nouvelle vérification de l'inventaire distant et publication atomique.
- Exécution autonome : répertoire de travail obligatoire, options `--check`, `--model` et `--json`. Bibliothèque standard Python 3 uniquement.

### Serveur C

- Nouveau module `gribsync.c` / `gribsync.h`, API `REQ_SYNC_GRIB = 21`, réservée au niveau administrateur.
- Actions `check`, `start` et `status`. Sélection d'un modèle pour start.

### Client Web

- Nouveau `gribsync.js`, entrée Grib Sync conditionnée par `gribSyncActivated` dans `r3param.js`.
- Vérification à l'ouverture, tableau SweetAlert2, sélection des mises à jour disponibles et volume total dynamique.
- Synchronisation séquentielle des modèles sélectionnés, interrogation de status chaque seconde pendant le travail et bilan final. Pas d'interrogation périodique permanente.

### Validation et limites

Tests du script en ligne de commande, téléchargement initial, vérification des fichiers déjà présents, sélection GFS, API locale et interface Web. Correction de la transmission du paramètre model entre le C et Python. Le fonctionnement local a été confirmé par l'utilisateur. Restent à valider les conditions réelles à bord, notamment les interruptions de connexion. Pas de progression en pourcentage ni d'annulation via l'API ; contrôle GRIB structurel, sans validation météorologique complète.

---

## 13. Synthèse des évolutions par composant

| Composant | Évolutions |
|---|---|
| `r3gribget` | Automatisation GFS, adaptations ARPEGE |
| Acquisition RTOFS | Script Python Saildocs |
| API `type=2` | Météo ponctuelle, séries temporelles, courants, VR |
| API `type=4` | Tableau des meilleures VMG et recommandation `cogRangeReco` |
| `findWindGrib` | Gestion de deux générations GFS et de leur mélange |
| Serveur C | Nouveaux paramètres, JSON enrichi, contrôles HTTP et autorisations ; un seul bateau traité par requête, listes de compétiteurs C supprimées |
| `r3util.c` / `common.c` | Confinement des chemins et validation des paramètres |
| `r3util.js` / `r3param.js` | Authentification centralisée, retrait des identifiants en dur |
| `simplemeteo.py` | Consultation météo ponctuelle |
| `pointsmeteo.py` | Export CSV |
| Client Web | Compare Wind, consultation météo ponctuelle |
| Client Web VR | Lancement VR et estimation de `alphaVR` |
| Polaires | Fusion `bestVmg` / `bestVmgBack` |
| `engine` | Isochrones : génération COG/VMG, secteurs angulaires/bandes, deux amures, critères radial/VMC, pénalités ; identifiants 64 bits, filiation et allocations fiabilisées |
| `r3par.js` / `r3.js` | Paramètres techniques simplifiés, recommandations selon la polaire, isochrones ordonnées par le serveur |
| iOS | Travaux de portage C/Swift/JavaScript |
| Nginx | Accès aux fichiers, reverse proxy, séparation des services, API POST uniquement |
| `nmea.c` / `nmea.h` | Acquisition multithread GPS/AIS, décodage et gestion des cibles |
| API `type=18` / `type=19` | Consultation GPS et AIS en JSON |
| `aisgps.js` / `r3param.js` | Affichage GPS/AIS, interrogation périodique, popups et `aisDump()` |
| Simulation AIS | Ports virtuels `socat`, jeu de trames V2 et procédure de test |
| `track.c` / `track.h` / API 20 | Enregistrement autonome, CSV, segments, récupération et gestion des traces |
| `track.js` / `r3.css` | Tableau de bord Track et affichage incrémental des traces |
| `r3gribsync.py` | Synchronisation HTTPS sélective des GRIB, contrôles et publication atomique |
| `gribsync.c` / `gribsync.h` / API 21 | Pilotage asynchrone du script Python |
| `gribsync.js` / `r3param.js` | Menu conditionnel, sélection des modèles et bilan |
| Documentation technique | Mise à jour serveur/client, création de `Simulation_AIS.md`, nettoyage de `docpar.txt` et bilan final du moteur (section 8.9) |

---

## 14. Points restant à documenter

### Modèles météorologiques

- Algorithme exact du mélange GFS en mode VR.
- Méthode d'estimation de `alphaVR`.
- Gestion des cycles GFS manquants.
- Règles de disponibilité des données RTOFS.

### API

- Description exhaustive des paramètres `type=2`.
- Compléter les exemples de réponse de `type=4` pour les polaires multivoiles (la recommandation est documentée en section 8).
- Format et unités des valeurs météorologiques.
- Gestion des erreurs et des paramètres invalides.

### Routage

- Conserver les jeux de tests F/G et leurs paramètres pour reproduire des comparaisons de convergence et de performances (section 8).
- Poursuivre les validations ciblées sur GRIB réels pour les cas particuliers (waypoints multiples, zones interdites, pénalités), en complément des tests synthétiques et essais Web validés en section 8.9.
- Étudier la prise en compte du courant dans le dernier pas.

### Infrastructure

- Statut définitif du portage iOS.
- Statut de l'export binaire des grilles GRIB.
- État des optimisations mémoire pour les très gros GRIB. La durée de vie des tableaux du routage a été corrigée (section 8.9) ; pas de nouvelle optimisation systématique prévue à ce stade.

### GPS et AIS

- Validation du filtre Track à 5 m, de la continuité des segments à quai et des essais en mer/smartphone.

- Validation de la réception AIS réelle à bord et des conditions de réception de l'antenne.
- Vérification finale de `aisDump()` et des informations statiques affichées dans le navigateur.
- Validation en navigation du fonctionnement GPS/AIS simultané et hors connexion.

---

## 15. Historique des travaux retrouvés

| Période | Domaine |
|---|---|
| Mars 2025 | Analyse de la consommation mémoire des gros GRIB |
| Octobre 2025 | Acquisition GFS, cron, distribution HTTP des fichiers |
| Décembre 2025 | Étude d'export des grilles et début du portage iOS |
| Janvier 2026 | Intégration C/Swift/JavaScript, ressources iOS et tests API |
| Septembre 2026 | Séparation de l'application LBA et du serveur RCube |
| Novembre 2026 | Révision acquisition GRIB, RTOFS, VR, VMG, API et outils de comparaison |
| 25–27 novembre 2026 | Intégration GPS/AIS au serveur C et au client Web, simulation AIS et documentation |
| 28 novembre 2026 | CPA/TCPA, alertes visuelles, symbole GPS orienté, tests de collision et correction OSM |
| 29 novembre 2026 | Enregistrement GPS Track, API 20, tableau de bord et décision de filtrage à 5 m |
| 1–2 décembre 2026 | Durcissement C/HTTP, authentification client, secrets, hébergement et maintenance |
| 4 décembre 2026 | Synchronisation GRIB Python, API 21 et client Web sélectif |
| 15–18 décembre 2026 | Refonte, simplification, campagnes de validation et recommandations du moteur de routage ; abandon de GTK4 et actualisation des docs |
| 18 décembre 2026 (soirée) | Simplification des structures et gestion d’un seul bateau par requête, paramètres YAML, identifiants 64 bits, correction de la filiation et de la durée de vie des allocations, tests de non-régression et décision de stabilisation |

*Les périodes historiques 2025 sont conservées pour mémoire, sans les présenter comme des nouveautés 2026. Les développements non confirmés sont signalés comme études ou travaux à vérifier.*

---

**RCube — Documentation technique évolutive**

*Dernière mise à jour : 18 décembre 2026.*
