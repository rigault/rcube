#!/usr/bin/env python3
"""Compare two RCube GRIB reader executables on a real file (no dependencies)."""
import argparse
import array
import math
from pathlib import Path
import subprocess
import sys
import tempfile

def execute(exe, flow, source, output):
    p = subprocess.run([str(Path(exe).resolve()), flow, source, str(output)],
                       text=True, capture_output=True)
    if p.stderr:
        print(p.stderr.rstrip(), file=sys.stderr)
    print(p.stdout.rstrip())
    p.check_returncode()
    return dict(line.split("=", 1) for line in p.stdout.splitlines()
                if line.partition("=")[0] in ("grid", "steps", "cycle", "fields"))

def compare(a, b, atol):
    count = [0]*4
    nbad = [0]*4
    nonfinite = [0]*4
    maxerr = [0.0]*4
    sums = [0.0]*4
    if a.stat().st_size != b.stat().st_size or a.stat().st_size % 16:
        raise ValueError("different or invalid binary array sizes")
    with a.open("rb") as f, b.open("rb") as g:
        while aa := f.read(16*16384):
            bb = g.read(len(aa))
            x, y = array.array("f"), array.array("f")
            x.frombytes(aa)
            y.frombytes(bb)
            for k, (u, v) in enumerate(zip(x, y)):
                c = k % 4
                if not math.isfinite(u) or not math.isfinite(v):
                    nonfinite[c] += 1
                    continue
                count[c] += 1
                delta = abs(u-v)
                maxerr[c] = max(maxerr[c], delta)
                sums[c] += delta*delta
                nbad[c] += delta > atol
    print(f"\nComparison (absolute tolerance {atol:g}):")
    for c, name in enumerate(("U", "V", "W", "G")):
        rms = math.sqrt(sums[c]/count[c]) if count[c] else math.nan
        print(f"{name}: points={count[c]} max={maxerr[c]:.9g} rms={rms:.9g} "
              f"outside tolerance={nbad[c]} nonfinite={nonfinite[c]}")
    return not any(nbad) and not any(nonfinite)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("flow", choices=["wind", "current"])
    parser.add_argument("file")
    parser.add_argument("--inhouse", default="./testReadGrib0")
    parser.add_argument("--eccodes", default="./testReadGribECC")
    parser.add_argument("--atol", type=float, default=1e-5)
    args = parser.parse_args()
    if not math.isfinite(args.atol) or args.atol < 0:
        parser.error("--atol must be finite and nonnegative")
    try:
        with tempfile.TemporaryDirectory(prefix="rcube-grib-") as directory:
            p = Path(directory)
            a, b = p/"inhouse.bin", p/"eccodes.bin"
            ma = execute(args.inhouse, args.flow, args.file, a)
            mb = execute(args.eccodes, args.flow, args.file, b)
            ga, gb = ma["grid"].split(), mb["grid"].split()
            # Arrays are comparable only on the same geographic/time axes.
            if (ga[:2] != gb[:2] or len(ga) != 8 or len(gb) != 8 or
                    not all(math.isclose(float(x), float(y), abs_tol=1e-5, rel_tol=0)
                            for x, y in zip(ga[2:], gb[2:])) or
                    ma["cycle"] != mb["cycle"] or ma["steps"] != mb["steps"]):
                raise ValueError("grid or time metadata differ; raw array comparison not valid")
            fields_ok = set(ma["fields"].split()) == set(mb["fields"].split())
            if not fields_ok:
                print("WARNING: field lists differ")
            ok = compare(a, b, args.atol) and fields_ok
            print("PASS" if ok else "DIFFERENCES")
            return 0 if ok else 1
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1

if __name__ == "__main__":
    sys.exit(main())
