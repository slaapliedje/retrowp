#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""JIS X 0208 (as Windows' code page 932 has it) -> Unicode, WPJIS.TBL.

    python3 tools/make_jis_table.py [OUT]      (default build/WPJIS.TBL)

engine/include/jis.h reads it: "RWJT", u16 version 1, u16 rows 94, then
94 x 94 u16s, row by row, 0 where there is nothing. Big-endian; 17,680
bytes. From Python's cp932, NEC's row 13 included.
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def sjis(row, cell):
    lead = (row - 1) // 2 + 0x81
    if lead > 0x9F:
        lead += 0x40
    if row & 1:
        trail = cell + 0x3F + (1 if cell >= 64 else 0)
    else:
        trail = cell + 0x9E
    return bytes([lead, trail])


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, '..', 'build', 'WPJIS.TBL')
    t, n = [], 0
    for row in range(1, 95):
        for cell in range(1, 95):
            try:
                cp = ord(sjis(row, cell).decode('cp932'))
                n += 1
            except (UnicodeDecodeError, TypeError):
                cp = 0
            t.append(cp)
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    with open(out, 'wb') as f:
        f.write(b'RWJT' + struct.pack('>HH', 1, 94) + struct.pack('>%dH' % len(t), *t))
    print('%s: %d characters' % (out, n))


if __name__ == '__main__':
    main()
