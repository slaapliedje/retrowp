#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Grammar checking, chat and thesaurus from a local LLM (M25 T25.1).

The Pi's half of RetroWP's AI help, written for the Python gateway the
Pi already runs (odt_gateway.py imports this; one serial port means one
gateway process). It is a port of ollama_gateway.c: the same three ops,
the same prompts, the same parsing and the same rule that matters most:

  NEVER TRUST THE MODEL'S OWN POSITIONS. A grammar issue goes back to
  the machine as a byte offset and length in its paragraph, and a
  token-based model cannot count bytes. So the model is asked to quote
  the faulty text verbatim, the quote is found in the ORIGINAL request
  bytes by a plain substring search, and the offset is that match's. A
  quote not found verbatim -- paraphrased, or made up -- is dropped.
  Every issue a machine receives points at text really in its paragraph.

The LLM is anything that speaks Ollama's HTTP API (POST /api/generate,
GET /api/tags): Ollama itself on the Pi's CPU or a PC, or Hailo's
hailo-ollama on the AI HAT+ 2's Hailo-10H. Its address and the models
are command-line flags. An op is advertised in CAPS only when, at
start-up, the server answers /api/tags and lists that op's model: a
gateway whose LLM is missing says so instead of failing every request.

Differences from the C gateway, both deliberate:
  - a thesaurus word may be any letters, not only ASCII ones, so Greek
    (and the scripts to follow) get synonyms too;
  - JSON is the standard library's, so \\uXXXX escapes in a reply are
    decoded rather than dropped.

Run on its own (LLM ops only) for a smoke test, or through odt_gateway.py
with --llm-url on the Pi.
"""

import json
import sys
import urllib.error
import urllib.request

from wire_protocol import (
    STATUS_OK, STATUS_ERR, STATUS_UNSUPPORTED,
    OP_THESAURUS, OP_GRAMMAR_CHECK, OP_CHAT,
    parse_gateway_args, run_gateway_with_args,
)

# ollama_gateway.c's defaults and bounds, kept equal so the two answer alike.
DEFAULT_THESAURUS_MODEL = 'deepseek-coder-v2:16b'
DEFAULT_GRAMMAR_MODEL = 'gemma2:9b'
DEFAULT_CHAT_MODEL = 'gemma2:9b'
DEFAULT_TIMEOUT_S = 60.0      # a cold model takes ~20 s to load before it answers
PROBE_TIMEOUT_S = 5.0

THESAURUS_MAX_WORDS = 8
THESAURUS_MAX_WORD_BYTES = 63
WORD_MAX_BYTES = 128          # the incoming THESAURUS word, truncated to this
GRAMMAR_MAX_ISSUES = 16
GRAMMAR_QUOTE_MAX_BYTES = 255
GRAMMAR_MSG_MAX_BYTES = 159
GRAMMAR_SUGG_MAX_BYTES = 159
PARAGRAPH_MAX_BYTES = 2000    # the incoming GRAMMAR_CHECK paragraph, truncated to this
CHAT_PROMPT_MAX_BYTES = 2000
CHAT_REPLY_MAX_BYTES = 8192

# The prompts are ollama_gateway.c's, word for word: each was settled by
# trying models against it (docs/formats/offload-protocol.md).
THESAURUS_PROMPT = (
    'Word: %s\nList up to %d English synonyms for this word. Reply with ONLY a '
    'comma-separated list of words, no numbering, no explanation. If you do not know '
    'this word or it has no synonyms, reply with an empty line.')
GRAMMAR_PROMPT = (
    'Paragraph: %s\nFind grammar and usage issues in this paragraph. For each issue, '
    'output one line in EXACTLY this format, no other words on the line:\n'
    'QUOTE :: MESSAGE :: SUGGESTION\nExample line: teh dog :: Misspelled word :: the dog\n'
    'QUOTE must be copied verbatim, character for character, from the paragraph above '
    '-- do not paraphrase it. Do not repeat the words QUOTE, MESSAGE, or SUGGESTION '
    'anywhere in your output; use only the :: separator. Output ONLY these lines, no '
    'numbering, no preamble, no summary. If there are no issues, output exactly: NONE')


def clip_utf8(b, limit):
    """b cut to at most limit bytes, never inside a character."""
    if len(b) <= limit:
        return b
    b = b[:limit]
    return b.decode('utf-8', 'ignore').encode('utf-8')


def _u16(n):
    return bytes(((n >> 8) & 0xFF, n & 0xFF))


def encode_word_list(words):
    """gw_encode_word_list: u16 count, then count x (u16 len, bytes)."""
    out = bytearray(_u16(len(words)))
    for w in words:
        out += _u16(len(w)) + w
    return bytes(out)


def encode_grammar_issues(issues):
    """gw_encode_grammar_issues: u16 count, then count x (u16 start,
    u16 len, u16 msg_len + bytes, u16 sugg_len + bytes)."""
    out = bytearray(_u16(len(issues)))
    for start, length, msg, sugg in issues:
        out += _u16(start) + _u16(length) + _u16(len(msg)) + msg + _u16(len(sugg)) + sugg
    return bytes(out)


def parse_word_list(text):
    """Comma/newline separated tokens, trimmed; only those that look like
    one word (letters, hyphen, apostrophe; at most 63 bytes) are kept,
    the rest -- an empty token, a sentence the model added anyway --
    dropped rather than passed on."""
    words = []
    for tok in text.replace('\n', ',').split(','):
        tok = tok.strip(' \t\r')
        b = tok.encode('utf-8')
        if not tok or len(b) > THESAURUS_MAX_WORD_BYTES:
            continue
        if not all(c.isalpha() or c in "-'" for c in tok):
            continue
        words.append(b)
        if len(words) == THESAURUS_MAX_WORDS:
            break
    return words


def parse_grammar_issues(text, paragraph):
    """The model's QUOTE :: MESSAGE :: SUGGESTION lines, each kept only
    when its QUOTE is found verbatim in paragraph (the request's bytes);
    the offset is where it was found. A line of any other shape (NONE,
    a preamble, a model that ignored the format) is dropped."""
    issues = []
    for line in text.split('\n'):
        parts = line.split('::', 2)
        if len(parts) != 3:
            continue
        quote = clip_utf8(parts[0].strip(' \t\r').encode('utf-8'), GRAMMAR_QUOTE_MAX_BYTES)
        if not quote:
            continue
        at = paragraph.find(quote)
        if at < 0 or at > 0xFFFF:
            continue
        msg = clip_utf8(parts[1].strip(' \t\r').encode('utf-8'), GRAMMAR_MSG_MAX_BYTES)
        sugg = clip_utf8(parts[2].strip(' \t\r').encode('utf-8'), GRAMMAR_SUGG_MAX_BYTES)
        issues.append((at, len(quote), msg, sugg))
        if len(issues) == GRAMMAR_MAX_ISSUES:
            break
    return issues


def _model_listed(model, names):
    """Ollama lists "gemma2:9b", and "phi3" as "phi3:latest"."""
    for n in names:
        if n == model or (':' not in model and n == model + ':latest'):
            return True
    return False


class Llm:
    """One LLM server and the model each op uses."""

    def __init__(self, url, thesaurus_model, grammar_model, chat_model,
                 timeout_s=DEFAULT_TIMEOUT_S):
        self.url = url.rstrip('/')
        self.models = {OP_THESAURUS: thesaurus_model,
                       OP_GRAMMAR_CHECK: grammar_model,
                       OP_CHAT: chat_model}
        self.timeout_s = timeout_s
        self.available = set()

    def probe(self):
        """Which ops the server can answer: GET /api/tags, and each op
        whose model it lists. Returns a line for the log."""
        try:
            with urllib.request.urlopen(self.url + '/api/tags', timeout=PROBE_TIMEOUT_S) as r:
                names = [m.get('name', '') for m in json.load(r).get('models', [])]
        except (OSError, ValueError, AttributeError) as e:
            self.available = set()
            return 'no LLM at %s (%s)' % (self.url, e)
        self.available = {op for op, m in self.models.items() if _model_listed(m, names)}
        missing = sorted(set(self.models.values()) - {self.models[op] for op in self.available})
        line = 'LLM at %s: %s' % (self.url, ', '.join(
            '%s=%s' % (n, self.models[op]) for op, n in
            ((OP_THESAURUS, 'thesaurus'), (OP_GRAMMAR_CHECK, 'grammar'), (OP_CHAT, 'chat'))
            if op in self.available) or 'none of its models')
        if missing:
            line += '; not on the server: %s' % ', '.join(missing)
        return line

    def ops_supported(self):
        bits = 0
        for op in self.available:
            bits |= 1 << op
        return bits

    def generate(self, model, prompt):
        """The model's whole reply to prompt, or None when the server
        fails or does not answer in time."""
        body = json.dumps({'model': model, 'prompt': prompt, 'stream': False}).encode('utf-8')
        req = urllib.request.Request(self.url + '/api/generate', data=body,
                                     headers={'Content-Type': 'application/json'})
        try:
            with urllib.request.urlopen(req, timeout=self.timeout_s) as r:
                reply = json.load(r).get('response')
        except (OSError, ValueError, AttributeError):
            return None
        return reply if isinstance(reply, str) else None

    def handle(self, op, payload):
        """(status, payload) for one of the three ops; UNSUPPORTED for
        any other, or for one whose model the server lacked."""
        if op not in self.available:
            return STATUS_UNSUPPORTED, b''
        if op == OP_THESAURUS:
            word = clip_utf8(payload, WORD_MAX_BYTES).decode('utf-8', 'replace')
            text = self.generate(self.models[op], THESAURUS_PROMPT % (word, THESAURUS_MAX_WORDS))
            if text is None:
                return STATUS_ERR, b''
            return STATUS_OK, encode_word_list(parse_word_list(text))
        if op == OP_GRAMMAR_CHECK:
            para = clip_utf8(payload, PARAGRAPH_MAX_BYTES)
            text = self.generate(self.models[op], GRAMMAR_PROMPT % para.decode('utf-8', 'replace'))
            if text is None:
                return STATUS_ERR, b''
            return STATUS_OK, encode_grammar_issues(parse_grammar_issues(text, para))
        prompt = clip_utf8(payload, CHAT_PROMPT_MAX_BYTES).decode('utf-8', 'replace')
        text = self.generate(self.models[op], prompt)
        if text is None:
            return STATUS_ERR, b''
        return STATUS_OK, clip_utf8(text.encode('utf-8'), CHAT_REPLY_MAX_BYTES)


# Flags for any gateway that offers the LLM ops (this one, odt_gateway.py).
LLM_ARGS = [
    (('--llm-url',), {'default': None, 'metavar': 'URL',
                      'help': 'answer GRAMMAR_CHECK, CHAT and THESAURUS from the '
                              'Ollama-compatible LLM server at URL (Ollama: '
                              'http://127.0.0.1:11434; hailo-ollama on the AI HAT+ 2)'}),
    (('--llm-model',), {'default': None, 'metavar': 'NAME',
                        'help': 'one model for all three ops (each flag below overrides it)'}),
    (('--llm-thesaurus-model',), {'default': None, 'metavar': 'NAME',
                                  'help': 'default %s' % DEFAULT_THESAURUS_MODEL}),
    (('--llm-grammar-model',), {'default': None, 'metavar': 'NAME',
                                'help': 'default %s' % DEFAULT_GRAMMAR_MODEL}),
    (('--llm-chat-model',), {'default': None, 'metavar': 'NAME',
                             'help': 'default %s' % DEFAULT_CHAT_MODEL}),
    (('--llm-timeout-s',), {'default': DEFAULT_TIMEOUT_S, 'type': float, 'metavar': 'S',
                            'help': 'how long one answer may take (default %g; a cold '
                                    'model loads first)' % DEFAULT_TIMEOUT_S}),
]


def llm_setup(args, who):
    """The Llm the flags describe, probed, or None without --llm-url."""
    if not args.llm_url:
        return None
    one = args.llm_model
    llm = Llm(args.llm_url,
              args.llm_thesaurus_model or one or DEFAULT_THESAURUS_MODEL,
              args.llm_grammar_model or one or DEFAULT_GRAMMAR_MODEL,
              args.llm_chat_model or one or DEFAULT_CHAT_MODEL,
              args.llm_timeout_s)
    print('%s: %s' % (who, llm.probe()), file=sys.stderr, flush=True)
    return llm


def main():
    args = parse_gateway_args(__doc__, LLM_ARGS)
    llm = llm_setup(args, 'llm-gateway')
    if llm is None:
        print('llm-gateway: --llm-url is required', file=sys.stderr)
        return 2
    return run_gateway_with_args(args, llm.handle, llm.ops_supported(), 'llm-gateway')


if __name__ == '__main__':
    sys.exit(main() or 0)
