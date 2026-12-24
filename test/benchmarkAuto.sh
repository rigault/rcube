#!/bin/bash
# Rcube benchmark: nominal step distance d (NM), resolution ratio K.
set -u
export LC_ALL=C
URL=${URL:-http://localhost:8080}
GRIB=${GRIB:-grib/GFS_20261215_12Z_384.grb2}
EPOCH_START=${EPOCH_START:-1797336000}
POLAR=${POLAR:-pol/first260.pol}
V=${V:-5}
DISTANCES=${DISTANCES:-300}
D_VALUES=${D_VALUES:-1.25 2.5 5 10 15}
K_VALUES=${K_VALUES:-0.5 1 2 3 4 6 8}
ALGOS=${ALGOS:-1 2 7 8}
REVERSE=${REVERSE:-0}
case "$REVERSE" in 0|1) ;; *) echo "REVERSE must be 0 or 1" >&2; exit 1;; esac
OUT=${OUT:-results/auto_$(date -u +%Y%m%dT%H%M%SZ)_$$}
for cmd in curl jq awk; do command -v "$cmd" >/dev/null || { echo "Missing $cmd" >&2; exit 1; }; done
mkdir -p "$OUT" || exit 1
CSV="$OUT/results.csv"
printf '%s\n' 'D_nm,V_kn,d_requested_nm,K_requested,algo,timeStep_s,d_effective_nm,nSectors,K_effective,status,duration_s,dist_nm,reached,calc_s,remain_nm' > "$CSV"
printf '%s\n' "URL=$URL" "GRIB=$GRIB" "EPOCH_START=$EPOCH_START" "POLAR=$POLAR" "V=$V" "DISTANCES=$DISTANCES" "D_VALUES=$D_VALUES" "K_VALUES=$K_VALUES" "ALGOS=$ALGOS" "REVERSE=$REVERSE" > "$OUT/config.txt"
for D in $DISTANCES; do
  lat=$(awk -v D="$D" 'BEGIN {printf "%.8f",15+D/60}')
  if [[ $REVERSE == 1 ]]; then startLat=$lat; endLat=15; else startLat=15; endLat=$lat; fi
  for d in $D_VALUES; do
    step=$(awk -v d="$d" -v v="$V" 'BEGIN {printf "%d",3600*d/v+0.5}')
    de=$(awk -v t="$step" -v v="$V" 'BEGIN {printf "%.8f",v*t/3600}')
    for K in $K_VALUES; do
      for algo in $ALGOS; do
        case $algo in 1|2) factor=6.283185307179586;; 7|8) factor=2;; *) echo "Invalid algo $algo" >&2; exit 1;; esac
        n=$(awk -v f="$factor" -v D="$D" -v k="$K" -v d="$de" 'BEGIN {x=f*D*k/d; i=int(x); print i+(x-i>1e-8)}')
        ke=$(awk -v n="$n" -v d="$de" -v f="$factor" -v D="$D" 'BEGIN {printf "%.6f",n*d/(f*D)}')
        prefix="$D,$V,$d,$K,$algo,$step,$de,$n,$ke"
        status=ok
        if (( step < 900 )); then status=skip_step; elif (( n > 3600 || n < 1 )); then status=skip_sectors; fi
        if [[ $status != ok ]]; then echo "$prefix,$status,,,,," >> "$CSV"; continue; fi
        req="type=1&boat=pistacheI,$startLat,-40;&waypoints=$endLat,-40&timeStep=$step&epochStart=$EPOCH_START"
        req+="&polar=$POLAR&wavePolar=wavepol/polwave.csv&forbid=false&isoc=false&isodesc=false&withWaves=false&withCurrent=false"
        req+="&xWind=1&maxWind=100&penalty0=0&penalty1=0&penalty2=0&motorSpeed=2&threshold=0&dayEfficiency=1&nightEfficiency=1"
        req+="&initialAmure=0&staminaVR=100&VR=false&alphaVR=1&cogStep=1&cogRange=80&nSectors=$n&constWindTws=0&constWindTwd=0&constWave=0&constCurrentS=0&constCurrentD=0&grib=$GRIB&algo=$algo"
        file="$OUT/D${D}_d${d}_K${K}_a${algo}.json"
        if ! curl -sS --fail-with-body --connect-timeout 10 --max-time 600 --data "$req" "$URL" > "$file"; then status=http_error; values=",,,,"
        elif ! values=$(jq -er '.pistacheI | [.duration,.totDist,.destinationReached,.calculationTime,.distToDest] | select(all(.[]; . != null)) | @csv' "$file"); then status=invalid_response; values=",,,,"
        elif [[ $(jq -r '.pistacheI.destinationReached' "$file") != true ]]; then status=unreached; fi
        echo "$prefix,$status,$values" >> "$CSV"
        printf 'D=%s d=%s K=%s algo=%s step=%s N=%s %s %s\n' "$D" "$d" "$K" "$algo" "$step" "$n" "$status" "$values"
      done
    done
  done
done
printf 'Results: %s\n' "$CSV"
