#!/usr/bin/env python3
"""Check that every import of a packed .knl is a core export of the given SDK tree.

    python3 -I scripts/check-imports.py --sdk build/sdk-base build/mysynth.knl

Same rule as the SDK's tools/kennel/test_exports.py: the .knl's import names (reloc.parse) must all appear in the
tree's kn_exports.c (pack.core_exports(), release build unless KN_DIAG=1). pack.py does not check this itself and the
loader skips a file with an unknown import. Exit 0: all known; 1: unknown imports (listed); 2: usage / parse error.
"""
import argparse
import re
import sys
from pathlib import Path


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--sdk', required=True, help='SDK tree root (build/sdk-base or build/sdk)')
    ap.add_argument('knl', nargs='+', help='packed .knl file(s)')
    args = ap.parse_args()

    tools = Path(args.sdk).resolve() / 'ext' / 'kennel' / 'tools' / 'kennel'
    if not (tools / 'pack.py').is_file():
        print(f'error: {tools}/pack.py not found (is --sdk an unpacked SDK tree?)', file=sys.stderr)
        return 2
    sys.dont_write_bytecode = True        # keep __pycache__ out of the SDK tree
    sys.path.insert(0, str(tools))
    import pack
    import reloc

    exports = set(re.findall(r'\{\s*"(_\w+)"', pack.core_exports()))
    if not exports:
        print('error: no exports found in kn_exports.c', file=sys.stderr)
        return 2

    bad = 0
    for k in args.knl:
        try:
            imports = reloc.parse(Path(k).read_bytes())['imports']
        except Exception as e:                      # unreadable or not a .knl
            print(f'error: {k}: {e}', file=sys.stderr)
            return 2
        unknown = sorted(set(imports) - exports)
        print(f'{k}: {len(set(imports))} imports, {len(unknown)} unknown')
        for name in unknown:
            print(f'  unknown import: {name}')
        bad += len(unknown)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
