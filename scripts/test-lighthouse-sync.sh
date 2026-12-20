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
  tests/lighthouse_sync_check.c "$lib/src/libsurvive.a" "$lib/redist/libmpfit.a" \
  "$lib/libs/cnkalman/src/libcnkalman.a" "$lib/libs/cnmatrix/src/libcnmatrix.a" \
  -lz -lc++ -framework Accelerate -framework CoreFoundation -framework IOKit -o "$tmp/check"
"$tmp/check"
