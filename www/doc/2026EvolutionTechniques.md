# RCube — Journal des évolutions techniques 2026

**Moteur de routage C · Acquisition GRIB · API HTTP · Client Web · GPS/AIS · Outils Python**

*Version enrichie à partir des échanges de développement retrouvés jusqu'au 25 décembre 2026.*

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

- Depuis le 19 décembre 2026, sélection de la polaire bateau dans le dialogue de lancement VR ; aucune sélection de polaire de vagues en VR (voir section 11.3).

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

Le 19 décembre 2026, les anciennes fonctions JavaScript `bestVmg()` et `bestVmgBack()` sont supprimées ; le graphe de polaire utilise `bestVmgFine()` et `bestVmgBackFine()`. Les identifiants HTML homonymes sont conservés.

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

Toutes ces valeurs sont en secondes. Le moteur exigeait également un pas d'au moins 900 s (15 min) ; depuis le 22 décembre, le minimum est de 300 s (5 min), voir section 12 quinquies. Le client affiche l'erreur retournée par le serveur. Ce contrôle évite un déplacement propulsé de durée nulle ou négative.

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
| `timeStep` | 1800 s (30 min) comme référence ; 900, 600 ou 300 s pour affiner les essais côtiers (section 12 quinquies) |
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
- Dans `Par`, renommage de `opt` en `algo`, cohérent avec le paramètre de l'API. Le mot-clé YAML `ALGO` remplace `OPT`. Le champ historique `opt` dans le JSON de résultat était alors conservé pour la compatibilité client ; le 19 décembre, il est remplacé par `algo` côté serveur et côté client (section 11.3).
- Dans le fichier YAML, `BOAT_NAME` et `POR` remplacent la liste `COMPETITORS`. La version de transition savait lire les anciennes listes en ne retenant que le premier bateau ; le 20 décembre, cette compatibilité est supprimée (voir section 11.4). La requête de consultation des paramètres bruts (7) reflète la configuration simplifiée.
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

### 11.3 Consolidation du JavaScript (19 décembre 2026)

À la suite de la stabilisation du moteur C, la séance a porté sur la cohérence du client Web, la simplicité du lancement des routages et la suppression du code devenu obsolète.

#### Lancement et pas temporel

- Valeur par défaut commune : `DEFAULT_TIME_STEP = 1800` secondes (30 minutes), dans les dialogues classiques et VR. Les pas proposés étaient 15 min, 30 min, 1 h et 3 h ; le 22 décembre, ajout de 5 et 10 min (section 12 quinquies).
- Une ancienne valeur de 3 h pouvait rester mémorisée dans `localStorage` à la suite du routage préliminaire. Le marqueur `routingTimeStepVersion` permet une migration unique de cette valeur historique vers 30 min ; les choix volontaires ultérieurs de 3 h restent mémorisés.
- Suppression du routage préliminaire peu coûteux `requestTwo()` et de l'ajustement automatique `adjustIsoStep()`. Un lancement normal pour un seul bateau et un seul départ émet directement une requête avec le pas choisi. Les campagnes multi-départs et multi-bateaux conservent leurs traitements dédiés.

#### Séparation de la consultation et de la configuration des polaires

- Le menu Polar (polaire bateau et polaire de vagues) devient exclusivement un outil de consultation. `choosePolar()` ne modifie plus les paramètres du routage.
- Route / Launch propose après le choix du bateau les sélecteurs Polar et Wave Polar. Route / Launch VR mode propose seulement Polar ; le mode VR désactive les vagues et les courants et conserve le dernier choix de polaire de vagues pour un prochain routage classique.
- Les listes sont obtenues par l'API 6 dans `pol/` et `wavepol/`. Les fichiers temporaires ou incomplets (`.tmp`, `.part`) ne sont pas proposés. La disparition d'un fichier précédemment mémorisé impose un choix valide.
- Les changements sont enregistrés à la confirmation du lancement via `setRoutingPolars()` ; une annulation n'altère pas les sélections et Reset restaure les choix précédemment confirmés. `saveAppState()` mémorise `polarName` et `polWaveName` dans `localStorage`, sans enregistrer les identifiants de connexion, et synchronise les chemins de `routeParam`. Les choix sont conservés après fermeture du navigateur, pour un même profil et une même origine.
- La barre d'état maintient l'information de polaire de vagues entre deux routages ; lorsque l'effet des vagues est désactivé, elle porte la mention `(off)`.

#### Authentification et état de connexion

- Le menu Sign in indique Guest, le nom de l'utilisateur validé, Checking…, Unknown en cas d'échec de vérification ou Local pour l'API ne mettant pas en œuvre cette authentification HTTP Basic. Local ne dépend pas du mode cartographique.
- Le dialogue valide les identifiants par une requête `type=0` et la lecture de `Authorization-Level` avant de remplacer les identifiants en mémoire. Un niveau 0 est considéré comme invité ; un niveau positif confirme la connexion. Le retour HTTP seul ne suffit pas à vérifier l'identité.
- `rcubeAuthHeaders()` encode en UTF-8 (`TextEncoder`) avant Base64. Le wrapper `fetch` demeure limité à l'URL HTTPS de production explicitement configurée ; `credentials: "omit"` et `redirect: "error"` sont appliqués à ces requêtes pour éviter la réutilisation des identifiants gérés par le navigateur et les redirections.
- Le diagnostic de connexion peut être réalisé avec `curl -u admin -d "type=0" https://rcube.ddns.net/post-api/` (saisie interactive du mot de passe). La difficulté de connexion constatée pendant la séance venait en réalité d'un mot de passe erroné, et non de l'encodage. La correction UTF-8 est néanmoins conservée.

#### Nettoyage du code mort et contrat JSON

Audit statique de 27 scripts applicatifs et quatre pages HTML (hors configuration de déploiement `r3param.js`, bibliothèques et sauvegardes). Les références croisées entre scripts, les gestionnaires HTML et les appels indirects ont été pris en compte.

| Fichier | Suppressions ou simplifications |
|---|---|
| `r3.js` | `adjustIsoStep()`, `simplify()`, `findBounds()`, `updateRouteDisplay()` ; globales `MAX_N`, `timeSteps`, `rCubeInfo`, `orthoRoute`, `bounds` |
| `marks.js` | `oldgetMarks()` |
| `r3par.js` | `getParam()` |
| `r3util.js` | `showInitMessage()` |
| `r3polar.js` | `bestVmg()`, `bestVmgBack()` |
| `util.js` | `formatPolarName()`, `getLocalUtcOffsetInSeconds()` ; conserve `downloadTextFile()` |
| `filedump.js` | Suppression de la seconde définition identique de `downloadTextFile()` |
| `init.js`, `r3routereport.js`, autres fichiers concernés | Suppression des appels commentés et variables locales inutilisées |

Bilan de l'opération de nettoyage : 11 fonctions obsolètes, une définition en double et cinq définitions globales supprimées ; **375 lignes nettes en moins** avant la correction ultérieure de Grib / Check. Pas de refonte de l'architecture ni de changement recherché dans les calculs.

Côté serveur, le champ `opt` de la réponse JSON de routage est renommé en `algo`. Le client est aligné : le footer de `r3routereport.js` utilise désormais `Algo: ${routeData.algo}`. Le paramètre de requête `algo` existait déjà. L'ancien champ n'est plus utilisé dans les sources actives.

#### Contrôle de cohérence des GRIB vent et courant

Le menu Grib / Check pouvait émettre `currentGrib=currentgrib/` sans nom de fichier : `getServerInit()` ne renseigne pas ce nom et la consultation des métadonnées ne configure pas le routage.

`gribCheck()` (`r3grib.js`) utilise les noms disponibles, en privilégiant le courant de la dernière route correspondant au GRIB vent. En l'absence de nom, la requête 8 relit les paramètres du serveur ; si le nom reste indéfini, vide ou égal à `.`, une sélection du fichier manquant est proposée. La requête 14 envoie les deux chemins complets et le footer affiche les fichiers réellement contrôlés. L'annulation d'une sélection nécessaire annule le contrôle. Le choix reste propre au diagnostic et n'impose aucun changement aux routages suivants.

#### Validation et suite

- Vérification syntaxique des scripts et des scripts inline HTML, contrôle des déclarations et références, application du patch et intégrité des archives.
- Tests simulés de non-régression : migration du pas, persistance, séparation consultation/routage, sélections classiques et VR, états d'authentification ; comparaison du tableau et du graphe du rapport avant/après nettoyage ; huit scénarios pour Grib / Check (dont choix serveur, dernière route, sélection manuelle et annulation).
- Les corrections Web ont reçu un retour favorable de l'utilisateur. Les tests simulés ne valent pas validation exhaustive en navigation réelle.
- Mise à jour des références versionnées aux scripts dans les HTML afin de limiter les problèmes de cache. Les sauvegardes, notamment les copies anciennes de `r3param.js`, doivent rester hors de `www`.

À ce stade, privilégier la stabilisation : conserver ces jeux de tests dans le projet et les relancer avant chaque modification. Une validation de bout en bout avec le serveur local et quelques cas représentatifs sera utile ; pas de restructuration JavaScript supplémentaire engagée.

---

### 11.4 Sélection des GRIB et nettoyage des paramètres (20 décembre 2026)

#### Choix de la couverture prévisionnelle

Avec la sélection par modèle, le dernier GRIB disponible peut provenir d'un cycle plus récent mais encore partiellement téléchargé. Cela peut rendre la date de départ incompatible avec le GRIB ou interrompre le calcul avant l'arrivée, alors qu'un cycle antérieur du même modèle couvre davantage de temps.

- Nouveau booléen facultatif `mostComplete` dans `ClientRequest` et dans les requêtes API **1, 2, 5, 16 et 17**, quand `model` est présent sans fichier `grib` explicite.
- `false` (défaut) conserve la sélection par date de modification avec `mostRecentFile()`.
- `true` utilise `selectModelGrib()` : maximum de la fin de prévision UTC (cycle + horizon extrait du nom du fichier), à égalité cycle le plus récent. Les noms datés `.grb` / `.grb2` et les fichiers réguliers non vides sont contrôlés. Aucun candidat valide : erreur, sans repli silencieux.
- Le fichier explicite reste prioritaire hors VR. `MOST_RECENT_GRIB` dans le YAML conserve son rôle d'initialisation ; le nouveau booléen n'est pas un paramètre YAML. Courants, diagnostics, synchronisation et mélange des deux cycles GFS en VR inchangés.
- `launch.js` et `twa.js` proposent la ligne **GRIB selection: Most recent / Most complete**, juste après Model. Choix commun `routeParam.mostComplete`, mémorisé par `saveAppState()` dans localStorage et restauré au prochain lancement ; Reset revient à Most recent, Cancel ne valide pas les modifications. `buildBodyRequest()` et `buildBodyTwa()` transmettent la valeur (types 1 et 17). `launchVR.js` n'est pas modifié.
- Pour une consultation ponctuelle (2), les métadonnées (5) et le dump binaire (16), le même paramètre est disponible dans l'API ; les outils de consultation restent indépendants de la préférence de routage.
- Le choix ne prédit pas la durée du voyage et ne déclenche pas automatiquement un second calcul. Pour une fin de prévision identique (00Z + 384 h et 06Z + 378 h), le cycle 06Z est retenu.

**Validation utilisateur :** sur un long trajet, Most recent (GRIB 168 h) conduit à Destination Unreached ; Most complete (GRIB 384 h) conduit à Destination Reached. Le choix côté serveur remplit ainsi l'objectif recherché. Les tests JavaScript simulés valident le défaut, la transmission de true/false dans la requête 17, Reset, Cancel, la persistance entre deux sessions et l'indépendance vis-à-vis d'un lancement VR antérieur. Les essais de bout en bout TWA avec le serveur et le contrôle visuel dans le navigateur restent à réaliser.

#### Lecture et écriture des paramètres

- Rétablissement de `DESC`, facultatif (champ `Par.description`), dans `readParam()` et `writeParam()`.
- Dernières branches de compatibilité des anciens paramètres GTK4 retirées, notamment `SHP` et les anciens réglages d'affichage ignorés. `DMS_DISP` est conservé pour le formatage textuel C.
- Suppression du traitement de l'ancienne liste `COMPETITORS` : utiliser `BOAT_NAME` et `POR`. Les compétiteurs Web restent gérés côté client.
- Export numérique de `POR`, `PDEST`, `WP` et `FORBID_ZONES` à six décimales, sans caractère degré ; `VR` écrit en entier (0/1). Correction de l'indice de départ de la boucle d'écriture NMEA (0 au lieu de -1).
- Documentation serveur/client actualisée ; la description complète des paramètres reste à synchroniser avec `docpar.txt` si nécessaire.

---

### 11.5 Corrections de routage, erreurs HTTP et présentation (20–21 décembre 2026)

- **Waypoints :** dans `routingLaunch()` (`engine.c`), la date de départ d'une nouvelle étape cumule les pas complets de la seule étape qui vient de se terminer et son dernier pas fractionnaire : incrément `(nIsoc - nIsocBefore) * par.tStep + lastStepDuration`. L'ancien calcul à partir du total des isochrones pouvait assimiler les pas fractionnaires des étapes précédentes à des pas complets. La correction conserve le fonctionnement de la fin de fenêtre GRIB, sans introduire de nouvelle limite.
- **Calculs longs :** un routage d'environ 67,5 s réussissait en accès HTTP local mais recevait une erreur 504 via Nginx. Ajustement de `proxy_read_timeout` sur le reverse proxy. Un 504 ne signifie pas que le moteur C s'est arrêté ; ne pas relancer automatiquement la requête.
- **`handleRequest()` (`r3.js`) :** contrôle de `response.ok` avant le décodage JSON ; messages distinguant notamment 401, 403, 500, 502, 503, 504, échec réseau, JSON invalide, erreur applicative `_Error` et réponse de routage de structure inattendue. Une route calculée mais non aboutie (Destination Unreached) reste un résultat valide et non une erreur technique. Journalisation du statut HTTP et du temps de requête ; en cas de succès, la durée inclut la réception et le décodage du JSON, pas l'affichage.
- **`requestOne()` / `requestBestTime()` :** retrait du spinner même en cas d'erreur, échec éventuel de la copie dans le presse-papier non bloquant, arrêt des essais successifs à la première erreur technique et conservation des résultats déjà obtenus. Aucun changement de format de l'API.
- **`r3.css` :** marge intérieure horizontale adaptative (8 à 16 px) et défilement horizontal si besoin dans `.swal2-html-container`, sans modifier les dimensions des dialogues individuellement ; application aux dialogues SweetAlert2 existants.

Le routage long a été confirmé après correction du délai Nginx. Le traitement d'erreurs JS a fait l'objet de tests simulés ; les conditions réseau réelles et le rendu sur différents écrans restent à vérifier.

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

- Intégration dans `aisgps.js`, avec activation initialement manuelle et périodes d'interrogation définies dans `r3param.js` (`gpsActivated`, `aisActivated`, `gpsTimer`, `aisTimer`). Depuis le 25 décembre, les capacités sont lues via l'API 0 (section 12 sexies).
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
- Paramètres YAML `TRACK_DIR: track/` et `TRACK_INTERVAL: 10` (secondes, valeurs initiales historiques ; depuis le 25 décembre, chaîne vide et 0 par défaut, voir section 12 sexies). Horloge monotone pour l'échantillonnage, date GPS pour les points.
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

### Objectif et architecture initiale

*Cette section décrit la conception du 4 décembre. Pour l'implémentation actuelle des API 21 et 22, voir la section 12 ter.*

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

- Nouveau `gribsync.js`, entrée Grib Sync initialement conditionnée par une valeur manuelle de `gribSyncActivated` dans `r3param.js` ; depuis le 25 décembre, cette capacité provient du serveur (section 12 sexies).
- Vérification à l'ouverture, tableau SweetAlert2, sélection des mises à jour disponibles et volume total dynamique.
- Synchronisation séquentielle des modèles sélectionnés, interrogation de status chaque seconde pendant le travail et bilan final. Pas d'interrogation périodique permanente.

### Validation et limites

Tests du script en ligne de commande, téléchargement initial, vérification des fichiers déjà présents, sélection GFS, API locale et interface Web. Correction de la transmission du paramètre model entre le C et Python. Le fonctionnement local a été confirmé par l'utilisateur. Restent à valider les conditions réelles à bord, notamment les interruptions de connexion. Pas de progression en pourcentage ni d'annulation via l'API ; contrôle GRIB structurel, sans validation météorologique complète.

---

## 12 ter. Acquisition directe de GRIB à la demande (21 décembre 2026)

### Distinction des deux services

- **Grib Sync, API 21 (`REQ_SYNC_GRIB`)** : récupération des GRIB déjà présents sur le serveur de référence. L'implémentation C actuelle traite `check` et `start` de manière synchrone avec libcurl ; `status` retourne l'état idle. Le script `r3gribsync.py` reste un outil autonome. La publication C se fait par fichier temporaire et renommage atomique ; ses contrôles ne sont pas ceux du script Python historique. Le client conserve la compatibilité avec l'ancien suivi asynchrone.
- **Grib Get, API 22 (`REQ_GRIB_GET`)** : acquisition directe auprès des fournisseurs météo, sans attendre le cron ni passer par le serveur de référence. Les deux API restent réservées à l'administrateur.

### Protocole de l'API 22

| Action | Paramètres | Résultat |
|---|---|---|
| `check` | `type=22&action=check` | `status=OK`, `availability=estimated`, `flowPointBytes` (taille du point en mémoire), tableau `models` (modèle, cycle UTC estimé, `maxStep`) |
| `start` | `model=GFS&n=4&waypoints=60,-40;0,5` | Démarrage immédiat, `state=running`, `status=RUNNING`, `jobId`, `requestedHours`, `targetStep`, `lastStep=-1` |
| `status` | `n=jobId` (facultatif, absent ou 0 : tâche actuelle/dernière) | État `idle`, `running`, `done` ou `error` ; résultat final conservé jusqu'à la tâche suivante ou au redémarrage |

`n` est une durée entière positive (heures depuis le cycle), sauf pour status. Le champ `waypoints` contient exactement deux couples latitude/longitude en degrés décimaux signés : coin nord-ouest puis sud-est. Latitude de −90 à +90, longitude de −180 à +180, nord > sud et est > ouest. Pas de franchissement de l'antiméridien. Les séparateurs virgule et point-virgule sont transmis littéralement.

| Modèle | Horizon maximal théorique | Échéance cible |
|---|---:|---|
| GFS | 384 h | 1 h jusqu'à 120 h, puis 3 h |
| ECMWF | 240 h | 3 h jusqu'à 144 h, puis 6 h |
| ARPEGE | 102 h | Blocs 24, 48, 72, 102 h |
| AROME | 48 h | 1 h |

La cible est arrondie vers le premier pas/bloc couvrant la durée souhaitée. `check` estime le cycle à partir des délais configurés et annonce les limites du modèle ; il ne vérifie pas auprès des fournisseurs toutes les échéances déjà publiées. RTOFS (courants) reste réservé à la synchronisation API 21. La réponse actuelle utilise le tableau structuré `models`, et non les anciennes clés textuelles « GFS Run selected », etc.

### Serveur C : exécution et contrôles

- `common.c` valide les paramètres, `r3server.c` transmet la demande à `gribGet()` dans `gribsync.c`. Un thread pthread détaché dispose de ses propres paramètres (cycle et répertoire figés) ; le serveur n'attend pas sa fin. L'état partagé est protégé par mutex.
- Une seule acquisition GET active **par processus serveur**. Le démarrage d'une synchronisation API 21 est refusé pendant cette acquisition. Les autres requêtes peuvent être traitées ; le routage lui-même reste synchrone. Avec plusieurs backends derrière un proxy, start et status doivent atteindre le même processus ; les verrous et identifiants de job ne sont pas partagés entre processus.
- libcurl : connexion 15 s, transfert 300 s par requête et contrôle du débit minimal ; initialisation unique pour le module. `grib_copy` et `wgrib2` sont lancés par `posix_spawnp()`, sans shell, pour sélectionner/réduire les champs et la zone.
- Contrôle structurel des messages GRIB2 (signature, longueurs, fins de messages), fichiers temporaires isolés, vérification de l'assemblage et publication atomique dans `grib/`. Aucun écrasement par GET : un nom identique peut correspondre à une zone différente. Les autres producteurs, notamment le cron, doivent eux aussi publier atomiquement.
- À la première échéance indisponible ou invalide, conservation du GRIB partiel si un horizon positif utilisable existe : `state=done`, `status=PARTIAL` (sinon erreur, aucun fichier publié). Pour un téléchargement complet, `status=OK`. Le résultat contient `lastStep` réellement obtenu, `fileName`, `fileSize` (octets), `run` et les horizons demandé/cible. Les erreurs utilisent `_Error`.
- Les fichiers gardent leur nom habituel (modèle, cycle, horizon) et sont utilisables par Most recent / Most complete ; cette sélection ne tient pas compte de la couverture spatiale. Vérifier la zone avant un routage. Après un arrêt brutal, un répertoire temporaire caché peut subsister sans être sélectionné comme GRIB.

### Client Web

`gribsync.js`, fonction `getGrib()` : vérification de la tâche en cours avec status, puis check avant une nouvelle saisie. Choix du modèle, affichage du cycle estimé et de l'horizon maximal, durée initiale de 4 h, quatre bornes géographiques (celles du GRIB courant si valides, sinon 60° N / 40° O / 0° / 5° E). Validation locale et indication de l'arrondi de durée avant start.

Le dialogue estime également la RAM nécessaire au chargement du futur GRIB, en fonction du modèle, du rectangle et de l'horizon cible. Depuis la réduction de `FlowP`, la taille d'un point est fournie par `action=check` (voir section 12 quater).

Suivi de la progression par status toutes les 1,5 s, délai maximal de 15 s par requête. « Continue in background » ferme le suivi sans annuler le téléchargement ; rouvrir GRIB Get dans le même onglet reprend une tâche en cours ou son résultat encore attendu. Pas d'annulation API ni de relance automatique après erreur réseau. Bilan : modèle, cycle, horizon demandé/téléchargé, fichier, taille et avertissement si partiel.

### Validation et limites

Le module et le décodeur ont été contrôlés avec compilation ciblée, transport simulé et tests JavaScript (check/start/status, paramètres invalides, suivi et résultat partiel). L'utilisateur a confirmé le bon fonctionnement après intégration ; deux avertissements de compilation (redéclaration de `environ` et arguments de `posix_spawnp` non compatibles avec les qualificatifs const) ont été corrigés. Les tests ne constituent pas une validation complète ecCodes des champs météorologiques ni une vérification exhaustive des quatre fournisseurs en conditions réelles. Restent notamment les interruptions de connexion et les conflits avec un producteur externe.

---

## 12 quater. Réduction de la mémoire des grilles GRIB (21 décembre 2026)

### Principe et réalisation en deux étapes

Les grilles GRIB régulières sont repérées par les métadonnées de `Zone` (origine, pas et dimensions géographiques, liste des échéances). Les coordonnées de chaque point se déduisent donc de ses indices : il est inutile de les stocker dans chaque cellule météo.

- **Étape 1 — interpolation (`r3grib.c`) :** `findFlow()` détermine directement les indices fractionnaires à partir de la position et de la géométrie de la zone. Les coefficients spatiaux sont communs aux composantes et aux tranches temporelles utilisées. Les bornes, axes réduits à un point et échéances exactes sont traités sans accès hors tableau. Les conventions de longitude, l'interpolation temporelle et le comportement aux limites sont conservés.
- **Étape 2 — représentation compacte (`r3types.h`) :** suppression des deux flottants `lat` et `lon` de `FlowP`. La structure contient désormais quatre flottants `u, v, w, g`, soit **16 octets au lieu de 24 (−33,33 %)**. Le même format est conservé pour tous les modèles, le courant et l'ancien GRIB vent utilisé en VR. Il n'y a pas de structure différente par modèle.
- **Lecteurs GRIB :** `readgriballeccodes.c` utilise toujours les coordonnées fournies par ecCodes pour placer les valeurs dans le tableau, sans les mémoriser. `indexOf()` contrôle les indices spatiaux et temporels ; les dimensions et les débordements de calcul d'allocation sont vérifiés. `readgriballwithouteccodes.c` n'effectue plus le préremplissage géographique et conserve sa convention de longitude et sa politique d'allocation.
- **Diagnostic :** `printGrib()` reconstruit les coordonnées à partir de la zone ; suppression de `consistentGrib()` et du compteur `CheckGrib.outZone`. Les contrôles météorologiques, temporels, dimensionnels et de recouvrement sont conservés. Les contrôles d'indices au chargement ne constituent pas une validation exhaustive de la géométrie de chaque message.

### API, estimations et affichage

- API 5 (métadonnées GRIB) et API 22 (`action=check`) : nouveau champ numérique `"flowPointBytes": 16`, déterminé par `sizeof(FlowP)`. Les nouveaux clients utilisent cette valeur ; repli sur 24 pour un serveur antérieur.
- Avec ecCodes, l'allocation de la grille reste `sizeof(FlowP) * (nTimeStamp + 1) * nLat * nLon` (une tranche temporelle supplémentaire). Les estimations conservent cette formule ; le lecteur sans ecCodes n'alloue pas cette tranche supplémentaire.
- API 0 / Help Info : les trois compteurs GRIB vent, ancien vent VR et courant sont calculés à partir de `sizeof(FlowP)`. `Memory usage in bytes` est la mémoire résidente du processus (VmRSS Linux, convertie en octets, entier 64 bits), et non la somme des allocations. Une allocation par `calloc()` peut notamment comprendre des pages non encore résidentes.
- `r3grib.js` affiche « Server RAM (estimated) » à partir des dimensions réelles des métadonnées. `gribsync.js` estime la RAM avant téléchargement à partir du modèle, des échéances et de la zone (résolution nominale 0,25° pour GFS/ECMWF/ARPEGE, 0,01° pour AROME, avec prise en compte du domaine nominal AROME). Avertissement à partir de 1 Go décimal. Ce sont des estimations de grille en RAM, pas de taille du fichier GRIB ni de mémoire résidente totale.
- Aucun changement des paramètres de routage, des sorties de route, du mélange VR ou du format binaire de l'API 16 : les composantes exportées restent dans l'ordre `u, v, [g], [w]`, suivant les champs disponibles.

### Validation de l'optimisation

Le benchmark synthétique `benchFlowCompact` a été exécuté avec succès : 600 000 comparaisons sur six configurations de grilles (GFS, AROME, origine décalée, axes et temps dégénérés), écart maximal nul entre les étapes 1 et 2, écart maximal avec la référence mathématique de 3,55 × 10⁻¹⁵. Les tests de longitude, des interfaces vent/VR/courant, des formats API 16 et des diagnostics ont également réussi. Les compilations avec et sans ecCodes, l'interface C `capi` et cppcheck ont été validés par René.

**Routage réel avant/après, sur le même GRIB** `GFS_20261221_12Z_384.grb`, polaire `first260.pol`, algorithme 8, pas 30 min, départ 21 décembre 2026 à 20:50.

| Indicateur | Avant (24 octets) | Après (16 octets) |
|---|---:|---:|
| Destination | Atteinte | Atteinte |
| Durée du voyage | 9 j 14:50:15 | 9 j 14:50:15 |
| ETA | 31/12/2026 11:40 | 31/12/2026 11:40 |
| Nombre d'étapes | 463 | 463 |
| Durée du dernier pas | 00:20:16 | 00:20:16 |
| Temps de calcul | 40,6845 s | 40,9854 s |
| GRIB Wind Memory (octets) | 584 040 240 | 389 360 160 |
| Memory usage / VmRSS (octets) | 751 276 032 | 539 820 032 |

Le résultat de routage affiché est identique. Le gain sur la grille vent est de 194 680 080 octets (−33,33 %), et celui sur la mémoire résidente observée de 211 456 000 octets (−28,15 %). Le temps de routage varie de moins de 1 % sur cet essai, sans gain mesurable établi. Le chargement pourrait bénéficier de la réduction des écritures et du volume mémoire, mais aucun temps de chargement comparatif n'a été mesuré.

**Conclusion :** optimisation validée ; maintien de la structure unique à quatre flottants pour tous les modèles. Pas de nouvelle optimisation mémoire systématique prévue à ce stade. Toute modification de `FlowP` exige une recompilation complète des objets C qui en dépendent, serveur et `capi` compris.

---

## 12 quinquies. Masque terre/mer dynamique et routage côtier (22 décembre 2026)

### Représentation du masque

Le tableau historique de 6 485 401 octets a été remplacé par un bitmap : un bit par point, 1 = mer autorisée, 0 = terre ou zone interdite. Le fichier texte reste compatible avec l'ancien format (suite de caractères ASCII 0/1, sans séparateur, LF final facultatif). La résolution est détectée par la taille exacte du fichier dans `readIsSea()` (`r3util.c`) : le fichier est validé, chargé dans une allocation unique `SeaMask` (résolution en points/degré, dimensions, nombre de points et d'octets, tableau flexible `bits[]`).

| Résolution | Fichier | Points/degré | Grille (lon × lat) | Points | Octets du bitmap |
|---|---|---:|---|---:|---:|
| 6′ | `geo/issea.txt` | 10 | 3 601 × 1 801 | 6 485 401 | 810 676 |
| 1′ | `geo/issea1min.txt` | 60 | 21 601 × 10 801 | 233 312 401 | 29 164 051 |
| 30″ | `geo/issea30sec.txt` | 120 | 43 201 × 21 601 | 933 184 801 | 116 648 101 |

Les points vont de (90° N, 180° W) à (90° S, 180° E), ligne par ligne du nord au sud et de l'ouest à l'est, en incluant les deux bornes. Pour une résolution r en points/degré, `nLon=360*r+1`, `nLat=180*r+1`, `nBytes=(nPoints+7)/8`. Dans `inline.h`, `isSea()` arrondit les indices `x=lon*r+180*r`, `y=-lat*r+90*r` puis calcule `k=y*nLon+x` (en size_t). Le résultat est `(bits[k >> 3] & (1u << (k & 7))) != 0` : bit de poids faible en premier. `isSeaTolerant()` conserve le OU logique des quatre points voisins (floor/ceil). Ces accès sont génériques, sans parcours de polygones dans la boucle interne du moteur. Comme auparavant, les coordonnées doivent appartenir au domaine de la grille ; un masque NULL est considéré comme maritime par ces fonctions.

Le paramètre YAML `ISSEA: geo/issea30sec.txt` permet de choisir le nouveau masque sans recompilation (relance/rechargement nécessaire). Les autres résolutions restent disponibles. Les API serveur et C (type 0) exposent les champs numériques `Sea mask resolution (arcmin)` (6, 1 ou 0.5 ; 0 sans masque) et `Sea mask bitmap bytes` (octets du bitmap, hors en-tête).

### Génération des données

- 1′ : NOAA ETOPO1 Ice grid-registered (`ETOPO1_Ice_g_geotiff.tif`), 21 601 × 10 801 ; altitude négative classée mer, NoData exclu. `makeIsSea.py` produit 233 312 402 octets avec LF (154 118 889 points mer).
- 30″ : NOAA ETOPO 2022 Ice Surface GeoTIFF (`ETOPO_2022_v1_30s_N90W180_surface.tif`), 43 200 × 21 600 pixels centrés, origine GDAL (-180, 90), 30″, Float32, NoData -99999. `makeIsSea30sec.py` lit par blocs de 256 lignes et interpole les quatre altitudes voisines aux nœuds de RCube (signe de la somme), exclut les données invalides, traite les pôles de manière conservatrice et duplique le méridien ±180°. Publication via fichier .part. Résultat : 933 184 802 octets avec LF, 615 390 362 points mer (65,9452 %). Le changement de résolution s'accompagne d'un changement de source topographique et de rééchantillonnage.

### Zones interdites : réduction du temps de démarrage

La conversion des indices en coordonnées de `updateIsSeaWithForbiddenAreas()` a d'abord été corrigée (division de l'indice de ligne entier, et non de l'indice linéaire par une valeur flottante). Avec le nouveau masque, l'ancien parcours global examinait jusqu'à 933 millions de points, chacun confronté aux polygones. La version finale inverse les boucles : rectangle englobant de chaque polygone, bornes arrondies vers l'extérieur avec marge d'un point et limitées à la grille, saut des bits déjà nuls, puis test `isInPolygon()` inchangé et effacement du bit. La méthode conserve la convention de longitude de l'ancien test (pas de nouvelle interprétation des polygones traversant l'antiméridien). Les zones se cumulent par effacement, y compris si elles se recouvrent. Aucun bitmap secondaire ni changement de `buildNextIsochrone()`.

Mesure réelle sur le Beelink, même GRIB GFS 18Z 276 h, polaire Ultim_BP_XI, polaire de vagues et 20 zones de `VR/restrictedZones_Ultim.json` :

| Démarrage complet | Avant optimisation | Après optimisation |
|---|---:|---:|
| Temps jusqu'à l'écoute HTTP | 109,44 s | 6,14 s |
| VmRSS après requête type 0 (octets) | 455 864 320 | 455 921 664 |

Gain observé : 103,30 s, facteur 17,8 (−94,4 %). Il s'agit du démarrage complet, non d'une mesure isolée de la fonction ; la mémoire est pratiquement inchangée. Tests synthétiques d'égalité bit à bit entre ancien et nouveau parcours, y compris frontières, recouvrements et grille complète à 30″ avec un polygone local, réussis. L'équivalence sur le fichier VR réel reste à vérifier.

### Pas de routage minimal

`MIN_ROUTING_STEP_S=300`, `MAX_N_ISOC=((384+1)*3600/MIN_ROUTING_STEP_S)=4620` (auparavant 1540). `routing()` utilise le minimum en heures. Les sélecteurs de `launch.js`, `launchVR.js` et `twa.js` ajoutent 5 et 10 min, valeur de référence/default de lancement maintenue à 30 min. Le contrôle strict `timeStep > max(penalty0, penalty1)+penalty2` est conservé. Le pas météo de `infoCoordToJson()` est indépendant et n'est pas modifié. Vérifier également que la restauration du pas dans localStorage accepte les nouveaux choix (scripts JS non audités lors de ce chantier). Le maximum réservé pour `isocArray` sur 384 h passe de 1,24 à 3,73 Go (allocation virtuelle maximale ; VmRSS réel et pic mémoire à distinguer).

### Benchmarks reproductibles

`bench/testIsSeaBitmap.c` : les trois fichiers réels ont passé la vérification intégrale des bits, 10 006 tests de coordonnées par résolution et un test de zone interdite (400, 14 400 et 57 600 bits mer effacés avant l'optimisation finale). Les contrôles synthétiques d'égalité de la nouvelle rasterisation sont complémentaires.

`bench/benchmarkIsSea.sh` fixe le GRIB `GFS_20261222_06Z_384.grb2`, le départ à 06:00 UTC du 22 décembre 2026 (1797919200), la polaire `first260.pol`, les parcours Atlantic (60 min), Biscay (30 min) et Coastal (15 min), algos 1 et 8, forbid false/true et cinq répétitions (60 mesures + 12 préchauffages). Les réponses JSON, requêtes, temps serveur/HTTP, empreintes et métadonnées sont archivés ; le script contrôle la résolution avant/après les mesures. Les sommes de contrôle des données distantes n'ont pas été vérifiées dans les campagnes Beelink.

| Version | Zenbook : 60 calculs (s) | Beelink : 60 calculs (s) |
|---|---:|---:|
| Tableau d'octets 6′ | 683,88 | 808,09 |
| Bitmap fixe 6′ | 659,51 | 808,11 |
| Bitmap dynamique 6′ | 646,37 | série partielle (26 mesures) |
| Bitmap dynamique 1′ | 663,27 | 809,68 |
| Bitmap dynamique 30″ | 690,76 | non mesuré |

30″ contre 1′ : +4,15 % sur le Zenbook dans cette campagne ; contre l'ancien tableau d'octets, +1,01 %. Les trajectoires Atlantic/Biscay restent inchangées ; avec forbid=true, les routes Coastal changent. `bench/benchmarkTimeStep.sh` reprend le parcours Coastal (47.12,-2.50 à 47.42,-3.30), pas de 5/10/15 min, trois répétitions, algos 1 et 8 et les deux valeurs de forbid (36 mesures + 12 préchauffages). Sur ce second benchmark, le cumul 30″ est de 503,47 s contre 528,04 s à 1′ (−4,65 %), ce qui souligne la variabilité des mesures ; aucun surcoût systématique majeur n'est établi.

| Pas Coastal, forbid=true (algos 1 et 8) | 6′ | 1′ | 30″ | Temps médians 30″ algo 1 / 8 (s) |
|---|---|---|---|---:|
| 15 min | alerte | alerte | aucune alerte | 8,08 / 5,79 |
| 10 min | non testé | aucune alerte | aucune alerte | 12,48 / 8,50 |
| 5 min | non testé | aucune alerte | aucune alerte | 25,26 / 17,12 |

À 30″, algo 8 et pas de 15 min : 59,18 NM, 11 h 21 min 41 s, sans avertissement pour ce cas ; les paramètres identiques à 1′ donnent 59,12 NM, 11 h 21 min 56 s, avec avertissement. Avec forbid=false, les alertes côtières persistent. Toutes les destinations sont atteintes. Les tests à 30″ sont réalisés sur Zenbook ; le Beelink a validé le démarrage final mais pas encore la campagne complète à cette résolution. La mémoire résidente observée après la campagne Zenbook augmente d'environ 81 Mo entre 1′ et 30″ ; elle ne mesure pas le pic pendant le routage.

**Conclusion :** configuration à 30″ retenue pour les essais et l'usage de référence, masques historiques disponibles, pas de 5/10 min optionnels. La résolution est douze fois plus fine qu'à l'origine, sans refonte du moteur. Le contrôle des segments reste postérieur au routage : `checkRoute()` / `segmentOverSea()` peuvent signaler une traversée terrestre, l'échantillonnage intermédiaire est actuellement à 1 NM. L'absence d'avertissement n'établit pas la navigabilité réelle ; obstacle inférieur à la grille, segment manqué, bathymétrie/tirant d'eau et données de navigation restent des limites. Le contrôle exhaustif des segments pendant la génération n'a pas été adopté.

---

## 12 sexies. Unification des déploiements Embarqué et Cloud (25 décembre 2026)

### Objectif et architecture

Un seul jeu de sources C et de fichiers Web pour les deux environnements. La distinction se fait par configuration et non par duplication du code. Le fond de carte LOCAL, OSM ou Windy reste un choix indépendant du mode de déploiement.

| Réglage | Embarqué (Zenbook) | Cloud (Beelink) |
|---|---|---|
| Accès Web | http://localhost:8080 | https://rcube.ddns.net |
| API | Directe, même origine | /post-api/ via Nginx |
| AUTHENT | 0, machine de confiance | 1, HTTPS et niveaux Nginx |
| GPS/AIS | Ports NMEA configurés | Pas de NMEA |
| Track | Répertoire et intervalle configurés | Désactivé |
| Grib Sync (21) | 1 | Désactivé |
| Grib Get (22) | Administrateur | Administrateur |

Le serveur C reste à l'écoute sur 127.0.0.1. Le choix LOCAL du fond de carte ne signifie pas que le serveur est local.

### Configuration et serveur C

Extraits du fichier de paramètres, en complément des réglages de routage existants :

```yaml
# Embarqué
AUTHENT: 0
NMEA:
  - [/dev/ttyACM0, 13]  # B9600, GPS
  - [/dev/ttyUSB0, 15]  # B38400, AIS
TRACK_DIR: track
TRACK_INTERVAL: 2
GRIB_SYNC: 1
```

```yaml
# Cloud
AUTHENT: 1
# Pas de NMEA, TRACK_DIR, TRACK_INTERVAL ni GRIB_SYNC.
```

- `r3types.h` : ajout de `gribSync` dans `Par`.
- `r3util.c` : lecture et export de GRIB_SYNC (0 ou 1). Suppression des anciennes valeurs automatiques Track : grâce à l'initialisation à zéro de `Par`, `trackDir` vaut une chaîne vide, `trackInterval`, `nNmea` et `gribSync` valent 0 en l'absence de réglage. L'export omet les paramètres Track vides/nuls.
- `r3server.c` : initialiser Track uniquement si le répertoire est défini et l'intervalle positif ; `trackActivated` reflète le succès de cette initialisation. L'intervalle autorisé par le module est de 1 à 3600 secondes. Absence de configuration normale, sans message d'échec. API 20 renvoie « Track unavailable » si le stockage est indisponible.
- API 21 : rejet si GRIB_SYNC désactivé (« GRIB synchronization disabled »), en plus du contrôle administrateur existant. L'API 22 reste indépendante.
- Les modules NMEA et Track ne nécessitent pas de refonte. Les paramètres de services sont pris en compte au démarrage : redémarrer après modification du YAML.

### API 0 : découverte des capacités

La réponse `REQ_TEST` conserve ses champs existants, dont `Authorization-Level`, et ajoute cinq booléens :

| Champ | Embarqué (exemple) | Cloud (exemple) | Signification |
|---|---|---|---|
| authent | false | true | Contrôle d'autorisation activé |
| gpsActivated | true | false | Au moins un port NMEA configuré |
| aisActivated | true | false | Même condition NMEA |
| trackActivated | true | false | Initialisation du stockage réussie |
| gribSyncActivated | true | false | GRIB_SYNC activé |

Les flags GPS et AIS n'attestent pas de la réception des deux types de données : on ne spécialise pas les ports par type de message. La validité du GPS, les cibles AIS et l'état d'enregistrement restent fournis par les API 18, 19 et 20. Les capacités ne remplacent pas les autorisations.

### Client JavaScript unifié

`r3param.js` commun aux deux environnements :

```js
const isCloud = (window.location.hostname === "rcube.ddns.net");
let apiUrl = isCloud
   ? `${window.location.origin}/post-api/?_=${Date.now()}`
   : window.location.origin;
```

- Conservation des paramètres client (clé Windy, format DMS, intervalles GPS 2 s et AIS 5 s). Les quatre flags de capacité sont initialisés à false.
- `r3util.js` : identifiants d'authentification dynamiques `userId` et `password`, initialement vides. Sign in les valide par REQ.TEST et les conserve en mémoire ; Continue as guest les efface. Basic Auth reste limité à l'URL exacte de l'API de production HTTPS, indépendamment de la carte choisie et du champ authent.
- `loadServerCapabilities()` interroge la requête 0 avec un délai de 10 s et sans cache. Seule la valeur booléenne true active un service ; champ absent/invalide, échec réseau, HTTP, JSON ou applicatif ne doivent pas activer les services non confirmés.
- `index.html` : découverte des capacités en parallèle de la restauration de l'état et du choix cartographique ; attente avant l'initialisation de la carte, même en repli LOCAL. `updateCapabilityMenus()` affiche ou masque Track, Grib Sync et AIS Dump. Ils sont masqués initialement.
- GPS/AIS : `additionalInit()` démarre les interrogations 18/19 uniquement lorsque les capacités correspondantes sont confirmées et les périodes positives. Track : interrogation 20 toutes les 5 s uniquement si trackActivated. `gribsync.js` n'a plus de gestionnaire DOMContentLoaded propre à l'affichage du menu Grib Sync ; le dialogue conserve son contrôle de la capacité.
- Indicateur d'authentification indépendant de ces services ; Grib Get reste proposé indépendamment de Grib Sync. Pas de nouvelle interrogation périodique permanente des capacités.

### Procédures Git et transfert Web

Le fichier `www/js/r3param.js` n'est plus spécifique à chaque machine : suppression de son exclusion dans `.gitignore` et dans le rsync d'upload. `gitupdate` conserve son fonctionnement et la copie distincte `r3paramCloud.js` devient inutile. Les paramètres `routing.yaml` propres à chaque machine doivent être préservés (le transfert Web ne copie pas `par/` ; attention également aux mises à jour Git du YAML versionné). Le déploiement coordonné du serveur et du client garantit la disponibilité du nouveau contrat API.

### Redémarrage depuis le bureau

Proposition d'évolution du script existant sur le Zenbook, qui démarre le serveur et ouvre Chrome : si le port 8080 est déjà en écoute, demander l'arrêt via POST `type=-1793` (REQ_KILL, niveau administrateur 10), attendre la libération du port, puis relancer `./r3server 8080 /home/rr/rcube/par/routing.yaml` en arrière-plan avec `nohup` et journal `/home/rr/rcube/r3server.log`. Attendre la disponibilité HTTP de `/index.html` avant d'ouvrir Chrome. En cas d'échec, afficher une erreur Zenity sans lancer un second processus ni forcer l'arrêt. Le fichier .desktop peut conserver Terminal=false. Éviter le redémarrage pendant un calcul ou un téléchargement.

### Validation

Tests isolés de lecture et réexport YAML avec et sans services, ainsi que tests simulés JavaScript (14 cas) pour la découverte des capacités, les erreurs, les menus et l'ordre d'initialisation. Fonctionnement serveur et client confirmé par l'utilisateur. La procédure de redémarrage du lanceur reste à vérifier sur le poste. Documentation technique serveur et client et glossaire des paramètres mis à jour.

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
| `r3util.c` / `common.c` | Confinement des chemins et validation des paramètres ; sélection GRIB par fin UTC ; nettoyage des anciens paramètres, DESC et export YAML numérique |
| `r3util.js` / `r3param.js` | Authentification centralisée, retrait des identifiants en dur ; validation des identifiants via API 0 et indicateur de connexion |
| `simplemeteo.py` | Consultation météo ponctuelle |
| `pointsmeteo.py` | Export CSV |
| Client Web | Compare Wind, consultation météo ponctuelle |
| Client Web VR | Lancement VR, estimation de `alphaVR`, sélection de la seule polaire bateau |
| `launch.js` / `launchVR.js` / `r3.js` / `r3polar.js` | Pas par défaut 30 min, suppression du routage préliminaire, sélection des polaires indépendante de la consultation et persistance |
| API types 1, 2, 5, 16, 17 | Sélection facultative du GRIB par modèle selon `mostComplete` |
| `launch.js` / `twa.js` | Sélecteur Most recent / Most complete commun et persistant (hors VR) |
| `r3routereport.js` | Champ JSON `algo` à la place de `opt` |
| `r3grib.js` | Contrôle indépendant des GRIB vent/courant (API 14), résolution des fichiers manquants, estimation de la RAM du GRIB (API 5) |
| Maintenance JavaScript | Audit et suppression de 375 lignes nettes de code mort et commentaires, tests de non-régression |
| Polaires | Calcul des meilleures VMG ; côté client, conservation des fonctions `bestVmgFine` / `bestVmgBackFine` |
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
| `gribsync.c` / `gribsync.h` / API 21 | Synchronisation HTTPS sélective en C (synchrone), publication atomique |
| `gribsync.c` / `gribsync.h` / API 22 | Acquisition directe multithread, choix du modèle, de l'horizon et de la zone ; suivi et fichier partiel |
| `gribsync.js` / `r3param.js` | Grib Sync conditionnel ; Grib Get avec check, saisie géographique, estimation de RAM, suivi de tâche et bilan |
| `r3types.h` / `r3grib.c` / lecteurs GRIB | Interpolation à partir de la zone, `FlowP` à 16 octets, contrôles d’indices et diagnostics adaptés ; API 5 et 22 : `flowPointBytes` |
| `r3server.c` | Help Info / API 0 : taille calculée des grilles en mémoire et VmRSS sur 64 bits |
| `engine.c` / `r3.js` / Nginx | Horodatage des étapes avec waypoints, gestion des erreurs HTTP et délai proxy pour calculs longs |
| `r3.css` | Marges adaptatives des dialogues SweetAlert2 |
| `r3types.h` / `inline.h` / `r3util.c` | SeaMask bitmap dynamique 6′, 1′, 30″ ; rasterisation des zones par rectangle englobant |
| `r3server.c` / `capi.c` | API 0 : résolution du masque et nombre d’octets du bitmap |
| `engine.c` / `launch.js` / `launchVR.js` / `twa.js` | Pas minimal 5 min, choix supplémentaires 5 et 10 min |
| `bench/` / `geo/` | Tests bitmap, benchmarks IsSea/TimeStep et génération ETOPO 2022 à 30″ |
| `r3types.h` / `r3util.c` / `r3server.c` | Déploiement configurable Embarqué/Cloud ; défauts Track désactivés, GRIB_SYNC, cinq booléens de l'API 0 |
| `r3param.js` / `r3util.js` / `index.html` / `gribsync.js` | Configuration Web unique, sélection automatique d'URL, découverte des capacités serveur, menus et polling conditionnels |
| `.gitignore` / `upload` | Distribution du même r3param.js ; préservation des YAML de chaque machine |
| Documentation technique | Mise à jour serveur/client, création de `Simulation_AIS.md`, nettoyage de `docpar.txt`, bilan final du moteur (section 8.9) et consolidation JavaScript (section 11.3) |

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
- Vérifier l’équivalence de rasterisation sur les 20 zones VR réelles, les passages côtiers supplémentaires et les performances de routage à 30″ sur le Beelink (section 12 quinquies).

### Infrastructure

- Statut définitif du portage iOS.
- Compléter la validation de l’export binaire des grilles GRIB (API 16), dont le format reste inchangé après l’optimisation de `FlowP`.
- Optimisations mémoire : durée de vie des tableaux du routage corrigée (section 8.9), réduction de `FlowP` validée (section 12 quater). Le temps de chargement comparatif n’a pas été mesuré ; pas de nouvelle optimisation systématique prévue à ce stade.

### Client Web

- Vérifier le redémarrage du serveur embarqué depuis l’icône du bureau avec le script Bash adapté.
- Pérenniser les tests de non-régression JavaScript ; vérifier les parcours de connexion, lancement de routage, persistance et diagnostic GRIB sur un serveur de test.
- Envisager une restauration plus robuste des clés `localStorage` individuelles en cas de donnée invalide, sans effacer l’ensemble de la configuration.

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
| 19 décembre 2026 | Consolidation JavaScript : pas temporel, polaires de routage, authentification, audit de code mort, champ `algo`, contrôle de cohérence GRIB et mise à jour des docs |
| 20 décembre 2026 | Choix Most recent / Most complete dans l’API et les dialogues Launch et TWA Route ; restauration de DESC, suppression de COMPETITORS et anciens paramètres, corrections de l’export YAML ; correction du temps entre waypoints, délai Nginx et gestion des erreurs HTTP JavaScript |
| 21 décembre 2026 | API 22 Grib Get, téléchargement direct en thread, vérification des horizons estimés, rectangle, suivi, publication contrôlée ; marges SweetAlert2 |
| 21 décembre 2026 | Interpolation GRIB par indices ; réduction de FlowP de 24 à 16 octets, estimations mémoire (API 5 et 22), benchmark et routage réel avant/après validés |
| 22 décembre 2026 | Bitmap terre/mer à résolution dynamique jusqu’à 30″, pas de 5/10 min, benchmarks et optimisation du démarrage VR (109,44 → 6,14 s) |
| 25 décembre 2026 | Unification Embarqué/Cloud : client commun, services YAML, capacités API 0, menus et polling conditionnels, adaptation Git/upload et proposition de redémarrage depuis le bureau |

*Les périodes historiques 2025 sont conservées pour mémoire, sans les présenter comme des nouveautés 2026. Les développements non confirmés sont signalés comme études ou travaux à vérifier.*

---

**RCube — Documentation technique évolutive**

*Dernière mise à jour : 25 décembre 2026.*
