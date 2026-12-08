#!/usr/bin/env bash
# Fetch and verify the hundekraft 3.2 SDK bundle; extract it to build/sdk-base/ (never patched) and build/sdk/
# (a copy with every core/*.patch applied in sorted order; no patches = identical copy).
# Usage: scripts/fetch-sdk.sh [tarball]      (or SDK_TARBALL=<tarball>; otherwise the bundle is downloaded)
# Idempotent: both trees are replaced on every run. Exits non-zero on a checksum mismatch or a failed patch.
# Both trees are built in temp dirs and moved into place only when everything worked; the last thing written is
# build/.sdk-stamp (tarball sha + sha of the concatenated core/*.patch), which the Makefile depends on. On any failure
# the trees and the stamp are removed, so a half-built tree is never mistaken for a current one.
# PATCH_DIR overrides the patch directory (default core/; used by tests).
set -euo pipefail

URL="https://hundekraft.github.io/op1-workshop/source/hundekraft-3.2-source.tar.gz"
SHA256="7dac42580bac7ea0c44c88b07b39020f3f33a237a18789809b69bc701bcdb614"
TOP="hundekraft-3.2-source"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/build}"
BASE="$BUILD/sdk-base"
PATCHED="$BUILD/sdk"
STAMP="$BUILD/.sdk-stamp"
TMP_BASE="$BUILD/.sdk-base.tmp"
TMP_PATCHED="$BUILD/.sdk.tmp"
PATCH_DIR="${PATCH_DIR:-$ROOT/core}"
CACHED="$BUILD/$TOP.tar.gz"
TARBALL="${1:-${SDK_TARBALL:-}}"

sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }

# rm -rf of a big tree can fail with "Directory not empty" on macOS volumes (indexing races): retry once
rmtree() { rm -rf "$@" 2>/dev/null || { sleep 1; rm -rf "$@"; }; }

cleanup() {
    local rc=$?
    rmtree "$TMP_BASE" "$TMP_PATCHED"
    if [[ $rc -ne 0 ]]; then
        rmtree "$BASE" "$PATCHED"
        rm -f "$STAMP"
        echo "fetch-sdk failed: $BASE, $PATCHED and $STAMP removed" >&2
    fi
}
trap cleanup EXIT

mkdir -p "$BUILD"
rm -f "$STAMP"
rmtree "$TMP_BASE" "$TMP_PATCHED"

if [[ -z "$TARBALL" ]]; then
    TARBALL="$CACHED"
    if [[ ! -f "$TARBALL" ]]; then
        echo "downloading $URL"
        curl -fL --retry 4 --retry-delay 2 -o "$TARBALL.part" "$URL"
        mv "$TARBALL.part" "$TARBALL"
    fi
fi
[[ -f "$TARBALL" ]] || { echo "error: tarball not found: $TARBALL" >&2; exit 1; }

got="$(sha256 "$TARBALL" | cut -d' ' -f1)"
if [[ "$got" != "$SHA256" ]]; then
    echo "error: SHA-256 mismatch for $TARBALL" >&2
    echo "  expected $SHA256" >&2
    echo "  got      $got" >&2
    if [[ "$TARBALL" == "$CACHED" ]]; then
        rm -f "$TARBALL"
        echo "  the cached download was deleted; re-run to download it again" >&2
    else
        echo "  (your file was left alone: supply the correct tarball or run without an argument to download)" >&2
    fi
    exit 1
fi
echo "sha256 ok: $TARBALL"

mkdir -p "$TMP_BASE"
tar -xzf "$TARBALL" -C "$TMP_BASE" --strip-components=1
[[ -f "$TMP_BASE/ext/kennel/tools/kennel/pack.py" ]] || { echo "error: unexpected bundle layout in the tarball" >&2; exit 1; }
cp -R "$TMP_BASE" "$TMP_PATCHED"

patches=()
if [[ -d "$PATCH_DIR" ]]; then
    while IFS= read -r p; do
        [[ -n "$p" ]] && patches+=("$p")
    done < <(find "$PATCH_DIR" -maxdepth 1 -name '*.patch' | LC_ALL=C sort)
fi
patch_sha="none"
if [[ ${#patches[@]} -gt 0 ]]; then
    for p in "${patches[@]}"; do
        echo "applying $(basename "$p")"
        patch --batch --forward --no-backup-if-mismatch -p1 -d "$TMP_PATCHED" < "$p"
    done
    patch_sha="$(cat "${patches[@]}" | sha256 | cut -d' ' -f1)"
fi

rmtree "$BASE" "$PATCHED"
mv "$TMP_BASE" "$BASE"
mv "$TMP_PATCHED" "$PATCHED"
echo "$SHA256 $patch_sha" > "$STAMP"
echo "sdk-base: $BASE"
echo "sdk:      $PATCHED (${#patches[@]} patch(es) applied)"
