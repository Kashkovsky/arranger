#!/usr/bin/env bash
# Build binutils 2.42 + GCC 13.3.0 (C only, libgcc only) for bfin-elf into build/toolchain/ with the layout the
# SDK's pack.py expects:
#   build/toolchain/bfin/bin/bfin-elf-{as,ld,...}      (binutils)
#   build/toolchain/bfin-gcc/bin/bfin-elf-gcc          (gcc)
# macOS (native): Xcode command line tools and network access; GMP/MPFR/MPC are built inside the GCC tree from GCC's
#   checksum-verified downloads (contrib/download_prerequisites).
# Linux: build-essential curl xz-utils libgmp-dev libmpfr-dev libmpc-dev zlib1g-dev (see toolchain/Dockerfile).
# Source tarballs are cached in build/toolchain-src/ and checked against the SHA-256 values below, which were computed
# on 2026-12-07 from the downloads at ftp.gnu.org (the official .sig files were not checked).
# Each stage writes a stamp (build/toolchain/.binutils-done, .gcc-done) after its final install and is skipped when the
# stamp exists and its files are there. An interrupted stage restarts from scratch. The full log is also written to
# $BUILD/toolchain-build.log. build/toolchain-work (~2 GB) is deleted after a successful build.
# Env: JOBS=<n> parallel jobs; BUILD_DIR=<dir> instead of build/.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/build}"
OUT="$BUILD/toolchain"
SRC="$BUILD/toolchain-src"
WORK="$BUILD/toolchain-work"
LOG="$BUILD/toolchain-build.log"
TARGET=bfin-elf
export MAKEINFO=true   # no texinfo needed: documentation is not built

mkdir -p "$BUILD"
exec > >(tee "$LOG") 2>&1

BINUTILS_VERSION=2.42
BINUTILS_SHA256=f6e4d41fd5fc778b06b7891457b3620da5ecea1006c6a4a41ae998109f85a800
GCC_VERSION=13.3.0
GCC_SHA256=0845e9621c9543a13f484e94584a49ffc0129970e9914624235fc1d061a0c083

if command -v nproc >/dev/null 2>&1; then DEF_JOBS="$(nproc)"; else DEF_JOBS="$(sysctl -n hw.ncpu)"; fi
JOBS="${JOBS:-$DEF_JOBS}"

sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | cut -d' ' -f1; else shasum -a 256 "$1" | cut -d' ' -f1; fi; }

fetch() {  # url file sha
    local url="$1" file="$2" sha="$3"
    if [[ ! -f "$file" ]]; then
        echo "downloading $url"
        curl -fL --retry 4 --retry-delay 2 -o "$file.part" "$url"
        mv "$file.part" "$file"
    fi
    local got; got="$(sha256 "$file")"
    if [[ "$got" != "$sha" ]]; then
        echo "error: SHA-256 mismatch for $file: got $got, expected $sha" >&2
        rm -f "$file"
        exit 1
    fi
}

mkdir -p "$SRC" "$WORK" "$OUT"
BIN_PREFIX="$OUT/bfin"
GCC_PREFIX="$OUT/bfin-gcc"
LIBGCC="$GCC_PREFIX/lib/gcc/$TARGET/$GCC_VERSION/libgcc.a"
BIN_STAMP="$OUT/.binutils-done"
GCC_STAMP="$OUT/.gcc-done"

binutils_files_ok() { [[ -x "$BIN_PREFIX/bin/$TARGET-ld" && -x "$BIN_PREFIX/bin/$TARGET-as" ]]; }
gcc_files_ok()      { [[ -x "$GCC_PREFIX/bin/$TARGET-gcc" && -f "$LIBGCC" ]]; }

# GMP / MPFR / MPC for GCC: macOS builds them inside the GCC tree, Linux uses the system libraries.
IN_TREE_PREREQ=0
SYS_ZLIB=()
if [[ "$(uname -s)" == Darwin ]]; then
    IN_TREE_PREREQ=1
    SYS_ZLIB=(--with-system-zlib)    # the bundled zlib does not compile against the macOS SDK (fdopen macro clash)
fi

fetch "https://ftp.gnu.org/gnu/binutils/binutils-$BINUTILS_VERSION.tar.xz" "$SRC/binutils-$BINUTILS_VERSION.tar.xz" "$BINUTILS_SHA256"
fetch "https://ftp.gnu.org/gnu/gcc/gcc-$GCC_VERSION/gcc-$GCC_VERSION.tar.xz" "$SRC/gcc-$GCC_VERSION.tar.xz" "$GCC_SHA256"

if [[ -f "$BIN_STAMP" ]] && binutils_files_ok; then
    echo "binutils already built"
else
    echo "== binutils $BINUTILS_VERSION"
    rm -f "$BIN_STAMP"
    rm -rf "$WORK/binutils-$BINUTILS_VERSION" "$WORK/build-binutils" "$BIN_PREFIX"
    tar -C "$WORK" -xf "$SRC/binutils-$BINUTILS_VERSION.tar.xz"
    mkdir -p "$WORK/build-binutils"
    ( cd "$WORK/build-binutils"
      "../binutils-$BINUTILS_VERSION/configure" --target="$TARGET" --prefix="$BIN_PREFIX" \
          --disable-nls --disable-werror --disable-gdb --disable-sim --disable-gprofng --disable-docs \
          ${SYS_ZLIB[@]+"${SYS_ZLIB[@]}"}
      make -j"$JOBS"
      make install )
    binutils_files_ok || { echo "error: binutils install is incomplete" >&2; exit 1; }
    date -u +%Y-%m-%dT%H:%M:%SZ > "$BIN_STAMP"
fi

if [[ -f "$GCC_STAMP" ]] && gcc_files_ok; then
    echo "gcc already built"
else
    echo "== gcc $GCC_VERSION"
    rm -f "$GCC_STAMP"
    export PATH="$BIN_PREFIX/bin:$PATH"
    rm -rf "$WORK/gcc-$GCC_VERSION" "$WORK/build-gcc" "$GCC_PREFIX"
    tar -C "$WORK" -xf "$SRC/gcc-$GCC_VERSION.tar.xz"
    if [[ "$IN_TREE_PREREQ" == 1 ]]; then
        ( cd "$WORK/gcc-$GCC_VERSION" && ./contrib/download_prerequisites --no-isl 2>&1 | tail -n 5 )
    fi
    mkdir -p "$WORK/build-gcc"
    ( cd "$WORK/build-gcc"
      "../gcc-$GCC_VERSION/configure" --target="$TARGET" --prefix="$GCC_PREFIX" \
          --with-as="$BIN_PREFIX/bin/$TARGET-as" --with-ld="$BIN_PREFIX/bin/$TARGET-ld" \
          --enable-languages=c --without-headers --with-newlib \
          --disable-nls --disable-shared --disable-threads --disable-multilib --disable-bootstrap \
          --disable-libssp --disable-libquadmath --disable-libgomp --disable-libatomic --disable-libsanitizer \
          --disable-libstdcxx --disable-lto --disable-plugin \
          ${SYS_ZLIB[@]+"${SYS_ZLIB[@]}"}
      make -j"$JOBS" all-gcc
      make install-gcc
      make -j"$JOBS" all-target-libgcc
      make install-target-libgcc )
    gcc_files_ok || { echo "error: gcc install is incomplete (no $LIBGCC)" >&2; exit 1; }
    date -u +%Y-%m-%dT%H:%M:%SZ > "$GCC_STAMP"
fi

rm -rf "$WORK" 2>/dev/null || { sleep 1; chmod -R u+w "$WORK" 2>/dev/null || true; rm -rf "$WORK"; }   # a first rm -rf can race on a big tree
"$GCC_PREFIX/bin/$TARGET-gcc" --version | head -n 1
"$BIN_PREFIX/bin/$TARGET-ld" --version | head -n 1
echo "toolchain ready: $OUT"
