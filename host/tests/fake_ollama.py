#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""A stand-in for Ollama's HTTP API, for host/tests/test_llm_gateway.c.

Listens on 127.0.0.1 at a port the OS picks and prints it as one line on
stdout, as the gateways do, so gateway_start_bin() can start it. Answers
GET /api/tags with --models, and POST /api/generate with fixed replies
chosen by the prompt -- including the shapes a real model gets wrong (a
paraphrased quote, a preamble line, a stray sentence in a word list), so
the gateway's checks are what the tests see, not the model's luck.
"""

import argparse
import json
import os
import re
import sys
import threading
import time
from http.server import BaseHTTPRequestHandler, HTTPServer

# The July smoke's paragraph (docs/milestones.md, T8.1): three real errors.
PARAGRAPH = ('The team are excited to announce there new product, '
             'which dont require any special setup.')

GRAMMAR_REPLY = '\n'.join([
    'Here are the issues I found:',                                    # no "::": dropped
    'team are :: Subject-verb agreement :: team is',
    'there new product :: Wrong word :: their new product',
    'dont require :: Missing apostrophe and agreement :: does not require',
    'the team is excited :: Paraphrased, not in the text :: x',        # not verbatim: dropped
    'σφάλμα :: Not in this paragraph :: x',                            # not in it: dropped
])

GREEK_PARAGRAPH = 'Τα παιδιά παίζει στον κήπο.'
GREEK_REPLY = 'παιδιά παίζει :: Συμφωνία υποκειμένου και ρήματος :: παιδιά παίζουν'


# Translation (M32): letters outside the marks become another script's, so
# a test can see what was translated and that the marks held. Words that
# steer the fake: TAGLOSS (every reply drops the marks), TAGFLAKY (the
# first reply for a text drops them, the second keeps them), TRFAIL (the
# server fails), PREAMBLE (the reply comes labelled and quoted).
GREEK = dict(zip('abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ',
                 'αβψδεφγηιξκλμνοπθρστυωςχυζΑΒΨΔΕΦΓΗΙΞΚΛΜΝΟΠΘΡΣΤΥΩΣΧΥΖ'))
CYRILLIC = dict(zip('abcdefghijklmnopqrstuvwxyz', 'абцдефгхийклмнопярстужвхыз'))
TAG = re.compile(r'(</?[sx]\d+/?>)')


def fake_translate(text, language, seen):
    table = GREEK if language == 'Greek' else CYRILLIC if language == 'Russian' else {}
    parts = TAG.split(text)
    out = ''.join(p if TAG.fullmatch(p) else ''.join(table.get(c, c) for c in p) for p in parts)
    seen[text] = seen.get(text, 0) + 1
    if 'TAGLOSS' in text or ('TAGFLAKY' in text and seen[text] == 1):
        out = TAG.sub('', out)
    if 'PREAMBLE' in text:
        out = 'Translation: "' + out + '"'
    return out


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def _send(self, obj):
        body = json.dumps(obj).encode('utf-8')
        self.send_response(200)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path != '/api/tags':
            self.send_error(404)
            return
        self._send({'models': [{'name': n} for n in self.server.models]})

    def do_POST(self):
        if self.path != '/api/generate':
            self.send_error(404)
            return
        req = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        prompt = req.get('prompt', '')
        self.server.log.write('%s\t%s\n' % (req.get('model'), prompt.split('\n')[0]))
        self.server.log.flush()
        if prompt.startswith('Correct the spelling'):
            # --llm-grammar-style rewrite: the paragraph, corrected.
            text = prompt.split('Text: ', 1)[1]
            if text == PARAGRAPH:
                reply = ('Text: "The team is excited to announce their new product, '
                         'which doesn\'t require any special setup."')
            elif 'OFFTOPIC' in text:
                reply = 'I am sorry, I cannot help with grammar today.'
            else:
                reply = text
            self._send({'model': req.get('model'), 'response': reply, 'done': True})
            return
        if prompt.startswith('Translate the text below into '):
            language = prompt[len('Translate the text below into '):].split('.', 1)[0]
            text = prompt.split('\n\nText: ', 1)[1]
            if 'TRFAIL' in text:
                self.send_error(500)
                return
            reply = fake_translate(text, language, self.server.seen)
            self._send({'model': req.get('model'), 'response': reply, 'done': True})
            return
        if 'SLOW' in prompt:
            time.sleep(5)
            reply = 'too late'
        elif prompt.startswith('Word: happy'):
            reply = 'glad, cheerful,  joyful , I hope these help, Glad, content,'
        elif prompt.startswith('Word: χαρούμενος'):
            reply = 'ευτυχισμένος, εύθυμος'
        elif prompt.startswith('Paragraph: ' + PARAGRAPH):
            reply = GRAMMAR_REPLY
        elif prompt.startswith('Paragraph: ' + GREEK_PARAGRAPH):
            reply = GREEK_REPLY
        elif prompt.startswith('Paragraph: '):
            reply = 'NONE'
        else:
            reply = 'You said: ' + prompt + ' -- Γεια σου!'
        self._send({'model': req.get('model'), 'response': reply, 'done': True})


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--models', default='gemma2:9b,deepseek-coder-v2:16b')
    ap.add_argument('--log', default=None, help='append "model<TAB>first prompt line" per request')
    args = ap.parse_args()
    srv = HTTPServer(('127.0.0.1', 0), Handler)
    srv.models = [m for m in args.models.split(',') if m]
    srv.seen = {}
    srv.log = open(args.log, 'a', encoding='utf-8') if args.log else open('/dev/null', 'w')
    print(srv.server_address[1], flush=True)
    sys.stdout.close()
    parent = os.getppid()

    def orphaned():
        # A test that failed before stopping this one must not leave it
        # serving forever: gone with the test binary that started it.
        while os.getppid() == parent:
            time.sleep(1)
        os._exit(0)

    threading.Thread(target=orphaned, daemon=True).start()
    srv.serve_forever()


if __name__ == '__main__':
    main()
