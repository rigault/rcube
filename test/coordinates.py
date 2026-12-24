import re

def _toDMS(value, positive, negative):
    direction = positive if value >= 0 else negative
    totalSeconds = round(abs(value) * 3600)

    degrees, remainder = divmod(totalSeconds, 3600)
    minutes, seconds = divmod(remainder, 60)

    return f'{degrees}°{minutes:02d}\'{seconds:02d}"{direction}'


def _fromDMS(value, positive, negative):
    pattern = r"""^\s*(\d+)°(\d{1,2})'?(\d{1,2})?"?([NSEW])\s*$"""
    match = re.fullmatch(pattern, value.strip().upper())

    if not match:
        raise ValueError(f"Coordonnée invalide : {value}")

    degrees = int(match.group(1))
    minutes = int(match.group(2))
    seconds = int(match.group(3) or 0)
    direction = match.group(4)

    if direction not in (positive, negative):
        raise ValueError(f"Orientation invalide : {direction}")

    if minutes >= 60 or seconds >= 60:
        raise ValueError(f"Minutes ou secondes invalides : {value}")

    result = degrees + minutes / 60 + seconds / 3600
    return result if direction == positive else -result

def latToStr(lat):
    if not -90 <= lat <= 90:
        raise ValueError("Latitude hors limites")
    return _toDMS(lat, "N", "S")


def strToLat(value):
    lat = _fromDMS(value, "N", "S")
    if not -90 <= lat <= 90:
        raise ValueError("Latitude hors limites")
    return lat


def lonToStr(lon):
    if not -180 <= lon <= 180:
        raise ValueError("Longitude hors limites")
    return _toDMS(lon, "E", "W")


def strToLon(value):
    lon = _fromDMS(value, "E", "W")
    if not -180 <= lon <= 180:
        raise ValueError("Longitude hors limites")
    return lon
