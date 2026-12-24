#!/bin/bash

for timeStep in 900 1800 3600 7200 10800; do
   for nSectors in 180 360 720 1440 2880 3600; do

      printf "\n=== TimeStep: %d min - Sectors: %d ===\n" \
         "$((timeStep / 60))" "$nSectors"

      ./benchmarkRouting.sh "$timeStep" "$nSectors"

   done
done
