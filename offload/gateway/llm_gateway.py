#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Grammar checking, chat, thesaurus and translation from a local LLM
(M25 T25.1; translation M32 T32.1).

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

Two ways to check grammar (--llm-grammar-style):
  quote    the C gateway's: the model lists QUOTE :: MESSAGE :: SUGGESTION
           lines, each kept only if its quote is in the paragraph. Needs a
           model that follows a format: gemma2 9B does; the 1.5B models
           the Hailo-10H runs did not once in testing (2026-11-28).
  rewrite  the model only corrects the paragraph, which small models do
           well, and the changes are found here by comparing the words of
           the two (difflib). Every offset still comes from this side; a
           reply too unlike the paragraph (a model that answered something
           else) is taken as no issues.

Differences from the C gateway, all deliberate:
  - a thesaurus word may be any letters, not only ASCII ones, so Greek
    (and the scripts to follow) get synonyms too;
  - JSON is the standard library's, so \\uXXXX escapes in a reply are
    decoded rather than dropped.

Translation (OFFLOAD_TRANSLATE) takes a language code, a NUL and a
paragraph whose formatting is marked <sN>...</sN> and <xN/> (the engine's
translate.h). The model is asked to keep the marks; a reply whose marks
differ from the request's is asked for once more, and the better of the
two goes back. The machine copes with broken marks (it keeps the words
and loses the formatting), so a reply is never refused for them.

Run on its own (LLM ops only) for a smoke test, or through odt_gateway.py
with --llm-url on the Pi.
"""

import difflib
import json
import re
import sys
import urllib.error
import urllib.request

from wire_protocol import (
    STATUS_OK, STATUS_ERR, STATUS_UNSUPPORTED,
    OP_THESAURUS, OP_GRAMMAR_CHECK, OP_CHAT, OP_TRANSLATE,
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
TRANSLATE_TEXT_MAX_BYTES = 6000     # the engine sends at most 1500 (WP_TRANSLATE_PIECE_MAX)
TRANSLATE_REPLY_MAX_BYTES = 24000
TRANSLATE_MIN_TIMEOUT_S = 300.0     # a 1500-byte piece on the Pi's CPU
TRANSLATE_TRIES = 2

# The engine's wp_translate_languages, by code: the name goes in the prompt.
LANGUAGES = {
    'en': 'English', 'fr': 'French', 'de': 'German', 'es': 'Spanish',
    'it': 'Italian', 'pt': 'Portuguese', 'nl': 'Dutch', 'sv': 'Swedish',
    'da': 'Danish', 'no': 'Norwegian', 'fi': 'Finnish', 'el': 'Greek',
    'ru': 'Russian', 'uk': 'Ukrainian', 'ja': 'Japanese',
}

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


REWRITE_PROMPT = (
    'Correct the spelling and grammar of the text below. Reply with ONLY the corrected '
    'text, nothing else. If it is already correct, reply with it unchanged.\n\nText: %s')
TRANSLATE_PROMPT = (
    'Translate the text below into %s. It is one paragraph of a longer document. '
    'The text contains markup tags such as <s1>, </s1> and <x1/>. Keep every tag exactly '
    'as written, around the translated words it belongs to; do not add, remove, renumber '
    'or translate any tag. Reply with ONLY the translated text: no notes, no quotes, no '
    'explanation.\n\nText: %s')
TRANSLATE_TAG = re.compile(r'</?[sSxX]\d{1,4} ?/?>')

REWRITE_MESSAGE = b'Suggested correction'
REWRITE_MIN_LIKENESS = 0.6     # below this the reply is not a correction of the paragraph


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
    the rest -- an empty token, a sentence the model added anyway, a
    word it already gave -- dropped rather than passed on."""
    words = []
    for tok in text.replace('\n', ',').split(','):
        tok = tok.strip(' \t\r')
        b = tok.encode('utf-8')
        if not tok or len(b) > THESAURUS_MAX_WORD_BYTES:
            continue
        if not all(c.isalpha() or c in "-'" for c in tok):
            continue
        if any(w.decode('utf-8').casefold() == tok.casefold() for w in words):
            continue                     # a model repeats itself ("joyful" twice)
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


def _tidy_rewrite(reply, original):
    """The corrected text alone: a "Text:" or "Corrected text:" label the
    model echoed, and quotes it wrapped the answer in, taken off."""
    text = reply.strip()
    text = re.sub(r'^(corrected text|corrected|text)\s*:\s*', '', text, flags=re.I)
    for q in ('"', "'", '\u201c\u201d'):
        a, b = (q[0], q[-1])
        if len(text) > 1 and text[0] == a and text[-1] == b and not original.startswith(a):
            text = text[1:-1].strip()
    return text


def parse_rewrite_issues(reply, paragraph):
    """Issues from a corrected paragraph: the words that differ between
    paragraph (the request's bytes) and the reply, found by difflib; each
    issue the original words' byte span, its suggestion the words that
    replace them. Words the model only added are suggested with the word
    before them (or after, at the start). Nothing when the paragraph is
    not UTF-8, or the reply is too unlike it to be its correction."""
    try:
        orig = paragraph.decode('utf-8')
    except UnicodeDecodeError:
        return []
    fixed = _tidy_rewrite(reply, orig)
    a = [(m.group(), m.start(), m.end()) for m in re.finditer(r'\S+', orig)]
    b = [m.group() for m in re.finditer(r'\S+', fixed)]
    if not a or not b:
        return []
    sm = difflib.SequenceMatcher(None, [w for w, _, _ in a], b, autojunk=False)
    if sm.ratio() < REWRITE_MIN_LIKENESS:
        return []

    def byte_at(i):
        return len(orig[:i].encode('utf-8'))

    issues = []
    for tag, i1, i2, j1, j2 in sm.get_opcodes():
        if tag == 'equal':
            continue
        if tag == 'insert':
            if i1 > 0:
                i1, i2, sugg = i1 - 1, i1, ' '.join([a[i1 - 1][0]] + b[j1:j2])
            else:
                i1, i2, sugg = 0, 1, ' '.join(b[j1:j2] + [a[0][0]])
        else:
            sugg = ' '.join(b[j1:j2])
        start, end = byte_at(a[i1][1]), byte_at(a[i2 - 1][2])
        if start > 0xFFFF or end - start > 0xFFFF:
            continue
        issues.append((start, end - start, REWRITE_MESSAGE,
                       clip_utf8(sugg.encode('utf-8'), GRAMMAR_SUGG_MAX_BYTES)))
        if len(issues) == GRAMMAR_MAX_ISSUES:
            break
    return issues


def tag_signature(text):
    """The marks in text, normalised and sorted: two texts whose marks
    agree have the same signature."""
    return sorted(re.sub(r'[ ]', '', t).lower() for t in TRANSLATE_TAG.findall(text))


def tidy_translation(reply, original):
    """A model's translation without what models add round it: a
    'Text:' or 'Translation:' label, quotes the original did not have."""
    t = reply.strip()
    t = re.sub(r'^(text|translation|translated text)\s*:\s*', '', t, flags=re.I)
    if len(t) >= 2 and t[0] == t[-1] and t[0] in '"\'' and original.strip()[:1] != t[0]:
        t = t[1:-1].strip()
    for q in (('\u201c', '\u201d'), ('\u00ab', '\u00bb')):
        if t.startswith(q[0]) and t.endswith(q[1]) and not original.strip().startswith(q[0]):
            t = t[1:-1].strip()
    return t


def _model_listed(model, names):
    """Ollama lists "gemma2:9b", and "phi3" as "phi3:latest"."""
    for n in names:
        if n == model or (':' not in model and n == model + ':latest'):
            return True
    return False


class Llm:
    """One LLM server and the model each op uses."""

    def __init__(self, url, thesaurus_model, grammar_model, chat_model,
                 timeout_s=DEFAULT_TIMEOUT_S, grammar_style='quote', translate_model=None):
        self.url = url.rstrip('/')
        self.grammar_style = grammar_style
        self.models = {OP_THESAURUS: thesaurus_model,
                       OP_GRAMMAR_CHECK: grammar_model,
                       OP_CHAT: chat_model,
                       OP_TRANSLATE: translate_model or chat_model}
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
            ((OP_THESAURUS, 'thesaurus'), (OP_GRAMMAR_CHECK, 'grammar'), (OP_CHAT, 'chat'),
             (OP_TRANSLATE, 'translate'))
            if op in self.available) or 'none of its models')
        if missing:
            line += '; not on the server: %s' % ', '.join(missing)
        return line

    def ops_supported(self):
        bits = 0
        for op in self.available:
            bits |= 1 << op
        return bits

    def generate(self, model, prompt, timeout_s=None):
        """The model's whole reply to prompt, or None when the server
        fails or does not answer in time."""
        body = json.dumps({'model': model, 'prompt': prompt, 'stream': False}).encode('utf-8')
        req = urllib.request.Request(self.url + '/api/generate', data=body,
                                     headers={'Content-Type': 'application/json'})
        try:
            with urllib.request.urlopen(req, timeout=timeout_s or self.timeout_s) as r:
                reply = json.load(r).get('response')
        except (OSError, ValueError, AttributeError):
            return None
        return reply if isinstance(reply, str) else None

    def translate(self, payload):
        """OFFLOAD_TRANSLATE: code NUL text -> the text in that language."""
        code, sep, text = payload.partition(b'\0')
        name = LANGUAGES.get(code.decode('ascii', 'replace'))
        if not sep or name is None:
            return STATUS_ERR, b''
        text = clip_utf8(text, TRANSLATE_TEXT_MAX_BYTES).decode('utf-8', 'replace')
        if not text.strip():
            return STATUS_ERR, b''
        want = tag_signature(text)
        best = None
        for _ in range(TRANSLATE_TRIES):
            reply = self.generate(self.models[OP_TRANSLATE], TRANSLATE_PROMPT % (name, text),
                                  max(self.timeout_s, TRANSLATE_MIN_TIMEOUT_S))
            if reply is None:
                break
            reply = tidy_translation(reply, text)
            if not reply:
                continue
            if tag_signature(reply) == want:
                best = reply
                break
            if best is None:
                best = reply
        if best is None:
            return STATUS_ERR, b''
        return STATUS_OK, clip_utf8(best.encode('utf-8'), TRANSLATE_REPLY_MAX_BYTES)

    def handle(self, op, payload):
        """(status, payload) for one of the LLM ops; UNSUPPORTED for
        any other, or for one whose model the server lacked."""
        if op not in self.available:
            return STATUS_UNSUPPORTED, b''
        if op == OP_TRANSLATE:
            return self.translate(payload)
        if op == OP_THESAURUS:
            word = clip_utf8(payload, WORD_MAX_BYTES).decode('utf-8', 'replace')
            text = self.generate(self.models[op], THESAURUS_PROMPT % (word, THESAURUS_MAX_WORDS))
            if text is None:
                return STATUS_ERR, b''
            return STATUS_OK, encode_word_list(parse_word_list(text))
        if op == OP_GRAMMAR_CHECK:
            para = clip_utf8(payload, PARAGRAPH_MAX_BYTES)
            rewrite = self.grammar_style == 'rewrite'
            text = self.generate(self.models[op], (REWRITE_PROMPT if rewrite else GRAMMAR_PROMPT)
                                 % para.decode('utf-8', 'replace'))
            if text is None:
                return STATUS_ERR, b''
            issues = parse_rewrite_issues(text, para) if rewrite else parse_grammar_issues(text, para)
            return STATUS_OK, encode_grammar_issues(issues)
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
    (('--llm-translate-model',), {'default': None, 'metavar': 'NAME',
                                  'help': 'for TRANSLATE; default the chat model'}),
    (('--llm-grammar-style',), {'default': 'quote', 'choices': ('quote', 'rewrite'),
                                'help': 'quote: the model lists each issue (needs a model '
                                        'that follows a format, ~9B); rewrite: the model '
                                        'corrects the paragraph and the changes are found '
                                        'here (small models, the Hailo-10H). Default quote'}),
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
              args.llm_timeout_s, args.llm_grammar_style,
              args.llm_translate_model or one)
    print('%s: %s (grammar: %s)' % (who, llm.probe(), args.llm_grammar_style),
          file=sys.stderr, flush=True)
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
