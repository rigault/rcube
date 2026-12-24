
#!/bin/bash

URL="http://localhost:8080"
#URL="https://rcube.ddns.net/post-api/"

# Command line parameters
TIME_STEP=${1:-3600}
N_SECTORS=${2:-1440}
PENALTY=${3:-1200}
TWD=${4:-0}

# Optional environment parameters
BOAT=${BOAT:-"40.319195,-20.219822"}
DEST=${DEST:-"48.200765,-20.395603"}

TWS=${TWS:-15}
EPOCH_START=${EPOCH_START:-1797357720}

PENALTY0=${PENALTY0:-$PENALTY}
PENALTY1=${PENALTY1:-$PENALTY}
PENALTY2=${PENALTY2:-0}

ALGOS=${ALGOS:-"1 2 3 4 7 8"}
ISOC=${ISOC:-false}
SCENARIO=${SCENARIO:-default}

# Check time step compatibility with penalties
MAX_PENALTY=$(( PENALTY0 > PENALTY1 ? PENALTY0 : PENALTY1 ))
MAX_PENALTY=$(( MAX_PENALTY + PENALTY2 ))

if (( TIME_STEP < 900 || TIME_STEP <= MAX_PENALTY )); then
   echo "Invalid timeStep: $TIME_STEP s (max penalty: $MAX_PENALTY s)" >&2
   exit 1
fi

# Build API request
REQUEST="type=1&boat=pistacheI,$BOAT;&waypoints=$DEST"
REQUEST+="&timeStep=$TIME_STEP&epochStart=$EPOCH_START"
REQUEST+="&polar=pol/first260.pol&wavePolar=wavepol/polwave.csv"
REQUEST+="&forbid=false&isoc=$ISOC&isodesc=false"
REQUEST+="&withWaves=false&withCurrent=false&xWind=1&maxWind=100"
REQUEST+="&penalty0=$PENALTY0&penalty1=$PENALTY1&penalty2=$PENALTY2"
REQUEST+="&motorSpeed=2&threshold=0&dayEfficiency=1&nightEfficiency=1"
REQUEST+="&initialAmure=0&staminaVR=100&VR=false&alphaVR=0.53"
REQUEST+="&cogStep=1&cogRange=80&nSectors=$N_SECTORS"
REQUEST+="&constWindTws=$TWS&constWindTwd=$TWD"
REQUEST+="&constWave=0&constCurrentS=0&constCurrentD=0&model=GFS"

echo "$REQUEST"
echo

# Output directory
OUTPUT_DIR="results/${SCENARIO}/${TIME_STEP}_${N_SECTORS}_p${PENALTY0}-${PENALTY1}-${PENALTY2}_tws${TWS}_twd${TWD}"

mkdir -p "$OUTPUT_DIR" || exit 1

# Save request and initialize CSV
echo "$REQUEST" > "$OUTPUT_DIR/request.txt"

CSV="$OUTPUT_DIR/results.csv"

echo "algo,timeStep_s,nSectors,tws,twd,penalty0,penalty1,penalty2,duration_s,dist_nm,reached,calc_s,remain_nm,nAmureChange" > "$CSV"

# Display header
printf "%-5s %-18s %10s %10s %12s %10s %8s\n" \
   "Algo" "Duration" "Dist (NM)" "Reached" \
   "Calc (s)" "Remain NM" "Amures"

# Run algorithms
for algo in $ALGOS; do

   if ! response=$(curl -fsS --data "$REQUEST&algo=$algo" "$URL"); then
      echo "Algo $algo: HTTP request failed" >&2
      continue
   fi

   # Save complete JSON response
   printf '%s\n' "$response" > "$OUTPUT_DIR/algo${algo}.json"

   # Extract results
   if ! values=$(jq -er '
      .pistacheI
      | [.duration, .totDist, .destinationReached,
         .calculationTime, .distToDest, .nAmureChange]
      | select(all(.[]; . != null))
      | @tsv
   ' <<< "$response"); then
      echo "Algo $algo: invalid response" >&2
      jq -r '._Error // empty' <<< "$response"
      continue
   fi

   read -r duration dist reached calc remaining amures <<< "$values"

   # Save CSV results
   echo "$algo,$TIME_STEP,$N_SECTORS,$TWS,$TWD,$PENALTY0,$PENALTY1,$PENALTY2,$duration,$dist,$reached,$calc,$remaining,$amures" >> "$CSV"

   # Format duration
   duration=${duration%.*}

   days=$((duration / 86400))
   hours=$((duration % 86400 / 3600))
   minutes=$((duration % 3600 / 60))
   seconds=$((duration % 60))

   printf -v elapsed "%dd %02d:%02d:%02d" \
      "$days" "$hours" "$minutes" "$seconds"

   # Display results
   printf "%-5d %-18s %10s %10s %12s %10s %8s\n" \
      "$algo" "$elapsed" "$dist" "$reached" \
      "$calc" "$remaining" "$amures"

done

