#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""An SKK dictionary (EUC-JP) -> WPSKK.DIC, RetroWP's kana-to-Kanji file.

    python3 tools/make_kana_dict.py [SKK-JISYO] [OUT]
    (defaults: tools/dict/SKK-JISYO.M, build/WPSKK.DIC)

engine/include/kanadict.h reads it. A 1 MB machine cannot hold a
dictionary, so the file is searched on disk: its lines, sorted by
reading, are packed into blocks, and only an index of each block's first
reading is kept in memory; a lookup reads the one block its reading can
be in.

Both of SKK's kinds of entry go in: a whole reading (かんじ /漢字/幹事/)
and a verb's or adjective's stem with the first letter of its ending's
romaji (かk /書/掛/, whose candidates take the ending: 書く). A
candidate's annotation (;...) is dropped, and so is one that is a Lisp
form ((concat ...)), which only Emacs could evaluate.

The file, numbers big-endian:

  0   4  "RWKD"
  4   2  version, 1
  6   2  block size in bytes
  8   4  blocks
  12  4  bytes of index that follow
  16     the index, a block each: 1 byte length, then the block's first
         reading (UTF-8)
  then the blocks, each block-size bytes: lines "reading /c1/c2/.../\\n"
  in UTF-8, sorted by the reading's bytes, NUL-padded; a line never
  crosses a block (one longer than a block keeps the candidates that fit).
"""

import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
BLOCK = 2048


def entries(path):
    out = {}
    with open(path, 'rb') as f:
        for raw in f:
            line = raw.decode('euc_jp', errors='replace').rstrip('\n')
            if not line or line.startswith(';'):
                continue
            reading, _, rest = line.partition(' /')
            cands = []
            for c in rest.split('/'):
                c = c.split(';', 1)[0]
                if not c or c.startswith('(') or '�' in c:
                    continue
                if c not in cands:
                    cands.append(c)
            if cands and reading and ' ' not in reading:
                out.setdefault(reading, [])
                for c in cands:
                    if c not in out[reading]:
                        out[reading].append(c)
    return out


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, 'dict', 'SKK-JISYO.M')
    dst = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, '..', 'build', 'WPSKK.DIC')
    ents = entries(src)
    lines = []
    for reading in sorted(ents, key=lambda r: r.encode('utf-8')):
        key = reading.encode('utf-8')
        body = b'/'
        for c in ents[reading]:
            more = c.encode('utf-8') + b'/'
            if len(key) + 1 + len(body) + len(more) + 1 > BLOCK:
                break
            body += more
        lines.append((key, key + b' ' + body + b'\n'))
    blocks, index = [], b''
    cur = b''
    first = None
    for key, line in lines:
        if len(cur) + len(line) > BLOCK:
            blocks.append(cur.ljust(BLOCK, b'\0'))
            index += bytes([len(first)]) + first
            cur, first = b'', None
        if first is None:
            first = key
        cur += line
    if cur:
        blocks.append(cur.ljust(BLOCK, b'\0'))
        index += bytes([len(first)]) + first
    head = b'RWKD' + struct.pack('>HHII', 1, BLOCK, len(blocks), len(index))
    os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
    with open(dst, 'wb') as f:
        f.write(head + index + b''.join(blocks))
    print('%s: %d readings, %d blocks of %d, index %d bytes, %d bytes'
          % (dst, len(lines), len(blocks), BLOCK, len(index), 16 + len(index) + len(blocks) * BLOCK))


if __name__ == '__main__':
    main()
