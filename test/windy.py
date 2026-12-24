import json
from urllib.request import Request, urlopen

WINDY_KEY = "C2A8tBkbZ9LmTk3JEfj7jSTmmxEYG53q"

def getWindy(lat, lon):
    payload = {
        "lat": lat,
        "lon": lon,
        "model": "gfs",
        "parameters": ["wind"],
        "levels": ["surface"],
        "key": WINDY_KEY
    }

    request = Request(
        "https://api.windy.com/api/point-forecast/v2",
        data=json.dumps(payload).encode("utf-8"),
        headers={"Content-Type": "application/json"},
        method="POST"
    )

    with urlopen(request, timeout=30) as response:
        return json.load(response)


data = getWindy(41.24, -16.0)

for t, u, v in zip(
    data["ts"],
    data["wind_u-surface"],
    data["wind_v-surface"]
):
    print(t, u, v)
