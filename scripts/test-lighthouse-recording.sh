#!/bin/sh
# After scripts/build-libsurvive.sh, no headset required.
set -eu
cd "$(dirname "$0")/.."
src=external/libsurvive
lib=build/libsurvive/build
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu11 -O2 -DFLT=double -Wno-deprecated-declarations \
  -I"$src/src" -I"$src/include/libsurvive" -I"$src/include" -I"$src/redist" \
  -I"$src/libs/cnmatrix/include" -I"$src/libs/cnkalman/include" -I"$lib/include" \
  tests/lighthouse_recording_check.c "$lib/src/libsurvive.a" "$lib/redist/libmpfit.a" \
  "$lib/libs/cnkalman/src/libcnkalman.a" "$lib/libs/cnmatrix/src/libcnmatrix.a" \
  -lz -lc++ -framework Accelerate -framework CoreFoundation -framework IOKit -o "$tmp/check"
ulimit -c 0
python3 - "$tmp" <<'PY'
from collections import Counter
import gzip
from pathlib import Path
import subprocess
import sys

tmp = Path(sys.argv[1])
expected = Counter(line for d in range(4) for i in range(800)
                   for line in (f"D{d} CONFIG payload-D{d}-{i}", f"D{d} C {i}"))
for run in range(3):
    output = tmp / f"test-{run}.rec.gz"
    subprocess.run([tmp / "check", "--configfile", tmp / "test.json", "--record", output],
                   cwd=tmp, timeout=10, check=True)
    with gzip.open(output, "rt") as record:
        actual = Counter(line.rstrip().partition(" ")[2] for line in record)
    missing = expected - actual
    if missing:
        sys.exit(f"{sum(missing.values())} missing or corrupt entries, e.g. {next(iter(missing))}")
    if any(actual[line] != 1 for line in expected):
        sys.exit("Duplicate records")
    print("All 6400 entries found")
PY
