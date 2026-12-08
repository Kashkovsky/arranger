# op1-patterns build. GNU make 3.81+ (macOS default) is enough. `make help` lists the targets.

BUILD     ?= build
SDK       := $(BUILD)/sdk
SDK_BASE  := $(BUILD)/sdk-base
TOOLCHAIN := $(BUILD)/toolchain
PYTHON    ?= python3

export PYTHONDONTWRITEBYTECODE = 1
export BUILD_DIR := $(abspath $(BUILD))

SDK_STAMP  := $(BUILD)/.sdk-stamp
SDK_H      := $(SDK)/ext/kennel/synth_sdk
SDK_H_BASE := $(SDK_BASE)/ext/kennel/synth_sdk
PACK_BASE  := $(SDK_BASE)/ext/kennel/tools/kennel/pack.py
TC_ABS     := $(abspath $(TOOLCHAIN))
GCC        := $(TC_ABS)/bfin-gcc/bin/bfin-elf-gcc
LD         := $(TC_ABS)/bfin/bin/bfin-elf-ld

# pack.py's CFLAGS (pack.py:30); `make werror` adds -Werror (pack.py refuses -Werror in plugin.json and hides warnings).
# KN_DIAG=1 adds -DKN_DIAG=1 as pack.py does.
PACK_CFLAGS := -O2 -mcpu=bf524 -ffreestanding -fno-builtin -nostdlib -fno-common -Wall $(if $(filter 1,$(KN_DIAG)),-DKN_DIAG=1)

# one toolchain check for every target that needs the compiler and linker
TC_CHECK = test -x $(GCC) -a -x $(LD) || { echo "error: no bfin-elf toolchain in $(TOOLCHAIN); run 'make toolchain'" >&2; exit 1; }

# ---- host tests --------------------------------------------------------------------------------------------------
HOST_CC     ?= cc
HOST_CFLAGS  = -std=c11 -Wall -Wextra -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
               -DOP1_HOST -Itests -I$(SDK_H) -Iarranger
# tests/host: test_*.c are the tests, every other .c is a helper linked into each of them (and into shots);
# tools that are not tests live in tests/tools
TEST_SRCS   := $(wildcard tests/host/test_*.c)
HELPER_SRCS := $(filter-out $(TEST_SRCS),$(wildcard tests/host/*.c))
MODEL_SRCS  := $(filter-out arranger/arranger.c arranger/screen.c,$(wildcard arranger/*.c))
HOST_DEPS   := $(wildcard tests/host/*.h tests/harness/*.h arranger/*.h)
TEST_BINS   := $(patsubst tests/host/%.c,$(BUILD)/host-test/%,$(TEST_SRCS))
SHOTS_BIN   := $(BUILD)/shots-host
SHOTS_DIR   := $(BUILD)/shots

.DEFAULT_GOAL := help
.PHONY: help sdk toolchain host-test screenshots knl-template check check-imports check-imports-neg check-imports-pos \
        check-tree knl knl-imports werror hw-helpers firmware clean distclean

help:
	@echo "targets:"
	@echo "  sdk                 fetch + verify the SDK -> $(SDK_BASE) (unpatched), $(SDK) (core/*.patch applied)"
	@echo "  toolchain           build the bfin-elf toolchain -> $(TOOLCHAIN) (30-90 min, once)"
	@echo "  host-test           host unit tests (tests/host/test_*.c), ASan + UBSan"
	@echo "  screenshots         render the arranger screens (tests/tools/shots.c) -> $(SHOTS_DIR)/*.svg, *.png (2x)"
	@echo "  knl-template        pack the SDK template synth -> $(BUILD)/mysynth.knl (unpatched SDK)"
	@echo "  check-imports       imports of mysynth.knl are all core exports of the unpatched SDK"
	@echo "  check-imports-neg   tests/imports-neg must be rejected (unknown import)"
	@echo "  check-imports-pos   tests/imports-pos must pass with exactly 1 import"
	@echo "  check-tree          git tracks no firmware, R246 data, build output, toolchain or other binary file (scripts/check-tree.py)"
	@echo "  check               check-tree + host-test + the shots build + check-imports + check-imports-neg + check-imports-pos"
	@echo "  knl                 pack arranger/ -> $(BUILD)/arranger.knl (unpatched SDK: the stock 3.2 core)"
	@echo "  knl-imports         check the imports of arranger.knl against the unpatched SDK"
	@echo "  werror              compile the arranger plugin.json sources with pack.py's CFLAGS + -Werror"
	@echo "  hw-helpers          pack the hardware-test helpers tests/hw/afill1, afill2 and check their imports"
	@echo "  firmware R246=PATH  build the patched firmware (needs your own unmodified R246; never commit it)"
	@echo "  clean | distclean   clean keeps the SDK trees and toolchain; distclean removes $(BUILD)"
	@echo "variables: BUILD ($(BUILD)), SDK_TARBALL (local SDK bundle instead of a download), R246, JOBS (toolchain),"
	@echo "           HOST_CC ($(HOST_CC)), PYTHON ($(PYTHON)), KN_DIAG=1 (werror: -DKN_DIAG=1 as pack.py)"

sdk:
	scripts/fetch-sdk.sh

# One stamp, written last by fetch-sdk.sh: depends on the patches, so changed or added core/*.patch refetch.
# (A deleted patch is not seen by make: run `make sdk`.)
$(SDK_STAMP): $(wildcard core/*.patch) scripts/fetch-sdk.sh
	scripts/fetch-sdk.sh

toolchain:
	scripts/build-toolchain.sh

host-test: $(TEST_BINS)
	@set -e; for t in $(TEST_BINS); do echo "== $$t"; $$t; done; echo "host-test: $(words $(TEST_BINS)) test binaries passed"

$(BUILD)/host-test/%: tests/host/%.c $(HELPER_SRCS) $(MODEL_SRCS) $(HOST_DEPS) $(SDK_STAMP)
	@mkdir -p $(BUILD)/host-test
	$(HOST_CC) $(HOST_CFLAGS) $< $(HELPER_SRCS) $(MODEL_SRCS) -lm -o $@

# test_glue #includes arranger/arranger.c (which #includes screen.c); both stay out of MODEL_SRCS
$(BUILD)/host-test/test_glue: arranger/arranger.c arranger/screen.c

# screenshots: the real screen code on the host, one SVG (320 x 160) and one PNG (640 x 320) per state
screenshots: $(SHOTS_BIN)
	@mkdir -p $(SHOTS_DIR)
	$(SHOTS_BIN) $(SHOTS_DIR)

$(SHOTS_BIN): tests/tools/shots.c arranger/arranger.c arranger/screen.c $(HELPER_SRCS) $(MODEL_SRCS) $(HOST_DEPS) $(SDK_STAMP)
	@mkdir -p $(BUILD)
	$(HOST_CC) $(HOST_CFLAGS) tests/tools/shots.c $(HELPER_SRCS) $(MODEL_SRCS) -lm -o $@

# ---- SDK .knl packing and import checks (the unpatched tree is the reference for exports) --------------------------
knl-template: $(SDK_STAMP)
	@$(TC_CHECK)
	rm -rf $(BUILD)/mysynth $(BUILD)/mysynth.knl
	cp -R $(SDK_BASE)/ext/kennel/synth_sdk/template/synth $(BUILD)/mysynth
	$(PYTHON) -I $(PACK_BASE) $(BUILD)/mysynth -o $(BUILD)/mysynth.knl --toolchain $(TC_ABS)

check-imports: knl-template
	$(PYTHON) -I scripts/check-imports.py --sdk $(SDK_BASE) $(BUILD)/mysynth.knl

check-imports-neg: $(SDK_STAMP)
	@$(TC_CHECK)
	rm -f $(BUILD)/imports-neg.knl
	$(PYTHON) -I $(PACK_BASE) tests/imports-neg -o $(BUILD)/imports-neg.knl --toolchain $(TC_ABS)
	@out=$$($(PYTHON) -I scripts/check-imports.py --sdk $(SDK_BASE) $(BUILD)/imports-neg.knl); rc=$$?; echo "$$out"; \
	 if [ $$rc -eq 0 ]; then echo "error: check-imports accepted tests/imports-neg (expected an unknown import)" >&2; exit 1; fi; \
	 if [ $$rc -ne 1 ]; then echo "error: check-imports failed with status $$rc, not 1" >&2; exit 1; fi; \
	 case "$$out" in *"unknown import: _op1_does_not_exist"*) echo "check-imports-neg: rejected as expected";; \
	   *) echo "error: check-imports failed, but not for _op1_does_not_exist" >&2; exit 1;; esac

check-imports-pos: $(SDK_STAMP)
	@$(TC_CHECK)
	rm -f $(BUILD)/imports-pos.knl
	$(PYTHON) -I $(PACK_BASE) tests/imports-pos -o $(BUILD)/imports-pos.knl --toolchain $(TC_ABS)
	@out=$$($(PYTHON) -I scripts/check-imports.py --sdk $(SDK_BASE) $(BUILD)/imports-pos.knl) || { echo "$$out"; echo "error: tests/imports-pos was rejected" >&2; exit 1; }; \
	 echo "$$out"; \
	 case "$$out" in *"1 imports, 0 unknown"*) echo "check-imports-pos: accepted as expected";; \
	   *) echo "error: expected '1 imports, 0 unknown'" >&2; exit 1;; esac

# no firmware image, R246 file, build output or toolchain binary in git (git ls-files; release checklist)
# (a source archive without .git has nothing to check)
check-tree:
	@if [ -e .git ]; then echo "$(PYTHON) -I scripts/check-tree.py"; $(PYTHON) -I scripts/check-tree.py; \
	 else echo "check-tree: not a git checkout: nothing to check"; fi

# check also builds the screenshot tool (not run: `make screenshots` renders), so a glue change cannot break it unseen
check: check-tree host-test $(SHOTS_BIN) check-imports check-imports-neg check-imports-pos

knl: $(SDK_STAMP)
	@if [ ! -f arranger/plugin.json ]; then echo "arranger/ does not exist yet (later phase): nothing to pack"; exit 0; fi; \
	 $(TC_CHECK); \
	 echo "$(PYTHON) -I $(PACK_BASE) arranger -o $(BUILD)/arranger.knl"; \
	 $(PYTHON) -I $(PACK_BASE) arranger -o $(BUILD)/arranger.knl --toolchain $(TC_ABS)

# the stock core's exports (the unpatched tree): the arranger ships for stock hundekraft 3.2
knl-imports: $(SDK_STAMP)
	@if [ ! -f arranger/plugin.json ]; then echo "arranger/ does not exist yet (later phase): nothing to check"; exit 0; fi; \
	 test -f $(BUILD)/arranger.knl || { echo "error: $(BUILD)/arranger.knl missing; run 'make knl'" >&2; exit 1; }; \
	 $(PYTHON) -I scripts/check-imports.py --sdk $(SDK_BASE) $(BUILD)/arranger.knl

# hardware-test helpers (P6 run, results in docs/release.md): the pool fillers, packed for and checked against the stock core
HW_HELPERS := afill1 afill2
hw-helpers: $(SDK_STAMP)
	@$(TC_CHECK); set -e; \
	 for p in $(HW_HELPERS); do \
	    echo "$(PYTHON) -I $(PACK_BASE) tests/hw/$$p -o $(BUILD)/$$p.knl"; \
	    $(PYTHON) -I $(PACK_BASE) tests/hw/$$p -o $(BUILD)/$$p.knl --toolchain $(TC_ABS); \
	    $(PYTHON) -I scripts/check-imports.py --sdk $(SDK_BASE) $(BUILD)/$$p.knl; \
	 done

# werror compiles the sources listed in arranger/plugin.json the way pack.py does: cflags, source_cflags, include_dirs
# (relative to arranger/) and sdk_include_dirs (relative to synth_sdk), plus -I<synth_sdk> and -Werror.
define WERROR_PY
import json, pathlib, sys
d = pathlib.Path('arranger'); m = json.loads((d / 'plugin.json').read_text()); sdk = pathlib.Path(sys.argv[1]).resolve()
inc = ['-I' + str((d / r).resolve()) for r in m.get('include_dirs', [])] + ['-I' + str((sdk / r).resolve()) for r in m.get('sdk_include_dirs', [])]
sf = m.get('source_cflags', {})
for s in m['sources']: print(s + '\t' + ' '.join(m.get('cflags', []) + sf.get(s, []) + inc))
endef
export WERROR_PY

werror: $(SDK_STAMP)
	@if [ ! -f arranger/plugin.json ]; then echo "arranger/plugin.json does not exist yet (later phase): nothing to compile"; exit 0; fi; \
	 $(TC_CHECK); \
	 mkdir -p $(BUILD)/werror; set -e; \
	 $(PYTHON) -c "$$WERROR_PY" $(SDK_H_BASE) > $(BUILD)/werror/sources.tsv; \
	 while IFS="$$(printf '\t')" read -r src flags; do \
	    echo "bfin-elf-gcc -Werror arranger/$$src $$flags"; \
	    $(GCC) $(PACK_CFLAGS) $$flags -Werror -I$(SDK_H_BASE) -c arranger/$$src -o $(BUILD)/werror/$$(basename $$src .c).o; \
	 done < $(BUILD)/werror/sources.tsv; echo "werror: ok"

firmware: $(SDK_STAMP)
	@if [ -z "$(R246)" ]; then echo "error: set R246=/path/to/your/unmodified/op1_246.op1 (not part of this repo; never commit it)" >&2; exit 1; fi; \
	 test -f "$(R246)" || { echo "error: R246 file not found: $(R246)" >&2; exit 1; }; \
	 $(TC_CHECK); \
	 $(PYTHON) $(SDK)/build.py --firmware "$(abspath $(R246))" --toolchain $(TC_ABS)/bfin-gcc/bin --binutils $(TC_ABS)/bfin/bin

# clean keeps the SDK trees and the toolchain (slow to rebuild); distclean removes all of $(BUILD)
clean:
	rm -rf $(BUILD)/host-test $(BUILD)/werror $(BUILD)/mysynth $(SHOTS_BIN) $(SHOTS_BIN).dSYM $(SHOTS_DIR)
	rm -f $(BUILD)/*.knl

distclean:
	rm -rf $(BUILD)
