# RCube — Simulation AIS, GPS et Track sous Linux

## Principe

`socat` crée deux ports série virtuels reliés entre eux. Les trames NMEA injectées dans `/tmp/ais-in` sont lues par `r3server` sur `/tmp/ais-out`. Aucun récepteur AIS physique n'est nécessaire.

## Préparation (une seule fois)

```bash
sudo apt install socat
```

Disposer du fichier `ais-test.txt` (version V2, avec positions, noms et dimensions des cinq navires fictifs).

Dans `par/routing.yaml`, remplacer la ligne du récepteur AIS physique par celle du port virtuel :

```yaml
NMEA:
  - [/dev/ttyACM0, 13]  # GPS réel, facultatif, 9600 bauds
  - [/tmp/ais-out, 15]  # AIS simulé, 38400 bauds
```

Les valeurs 13 et 15 correspondent aux constantes de vitesse Linux B9600 et B38400. Ne pas laisser simultanément la ligne AIS physique si elle n'est pas utilisée.

## Fenêtre 1 — Création des ports virtuels

```bash
socat -d -d PTY,raw,echo=0,link=/tmp/ais-in PTY,raw,echo=0,link=/tmp/ais-out
```

Laisser cette fenêtre ouverte. Il est normal que la commande reste en attente.

## Fenêtre 2 — Lancement du serveur RCube

Depuis le répertoire d'exécution de RCube :

```bash
./r3server 8080 par/routing.yaml
```

Arrêter au préalable une éventuelle ancienne instance utilisant le port 8080. Laisser le serveur tourner.

## Fenêtre 3 — Injection des trames AIS

Se placer dans le répertoire contenant `ais-test.txt`.

Injection unique :

```bash
cat ais-test.txt > /tmp/ais-in
```

Ou, de préférence, injection continue toutes les cinq secondes :

```bash
while true; do
   cat ais-test.txt > /tmp/ais-in
   sleep 5
done
```

Ne pas lancer un autre lecteur sur `/tmp/ais-out` pendant que RCube l'utilise.

## Fenêtre 4 — Vérification de l'API

```bash
curl -s http://localhost:8080 -d 'type=19' | python3 -m json.tool
```

Résultat attendu : `enabled: true`, `nTargets: 5`, `truncated: false`.

| MMSI | Nom | Dimensions (m) | Classe |
|---|---|---|---|
| 227000001 | OCEAN SPIRIT | 92 × 15 | A |
| 227000002 | ATLANTIC STAR | 185 × 28 | A |
| 227000003 | CARGO TEST | 70 × 12 | A |
| 227000004 | PENELOPE | 8 × 3 | B |
| 227000005 | ALBATROS | 11 × 4 | B |

Les injections successives actualisent les mêmes MMSI, sans créer de doublons.

## Fenêtre 5 — Navigateur

Dans `js/r3param.js`, vérifier les paramètres (exemple) :

```javascript
let apiUrl = "http://localhost:8080";
let aisActivated = true;
let aisTimer = 5;
```

Ouvrir `http://localhost:8080/` (si les fichiers statiques sont servis à cette adresse). Le mode LOCAL permet un test sans Internet, avec les ressources locales installées.

Afficher la zone de La Baule / Pornichet : trois cibles vertes (classe A), deux bleues (classe B), dont un cercle pour CARGO TEST. Cliquer sur une cible pour afficher ses informations. Dans la console JavaScript :

```javascript
aisDump ();
```

Aucun label permanent ni vecteur de déplacement.

## Test du vieillissement

Arrêter uniquement l'injection (Ctrl+C dans la fenêtre 3), en laissant socat et le serveur actifs.

- Après plus de 60 secondes : les cibles deviennent grises.
- Après plus de 600 secondes : elles ne sont plus envoyées dans le JSON et disparaissent de la carte.
- Relancer l'injection : les cinq cibles réapparaissent.

Les délais d'affichage dépendent également de la période d'interrogation du client.

## Simulation GPS et risques de collision (28 novembre 2026)

Pour ce test, désactiver les entrées GPS et AIS physiques dans `par/routing.yaml` et conserver uniquement `NMEA: - [/tmp/ais-out, 15]` (sous forme de liste YAML sur deux lignes). Ne jamais injecter ces données fictives dans un système utilisé pour naviguer. Activer `gpsActivated` et `aisActivated` dans le client. Garder les fenêtres 1 et 2 comme précédemment.

Dans la fenêtre 3, remplacer la boucle AIS seule par cette boucle (aucun script Python nécessaire) :

```bash
while true; do
   printf '%s\r\n' '$GPRMC,120000.00,A,4713.8000,N,00221.8524,W,5.0,270.0,281126,,,A*42'
   cat ais-test.txt
   sleep 1
done > /tmp/ais-in
```

La trame RMC fixe notre bateau à 5 nœuds, COG 270°. Les positions restent fixes ; le TCPA ne décroît donc pas naturellement. Pour changer de scénario, arrêter la boucle puis remplacer uniquement la trame GPS.

| Scénario pour ATLANTIC STAR | CPA approximatif (NM) | TCPA approximatif (s) | risk |
|---|---:|---:|---:|
| Face à face | 0 | 300 | 2 |
| Surveillance | 0,4 | 1200 | 1 |
| Croisement | 1 | 600 | 0 |

Trame rouge (déjà utilisée avec succès : ATLANTIC STAR et PENELOPE clignotent) :

```text
$GPRMC,120000.00,A,4713.8000,N,00221.8524,W,5.0,270.0,281126,,,A*42
```

Trame orange (test réussi : ATLANTIC STAR seul, halo orange) :

```text
$GPRMC,120000.00,A,4714.2000,N,00215.4091,W,5.0,270.0,281126,,,A*4F
```

Trame sans alerte pour ATLANTIC STAR (à tester ; les autres cibles peuvent déclencher une alerte) :

```text
$GPRMC,120000.00,A,4714.8000,N,00219.7042,W,5.0,270.0,281126,,,A*44
```

Dans la fenêtre 4, contrôler les données :

```bash
curl -s http://localhost:8080/ -d 'type=18' | jq .
curl -s http://localhost:8080/ -d 'type=19' |
   jq '.targets[] | {name, distance, cpa, tcpa, risk, collisionValid}'
```

Installer `jq` si nécessaire (`sudo apt install jq`). Dans la fenêtre 5, vérifier le symbole GPS bleu orienté vers l’ouest, les halos AIS et `aisDump()` (distance et CPA en NM, TCPA en minutes). Les valeurs attendues sont approximatives et dépendent de l’âge des positions.

Test complémentaire à effectuer : supprimer la ligne `printf` de la boucle, laisser les trames AIS circuler. Après expiration du GPS (5 s puis rafraîchissement client), les cibles doivent rester visibles, les halos disparaître et le risque devenir Unknown (-1). Vérifier également le retour des alertes en réinjectant le GPS.


## Simulation des traces GPS — Track (29 novembre 2026)

Utiliser les fenêtres 1 et 2 précédentes, avec uniquement le port NMEA virtuel. Configuration YAML :

```yaml
NMEA:
  - [/tmp/ais-out, 15]
TRACK_DIR: track/
TRACK_INTERVAL: 2
```

L'intervalle de 2 secondes est réservé au test rapide ; rétablir 10 secondes ensuite. Ne pas utiliser ce simulateur en navigation réelle. Arrêter toute autre injection sur le même port.

### Fenêtre 3 — GPS dynamique ou immobile

```bash
python3 -u - <<'PY' > /tmp/ais-in
import time

speed = 5.0  # knots; use 0.0 for stationary test
stationary_seconds = 0  # set to 60 to test departure after a stop
lat = 15.0   # minutes north of 47 degrees
i = 0
while True:
    sog = 0.0 if i < stationary_seconds else speed
    now = time.gmtime()
    utc = time.strftime("%H%M%S", now)
    date = time.strftime("%d%m%y", now)
    msg = f"GPRMC,{utc}.00,A,47{lat:07.4f},N,00222.0000,W,{sog:.1f},0.0,{date},,,A"
    checksum = 0
    for c in msg:
        checksum ^= ord(c)
    print(f"${msg}*{checksum:02X}\r", flush=True)
    lat += sog / 3600
    i += 1
    time.sleep(1)
PY
```

Pour tester à quai, mettre `speed = 0.0` avant le lancement. La date UTC et le checksum sont recalculés à chaque trame.

### Fenêtre 4 — Contrôle API

```bash
curl -s http://localhost:8080/ -d 'type=18' | jq .
curl -s http://localhost:8080/ -d 'type=20&action=start&file=test_track.csv' | jq .
curl -s http://localhost:8080/ -d 'type=20&action=status' | jq .
curl -s http://localhost:8080/ -d 'type=20&action=points&file=test_track.csv&from=0' | jq .
curl -s http://localhost:8080/ -d 'type=20&action=pause' | jq .
curl -s http://localhost:8080/ -d 'type=20&action=resume' | jq .
curl -s http://localhost:8080/ -d 'type=20&action=stop' | jq .
curl -s http://localhost:8080/ -d 'type=6&dir=track' | jq .
```

Espacer les commandes pour laisser le temps d'enregistrer des points. Choisir un nom inédit si le fichier existe. Observer le CSV avec `tail -f track/test_track.csv` depuis le répertoire de travail du serveur.

### Fenêtre 5 — Navigateur et tests

Ouvrir le menu Track. Les commandes du tableau de bord peuvent remplacer les commandes curl.

| Test | Résultat attendu |
|---|---|
| GPS mobile à 5 kn | Trace orange, points et distance croissants |
| Pause / Resume | Aucun point pendant la pause, nouveau segment à la reprise |
| Fermeture puis réouverture du navigateur | Enregistrement autonome, récupération de la trace active |
| Redémarrage serveur en cours d'enregistrement | Récupération via `.active`, nouveau segment |
| Stop puis reprise du fichier | Conservation des points, nouveau segment |
| Masquage, affichage, renommage, suppression | Vérifier sur des fichiers de test inactifs |
| GPS fixe avec filtre 5 m | Premier point enregistré, puis compteur et distance stables |
| GPS à 0,5 kn avec filtre 5 m | Enregistrement environ toutes les 20 secondes |
| Perte GPS puis retour | Nouveau segment après un trou de réception, mais pas après une simple immobilité |

Pour tester la continuité après immobilité, mettre `stationary_seconds = 60` et `speed = 5.0` avant de lancer le script, sans couper les trames ni réinitialiser la latitude. Le numéro de segment doit rester identique. Le filtrage à 5 m reste à valider après intégration. Avec un GPS réel, le bruit peut dépasser 5 m : contrôler le compteur et la distance fictive après une nuit à quai.

Arrêter la trace de test et restaurer `TRACK_INTERVAL: 10` (ou sa valeur initiale) avant le retour au matériel réel.

## Fin du test et retour au récepteur réel

Arrêter l'injection, puis le serveur, puis socat (Ctrl+C dans leurs fenêtres respectives).

Rétablir la configuration matérielle :

```yaml
NMEA:
  - [/dev/ttyACM0, 13]
  - [/dev/ttyUSB0, 15]
```

Vérifier les noms réels des périphériques et les droits d'accès avant de relancer le serveur.

**Note :** la simulation valide le décodage et l'affichage AIS, mais pas la réception radio ni l'antenne du Matsutec AR-10.
