#!/usr/bin/env python3
"""Check that git tracks no firmware image, R246 data, build output, toolchain binary or other binary file.

    python3 -I scripts/check-tree.py

Reads the committed content (the index: git ls-files -s and git cat-file --batch), not the working copy. A tracked
file fails when
  - its suffix is a firmware, image, object, archive or listing suffix (SUFFIXES);
  - a folder on its path is build, build-*, firmware, toolchain-src or toolchain-work, in any case;
  - its content starts with a known binary header (MAGIC, MACHO, a Blackfin LDR block, an OP-1 .op1 update);
  - it is not text (UTF-8 with no NUL byte), unless it is a docs/images/*.png that starts with the PNG signature;
  - it is larger than 1 MB;
  - it is a gitlink (a submodule).
Exit 0: clean; 1: problems (listed); 2: git failed.
"""
import os
import subprocess
import sys
import zlib
from functools import reduce
from operator import xor

SUFFIXES = set('.op1 .fw .knl .ldr .bin .elf .o .a .so .dylib .exe .dll .lib .img .raw .hex .dfu .srec .rom .dmg .iso '
               '.tar .tgz .gz .xz .bz2 .zip .7z .zst .lz .lzma .rar .jar .dis .lst'.split())
DIRS = {'build', 'firmware', 'toolchain-src', 'toolchain-work'}
# file(1) magic numbers: Mach-O (32/64-bit, both byte orders, universal) and the other common binaries and archives
MACHO = {b'\xfe\xed\xfa\xce', b'\xfe\xed\xfa\xcf', b'\xce\xfa\xed\xfe', b'\xcf\xfa\xed\xfe', b'\xca\xfe\xba\xbe'}
MAGIC = ((b'\x7fELF', 'ELF binary'), (b'MZ', 'Windows binary'), (b'!<arch>\n', 'ar archive'), (b'\x1f\x8b', 'gzip'),
         (b'PK\x03\x04', 'zip'), (b'\xfd7zXZ\x00', 'xz'), (b'BZh', 'bzip2'), (b"7z\xbc\xaf'\x1c", '7z'),
         (b'\x28\xb5\x2f\xfd', 'zstd'))
PNG = b'\x89PNG\r\n\x1a\n'
MAX_BYTES = 1000 * 1000


def run(*args, data=None):
    r = subprocess.run(('git',) + args, input=data, capture_output=True)
    if r.returncode:
        print('error: git %s failed: %s' % (args[0], r.stderr.decode(errors='replace').strip()), file=sys.stderr)
        sys.exit(2)
    return r.stdout


def read_batch(shas):
    """the content of each blob, in order, from one git cat-file --batch ("<sha> blob <size>\\n<data>\\n" each)"""
    out, pos = run('cat-file', '--batch', data=b''.join(sha + b'\n' for sha in shas)), 0
    for sha in shas:
        nl = out.find(b'\n', pos)
        head = out[pos:nl].split()
        if nl < 0 or len(head) != 3 or head[0] != sha or head[1] != b'blob' or not head[2].isdigit():
            print('error: git cat-file: bad header %r' % out[pos:nl], file=sys.stderr)
            sys.exit(2)
        size = int(head[2])
        yield out[nl + 1:nl + 1 + size]
        pos = nl + 2 + size


def kind(data):
    if data[:4] in MACHO:
        return 'Mach-O binary'
    for magic, name in MAGIC:
        if data.startswith(magic):
            return name
    # SDK tools/firmware/runtime.py validate_ldr: a 16-byte block header with byte 3 = 0xAD and an XOR of 0
    if len(data) >= 16 and data[3] == 0xAD and reduce(xor, data[:16]) == 0:
        return 'Blackfin LDR'
    # SDK tools/firmware/runtime.py unpack: an .op1 is the little-endian CRC-32 of the rest, then LZMA
    if len(data) > 8 and int.from_bytes(data[:4], 'little') == zlib.crc32(data[4:]):
        return 'OP-1 firmware update (.op1)'
    return None


def is_text(data):
    try:
        data.decode('utf-8')
    except UnicodeDecodeError:
        return False
    return b'\0' not in data


def problems(path, data):
    suffix = os.path.splitext(path)[1].lower()
    folder = next((f for f in path.lower().split('/')[:-1] if f in DIRS or f.startswith('build-')), None)
    png = os.path.dirname(path) == 'docs/images' and suffix == '.png' and data.startswith(PNG)
    content = kind(data) or (None if png or is_text(data) else 'not text')
    out = ['suffix ' + suffix] if suffix in SUFFIXES else []
    out += ['under %s/' % folder] if folder else []
    out += [content] if content else []
    out += ['%d bytes (over 1 MB)' % len(data)] if len(data) > MAX_BYTES else []
    return out


def main():
    os.chdir(run('rev-parse', '--show-toplevel').decode().strip())
    entries = [e.split(b'\t', 1) for e in run('ls-files', '-s', '-z').split(b'\0') if e]
    bad, files = [], []
    for meta, path in entries:
        mode, sha = meta.split()[:2]
        path = path.decode('utf-8', 'surrogateescape')
        if mode == b'160000':
            bad.append(path + ': gitlink (submodule)')
        else:
            files.append((path, sha))
    for (path, _), data in zip(files, read_batch([sha for _, sha in files])):
        found = problems(path, data)
        if found:
            bad.append(path + ': ' + '; '.join(found))
    for line in sorted(bad):
        print('tracked: ' + line)
    print('check-tree: %d tracked entries, %d problems' % (len(entries), len(bad)))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
