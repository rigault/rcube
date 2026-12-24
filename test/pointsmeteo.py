
#!/usr/bin/env python3
"""Compare wind values from RCube API with Windy."""

import csv
import json
import sys
from datetime import datetime
from zoneinfo import ZoneInfo
from urllib.parse import urlencode
from urllib.request import Request, urlopen
from coordinates import latToStr, strToLat, lonToStr, strToLon

# ============================================================
# PARAMETRES
# ============================================================

URL = "https://rcube.ddns.net/post-api/"

DEPART = "2026-11-25 14:00"  # Heure locale française
N = 10                       # Nombre d'heures

POINTS = [
    (strToLat('''45°30'00"N'''), strToLon('''15°30'W''')),
    (41.24, -16.00),
    (42.00, -15.00),
    (43.00, -14.00),
]

MODEL = "GFS"
VR = True
ALPHA_VR = 0.5

# ============================================================
# API
# ============================================================

def get_meteo(lat, lon, epoch_start):
    """Request hourly wind values for one coordinate."""

    params = {
        "type": 2,
        "boat": f"bidon,{lat},{lon}",
        "model": MODEL,
        "VR": str(VR).lower(),
        "alphaVR": ALPHA_VR,
        "n": N,
        "epochStart": epoch_start,
    }
    paramLine = "&".join(
       f"{key}={value}" for key, value in params.items()
    ).encode("utf-8")
    print(paramLine.decode(), file=sys.stderr)
    request = Request(
        URL,
        data=paramLine,
        method="POST",
    )

    with urlopen(request, timeout=60) as response:
        result = json.load(response)

    if "_Error" in result:
        raise RuntimeError(result["_Error"])

    return result


# ============================================================
# MAIN
# ============================================================

def main():

    # Conversion de l'heure française en epoch Unix
    start = datetime.strptime(DEPART, "%Y-%m-%d %H:%M")
    start = start.replace(tzinfo=ZoneInfo("Europe/Paris"))
    epoch_start = int(start.timestamp())

    results = []

    for lat, lon in POINTS:
        print(f"Request: {lat}, {lon}", file=sys.stderr)

        result = get_meteo(lat, lon, epoch_start)
        results.append(result)

    # Metadata
    first = results[0]

    print(f"# Start: {DEPART}")
    print(f"# VR: {str(VR).lower()}")
    print(f"# alphaVR: {ALPHA_VR}")
    print(f"# grib: {first.get('grib', '')}")
    print(f"# gribVRold: {first.get('gribVRold', '')}")
    print()

    # CSV table
    writer = csv.writer(sys.stdout, delimiter=";")

    writer.writerow(
        ["Lat", "Lon"] + [f"H+{h}" for h in range(N)]
    )

    for (lat, lon), result in zip(POINTS, results):

        row = [lat, lon]
        meteo = result["meteoArray"]

        for h in range(N):
            if h < len(meteo):
                values = meteo[h]

                # meteoArray:
                # [u, v, g, w, ucurr, vcurr, twd, tws]
                twd = values[6] % 360
                tws = values[7]
                row.append(f"{twd:.1f}, {tws:.1f}")
            else:
                row.append("")

        writer.writerow(row)


if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print(f"Error: {exc}", file=sys.stderr)
        sys.exit(1)

