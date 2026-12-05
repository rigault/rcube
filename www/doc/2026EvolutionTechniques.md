# RCube — Journal des évolutions techniques 2026

**Moteur de routage C · Acquisition GRIB · API HTTP · Client Web · GPS/AIS · Outils Python**

*Version enrichie à partir des échanges de développement retrouvés jusqu'au 4 décembre 2026.*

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

Introduction d'un tableau de meilleures VMG dans la réponse de consultation des polaires.

Objectif : mettre les résultats de calcul de VMG à disposition du moteur et du client.

---

## 8. Nouvelles stratégies de routage

### 8.1 Routage VMG

Introduction dans `engine` d'une stratégie de recherche de route fondée sur la meilleure VMG, en complément du calcul de direction directe.

### 8.2 Routage mixte

Ajout d'une stratégie combinant le fonctionnement normal et la recherche de meilleure VMG.

| Option | Stratégie |
|---|---|
| Normale | Routage classique |
| `opt=3` | Routage basé sur la meilleure VMG |
| `opt=5` | Routage mixte normal / meilleure VMG |

### 8.3 Adaptation du client Web

- Ajout des nouvelles options dans le lancement de route.
- Transmission de l'option sélectionnée au serveur.
- Prise en compte des résultats par l'interface.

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
| API `type=4` | Tableau des meilleures VMG |
| `findWindGrib` | Gestion de deux générations GFS et de leur mélange |
| Serveur C | Nouveaux paramètres, JSON enrichi, contrôles HTTP et autorisations |
| `r3util.c` / `common.c` | Confinement des chemins et validation des paramètres |
| `r3util.js` / `r3param.js` | Authentification centralisée, retrait des identifiants en dur |
| `simplemeteo.py` | Consultation météo ponctuelle |
| `pointsmeteo.py` | Export CSV |
| Client Web | Compare Wind, consultation météo ponctuelle |
| Client Web VR | Lancement VR et estimation de `alphaVR` |
| Polaires | Fusion `bestVmg` / `bestVmgBack` |
| `engine` | Routage VMG et mixte |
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
| Documentation technique | Mise à jour serveur/client et création de `Simulation_AIS.md` |

---

## 14. Points restant à documenter

### Modèles météorologiques

- Algorithme exact du mélange GFS en mode VR.
- Méthode d'estimation de `alphaVR`.
- Gestion des cycles GFS manquants.
- Règles de disponibilité des données RTOFS.

### API

- Description exhaustive des paramètres `type=2`.
- Structure JSON complète de `type=4`.
- Format et unités des valeurs météorologiques.
- Gestion des erreurs et des paramètres invalides.

### Routage

- Détail du calcul de meilleure VMG.
- Critères de sélection des stratégies normale, VMG et mixte.
- Comparaison des performances des différents modes.

### Infrastructure

- Statut définitif du portage iOS.
- Statut de l'export binaire des grilles GRIB.
- État des optimisations mémoire pour les très gros GRIB.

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

*Les périodes historiques 2025 sont conservées pour mémoire, sans les présenter comme des nouveautés 2026. Les développements non confirmés sont signalés comme études ou travaux à vérifier.*

---

**RCube — Documentation technique évolutive**

*Dernière mise à jour : 4 décembre 2026.*
