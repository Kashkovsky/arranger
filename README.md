# Teenage Engineering OP-1 Arranger plugin

<img width="640" height="320" alt="image" src="https://github.com/user-attachments/assets/c80e98ee-30c8-4a30-90a1-ceb2f9af63cc" /><img width="640" height="320" alt="image" src="https://github.com/user-attachments/assets/aa3f4490-7505-49ae-b0a7-7b6b0bfc2f80" /><img width="640" height="320" alt="image" src="https://github.com/user-attachments/assets/d4700fe3-dafe-45c2-aec7-76a65d205563" />

arranger is a pattern and song sequencer plugin (kennel feature) for the OP-1 on hundekraft firmware. It brings a
Digitakt / Ableton-style workflow: patterns of up to 64 steps with a synth part and a drum part, 8 banks of 16
patterns, and a song of up to 64 rows that chains them. The part of the current mode (synth or drum) sounds on the
OP-1; the other part goes out as USB MIDI (default channels: synth 1, drums 10). It records by step or live, follows
the tape and MIDI clock, and saves itself on the OP-1 in two generations.

**User manual: [docs/manual.md](docs/manual.md).**

**Download:** `arranger.knl` and its SHA-256 are on the [GitHub releases page](https://github.com/Kashkovsky/arranger/releases).

## Install

1. Build `build/arranger.knl` (`make sdk toolchain knl`, below) or get a released `arranger.knl` and check its
   SHA-256 ([docs/release.md](docs/release.md)).
2. In the hundekraft workshop: **Your plugins**, add it, **Review changes**, **Send to OP-1**, then **T1** on the OP-1.
3. Pick **arranger** as the sequencer on the SEQ screen. Details and boot-crash recovery:
   [docs/manual.md](docs/manual.md#install).

**Target firmware:** hundekraft **3.3.2** (the player's core). The plugin is built from the hundekraft **3.2** source
SDK; the core exports it imports and the firmware addresses it reads were checked against the 3.3.2 image. The author
ran the hardware checklist on 3.3.2 and reported every step passing (see [docs/release.md](docs/release.md)).

## Docs

| File | What it is |
|---|---|
| [docs/manual.md](docs/manual.md) | User manual for OP-1 players |
| [docs/release.md](docs/release.md) | Release checklist and record: build, hardware results, known limits, firmware reads |
| [CHANGELOG.md](CHANGELOG.md) | What changed in each release |
| [docs/controls.md](docs/controls.md) | The approved control map (revisions 1-3), implemented in `arranger/screen.c` |
| [docs/sdk-findings.md](docs/sdk-findings.md) | What the hundekraft 3.2 SDK offers a sequencer plugin |
| [docs/images/](docs/images) | Screenshots drawn by the real screen code (`make screenshots`) |

## Build

The build fetches the hundekraft 3.2 SDK bundle, verifies its SHA-256, builds a Blackfin (`bfin-elf`) toolchain, and
packs `.knl` files with the SDK's own `pack.py`.

### Prerequisites

- Python 3, `make`, a C compiler (macOS: Xcode command line tools, `xcode-select --install`), `curl`, `tar`, `patch`.
- Toolchain on macOS: network access only. GMP/MPFR/MPC are built inside the GCC tree from GCC's checksum-verified
  downloads, so Homebrew packages are not used. About 2.3 GB of disk at peak.
- Toolchain on Linux: `build-essential curl xz-utils libgmp-dev libmpfr-dev libmpc-dev zlib1g-dev`, or use Docker.
- Firmware builds only: your own unmodified R246 firmware (`op1_246.op1`).

### Quickstart

```sh
make sdk              # download + verify the SDK -> build/sdk-base (unpatched) and build/sdk (core/*.patch applied)
make toolchain        # binutils 2.42 + GCC 13.3.0 for bfin-elf -> build/toolchain (30-90 min, once)
make host-test        # host unit tests (tests/host/test_*.c) with ASan + UBSan
make knl-template     # pack the SDK's template synth -> build/mysynth.knl
make check-imports    # every import of mysynth.knl is a core export of the unpatched SDK
make check-imports-neg  # tests/imports-neg imports an unknown symbol; passes when the check rejects it
make check-imports-pos  # tests/imports-pos imports one real export; passes when accepted
make check-tree       # git tracks no firmware, R246 data, build output, toolchain or other binary file
make check            # check-tree + host-test + the screenshot tool build + all three import checks
make screenshots      # render the arranger screens with the real screen code -> build/shots/*.svg, *.png
```

`make help` lists every target and variable.

Offline: `SDK_TARBALL=/path/to/hundekraft-3.2-source.tar.gz make sdk`
(or `scripts/fetch-sdk.sh /path/to/hundekraft-3.2-source.tar.gz`). The script stops with an error unless the SHA-256 is
`7dac42580bac7ea0c44c88b07b39020f3f33a237a18789809b69bc701bcdb614`.

Other targets: `make knl` (pack `arranger/` -> `build/arranger.knl` with the unpatched SDK, for the stock core),
`make knl-imports` (check its imports against the unpatched SDK `build/sdk-base`: every import must be a stock core
export), `make werror` (compile the sources in `arranger/plugin.json` with pack.py's CFLAGS plus `-Werror`, which
pack.py itself refuses), `make hw-helpers` (pack the hardware-test helpers `tests/hw/afill1`, `afill2` and check their
imports), `make screenshots` (build `tests/tools/shots.c` and render each screen state to `build/shots/NAME.svg`
(320 x 160) and `NAME.png` (640 x 320); `docs/images/` holds a copy of the PNGs), `make clean`, `make distclean`
(also removes the SDK trees and the toolchain).

### Toolchain

`scripts/build-toolchain.sh` writes the layout `pack.py` looks for: `build/toolchain/bfin/bin/bfin-elf-ld` (binutils)
and `build/toolchain/bfin-gcc/bin/bfin-elf-gcc` (GCC, C only, libgcc only). Source tarballs are cached in
`build/toolchain-src/` and checked against SHA-256 values hard-coded in the script.

- Which path worked: the native macOS build (Apple Silicon, Xcode command line tools, no Homebrew packages) was
  verified on 2026-12-07. The Docker path below has not been run yet.
- Disk: about 2.3 GB at peak (`build/toolchain-work` alone is about 2.1 GB). The script deletes `build/toolchain-work`
  after a successful build and keeps the downloaded sources in `build/toolchain-src/`; the finished toolchain is
  about 55 MB.
- Log: the script writes its full output to `build/toolchain-build.log` as well as the terminal.
- Restarts: each stage (binutils, GCC + libgcc) writes a stamp in `build/toolchain/` after its final install and is
  skipped when the stamp and the files are there. An interrupted run restarts the stage it was in from scratch.

Linux / Docker fallback (runs the same script on Ubuntu 22.04; the result goes to `build-linux/`):

```sh
docker build -t op1-toolchain -f toolchain/Dockerfile toolchain
docker run --rm --user "$(id -u):$(id -g)" -v "$PWD":/work op1-toolchain
docker run --rm --user "$(id -u):$(id -g)" -v "$PWD":/work op1-toolchain make BUILD=build-linux sdk knl-template check-imports
```

### Host tests

`tests/harness/op1_host.h` is the `OP1_HOST` header that the SDK's `op1_plugin.h` includes but the bundle does not
ship: it maps the firmware addresses (`OP1_PITCH_INC`, voice memory, knobs, screen calls) to `host_*` mock state.
`tests/host/test_util.h` defines that state once per test binary and provides `CHECK` / `CHECK_EQ` / `TEST_DONE()`.
`make host-test` builds every `tests/host/test_*.c` into its own binary with the other `tests/host/*.c` helpers and
`arranger/*.c` (except `arranger.c` and `screen.c`), then runs it. `test_glue.c` and the screenshot tool
`tests/tools/shots.c` both `#include` `tests/host/glue_host.h`, which holds their shared mocks, fakes and simulated core
and `#include`s `arranger.c` (which includes `screen.c`). Tools that are not tests live in `tests/tools/`: `make check`
builds the screenshot tool, `make screenshots` runs it.

### Firmware build

```sh
make firmware R246=/path/to/op1_246.op1
```

Runs the SDK's `build.py` on the patched tree `build/sdk` with the toolchain above. The R246 file is yours: it is
not part of this repository and must never be committed.

## License

GPL-3.0-or-later with the OP-1 firmware permission, the same as the SDK (`LICENSE`, copied verbatim from the bundle).
`NOTICE` (third-party credits and permissions) is the SDK's, copied verbatim; it applies to everything built from the
SDK, so keep it with any binary you distribute.
