#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Time the gateway's LLM ops against a server (M25 T25.2).

Runs offload/gateway/llm_gateway.py's own Llm.handle -- the code a
vintage machine's request goes through -- for the July grammar paragraph
(three planted errors), a chat prompt and a thesaurus word, each run
--runs times after one warm-up, and prints the wall time of each and
what came back. For comparing one model on the Hailo-10H (hailo-ollama)
with the same model on the Pi's CPU (Ollama).

  llm_bench.py --url http://127.0.0.1:8000 --model qwen2.5-instruct:1.5b
"""

import argparse
import os
import struct
import sys
import time

_here = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [_here, os.path.join(_here, '..', '..', 'offload', 'gateway')]  # repo, or beside the gateway
from llm_gateway import Llm                      # noqa: E402
from wire_protocol import (STATUS_OK, OP_GRAMMAR_CHECK, OP_CHAT,   # noqa: E402
                           OP_THESAURUS)

PARAGRAPH = ('The team are excited to announce there new product, '
             'which dont require any special setup.').encode('utf-8')
PLANTED = (b'team are', b'there', b'dont')
CHAT = b'In one sentence, what is a word processor?'
WORD = b'happy'


def grammar_spans(payload):
    n = struct.unpack('>H', payload[:2])[0]
    pos, out = 2, []
    for _ in range(n):
        start, length, mlen = struct.unpack('>HHH', payload[pos:pos + 6])
        pos += 6 + mlen
        slen = struct.unpack('>H', payload[pos:pos + 2])[0]
        sugg = payload[pos + 2:pos + 2 + slen]
        pos += 2 + slen
        out.append((PARAGRAPH[start:start + length], sugg))
    return out


def words(payload):
    n = struct.unpack('>H', payload[:2])[0]
    pos, out = 2, []
    for _ in range(n):
        ln = struct.unpack('>H', payload[pos:pos + 2])[0]
        out.append(payload[pos + 2:pos + 2 + ln].decode('utf-8'))
        pos += 2 + ln
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--url', required=True)
    ap.add_argument('--model', required=True)
    ap.add_argument('--runs', type=int, default=3)
    ap.add_argument('--timeout-s', type=float, default=300.0)
    ap.add_argument('--grammar-style', choices=('quote', 'rewrite'), default='quote')
    a = ap.parse_args()
    llm = Llm(a.url, a.model, a.model, a.model, a.timeout_s, a.grammar_style)
    print('%s (grammar: %s)' % (llm.probe(), a.grammar_style))
    if not llm.available:
        return 1
    t0 = time.monotonic()
    llm.handle(OP_CHAT, b'Hello')
    print('warm-up (load): %.1f s' % (time.monotonic() - t0))
    for op, name, payload in ((OP_GRAMMAR_CHECK, 'grammar', PARAGRAPH),
                              (OP_CHAT, 'chat', CHAT), (OP_THESAURUS, 'thesaurus', WORD)):
        times = []
        for i in range(a.runs):
            t0 = time.monotonic()
            status, out = llm.handle(op, payload)
            times.append(time.monotonic() - t0)
            if status != STATUS_OK:
                print('  %s run %d: status %d' % (name, i + 1, status))
                continue
            if op == OP_GRAMMAR_CHECK:
                spans = grammar_spans(out)
                hit = sum(1 for p in PLANTED if any(p in s for s, _ in spans))
                desc = '%d issue(s), %d/3 planted: %s' % (
                    len(spans), hit, '; '.join('%s -> %s' % (s.decode(), g.decode())
                                               for s, g in spans))
            elif op == OP_CHAT:
                desc = out.decode('utf-8', 'replace').strip().replace('\n', ' ')[:160]
            else:
                desc = ', '.join(words(out))
            print('  %s run %d: %.1f s  %s' % (name, i + 1, times[-1], desc))
        print('%s: median %.1f s' % (name, sorted(times)[len(times) // 2]))
    return 0


if __name__ == '__main__':
    sys.exit(main())
