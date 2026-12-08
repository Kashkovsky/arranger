#!/bin/sh
# Builds the route-smoke test feature (never shipped; P5 results in docs/release.md) for the stock hundekraft 3.2 core:
#   tests/hw/route-smoke/pack.sh            -> build/route-smoke.knl
# pack.py refuses sources and include dirs outside the plugin folder (pack.py:110-123) and wants the folder name to
# equal the plugin id (pack.py:448), so this copies the folder plus arranger/*.h and arranger/route.c into
# build/route-smoke/ and packs that copy with the UNPATCHED SDK's pack.py (build/sdk-base), as the Makefile's
# PACK_BASE does. Then it checks that every import is a stock 3.2 core export and prints the file's SHA-256.
# Needs `make sdk` and `make toolchain`. Variables: BUILD (build), PYTHON (python3).
set -eu
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$ROOT"
BUILD=${BUILD:-build}
case $BUILD in /*) ;; *) BUILD=$ROOT/$BUILD ;; esac
PYTHON=${PYTHON:-python3}
SDK_BASE=$BUILD/sdk-base
PACK_BASE=$SDK_BASE/ext/kennel/tools/kennel/pack.py
TC=$BUILD/toolchain
OUT=$BUILD/route-smoke
KNL=$BUILD/route-smoke.knl

test -f "$PACK_BASE" || { echo "error: $PACK_BASE missing; run 'make sdk'" >&2; exit 1; }
test -x "$TC/bfin-gcc/bin/bfin-elf-gcc" -a -x "$TC/bfin/bin/bfin-elf-ld" ||
    { echo "error: no bfin-elf toolchain in $TC; run 'make toolchain'" >&2; exit 1; }

rm -rf "$OUT" "$KNL"
mkdir -p "$OUT"
cp tests/hw/route-smoke/route-smoke.c tests/hw/route-smoke/plugin.json "$OUT/"
# every arranger header, plus the arranger sources that plugin.json "sources" lists (keep the two in step)
cp arranger/*.h arranger/route.c "$OUT/"
"$PYTHON" -I "$PACK_BASE" "$OUT" -o "$KNL" --toolchain "$TC"
"$PYTHON" -I scripts/check-imports.py --sdk "$SDK_BASE" "$KNL"
shasum -a 256 "$KNL"
