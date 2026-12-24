
#!/bin/bash

export BOAT="48.725963,-33.317585"
export DEST="48.200765,-20.395603"

export PENALTY0=1800
export PENALTY1=120
export PENALTY2=120

export TWS=15
export ALGOS="1 2 7 8"
export ISOC=false

for step in 2400 3600 7200 10800; do
   for sectors in 360 720 1440 3600; do
      echo
      echo "===== Step=$step Sectors=$sectors ====="
      ./benchMarkConstWind.sh "$step" "$sectors" 1800 0
   done
done

