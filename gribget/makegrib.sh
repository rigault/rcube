#!/usr/bin/env bash
set -euo pipefail

# ===== Paramètres ==============================================================
# Vent AVANT T1 (Nord -> u=0, v<0)
U0="${U0:-0}"
V0="${V0:--10}"

# Vent APRES/À PARTIR DE T1 (Ouest -> u>0, v=0)
U1="${U1:-10}"
V1="${V1:-0}"

# Pas de temps et durée totale
STEP_H="${STEP_H:-1}"      # heures
TOTAL_H="${TOTAL_H:-240}"  # heures, fin incluse à +TOTAL_H
T1_H="${T1_H:-36}"         # changement à +36h par défaut

# ---- Zone demandée ------------------------------------------------------------
# Latitudes 60N -> 0, Longitudes 60W -> 10E
LAT_FIRST="${LAT_FIRST:-60}"     # °N (premier point nord)
LAT_LAST="${LAT_LAST:-0}"        # °N (dernier point sud)
LON_FIRST="${LON_FIRST:--60}"    # ° (ouest négatif)
LON_LAST="${LON_LAST:-10}"       # ° (est positif)

# Résolution (degrés)
DI="${DI:-1}"   # incrément en i (lon)
DJ="${DJ:-1}"   # incrément en j (lat)

# Ni/Nj déduits automatiquement des bornes et incréments
calc_N () { # borne1, borne2, d  -> nombre de points (= |b1-b2|/d + 1)
  awk -v a="$1" -v b="$2" -v d="$3" 'BEGIN{print int(( (a>b?a-b:b-a) / d ) + 0.5) + 1 }'
}
NI="${NI:-$(calc_N "$LON_FIRST" "$LON_LAST" "$DI")}"
NJ="${NJ:-$(calc_N "$LAT_FIRST" "$LAT_LAST" "$DJ")}"
TOTPTS=$(( NI * NJ ))

# ==============================================================================

command -v grib_set >/dev/null || { echo "Erreur: 'grib_set' (ecCodes) introuvable."; exit 1; }

# --- T0 = synoptique UTC précédent (00/06/12/18)
H_NOW=$(date -u +%H); H6=$(( (10#$H_NOW/6)*6 ))
T0_EPOCH=$(date -u -d "$(date -u +%Y-%m-%d) ${H6}:00" +%s)
T1_EPOCH=$(( T0_EPOCH + T1_H*3600 ))
END_EPOCH=$(( T0_EPOCH + TOTAL_H*3600 ))
T0_ISO=$(date -u -d "@$T0_EPOCH" +%Y-%m-%dT%H:%M)
T1_ISO=$(date -u -d "@$T1_EPOCH" +%Y-%m-%dT%H:%M)
END_ISO=$(date -u -d "@$END_EPOCH" +%Y-%m-%dT%H:%M)
DATA_DATE=$(date -u -d "@$T0_EPOCH" +%Y%m%d)
DATA_TIME=$(date -u -d "@$T0_EPOCH" +%H%M)

OUT="../grib/SYN_$(date -u -d "@$T0_EPOCH" +%Y%m%d_%HZ)_$TOTAL_H.grb"

echo "T0 (UTC)   : $T0_ISO"
echo "T1 (UTC)   : $T1_ISO"
echo "Fin (UTC)  : $END_ISO"
echo "Pas        : ${STEP_H}h"
echo "Grille     : ${NI}x${NJ}  ${LAT_FIRST}:${LAT_LAST} / ${LON_FIRST}:${LON_LAST}  di=${DI} dj=${DJ}"
echo "Sortie     : $OUT"
rm -f "$OUT"

SAMPLE="/usr/share/eccodes/samples/GRIB2.tmpl"
[ -f "$SAMPLE" ] || SAMPLE="/usr/share/grib_api/samples/GRIB2.tmpl"
[ -f "$SAMPLE" ] || { echo "Sample GRIB2.tmpl introuvable."; exit 1; }


# Boucle étapes
step=0
while [ $step -le $TOTAL_H ]; do
  if [ $step -lt $T1_H ]; then
    U_VAL="$U0"; V_VAL="$V0"
  else
    U_VAL="$U1"; V_VAL="$V1"
  fi

  # U 10 m (10u / paramId=165)
  grib_set -r -s "editionNumber=2,gridType=regular_ll,Ni=${NI},Nj=${NJ},latitudeOfFirstGridPointInDegrees=${LAT_FIRST},longitudeOfFirstGridPointInDegrees=${LON_FIRST},latitudeOfLastGridPointInDegrees=${LAT_LAST},longitudeOfLastGridPointInDegrees=${LON_LAST},iDirectionIncrementInDegrees=${DI},jDirectionIncrementInDegrees=${DJ},bitmapPresent=0,packingType=grid_simple,bitsPerValue=16,discipline=0,parameterCategory=2,parameterNumber=2,dataDate=${DATA_DATE},dataTime=${DATA_TIME},typeOfLevel=heightAboveGround,level=10,stepType=instant,step=${step},shortName=10u" \
           -d "$U_VAL" \
           "$SAMPLE" "tmp_u_${step}.grb"

  # V 10 m (10v / paramId=166)
  grib_set -r -s "editionNumber=2,gridType=regular_ll,Ni=${NI},Nj=${NJ},latitudeOfFirstGridPointInDegrees=${LAT_FIRST},longitudeOfFirstGridPointInDegrees=${LON_FIRST},latitudeOfLastGridPointInDegrees=${LAT_LAST},longitudeOfLastGridPointInDegrees=${LON_LAST},iDirectionIncrementInDegrees=${DI},jDirectionIncrementInDegrees=${DJ},bitmapPresent=0,packingType=grid_simple,bitsPerValue=16,discipline=0,parameterCategory=2,parameterNumber=3,dataDate=${DATA_DATE},dataTime=${DATA_TIME},typeOfLevel=heightAboveGround,level=10,stepType=instant,step=${step},shortName=10v" \
           -d "$V_VAL" \
           "$SAMPLE" "tmp_v_${step}.grb"

  cat "tmp_u_${step}.grb" "tmp_v_${step}.grb" >> "$OUT"
  rm -f "tmp_u_${step}.grb" "tmp_v_${step}.grb"

  step=$(( step + STEP_H ))
done

echo "OK -> $OUT"

