# SPDX-License-Identifier: GPL-2.0-or-later
"""OFFLOAD_KANA (M27 T27.4): a kana reading -> its Kanji, from a bigger
SKK dictionary than a vintage machine keeps (SKK-JISYO.L, 175,000
readings, 4.5 MB; GPL-2.0-or-later as RetroWP is).

The machine sends the whole reading (UTF-8 hiragana) and gets back, as
engine/src/kanaconv.c would have worked it out from its own WPSKK.DIC:
the reading whole if the dictionary has it, else the longest stem with an
ending of up to three kana keyed by the ending's first romaji letter
(たべる as たb: 食 + べる). Reply: u8 the ending's length in kana, then the
candidates "/c1/c2/.../" in UTF-8; an empty reply when there are none, so
the machine falls back on its own dictionary.

    --kana-dict PATH    an SKK dictionary (EUC-JP), e.g. SKK-JISYO.L
"""

import sys

from wire_protocol import STATUS_OK, STATUS_ERR

KANA_ARGS = [
    (('--kana-dict',), {'default': None,
                        'help': 'an SKK dictionary (EUC-JP) for OFFLOAD_KANA'}),
]

# The letter SKK keys an ending by, per hiragana: kanaconv.c's table.
_ROWS = [
    ('ぁあ', 'a'), ('ぃい', 'i'), ('ぅう', 'u'), ('ぇえ', 'e'), ('ぉお', 'o'),
    ('かきくけこ', 'k'), ('がぎぐげご', 'g'), ('さしすせそ', 's'), ('ざずぜぞ', 'z'), ('じ', 'zj'),
    ('たってと', 't'), ('ち', 'tc'), ('つ', 't'), ('だぢづでど', 'd'), ('なにぬねの', 'n'),
    ('はひふへほ', 'h'), ('ばびぶべぼ', 'b'), ('ぱぴぷぺぽ', 'p'), ('まみむめも', 'm'),
    ('ゃやゅゆょよ', 'y'), ('らりるれろ', 'r'), ('ゎわを', 'w'), ('ん', 'n'),
]
LETTERS = {}
for kana, letters in _ROWS:
    for k in kana:
        LETTERS[k] = letters


def load_dict(path):
    out = {}
    with open(path, 'rb') as f:
        for raw in f:
            line = raw.decode('euc_jp', errors='replace').rstrip('\n')
            if not line or line.startswith(';'):
                continue
            reading, _, rest = line.partition(' /')
            if not reading or ' ' in reading:
                continue
            cands = out.setdefault(reading, [])
            for c in rest.split('/'):
                c = c.split(';', 1)[0]
                if c and not c.startswith('(') and '�' not in c and c not in cands:
                    cands.append(c)
    return {r: c for r, c in out.items() if c}


def lookup(table, reading):
    """(ending length, candidates) for reading, or (0, [])."""
    if reading in table:
        return 0, table[reading]
    n = len(reading)
    for i in range(n - 1, 0, -1):
        if n - i > 3:
            break
        for letter in LETTERS.get(reading[i], ''):
            key = reading[:i] + letter
            if key in table:
                return n - i, table[key]
    return 0, []


class KanaDict:
    def __init__(self, path):
        self.table = load_dict(path)

    def handle(self, payload):
        try:
            reading = payload.decode('utf-8')
        except UnicodeDecodeError:
            return STATUS_ERR, b''
        okuri, cands = lookup(self.table, reading)
        if not cands:
            return STATUS_OK, b''
        return STATUS_OK, bytes([okuri]) + ('/' + '/'.join(cands) + '/').encode('utf-8')


def kana_setup(args, name):
    """A KanaDict when --kana-dict names a readable one, else None."""
    if not getattr(args, 'kana_dict', None):
        return None
    try:
        kd = KanaDict(args.kana_dict)
    except OSError as e:
        print('%s: no kana dictionary at %s (%s)' % (name, args.kana_dict, e), file=sys.stderr, flush=True)
        return None
    print('%s: kana dictionary %s, %d readings' % (name, args.kana_dict, len(kd.table)), file=sys.stderr, flush=True)
    return kd
