#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Romaji -> hiragana, as SKK and most Japanese IMEs take it, into
engine/src/romaji_table.h (engine/src/romaji.c's table).

Run from the repo root:  python3 tools/make_romaji_table.py

Hepburn (shi, chi, tsu, ja, fu) and kunrei (si, ti, tu, zya, hu) both,
x or l before a kana for the small one (xa, ltu, xya), nn and n' for n.
A doubled consonant (kk) and n before a consonant are romaji.c's rules,
not entries. Every entry is at most four letters and two kana; the table
is sorted for a binary search.
"""
import os
import sys
T = {}
def add(r, k): 
    assert r not in T or T[r] == k, r
    T[r] = k
V = 'aiueo'
rows = {
 '': 'あいうえお', 'k': 'かきくけこ', 'g': 'がぎぐげご', 's': 'さしすせそ', 'z': 'ざじずぜぞ',
 't': 'たちつてと', 'd': 'だぢづでど', 'n': 'なにぬねの', 'h': 'はひふへほ', 'b': 'ばびぶべぼ',
 'p': 'ぱぴぷぺぽ', 'm': 'まみむめも', 'r': 'らりるれろ', 'x': 'ぁぃぅぇぉ', 'l': 'ぁぃぅぇぉ',
}
for c, ks in rows.items():
    for v, k in zip(V, ks): add(c + v, k)
for v, k in zip('auo', 'やゆよ'): add('y' + v, k)
add('ye', 'いぇ')
for v, k in zip(V, ['わ', 'うぃ', 'う', 'うぇ', 'を']): add('w' + v, k)
# yoon: consonant + y + a/u/o (and e)
yo = {'k': 'き', 'g': 'ぎ', 's': 'し', 'z': 'じ', 't': 'ち', 'c': 'ち', 'd': 'ぢ', 'n': 'に',
      'h': 'ひ', 'b': 'び', 'p': 'ぴ', 'm': 'み', 'r': 'り', 'j': 'じ', 'f': 'ふ', 'v': 'ゔ'}
for c, base in yo.items():
    for v, s in zip('auoei', 'ゃゅょぇぃ'):
        if v == 'i' and c not in 'tdk': continue
        add(c + 'y' + v, base + s)
# Hepburn
for v, s in zip('auoe', 'ゃゅょぇ'):
    add('sh' + v, 'し' + s); add('ch' + v, 'ち' + s); add('j' + v, 'じ' + s)
add('shi', 'し'); add('chi', 'ち'); add('tsu', 'つ'); add('ji', 'じ'); add('fu', 'ふ')
for v, k in zip('aieo', ['ふぁ', 'ふぃ', 'ふぇ', 'ふぉ']): add('f' + v, k)
for v, k in zip(V, ['ゔぁ', 'ゔぃ', 'ゔ', 'ゔぇ', 'ゔぉ']): add('v' + v, k)
for v, k in zip('aieo', ['つぁ', 'つぃ', 'つぇ', 'つぉ']): add('ts' + v, k)
add('thi', 'てぃ'); add('dhi', 'でぃ'); add('twu', 'とぅ'); add('dwu', 'どぅ')
add('ca', 'か'); add('cu', 'く'); add('co', 'こ'); add('ci', 'し'); add('ce', 'せ')
add('qa', 'くぁ'); add('qi', 'くぃ'); add('qu', 'く'); add('qe', 'くぇ'); add('qo', 'くぉ')
# small kana
for p in 'xl':
    for v, s in zip('auo', 'ゃゅょ'): add(p + 'y' + v, s)
    add(p + 'tu', 'っ'); add(p + 'tsu', 'っ'); add(p + 'wa', 'ゎ'); add(p + 'ka', 'ゕ'); add(p + 'ke', 'ゖ')
add('nn', 'ん'); add("n'", 'ん')
add('wyi', 'ゐ'); add('wye', 'ゑ')
assert max(len(r) for r in T) <= 4
items = sorted(T.items())
out = []
print = lambda s='': out.append(s)
print('/* Generated: romaji, then up to two hiragana. %d entries. */' % len(items))
print('static const romaji_entry k_romaji[] = {   /* sorted by romaji */')
for r, k in items:
    cps = [ord(c) for c in k] + [0] * (2 - len(k))
    rr = r.replace("'", "\\'")
    print('    { "%s", 0x%04X, 0x%04X },' % (r.replace('\\', '\\\\'), cps[0], cps[1]))
print('};')

path = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'engine', 'src', 'romaji_table.h')
with open(path, 'w', encoding='ascii') as f:
    f.write('/* SPDX-License-Identifier: GPL-2.0-or-later */\n'
            '/* tools/make_romaji_table.py writes this file: edit that, not this. */\n')
    f.write('\n'.join(out) + '\n')
sys.stdout.write('%s: %d entries\n' % (path, len(items)))
