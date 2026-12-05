#!/usr/bin/env python3
"""Synchronize recent RCube GRIB files over HTTPS."""

import argparse
import fcntl
import json
import os
from pathlib import Path
import re
import sys
import tempfile
from urllib.request import Request, urlopen
from urllib.parse import urlencode, quote

SERVER = 'https://rcube.ddns.net'
MODELS = {'grib': ('GFS', 'ARPEGE', 'ECMWF'), 'currentgrib': ('RTOFS',)}
PATTERN = re.compile(r'(GFS|ARPEGE|ECMWF|RTOFS)_(\d{8})_(\d{2})Z_(\d+)\.grb2?')
TIMEOUT = 30


def key(name):
    """Return model, run and forecast horizon from a GRIB filename."""
    m = PATTERN.fullmatch(name)
    return (m[1], m[2], m[3], int(m[4])) if m else None


def inventory(directory):
    """Read the remote directory using RCube request 6."""
    request = Request(SERVER + '/post-api/', data=urlencode(
        {'type': 6, 'dir': directory}).encode())
    with urlopen(request, timeout=TIMEOUT) as response:
        rows = json.load(response)
    if not isinstance(rows, list):
        raise ValueError('Invalid remote inventory')
    return {name: (size, date) for name, size, date in rows
            if isinstance(name, str) and key(name)
            and type(size) is int and size > 0}


def valid_grib(path):
    """Check GRIB1/2 message boundaries, lengths and end markers."""
    size = path.stat().st_size
    with path.open('rb') as f:
        pos = 0
        while pos < size:
            f.seek(pos)
            header = f.read(16)
            if len(header) < 8 or header[:4] != b'GRIB':
                return False
            if header[7] == 1:
                length = int.from_bytes(header[4:7], 'big')
                if length < 12:
                    return False
            elif header[7] == 2 and len(header) == 16:
                length = int.from_bytes(header[8:16], 'big')
                if length < 20:
                    return False
            else:
                return False
            if pos + length > size:
                return False
            f.seek(pos + length - 4)
            if f.read(4) != b'7777':
                return False
            pos += length
    return size > 0 and pos == size


def download(directory, name, metadata, destination):
    """Download, validate and atomically publish a GRIB file."""
    size, _ = metadata
    url = f'{SERVER}/files/{directory}/{quote(name)}'
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(dir=destination.parent,
                prefix='.' + name + '.', suffix='.part', delete=False) as out:
            temporary = Path(out.name)
            with urlopen(url, timeout=TIMEOUT) as response:
                received = 0
                while chunk := response.read(1024 * 1024):
                    received += len(chunk)
                    if received > size:
                        raise ValueError('Remote file larger than expected')
                    out.write(chunk)
            out.flush()
            os.fsync(out.fileno())
        if received != size or not valid_grib(temporary):
            raise ValueError('Invalid or incomplete GRIB')
        if inventory(directory).get(name) != metadata:
            raise ValueError('Remote file changed during download; retry later')
        os.replace(temporary, destination)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def synchronize(args):
    """Select and synchronize the latest file for each requested model."""
    results = []
    for directory, models in MODELS.items():
        models = [m for m in models if not args.model or m == args.model]
        if not models:
            continue
        try:
            remote = inventory(directory)
        except Exception as exc:
            results.extend(dict(model=m, status='error', error=str(exc)) for m in models)
            continue
        folder = args.wd / directory
        for model in models:
            result = dict(model=model, status='error', size=0)
            try:
                candidates = [n for n in remote if key(n)[0] == model]
                if not candidates:
                    raise ValueError('No remote GRIB available')
                name = max(candidates, key=lambda n: (key(n)[1:], remote[n][0], n))
                size = remote[name][0]
                result.update(file=name, size=size)
                destination = folder / name
                newer = [p for p in folder.iterdir() if p.is_file() and not p.is_symlink()
                         and key(p.name) and key(p.name)[0] == model
                         and key(p.name)[1:] > key(name)[1:] and valid_grib(p)] if folder.exists() else []
                if newer:
                    result.update(status='local_newer', local=max(newer, key=lambda p: key(p.name)[1:]).name)
                elif destination.is_file() and not destination.is_symlink() and destination.stat().st_size == size and valid_grib(destination):
                    result['status'] = 'present'
                elif args.check:
                    result['status'] = 'available'
                else:
                    folder.mkdir(parents=True, exist_ok=True)
                    if not args.json:
                        print(f'Downloading {name} ({size / 1e6:.2f} MB)...', flush=True)
                    download(directory, name, remote[name], destination)
                    result['status'] = 'downloaded'
            except Exception as exc:
                result.update(status='error', error=str(exc))
            results.append(result)
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('wd', type=Path, help='RCube working directory')
    parser.add_argument('--check', action='store_true', help='Check without downloading')
    parser.add_argument('--model', choices=sum(MODELS.values(), ()))
    parser.add_argument('--json', action='store_true', help='JSON output')
    args = parser.parse_args()
    try:
        if not args.wd.is_dir():
            raise ValueError('Working directory does not exist')
        with (args.wd / '.gribsync.lock').open('a') as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            results = synchronize(args)
    except Exception as exc:
        results = [dict(status='error', error=str(exc))]
    total = sum(r.get('size', 0) for r in results if r['status'] == 'downloaded')
    pending = sum(r.get('size', 0) for r in results if r['status'] == 'available')
    errors = sum(r['status'] == 'error' for r in results)
    if args.json:
        print(json.dumps(dict(results=results, downloadedBytes=total,
                              availableBytes=pending, errors=errors), indent=2))
    else:
        for r in results:
            print(f"{r.get('model', 'Sync'):7} {r.get('file', ''):35} {r['status']} {r.get('error', r.get('local', ''))}")
        print(f'Downloaded: {total / 1e6:.2f} MB; available: {pending / 1e6:.2f} MB; errors: {errors}')
    return int(errors > 0)


if __name__ == '__main__':
    sys.exit(main())
