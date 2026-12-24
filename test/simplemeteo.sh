#!/bin/bash
#Compare wind values from RCube API with Windy
URL="https://rcube.ddns.net/post-api/"
DEPART="2026-12-13 14:00"  # Heure locale française
N=1                        # Nombre d'heures
LAT="45°30'30\""
LON="15°30'W"
MODEL="GFS"
VR=true
ALPHA_VR=0.5

epochStart=$(date -d "$DEPART" +%s)
echo "epochStart = $epochStart"
result=$(curl -s $URL -d "type=2&boat=bidon,$LAT,$LON&n=$N&VR=$VR&alphaVR=$ALPHA_VR&model=$MODEL&epochStart=$epochStart")
echo -n Twd, Tws:" " 
echo $result
echo $result | jq | tail -n 5 | head -n 2 | tr -d ' \n' | sed "s/,/, /"
echo


