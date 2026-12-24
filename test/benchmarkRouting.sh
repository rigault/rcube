#!/bin/bash

URL="http://localhost:8080"
#URL="https://rcube.ddns.net/post-api/"
TIME_STEP=${1:-900}
N_SECTORS=${2:-360}

REQUEST="type=1"
REQUEST+="&boat=pistacheI,30,-40;"
REQUEST+="&waypoints=35,-40"
REQUEST+="&timeStep=$TIME_STEP&epochStart=1797120000"
REQUEST+="&polar=pol/first260.pol&wavePolar=wavepol/polwave.csv"
REQUEST+="&forbid=false&isoc=false&isodesc=false"
REQUEST+="&withWaves=false&withCurrent=false"
REQUEST+="&xWind=1&maxWind=100"
REQUEST+="&penalty0=0&penalty1=0&penalty2=0"
REQUEST+="&motorSpeed=2&threshold=0"                # no motor
REQUEST+="&dayEfficiency=1&nightEfficiency=1"
REQUEST+="&initialAmure=0&staminaVR=100&VR=false&alphaVR=1"
REQUEST+="&cogStep=1&cogRange=80"
REQUEST+="&nSectors=$N_SECTORS"
REQUEST+="&constWindTws=0&constWindTwd=0&constWave=0"
REQUEST+="&constCurrentS=0&constCurrentD=0"
REQUEST+="&grib=grib/SYN_20261213_00Z_240.grb"

echo $REQUEST
echo

printf "%-5s %-18s %10s %10s %12s %10s\n" \
   "Algo" "Duration" "Dist (NM)" "Reached" "Calc (s)" "Remain NM"

OUTPUT_DIR="results/${TIME_STEP}_${N_SECTORS}"
mkdir -p "$OUTPUT_DIR"


# for algo in {1..8}; do
for algo in 1 2 7 8; do
   if ! response=$(curl -fsS --data "$REQUEST&algo=$algo" "$URL"); then
      echo "Algo $algo: HTTP request failed" >&2
      continue
   fi

   if ! values=$(jq -er '
      .pistacheI
      | [.duration, .totDist, .destinationReached,
         .calculationTime, .distToDest]
      | select(all(.[]; . != null))
      | @tsv
   ' <<< "$response"); then
      echo "Algo $algo: invalid response" >&2
      continue
   fi

   read -r duration dist reached calc remaining <<< "$values"

   duration=${duration%.*}

   days=$((duration / 86400))
   hours=$((duration % 86400 / 3600))
   minutes=$((duration % 3600 / 60))
   seconds=$((duration % 60))

   printf -v elapsed "%dd %02d:%02d:%02d" \
      "$days" "$hours" "$minutes" "$seconds"

   printf "%-5d %-18s %10s %10s %12s %10s\n" \
      "$algo" "$elapsed" "$dist" "$reached" "$calc" "$remaining"

   printf '%s\n' "$response" > "$OUTPUT_DIR/algo${algo}.json"

done
