#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Standalone document-conversion gateway: ODT<->RTF and RTF->PDF (M7
T7.2, T7.3).

A third offload/gateway executable, alongside mock_gateway.c (fixture-
backed THESAURUS/SPELL_CHECK) and ollama_gateway.c (real-LLM-backed
THESAURUS). This one answers OFFLOAD_CONVERT_IMPORT for format_id=ODT
or format_id=DOCX (Word, read by docx_reader.py),
and OFFLOAD_CONVERT_EXPORT for format_id=ODT, PDF or DOCX (docx_writer.py) --
and OFFLOAD_PRINT -- the PDF, printed on this machine's printer -- when
it has one to print on (--printer / --print-dir, below) -- and keeps
documents for the machines that send them, with OFFLOAD_STORE, LIST and
FETCH (doc_store.py, or doc_store_git.py with --store-git), when given a
folder for them (--store). It is also the Pi's AI, so that one gateway
serves the one serial port: GRAMMAR_CHECK, CHAT and THESAURUS from an
Ollama-compatible LLM with --llm-url (llm_gateway.py, M25 T25.1), and
DICTATE with --dictate (whisper_gateway.py). Everything else
responds OFFLOAD_UNSUPPORTED. There is deliberately no
PDF *import*: PDF has no general, reliable text-reconstruction guarantee
(docs/formats/offload-protocol.md has the reasoning), so it is export-only.

Written in Python, not C, per CLAUDE.md's explicit allowance
("offload/gateway: the Pi-side gateway (modern C/Python)"): ODT is a ZIP
of XML, and Python's stdlib (zipfile, xml.etree) makes that tractable in
a few hundred lines instead of hand-rolling DEFLATE and an XML parser in
C -- the same "don't reinvent a real subsystem" judgment call
docs/services/spell.md already made about not building a Hunspell-
compatible affix engine from scratch.

Design decision (docs/formats/offload-protocol.md has the full writeup):
RTF is the wire-level interchange format, not the internal document
model. The engine always ships/receives RTF across this op, using its
own already-tested format_rtf_import/format_rtf_export -- this gateway
only ever needs to convert ODT <-> RTF, and specifically RTF in the ONE
shape format_rtf_export produces / format_rtf_import accepts (documented
exactly in docs/formats/rtf.md), not arbitrary third-party RTF. That is
what makes a from-scratch RTF reader/writer here tractable: it is a
narrow, fully-specified target, not a general RTF implementation.

Re-implements the wire protocol (magic/version/type/op/status/seq/
length/payload/CRC16-CCITT-FALSE, HELLO/CAPS handshake) independently in
Python rather than sharing code with offload/transport/wire.c (which is
C) -- exactly like mock_gateway.c and ollama_gateway.c don't share code
with each other beyond gw_common.c (also C-only); a Python gateway has
no analogous shared module to link against, so it re-derives the same
documented byte layout from docs/formats/offload-protocol.md instead,
resyncing on the magic as wire.c's reader does (see wire_protocol.py).
"""

import io
import os
import re
import shutil
import struct
import subprocess
import sys
import time
import zipfile
import zlib
from xml.sax.saxutils import escape as xml_escape
import xml.etree.ElementTree as ET

from wire_protocol import (
    STATUS_OK, STATUS_UNSUPPORTED, STATUS_ERR,
    OP_CONVERT_IMPORT, OP_CONVERT_EXPORT, OP_PRINT, OP_PRINT_OPTIONS,
    OP_STORE, OP_LIST, OP_FETCH, OP_DICTATE,
    OP_THESAURUS, OP_GRAMMAR_CHECK, OP_CHAT, OP_KANA, OP_TRANSLATE,
    parse_gateway_args, run_gateway_with_args,
)
from llm_gateway import LLM_ARGS, llm_setup
from whisper_gateway import DICTATE_ARGS, dictate_setup, handle_dictate
from kana_gateway import KANA_ARGS, kana_setup
from doc_store import DocStore, DEFAULT_VERSIONS
from doc_store_git import GitDocStore, GitStoreError
from docx_reader import docx_bytes_to_paragraphs
from docx_writer import paragraphs_to_docx_bytes
import unicodedata
import ttf_embed

FORMAT_ODT = 1
FORMAT_PDF = 2
FORMAT_DOCX = 3   # docx_reader.py in, docx_writer.py out

# ---------------------------------------------------------------------
# ODF (ODT) unit conversion
# ---------------------------------------------------------------------

_ODF_LEN_RE = re.compile(r'^(-?[0-9.]+)(in|cm|mm|pt|px)?$')


def twips_from_odf_len(s):
    if not s:
        return 0
    m = _ODF_LEN_RE.match(s.strip())
    if not m:
        return 0
    val = float(m.group(1))
    unit = m.group(2) or 'in'
    inches = {'in': val, 'cm': val / 2.54, 'mm': val / 25.4,
              'pt': val / 72.0, 'px': val / 96.0}[unit]
    return int(round(inches * 1440))


def odf_len_from_twips(twips):
    return '%.4fin' % (twips / 1440.0)


_ODF_NS = {
    'office': 'urn:oasis:names:tc:opendocument:xmlns:office:1.0',
    'text': 'urn:oasis:names:tc:opendocument:xmlns:text:1.0',
    'style': 'urn:oasis:names:tc:opendocument:xmlns:style:1.0',
    'fo': 'urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0',
    'svg': 'urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0',
    'dc': 'http://purl.org/dc/elements/1.1/',
}


def _q(prefix, local):
    return '{%s}%s' % (_ODF_NS[prefix], local)


def _new_para():
    # sl/slmult: RTF line spacing; tabs: [(position_twips, kind)] with kind
    # one of 'left', 'right', 'center', 'decimal' -- the same stops the
    # engine lays out with (docmodel.h), from the column's left edge.
    return {'align': 'left', 'li': 0, 'ri': 0, 'fi': 0, 'sb': 0, 'sa': 0,
            'sl': 0, 'slmult': 0, 'tabs': [], 'runs': []}


def _new_run():
    # font: the face's name, None for the reader's default; family: RTF's
    # generic family word without the 'f' ('roman', 'swiss', 'modern',
    # 'script', 'decor'), None for unknown -- what a PDF picks its
    # built-in face by and an ODT declares as the generic family.
    return {'b': False, 'i': False, 'ul': False, 'strike': False, 'outl': False, 'super': False, 'sub': False,
            'size_twips': 240, 'color': None, 'font': None, 'family': None, 'text': ''}


# Margin notes (M30 T30.8; the engine's annot.h): a run under a note
# carries 'cmt', (id, text) -- the same tuple on every run of one note,
# which may run on across paragraphs. Every format writes a note where
# its first run starts and its last run ends.
def note_edges(paragraphs):
    """(starts, ends): dicts of (paragraph, run) -> the note that starts
    before that run / ends after it."""
    flat = [(pi, ri, r) for pi, p in enumerate(paragraphs) for ri, r in enumerate(p.get('runs') or [])]
    starts, ends = {}, {}
    for k, (pi, ri, r) in enumerate(flat):
        c = r.get('cmt')
        if not c:
            continue
        before = flat[k - 1][2].get('cmt') if k > 0 else None
        after = flat[k + 1][2].get('cmt') if k + 1 < len(flat) else None
        if not before or before[0] != c[0]:
            starts[(pi, ri)] = c
        if not after or after[0] != c[0]:
            ends[(pi, ri)] = c
    return starts, ends


def _mark_note(paragraphs, start, end, note):
    """Runs from (paragraph, run) start up to end, exclusive, given note.
    paragraphs may include the one still being read, last."""
    (p0, r0), (p1, r1) = start, end
    for pi in range(p0, min(p1, len(paragraphs) - 1) + 1):
        runs = paragraphs[pi].get('runs') or []
        lo = r0 if pi == p0 else 0
        hi = r1 if pi == p1 else len(runs)
        for ri in range(lo, min(hi, len(runs))):
            runs[ri]['cmt'] = note


def _mark_last_word(runs, note):
    """A note with no range: on the word before it, split off its run."""
    while runs and not runs[-1].get('text', '').strip():
        if len(runs) == 1:
            return
        runs = runs[:-1]
    if not runs:
        return
    last = runs[-1]
    t = last['text'].rstrip()
    cut = max(t.rfind(' '), t.rfind('\t')) + 1
    if cut > 0:
        head = dict(last, text=last['text'][:cut])
        last['text'] = last['text'][cut:]
        runs.insert(len(runs) - 1, head)
    last['cmt'] = note


_FAMILY_WORDS = (
    ('modern', ('courier', 'mono', 'consol', 'typewriter', 'fixed', 'terminal', 'menlo', 'monaco')),
    ('swiss', ('sans',)),
    ('roman', ('times', 'roman', 'serif', 'georgia', 'garamond', 'palatino', 'book', 'century',
               'cambria', 'dutch', 'new york', 'baskerville', 'bodoni')),
    ('script', ('script', 'brush', 'chancery', 'comic')),
)


def font_family_guess(name):
    """A family for a bare face name -- the engine's wp_font_family_guess,
    word for word, so both sides of the link agree."""
    if not name:
        return None
    low = name.lower()
    for family, words in _FAMILY_WORDS:
        if any(w in low for w in words):
            return family
    return 'swiss'


# ---------------------------------------------------------------------
# ODT bytes -> paragraph model (CONVERT_IMPORT's first half)
# ---------------------------------------------------------------------

# The most one part of an ODT (content.xml, styles.xml) may inflate to.
# A real document's content.xml is a few hundred KB; a zip bomb's is
# gigabytes from a few KB on the wire.
ODT_MAX_PART_BYTES = 32 * 1024 * 1024


def _zip_read(zf, name):
    """The entry's bytes, refused past ODT_MAX_PART_BYTES -- by the size
    it claims and, since that can lie, by what actually inflates."""
    if zf.getinfo(name).file_size > ODT_MAX_PART_BYTES:
        raise ValueError('%s inflates past %d bytes' % (name, ODT_MAX_PART_BYTES))
    with zf.open(name) as f:
        data = f.read(ODT_MAX_PART_BYTES + 1)
    if len(data) > ODT_MAX_PART_BYTES:
        raise ValueError('%s inflates past %d bytes' % (name, ODT_MAX_PART_BYTES))
    return data


def _odt_faces(root):
    """<style:font-face style:name="X" svg:font-family="'X'"
    style:font-family-generic="roman"/>: what a style:font-name names."""
    faces = {}
    decls = root.find('.//' + _q('office', 'font-face-decls'))
    for ff in decls.findall(_q('style', 'font-face')) if decls is not None else []:
        fam = (ff.get(_q('svg', 'font-family')) or ff.get(_q('style', 'name')) or '').strip("'\"")
        generic = ff.get(_q('style', 'font-family-generic'))
        faces[ff.get(_q('style', 'name'))] = (fam, generic if generic in ('roman', 'swiss', 'modern', 'script', 'decorative') else None)
    return faces


def _odt_text_props(tp, faces, d):
    """A <style:text-properties>'s own words put on the run d; what it
    does not say is left as d has it."""
    weight = tp.get(_q('fo', 'font-weight'))
    if weight:
        d['b'] = weight == 'bold'
    slant = tp.get(_q('fo', 'font-style'))
    if slant:
        d['i'] = slant == 'italic'
    uls = tp.get(_q('style', 'text-underline-style'))
    if uls:
        d['ul'] = uls != 'none'
    tls = tp.get(_q('style', 'text-line-through-style'))
    if tls:
        d['strike'] = tls != 'none'
    if tp.get(_q('style', 'text-outline')):
        d['outl'] = tp.get(_q('style', 'text-outline')) == 'true'
    pos = tp.get(_q('style', 'text-position'))
    if pos:
        if pos.startswith('super'):
            d['super'] = True
        elif pos.startswith('sub'):
            d['sub'] = True
    fsz = tp.get(_q('fo', 'font-size'))
    if fsz and not fsz.endswith('%'):
        d['size_twips'] = twips_from_odf_len(fsz) or d['size_twips']
    color = tp.get(_q('fo', 'color'))
    if color and color.startswith('#') and len(color) == 7:
        d['color'] = (int(color[1:3], 16), int(color[3:5], 16), int(color[5:7], 16))
    # A declared face by name, or (LibreOffice's other spelling) the
    # family itself, inline.
    fname = tp.get(_q('style', 'font-name'))
    inline = tp.get(_q('fo', 'font-family'))
    if fname:
        fam, generic = faces.get(fname, (fname, None))
    elif inline:
        fam, generic = inline.strip("'\""), tp.get(_q('style', 'font-family-generic'))
    if fname or inline:
        d['font'] = fam or fname
        d['family'] = ({'decorative': 'decor'}.get(generic, generic)
                       if generic in ('roman', 'swiss', 'modern', 'script', 'decorative')
                       else None) or font_family_guess(d['font'])


def odt_bytes_to_paragraphs(odt_bytes):
    with zipfile.ZipFile(io.BytesIO(odt_bytes)) as zf:
        content = _zip_read(zf, 'content.xml')
    root = ET.fromstring(content)

    para_styles = {}
    text_styles = {}
    faces = _odt_faces(root)
    autostyles = root.find('.//' + _q('office', 'automatic-styles'))
    if autostyles is not None:
        for st in autostyles.findall(_q('style', 'style')):
            name = st.get(_q('style', 'name'))
            family = st.get(_q('style', 'family'))
            if family == 'paragraph':
                pp = st.find(_q('style', 'paragraph-properties'))
                d = _new_para()
                if pp is not None:
                    align = pp.get(_q('fo', 'text-align'))
                    d['align'] = {'end': 'right', 'start': 'left'}.get(align, align) if align else 'left'
                    if d['align'] not in ('left', 'right', 'center', 'justify'):
                        d['align'] = 'left'
                    d['li'] = twips_from_odf_len(pp.get(_q('fo', 'margin-left')))
                    d['ri'] = twips_from_odf_len(pp.get(_q('fo', 'margin-right')))
                    d['fi'] = twips_from_odf_len(pp.get(_q('fo', 'text-indent')))
                    d['sb'] = twips_from_odf_len(pp.get(_q('fo', 'margin-top')))
                    d['sa'] = twips_from_odf_len(pp.get(_q('fo', 'margin-bottom')))
                    d['pagebb'] = (pp.get(_q('fo', 'break-before')) == 'page')
                if st.get(_q('style', 'master-page-name')):
                    d['master'] = st.get(_q('style', 'master-page-name'))
                para_styles[name] = d
            elif family == 'text':
                tp = st.find(_q('style', 'text-properties'))
                d = _new_run()
                if tp is not None:
                    _odt_text_props(tp, faces, d)
                text_styles[name] = d

    paragraphs = []
    body_text = root.find('.//' + _q('office', 'text'))
    if body_text is None:
        return paragraphs
    open_notes = {}    # office:name -> ((paragraph, run), note) of a ranged comment
    note_count = [0]

    for p_el in body_text.findall(_q('text', 'p')):
        style_name = p_el.get(_q('text', 'style-name'))
        para = dict(para_styles.get(style_name, _new_para()))
        para['runs'] = []

        def add_run(rstyle_name, text):
            if not text:
                return
            rd = dict(text_styles.get(rstyle_name, _new_run()))
            rd['text'] = text
            para['runs'].append(rd)

        def walk(el, rstyle):
            # A span's own children too: LibreOffice (and this module's
            # own writer) put <text:tab/> and <text:s/> inside spans, and
            # reading only a span's leading text dropped everything after
            # its first tab.
            add_run(rstyle, el.text)
            for child in el:
                tag = child.tag
                if tag == _q('text', 'span'):
                    walk(child, child.get(_q('text', 'style-name')))
                elif tag == _q('text', 's'):
                    add_run(rstyle, ' ' * int(child.get(_q('text', 'c'), '1')))
                elif tag == _q('text', 'tab'):
                    add_run(rstyle, '\t')
                elif tag == _q('office', 'annotation'):
                    # A comment: its paragraphs' words, one space between.
                    words = ' '.join(''.join(tp.itertext()).strip()
                                     for tp in child.iter(_q('text', 'p'))).strip()
                    if words:
                        note_count[0] += 1
                        note = (note_count[0], words)
                        name = child.get(_q('office', 'name'))
                        if name:
                            open_notes[name] = ((len(paragraphs), len(para['runs'])), note)
                        else:
                            _mark_last_word(para['runs'], note)
                elif tag == _q('office', 'annotation-end'):
                    got = open_notes.pop(child.get(_q('office', 'name')), None)
                    if got is not None:
                        _mark_note(paragraphs + [para], got[0], (len(paragraphs), len(para['runs'])), got[1])
                add_run(rstyle, child.tail)

        walk(p_el, None)

        paragraphs.append(para)

    return paragraphs


# ---------------------------------------------------------------------
# paragraph model -> ODT bytes (CONVERT_EXPORT's second half, format=ODT)
# ---------------------------------------------------------------------

_ODT_MIMETYPE = b'application/vnd.oasis.opendocument.text'

_ODT_MANIFEST = (
    '<?xml version="1.0" encoding="UTF-8"?>\n'
    '<manifest:manifest xmlns:manifest="urn:oasis:names:tc:opendocument:xmlns:manifest:1.0" manifest:version="1.2">\n'
    ' <manifest:file-entry manifest:full-path="/" manifest:version="1.2" manifest:media-type="application/vnd.oasis.opendocument.text"/>\n'
    ' <manifest:file-entry manifest:full-path="content.xml" manifest:media-type="text/xml"/>\n'
    ' <manifest:file-entry manifest:full-path="styles.xml" manifest:media-type="text/xml"/>\n'
    '</manifest:manifest>\n'
)

_ODF_NS_DECLS = (
    'xmlns:office="urn:oasis:names:tc:opendocument:xmlns:office:1.0" '
    'xmlns:style="urn:oasis:names:tc:opendocument:xmlns:style:1.0" '
    'xmlns:text="urn:oasis:names:tc:opendocument:xmlns:text:1.0" '
    'xmlns:fo="urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0" '
    'xmlns:svg="urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0" '
)


_MARGIN_MARK_RE = re.compile('#D(?![0-9A-Za-z\x80-\U0010ffff])|#')


def margin_tokens(part):
    """One part of a header or footer as the engine keeps it, as a list of
    ('text', s), ('page',) for its '#' and ('date',) for its '#D' -- which
    is the date only where no letter or digit follows (marginline.h)."""
    out, at = [], 0
    for m in _MARGIN_MARK_RE.finditer(part):
        if m.start() > at:
            out.append(('text', part[at:m.start()]))
        out.append(('page',) if m.group(0) == '#' else ('date',))
        at = m.end()
    if at < len(part):
        out.append(('text', part[at:]))
    return out


def margin_slots(sec, which):
    """Section sec's header (which 0) or footer (1) as its left, centre and
    right (text, look): one part is centred, two go left and right, three
    are all three, any more joined to the third -- the engine's own rule."""
    parts = (sec[1 + which] or '').split('|')
    parts = parts[:2] + (['|'.join(parts[2:])] if len(parts) > 2 else [])
    given = [(t, margin_look(sec, which, k)) for k, t in enumerate(parts)]
    none = ('', margin_look(sec, which))
    if len(given) == 1:
        return [none, given[0], none]
    if len(given) == 2:
        return [given[0], none, given[1]]
    return given


# A date as Word and ODF write its form, by the five the engine has
# (Preferences' Dates); the first where it is none of them.
_DATE_FORMS = (
    ('d MMMM yyyy', r'[0-9]{1,2} [A-Z][a-z]+ [0-9]{4}'),
    ('MMMM d, yyyy', r'[A-Z][a-z]+ [0-9]{1,2}, [0-9]{4}'),
    ('dd/MM/yyyy', r'[0-9]{2}/[0-9]{2}/[0-9]{4}'),
    ('MM/dd/yyyy', None),
    ('yyyy-MM-dd', r'[0-9]{4}-[0-9]{2}-[0-9]{2}'),
)
_ODF_DATE = {
    'd': '<number:day/>', 'dd': '<number:day number:style="long"/>',
    'MM': '<number:month number:style="long"/>',
    'MMMM': '<number:month number:style="long" number:textual="true"/>',
    'yyyy': '<number:year number:style="long"/>',
}


def margin_today(sec):
    """The date a '#D' shows, and its form as Word writes one: what the
    document's own machine had, or this one's."""
    today = getattr(sec, 'today', None)
    if today:
        return today
    t = time.localtime()
    return ('%d %s' % (t.tm_mday, time.strftime('%B %Y', t)), _DATE_FORMS[0][0])


def _odf_date_style(form):
    return ('<number:date-style style:name="RWPDate">%s</number:date-style>' % ''.join(
        _ODF_DATE.get(t) or '<number:text>%s</number:text>' % t for t in re.findall('d+|M+|y+|[^dMy]+', form)))


def _odt_text_attrs(r, faces):
    """A run's character format as <style:text-properties> attributes; its
    face goes into faces, to be declared."""
    tp_attrs = []
    if r.get('b'):
        tp_attrs.append('fo:font-weight="bold"')
    if r.get('i'):
        tp_attrs.append('fo:font-style="italic"')
    if r.get('ul'):
        tp_attrs.append('style:text-underline-style="solid" style:text-underline-width="auto" '
                         'style:text-underline-color="font-color"')
    if r.get('strike'):
        tp_attrs.append('style:text-line-through-style="solid"')
    if r.get('outl'):
        tp_attrs.append('style:text-outline="true"')
    if r.get('super'):
        tp_attrs.append('style:text-position="super 58%"')
    elif r.get('sub'):
        tp_attrs.append('style:text-position="sub 58%"')
    tp_attrs.append('fo:font-size="%.1fpt"' % (r.get('size_twips', 240) / 20.0))
    if r.get('color'):
        tp_attrs.append('fo:color="#%02x%02x%02x"' % r['color'])
    if r.get('font'):
        if r['font'] not in faces:
            faces[r['font']] = r.get('family') or font_family_guess(r['font'])
        tp_attrs.append('style:font-name="%s"' % xml_escape(r['font'], {'"': '&quot;'}))

    return tp_attrs


def _odt_margin_xml(sec, which, style, span_style):
    """One header or footer paragraph: left<tab>centre<tab>right, '#' a
    live page number and '#D' a live date; span_style names the style of a
    part whose look is not the paragraph's, None where it is."""
    def tok(t):
        if t[0] == 'page':
            return '<text:page-number text:select-page="current">1</text:page-number>'
        if t[0] == 'date':
            return ('<text:date style:data-style-name="RWPDate" text:fixed="false">%s</text:date>' %
                    xml_escape(margin_today(sec)[0]))
        return xml_escape(t[1])

    def part(text, look):
        xml = ''.join(tok(t) for t in margin_tokens(text))
        name = span_style(look) if xml else None
        return '<text:span text:style-name="%s">%s</text:span>' % (name, xml) if name else xml
    return '<text:p text:style-name="%s">%s</text:p>' % (style, '<text:tab/>'.join(
        part(t, look) for t, look in margin_slots(sec, which)))


class Section(tuple):
    """A section's (page, header, footer), unpacked as three as ever, and
    title_page: its first page without header and footer (RTF's
    \\titlepg, the engine's wp_section.title_page; M30 T30.4); looks: how
    the header and the footer are set, each None for the default or a list
    of its parts' own, a run without text or None each; today: the (date,
    form) a '#D' shows, None for this machine's; dists: how far each is from the paper's edge in points,
    None for the middle of its margin (M40 T40.4)."""
    def __new__(cls, page, header, footer, title_page=False, looks=(None, None), dists=(None, None),
                today=None):
        s = tuple.__new__(cls, (page, header, footer))
        s.title_page = bool(title_page)
        s.looks = tuple(looks)
        s.dists = tuple(dists)
        s.today = today
        return s


def title_page_of(sec):
    return bool(getattr(sec, 'title_page', False))


def margin_look(sec, which, part=0):
    """The run a part of section sec's header (which 0) or footer (1) is
    set in."""
    looks = getattr(sec, 'looks', (None, None))[which] or []
    return (looks[part] if part < len(looks) else None) or _new_run()


def margin_size(sec, which):
    """The size of its tallest part, in points: the line's."""
    line = sec[1 + which] or ''   # text, or the readers' list of parts
    n = min(3, line.count('|') + 1 if isinstance(line, str) else len(line)) or 1
    return max(_pdf_effective_size_pt(margin_look(sec, which, k)) for k in range(n))


def margin_place(sec, which, page):
    """How far the header's top (which 0) or the footer's foot (1) is from
    the paper's edge, in points: its own distance, kept out of the text,
    or what centres the line in its margin -- the engine's
    wp_section_margin_line_top."""
    margin = page[4 + which]
    h = MARGIN_LINE * margin_size(sec, which)
    dist = getattr(sec, 'dists', (None, None))[which]
    return max(0.0, (margin - h) / 2.0 if dist is None else min(dist, margin - h))


MARGIN_LINE = 1.2      # a header line's height in its size
MARGIN_ASCENT = 0.93   # and how much of that size is above its baseline


def _odt_title_master_name(si):
    """A title page's master: section si's first page, no header or
    footer, then on to the section's own master."""
    return 'RWPTitle%d' % (si + 1)


def _odt_master_name(si):
    """Section si's master page: the first is Standard, the default every
    ODF reader starts on; the rest are RetroWP's own."""
    return 'Standard' if si == 0 else 'RWPSection%d' % (si + 1)


def _odt_styles_xml(sections):
    """styles.xml: a page layout and a master page for each section
    (page, header, footer) -- size and margins in points, the header and
    footer in it, each in a paragraph style of its own: its look, a centre
    tab stop mid-column and a right one at the edge, so the three parts
    land where the PDF puts them.

    ODF's page margin is where the header starts, the text following the
    header's own height: so the margin is the header's place and its
    height the rest of the way to the text. A title page has no header and
    so a layout of its own, the text's margins as they are."""
    layouts, masters, styles, faces = [], [], [], {}
    spans = {}   # a part's look -> its text style, in the automatic styles
    dated = next((sec for sec in sections if '#D' in (sec[1] or '') + (sec[2] or '')), None)

    def layout(name, page, top, bottom, extra=''):
        w, h, ml, mr = page[:4]
        layouts.append('<style:page-layout style:name="%s">'
                       '<style:page-layout-properties fo:page-width="%.2fpt" fo:page-height="%.2fpt" '
                       'fo:margin-left="%.2fpt" fo:margin-right="%.2fpt" fo:margin-top="%.2fpt" '
                       'fo:margin-bottom="%.2fpt"/>%s</style:page-layout>' % (name, w, h, ml, mr, top, bottom, extra))

    for si, sec in enumerate(sections):
        page = sec[0]
        col = max(72.0, page[0] - page[2] - page[3])
        edge = [page[4], page[5]]
        inner = extra = ''
        for which, kind in ((0, 'header'), (1, 'footer')):
            if not sec[1 + which]:
                continue
            slots = margin_slots(sec, which)
            look = next((k for t, k in slots if t), margin_look(sec, which))
            if look.get('font') and any(t and not k.get('font') for t, k in slots):
                # A part in the default face cannot say so over the
                # paragraph's: then the paragraph names none.
                look = dict(look, font=None, family=None)
            if any(t for t, _ in slots[1:]):
                look = dict(look, ul=False, strike=False)   # or the tabs between are underlined too

            def span_style(other, look=look):
                attrs = ' '.join(_odt_text_attrs(other, faces))
                if attrs == ' '.join(_odt_text_attrs(look, faces)):
                    return None
                # What the paragraph's look has and this one's has not is
                # said too, or it would go on into it.
                for key, off in (('b', 'fo:font-weight="normal"'), ('i', 'fo:font-style="normal"'),
                                 ('ul', 'style:text-underline-style="none"'),
                                 ('strike', 'style:text-line-through-style="none"'),
                                 ('outl', 'style:text-outline="false"'),
                                 ('color', 'fo:color="#000000"')):
                    if look.get(key) and not other.get(key):
                        attrs += ' ' + off
                return spans.setdefault(attrs, 'RWPMargin%d' % (len(spans) + 1))
            name = 'RWP%s%d' % (kind.capitalize(), si + 1)
            styles.append('<style:style style:name="%s" style:family="paragraph">'
                          '<style:paragraph-properties><style:tab-stops>'
                          '<style:tab-stop style:position="%.2fpt" style:type="center"/>'
                          '<style:tab-stop style:position="%.2fpt" style:type="right"/>'
                          '</style:tab-stops></style:paragraph-properties>'
                          '<style:text-properties %s/></style:style>' %
                          (name, col / 2.0, col, ' '.join(_odt_text_attrs(look, faces))))
            inner += '<style:%s>%s</style:%s>' % (kind, _odt_margin_xml(sec, which, name, span_style), kind)
            edge[which] = margin_place(sec, which, page)
            height = page[4 + which] - edge[which]
            extra += ('<style:%s-style><style:header-footer-properties fo:min-height="%.2fpt" fo:margin-%s="%.2fpt" '
                      'style:dynamic-spacing="true"/></style:%s-style>' %
                      (kind, height, ('bottom', 'top')[which],
                       max(0.0, height - MARGIN_LINE * margin_size(sec, which)), kind))
        layout('RWPPage%d' % (si + 1), page, edge[0], edge[1], extra)
        masters.append('<style:master-page style:name="%s" style:page-layout-name="RWPPage%d">%s'
                       '</style:master-page>' % (_odt_master_name(si), si + 1, inner))
        if title_page_of(sec):
            layout('RWPTitlePage%d' % (si + 1), page, page[4], page[5])
            masters.append('<style:master-page style:name="%s" style:page-layout-name="RWPTitlePage%d" '
                           'style:next-style-name="%s"/>' % (_odt_title_master_name(si), si + 1,
                                                              _odt_master_name(si)))
    auto = ''.join('<style:style style:name="%s" style:family="text"><style:text-properties %s/></style:style>' % (n, a)
                   for a, n in spans.items())
    if dated is not None:
        auto += _odf_date_style(margin_today(dated)[1])
    return ('<?xml version="1.0" encoding="UTF-8"?>\n'
            '<office:document-styles ' + _ODF_NS_DECLS +
            'xmlns:number="urn:oasis:names:tc:opendocument:xmlns:datastyle:1.0" office:version="1.2">%s'
            '<office:styles>%s</office:styles>'
            '<office:automatic-styles>%s</office:automatic-styles>'
            '<office:master-styles>%s</office:master-styles>'
            '</office:document-styles>' % (_odt_face_decls(faces), ''.join(styles),
                                            auto + ''.join(layouts), ''.join(masters)))


def _odt_face_decls(faces):
    decls = ''.join('<style:font-face style:name="%s" svg:font-family="%s"%s/>' %
                    (xml_escape(n, {'"': '&quot;'}), xml_escape("'%s'" % n, {'"': '&quot;'}),
                     ' style:font-family-generic="%s"' % ('decorative' if f == 'decor' else f)
                     if f in ('roman', 'swiss', 'modern', 'script', 'decor') else '')
                    for n, f in faces.items())
    return '<office:font-face-decls>%s</office:font-face-decls>\n' % decls if decls else ''


def _pt_from_odf_len(s, default):
    t = twips_from_odf_len(s)
    return t / 20.0 if t else default


def _odt_margin_height(layout, kind):
    """The room a page layout's header or footer takes from the text, its
    spacing included, in points; 0 when it does not say."""
    st = layout.find(_q('style', kind + '-style'))
    pp = st.find(_q('style', 'header-footer-properties')) if st is not None else None
    if pp is None:
        return 0
    return _pt_from_odf_len(pp.get(_q('fo', 'min-height')) or pp.get(_q('svg', 'height')) or '', 0)


def margin_parts_kept(parts, looks):
    """A header's or footer's parts and their looks as the engine counts
    them: an empty middle dropped, a lone centre kept alone, a fourth and
    later joined to the third; (None, None) for one with nothing in it."""
    if len(parts) > 3:
        parts, looks = parts[:2] + [[t for p in parts[2:] for t in p]], looks[:3]
    if len(parts) == 3 and not parts[1]:
        parts, looks = [parts[0], parts[2]], [looks[0], looks[2]]
    elif len(parts) == 3 and not parts[0] and not parts[2]:
        parts, looks = [parts[1]], [looks[1]]
    return (parts, looks) if any(parts) else (None, None)


def odt_masters(odt_bytes):
    """From styles.xml: the default master page's name, and every master
    page as name -> (page, header, footer): the page as (width, height,
    left, right, top, bottom) in points or None, the header and footer as
    lists of parts (left/centre/right, an empty middle part dropped and a
    lone centre kept alone, the way the engine writes them), each part a
    list of ('text', s), ('page',) and ('date',) -- or None."""
    with zipfile.ZipFile(io.BytesIO(odt_bytes)) as zf:
        if 'styles.xml' not in zf.namelist():
            return None, {}
        root = ET.fromstring(_zip_read(zf, 'styles.xml'))
    masters = root.findall('.//' + _q('style', 'master-page'))
    if not masters:
        return None, {}
    layouts, heights = {}, {}
    for pl in root.findall('.//' + _q('style', 'page-layout')):
        pp = pl.find(_q('style', 'page-layout-properties'))
        if pp is not None:
            layouts[pl.get(_q('style', 'name'))] = (
                _pt_from_odf_len(pp.get(_q('fo', 'page-width')), 612.0),
                _pt_from_odf_len(pp.get(_q('fo', 'page-height')), 792.0),
                _pt_from_odf_len(pp.get(_q('fo', 'margin-left')), 72.0),
                _pt_from_odf_len(pp.get(_q('fo', 'margin-right')), 72.0),
                _pt_from_odf_len(pp.get(_q('fo', 'margin-top')), 72.0),
                _pt_from_odf_len(pp.get(_q('fo', 'margin-bottom')), 72.0))
            heights[pl.get(_q('style', 'name'))] = tuple(
                _odt_margin_height(pl, kind) for kind in ('header', 'footer'))

    def margin(master, tag):
        """Its parts and each one's look."""
        el = master.find(_q('style', tag))
        p_el = el.find(_q('text', 'p')) if el is not None else None
        if p_el is None:
            return None, None
        parts = [[]]

        def add(t):
            if t:
                parts[-1].append(('text', t))

        def walk(e):
            add(e.text)
            for c in e:
                if c.tag == _q('text', 'tab'):
                    parts.append([])
                elif c.tag == _q('text', 'page-number'):
                    parts[-1].append(('page',))
                elif c.tag == _q('text', 'date') and c.get(_q('text', 'fixed')) != 'true':
                    parts[-1].append(('date',))
                elif c.tag == _q('text', 's'):
                    add(' ' * int(c.get(_q('text', 'c'), '1')))
                else:
                    walk(c)
                add(c.tail)
        walk(p_el)
        return margin_parts_kept(parts, looks_of(p_el, len(parts)))

    faces = _odt_faces(root)
    named = {(st.get(_q('style', 'family')), st.get(_q('style', 'name'))): st
             for st in root.iter(_q('style', 'style'))}

    def styled(d, family, name, depth=0):
        st = named.get((family, name))
        if st is None or depth > 16:
            return
        styled(d, family, st.get(_q('style', 'parent-style-name')), depth + 1)
        tp = st.find(_q('style', 'text-properties'))
        if tp is not None:
            _odt_text_props(tp, faces, d)

    def looks_of(p_el, count):
        # Each part's first letter's: its paragraph's style, then its spans'.
        looks, at = [None] * count, [0]
        base = _new_run()
        styled(base, 'paragraph', p_el.get(_q('text', 'style-name')))

        def seen(shown, d):
            if shown and looks[at[0]] is None:
                looks[at[0]] = d

        def walk(e, d):
            seen((e.text or '').strip() or e.tag in (_q('text', 'page-number'), _q('text', 'date')), d)
            for c in e:
                inner = d
                if c.tag == _q('text', 'tab'):
                    at[0] += 1
                elif c.tag == _q('text', 'span'):
                    inner = dict(d)
                    styled(inner, 'text', c.get(_q('text', 'style-name')))
                walk(c, inner)
                seen((c.tail or '').strip(), d)
        walk(p_el, base)
        return looks

    info = {}
    for m in masters:
        lname = m.get(_q('style', 'page-layout-name'))
        page, texts, looks, dists = layouts.get(lname), [], [], [None, None]
        for which, kind in ((0, 'header'), (1, 'footer')):
            line, look = margin(m, kind)
            texts.append(line)
            looks.append(look)
            # ODF's page margin stops at the header; the text is its
            # height further in.
            height = heights.get(lname, (0, 0))[which]
            if page is not None and height and m.find(_q('style', kind)) is not None:
                dists[which] = page[4 + which]
                page = page[:4 + which] + (page[4 + which] + height,) + page[5 + which:]
        info[m.get(_q('style', 'name'))] = Section(page, texts[0], texts[1], False, looks, dists)
    default = 'Standard' if 'Standard' in info else masters[0].get(_q('style', 'name'))
    return default, info


def odt_page_and_margins(odt_bytes):
    """The default master page's (page, header, footer) -- odt_masters'
    shape -- or (None, None, None)."""
    default, info = odt_masters(odt_bytes)
    return info.get(default, (None, None, None))


def odt_sections(odt_bytes, paragraphs):
    """Numbers the paragraphs' sections and returns each section's (page,
    header, footer): a paragraph that names a master page other than the
    one in force starts a section on it (the same one again is only a page
    break, as it reads in LibreOffice)."""
    default, info = odt_masters(odt_bytes)
    current = default
    sections = [info.get(default, (None, None, None))]
    for k, p in enumerate(paragraphs):
        m = p.pop('master', None)
        if m is not None and m in info and m != current and k > 0:
            sections.append(info[m])
            current = m
        elif m is not None and k == 0 and m in info:
            sections[0] = info[m]
            current = m
        p['section'] = len(sections) - 1
    return sections


_ODT_CONTENT_HEADER = (
    '<?xml version="1.0" encoding="UTF-8"?>\n'
    '<office:document-content '
    'xmlns:office="urn:oasis:names:tc:opendocument:xmlns:office:1.0" '
    'xmlns:style="urn:oasis:names:tc:opendocument:xmlns:style:1.0" '
    'xmlns:text="urn:oasis:names:tc:opendocument:xmlns:text:1.0" '
    'xmlns:fo="urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0" '
    'xmlns:svg="urn:oasis:names:tc:opendocument:xmlns:svg-compatible:1.0" '
    'xmlns:dc="http://purl.org/dc/elements/1.1/" '
    'office:version="1.2">\n'
)


def _odt_text(text):
    """Run text as ODF wants it: escaped, and each tab a <text:tab/> --
    ODF collapses a literal tab character into a space like any other
    whitespace."""
    return xml_escape(text).replace('\t', '<text:tab/>')


# A leader as ODF draws one: its line style and its character.
_ODT_LEADERS = {'dot': ('dotted', '.'), 'hyphen': ('dash', '-'), 'underscore': ('solid', '_')}


def paragraphs_to_odt_bytes(paragraphs, page=None, header='', footer='', sections=None):
    """Minimal but real, spec-valid ODT: mimetype + META-INF/manifest.xml
    + content.xml only -- no styles.xml/meta.xml/settings.xml/Thumbnails,
    all optional per ODF 1.2. Verified openable by real LibreOffice
    (`soffice --headless --convert-to txt`), not just self-consistent
    with this project's own odt_bytes_to_paragraphs (docs/formats/odt.md
    has the cross-validation trace). Deliberately does NOT deduplicate
    styles the way a hand-authored ODT might -- one paragraph style and
    one text-run style per actual paragraph/run instance, the same
    pattern real LibreOffice output itself uses (P1, P2, T1, T2, ...),
    simpler to generate and still fully valid ODF."""
    styles = []
    body = []
    faces = {}     # face name -> family, for <office:font-face-decls>
    default_page = (612.0, 792.0, 72.0, 72.0, 72.0, 72.0)
    if not sections:
        sections = [(page, header, footer)]
    sections = [Section(s[0] or default_page, s[1] or '', s[2] or '', title_page_of(s),
                        getattr(s, 'looks', (None, None)), getattr(s, 'dists', (None, None)),
                        getattr(s, 'today', None)) for s in sections]
    last_sec = -1   # the first paragraph of each section names its master page
    note_starts, note_ends = note_edges(paragraphs)

    for pi, p in enumerate(paragraphs):
        pstyle_name = 'P%d' % (pi + 1)
        pp_attrs = []
        align = p.get('align', 'left')
        if align != 'left':
            pp_attrs.append('fo:text-align="%s"' % align)
        if p.get('li'):
            pp_attrs.append('fo:margin-left="%s"' % odf_len_from_twips(p['li']))
        if p.get('ri'):
            pp_attrs.append('fo:margin-right="%s"' % odf_len_from_twips(p['ri']))
        if p.get('fi'):
            pp_attrs.append('fo:text-indent="%s"' % odf_len_from_twips(p['fi']))
        if p.get('sb'):
            pp_attrs.append('fo:margin-top="%s"' % odf_len_from_twips(p['sb']))
        if p.get('sa'):
            pp_attrs.append('fo:margin-bottom="%s"' % odf_len_from_twips(p['sa']))
        psec = min(max(0, p.get('section', 0)), len(sections) - 1)
        master = ''
        if psec != last_sec:
            master = ' style:master-page-name="%s"' % (
                _odt_title_master_name(psec) if title_page_of(sections[psec]) else _odt_master_name(psec))
            last_sec = psec
        elif p.get('pagebb'):
            pp_attrs.append('fo:break-before="page"')
        # Tab stops (M30 T30.5, with their leaders): ODF counts them from
        # the paragraph's indent, the engine from the column's edge.
        tab_xml = ''
        if p.get('tabs'):
            leaders = p.get('tab_leaders') or {}
            stops = []
            for pos, kind in p['tabs']:
                at = pos - (p.get('li') or 0)
                if at <= 0:
                    continue
                a = ['style:position="%s"' % odf_len_from_twips(at)]
                if kind == 'decimal':
                    a.append('style:type="char" style:char="."')
                elif kind in ('right', 'center'):
                    a.append('style:type="%s"' % kind)
                lead = leaders.get(pos)
                if lead in _ODT_LEADERS:
                    a.append('style:leader-style="%s" style:leader-text="%s"' % _ODT_LEADERS[lead])
                stops.append('<style:tab-stop %s/>' % ' '.join(a))
            if stops:
                tab_xml = '<style:tab-stops>%s</style:tab-stops>' % ''.join(stops)
        styles.append(
            '<style:style style:name="%s" style:family="paragraph" style:parent-style-name="Standard"%s>'
            '<style:paragraph-properties %s>%s</style:paragraph-properties></style:style>'
            % (pstyle_name, master, ' '.join(pp_attrs), tab_xml))

        run_xml = []
        runs = p['runs'] or [_new_run()]
        for ri, r in enumerate(runs):
            note = note_starts.get((pi, ri))
            if note:
                run_xml.append('<office:annotation office:name="__Annotation__%d"><dc:creator>RetroWP</dc:creator>'
                               '<text:p>%s</text:p></office:annotation>' % (note[0], _odt_text(note[1])))
            tp_attrs = _odt_text_attrs(r, faces)

            if tp_attrs:
                tstyle_name = 'P%dT%d' % (pi + 1, ri + 1)
                styles.append('<style:style style:name="%s" style:family="text">'
                               '<style:text-properties %s/></style:style>' % (tstyle_name, ' '.join(tp_attrs)))
                run_xml.append('<text:span text:style-name="%s">%s</text:span>' %
                                (tstyle_name, _odt_text(r.get('text', ''))))
            else:
                run_xml.append(_odt_text(r.get('text', '')))
            note = note_ends.get((pi, ri))
            if note:
                run_xml.append('<office:annotation-end office:name="__Annotation__%d"/>' % note[0])

        body.append('<text:p text:style-name="%s">%s</text:p>' % (pstyle_name, ''.join(run_xml)))

    content = (_ODT_CONTENT_HEADER +
               _odt_face_decls(faces) +
               '<office:automatic-styles>\n' + '\n'.join(styles) +
               '</office:automatic-styles><office:body><office:text>' +
               ''.join(body) + '</office:text></office:body></office:document-content>')

    buf = io.BytesIO()
    with zipfile.ZipFile(buf, 'w') as zf:
        zf.writestr('mimetype', _ODT_MIMETYPE, compress_type=zipfile.ZIP_STORED)
        # Deflated: only the mimetype must be stored as is (ODF 1.2), and
        # the rest packs several-fold -- room under the link's one-frame
        # response for a real document.
        zf.writestr('META-INF/manifest.xml', _ODT_MANIFEST, compress_type=zipfile.ZIP_DEFLATED)
        zf.writestr('content.xml', content.encode('utf-8'), compress_type=zipfile.ZIP_DEFLATED)
        zf.writestr('styles.xml', _odt_styles_xml(sections).encode('utf-8'),
                    compress_type=zipfile.ZIP_DEFLATED)
    return buf.getvalue()


# ---------------------------------------------------------------------
# RTF <-> paragraph model. Deliberately narrow: only the ONE shape
# format_rtf_export produces / format_rtf_import accepts -- see the
# module docstring and docs/formats/offload-protocol.md.
# ---------------------------------------------------------------------

_CP1252_TO_UNICODE = {
    0x80: 0x20AC, 0x82: 0x201A, 0x83: 0x0192, 0x84: 0x201E, 0x85: 0x2026,
    0x86: 0x2020, 0x87: 0x2021, 0x88: 0x02C6, 0x89: 0x2030, 0x8A: 0x0160,
    0x8B: 0x2039, 0x8C: 0x0152, 0x8E: 0x017D, 0x91: 0x2018, 0x92: 0x2019,
    0x93: 0x201C, 0x94: 0x201D, 0x95: 0x2022, 0x96: 0x2013, 0x97: 0x2014,
    0x98: 0x02DC, 0x99: 0x2122, 0x9A: 0x0161, 0x9B: 0x203A, 0x9C: 0x0153,
    0x9E: 0x017E, 0x9F: 0x0178,
}
_UNICODE_TO_CP1252 = {v: k for k, v in _CP1252_TO_UNICODE.items()}

_RTF_TOKEN_RE = re.compile(rb"\\'([0-9a-fA-F]{2})|\\([a-zA-Z]+)(-?[0-9]+)?[ ]?|([{}])|([^\\{}\r\n]+)|\\([^a-zA-Z'])")


def _rtf_escape_text(s):
    out = []
    for ch in s:
        cp = ord(ch)
        if ch in '{}\\':
            out.append('\\' + ch)
        elif ch == '\t':
            out.append('\\tab ')       # a raw tab is ignorable whitespace to RTF readers
        elif cp < 0x80:
            out.append(ch)
        elif 0xA0 <= cp <= 0xFF:
            out.append("\\'%02x" % cp)
        elif cp in _UNICODE_TO_CP1252:
            out.append("\\'%02x" % _UNICODE_TO_CP1252[cp])
        elif cp <= 0xFFFF:
            out.append('\\u%d?' % (cp - 65536 if cp >= 0x8000 else cp))   # \\uc1: one fallback
        else:
            out.append('?')
    return ''.join(out)


def _rtf_run_words(r, font_num, color_index):
    """A run's character format as control words."""
    out = []
    if r.get('font') in font_num:
        out.append('\\f%d' % font_num[r['font']])
    if r.get('b'):
        out.append('\\b')
    if r.get('i'):
        out.append('\\i')
    if r.get('ul'):
        out.append('\\ul')
    if r.get('strike'):
        out.append('\\strike')
    if r.get('outl'):
        out.append('\\outl')
    if r.get('super'):
        out.append('\\super')
    if r.get('sub'):
        out.append('\\sub')
    out.append('\\fs%d' % (r.get('size_twips', 240) // 10))
    ci = color_index(r.get('color'))
    if ci:
        out.append('\\cf%d' % ci)
    return ''.join(out)


def _rtf_margin_group(dest, parts, looks=()):
    """{\\header ...} in the engine's shape: parts apart by \\tab (its
    '|'), the page number \\chpgn (its '#'), the date \\chdate (its '#D'),
    looks the control words each part is set in."""
    words = {'page': '\\chpgn ', 'date': '\\chdate '}
    out, last = [], None
    for i, part in enumerate(parts):
        look = looks[min(i, len(looks) - 1)] if looks else ''
        if i:
            out.append('\\tab')
        if look != last:
            out.append('\\plain' + look)
            last = look
        out.append(' ')
        for tok in part:
            out.append(words.get(tok[0]) or _rtf_escape_text(tok[1]))
    return '{\\%s\\pard%s}' % (dest, ''.join(out))


def paragraphs_to_rtf_bytes(paragraphs, page=None, header=None, footer=None, sections=None):
    """sections, when given (odt_sections), is each section's (page,
    header, footer) -- the first's in place of page/header/footer -- and
    every paragraph's 'section' says where a \\sect goes."""
    if sections:
        page, header, footer = sections[0]
    colors = []

    def color_index(rgb):
        if not rgb or rgb == (0, 0, 0):
            return 0
        if rgb not in colors:
            colors.append(rgb)
        return colors.index(rgb) + 1

    fonts = []    # face names, \\f1 onward; \\f0 is the reader's default
    looks = [margin_look(sec, which, k) for sec in sections or [] for which in (0, 1)
             for k in range(len(sec[1 + which] or ()))]

    for runs in [looks] + [p['runs'] for p in paragraphs]:
        for r in runs:
            color_index(r.get('color'))
            if r.get('font') and r['font'] not in [f for f, _ in fonts]:
                fonts.append((r['font'], r.get('family') or font_family_guess(r['font'])))

    # The engine's own shape (format_rtf_export.c): \\f0 a "Helvetica"
    # placeholder for the default face, which the \\*\\generator below
    # tells its reader not to take as Helvetica.
    parts = ['{\\rtf1\\ansi\\ansicpg1252\\deff0{\\fonttbl{\\f0\\fswiss Helvetica;}']
    for i, (name, family) in enumerate(fonts):
        parts.append('{\\f%d\\f%s %s;}' % (i + 1, family if family in ('roman', 'swiss', 'modern', 'script', 'decor') else 'nil',
                                         _rtf_escape_text(name)))
    parts.append('}')
    if colors:
        parts.append('{\\colortbl;')
        for (r, g, b) in colors:
            parts.append('\\red%d\\green%d\\blue%d;' % (r, g, b))
        parts.append('}')
    parts.append('{\\*\\generator RetroWP;}')
    if page is not None:
        parts.append('\\paperw%d\\paperh%d\\margl%d\\margr%d\\margt%d\\margb%d' %
                     tuple(int(round(v * 20)) for v in page))
    if sections and title_page_of(sections[0]):
        parts.append('\\titlepg')
    font_num = {name: i + 1 for i, (name, _) in enumerate(fonts)}

    def places(sec):
        # Where they are, unless that is the middle of the margin.
        out = ''
        for which, word in ((0, '\\headery'), (1, '\\footery')):
            dist = getattr(sec, 'dists', (None, None))[which]
            if dist is None or not sec[1 + which] or sec[0] is None:
                continue
            centred = margin_place(Section(sec[0], sec[1], sec[2], False, sec.looks), which, sec[0])
            if abs(dist - centred) >= 1.0 and dist > 0:
                out += word + '%d' % int(round(dist * 20))
        return out

    def group(kind, sec, which):
        text = sec[1 + which] or []
        looks = [_rtf_run_words(margin_look(sec, which, k), font_num, color_index) for k in range(len(text))]
        return _rtf_margin_group(kind, text, looks)

    first = sections[0] if sections else (page, header, footer)
    parts.append(places(first))
    if header:
        parts.append(group('header', first, 0))
    if footer:
        parts.append(group('footer', first, 1))
    parts.append('\r\n')

    cur_sec = 0
    note_starts, note_ends = note_edges(paragraphs)
    for pi, p in enumerate(paragraphs):
        psec = p.get('section', 0) if sections else 0
        if 0 < psec < len(sections) and psec != cur_sec:
            # The engine's own shape: \\sect\\sectd, the section's page,
            # and its header and footer -- an empty one only where the
            # section before had one, which is how it says it has none.
            spage, shead, sfoot = sections[psec]
            _, phead, pfoot = sections[cur_sec]
            parts.append('\\sect\\sectd')
            if spage is not None:
                parts.append('\\pgwsxn%d\\pghsxn%d\\marglsxn%d\\margrsxn%d\\margtsxn%d\\margbsxn%d' %
                             tuple(int(round(v * 20)) for v in spage))
            if title_page_of(sections[psec]):
                parts.append('\\titlepg')
            parts.append(places(sections[psec]))
            if shead or phead:
                parts.append(group('header', sections[psec], 0))
            if sfoot or pfoot:
                parts.append(group('footer', sections[psec], 1))
            parts.append('\r\n')
            cur_sec = psec
        parts.append('\\pard')
        align = p.get('align', 'left')
        if align == 'right':
            parts.append('\\qr')
        elif align == 'center':
            parts.append('\\qc')
        elif align == 'justify':
            parts.append('\\qj')
        if p.get('li'):
            parts.append('\\li%d' % p['li'])
        if p.get('ri'):
            parts.append('\\ri%d' % p['ri'])
        if p.get('fi'):
            parts.append('\\fi%d' % p['fi'])
        if p.get('sb'):
            parts.append('\\sb%d' % p['sb'])
        if p.get('sa'):
            parts.append('\\sa%d' % p['sa'])
        if p.get('pagebb'):
            parts.append('\\pagebb')
        if p.get('sl'):
            parts.append('\\sl%d\\slmult%d' % (p['sl'], 1 if p.get('slmult') else 0))
        leaders = p.get('tab_leaders') or {}
        for pos, kind in p.get('tabs', []):
            parts.append({'dot': '\\tldot', 'hyphen': '\\tlhyph', 'underscore': '\\tlul'}.get(leaders.get(pos), '') +
                         {'right': '\\tqr', 'center': '\\tqc', 'decimal': '\\tqdec'}.get(kind, '') +
                         '\\tx%d' % pos)

        for ri, r in enumerate(p['runs'] or [_new_run()]):
            note = note_starts.get((pi, ri))
            if note:
                parts.append('{\\*\\atrfstart %d}' % note[0])
            parts.append('{')
            parts.append(_rtf_run_words(r, font_num, color_index))
            parts.append(' ')
            parts.append(_rtf_escape_text(r.get('text', '')))
            parts.append('}')
            note = note_ends.get((pi, ri))
            if note:
                parts.append('{\\*\\atrfend %d}{\\*\\atnid RW}{\\*\\atnauthor RetroWP}\\chatn '
                             '{\\*\\annotation{\\*\\atnref %d}\\pard\\plain %s}' %
                             (note[0], note[0], _rtf_escape_text(note[1])))
        parts.append('\\par\r\n')

    parts.append('}')
    return ''.join(parts).encode('cp1252', errors='replace')


def rtf_bytes_to_paragraphs(rtf_bytes):
    paragraphs = []
    colors = [(0, 0, 0)]
    cur_para = _new_para()
    cur_run = _new_run()
    dest_stack = ['body']  # top = current (innermost) group's destination
    break_next = False   # a \\page or \\sect: the next paragraph starts a page
    uc = 1          # \\ucN: fallback characters after each \\uN
    skip = 0        # fallback characters still to drop
    tab_kind = 'left'
    tab_leader = None   # M30 T30.5: 'dot', 'hyphen' or 'underscore' (DOCX's names)
    section = 0     # \\sect so far: every paragraph says which section it is in
    fonts = {}      # RTF font number -> (name, family)
    ft_num, ft_family, ft_name = None, None, ''
    deff = 0
    ours = False    # \\*\\generator RetroWP: its \\f0 is the default face
    generator = ''
    # Comments (margin notes): where each \\atrfstart/\\atrfend stood, by
    # id, as (paragraph, run); the id or comment being read.
    note_at, note_end = {}, {}
    atr_id = ''
    ann_text, ann_ref = '', ''
    note_count = 0

    def font_commit():
        nonlocal ft_num, ft_family, ft_name
        name = ft_name.strip()
        if ft_num is not None and name:
            fonts[ft_num] = (name, ft_family or font_family_guess(name))
        ft_num, ft_family, ft_name = None, None, ''

    def font_select(run, num):
        if num is None or (ours and num == deff) or num not in fonts:
            run['font'], run['family'] = None, None
        else:
            run['font'], run['family'] = fonts[num]

    for m in _RTF_TOKEN_RE.finditer(rtf_bytes):
        hexval, word, num, brace, text, sym = m.groups()
        if sym is not None:
            # Control symbols: \\* marks a destination to skip (a field
            # instruction, a list table...) -- this reader used to drop
            # the star and keep the text; the escaped braces and
            # backslash are text.
            if sym == b'*':
                dest_stack[-1] = 'star'   # skipped -- unless the next word is \\generator
            elif sym in (b'{', b'}', b'\\') and dest_stack[-1] == 'body':
                cur_run['text'] += sym.decode('ascii')
            elif sym == b'~' and dest_stack[-1] == 'body':
                cur_run['text'] += ' '
            continue
        word = word.decode('ascii') if word is not None else None
        brace = brace.decode('ascii') if brace is not None else None
        dest = dest_stack[-1]

        if brace == '}' and dest == 'fonttbl' and ft_name.strip():
            font_commit()      # an entry in its own group may omit its ';'
        if brace == '}' and dest == 'generator':
            ours = generator.strip().rstrip(';').startswith('RetroWP')
        if brace == '}' and dest in ('atrfstart', 'atrfend', 'atnref', 'annotation') and len(dest_stack) > 1 \
                and dest_stack[-2] != dest:
            here = (len(paragraphs), len(cur_para['runs']) + (1 if cur_run['text'] else 0))
            if dest == 'atrfstart':
                note_at[atr_id.strip()] = here
            elif dest == 'atrfend':
                note_end[atr_id.strip()] = here
            elif dest == 'atnref':
                ann_ref = atr_id.strip()
            else:
                words = ' '.join(ann_text.split())
                if words:
                    note_count += 1
                    note = (note_count, words)
                    if cur_run['text']:
                        cur_para['runs'].append(cur_run)
                        cur_run = _new_run()
                    if ann_ref in note_at:
                        _mark_note(paragraphs + [cur_para], note_at.pop(ann_ref),
                                   note_end.pop(ann_ref, (len(paragraphs), len(cur_para['runs']))), note)
                    else:
                        _mark_last_word(cur_para['runs'], note)
        if brace == '{' or brace == '}':
            # format_rtf_export's character runs are SIBLING brace groups
            # at paragraph level, {run1}{run2}..., never nested inside
            # each other, so flushing/resetting cur_run on every brace
            # (open or close) is correct: a run's text always lands
            # between its own { and }. Flushing an empty cur_run while
            # inside/around a \fonttbl or \colortbl group is a harmless
            # no-op (those never touch cur_run, since dest != 'body' there).
            if cur_run['text']:
                cur_para['runs'].append(cur_run)
            cur_run = _new_run()
            if brace == '{':
                dest_stack.append(dest_stack[-1])
            elif len(dest_stack) > 1:
                dest_stack.pop()
            continue

        if hexval is not None:
            if dest == 'annotation' and skip > 0:
                skip -= 1
                continue
            if dest == 'annotation':
                b = int(hexval, 16)
                ann_text += chr(b) if b < 0x80 or 0xA0 <= b <= 0xFF else chr(_CP1252_TO_UNICODE.get(b, ord('?')))
                continue
            if dest != 'body':
                continue
            if skip > 0:
                skip -= 1
                continue
            b = int(hexval, 16)
            if b < 0x80 or 0xA0 <= b <= 0xFF:
                cur_run['text'] += chr(b)
            else:
                cur_run['text'] += chr(_CP1252_TO_UNICODE.get(b, ord('?')))
            continue

        if text is not None:
            if dest == 'fonttbl':
                for ch in text.decode('cp1252'):
                    if ch == ';':
                        font_commit()
                    else:
                        ft_name += ch
                continue
            if dest == 'generator':
                generator += text.decode('cp1252')
                continue
            if dest == 'annotation':
                t = text.decode('cp1252')
                if skip > 0:
                    t, skip = t[skip:], max(0, skip - len(t))
                ann_text += t
                continue
            if dest in ('atrfstart', 'atrfend', 'atnref'):
                atr_id += text.decode('cp1252')
                continue
            if dest == 'body':
                t = text.decode('cp1252')
                if skip > 0:
                    t, skip = t[skip:], max(0, skip - len(t))
                cur_run['text'] += t
            continue

        if word is None:
            continue
        n = int(num) if num else None

        if dest == 'star':
            parent = dest_stack[-2] if len(dest_stack) > 1 else 'body'
            if word == 'generator':
                dest_stack[-1] = 'generator'
            elif word in ('atrfstart', 'atrfend') and parent == 'body':
                dest_stack[-1] = word
                atr_id = ''
            elif word == 'annotation' and parent == 'body':
                dest_stack[-1] = 'annotation'
                ann_text, ann_ref = '', ''
            elif word == 'atnref' and parent == 'annotation':
                dest_stack[-1] = 'atnref'
                atr_id = ''
            else:
                dest_stack[-1] = 'skip'
            continue
        if dest == 'annotation':
            if word == 'u' and n is not None:
                ann_text += chr(n + 65536 if n < 0 else n)
                skip = uc
            elif word == 'uc':
                uc = n if n is not None else 1
            elif word in ('par', 'line', 'tab'):
                ann_text += ' '
            continue
        if dest in ('atrfstart', 'atrfend', 'atnref'):
            continue
        if word == 'deff':
            deff = n or 0
            continue
        if word == 'fonttbl':
            dest_stack[-1] = 'fonttbl'
            continue
        if dest == 'fonttbl':
            if word == 'f':
                if ft_name.strip():
                    font_commit()
                ft_num, ft_family, ft_name = n, None, ''
            elif word in ('fnil', 'froman', 'fswiss', 'fmodern', 'fscript', 'fdecor', 'ftech', 'fbidi'):
                ft_family = {'fnil': None, 'ftech': 'decor', 'fbidi': 'decor'}.get(word, word[1:])
            continue
        # Headers, footers and the other non-body destinations are not
        # body text (rtf_margin_texts reads the header and footer).
        if word in ('header', 'headerr', 'headerl', 'headerf', 'footer', 'footerr', 'footerl',
                    'footerf', 'info', 'stylesheet', 'pict', 'object', 'footnote', 'pntext',
                    'listtext', 'pn', 'filetbl', 'revtbl', 'xe'):
            dest_stack[-1] = 'skip'
            continue
        if word == 'colortbl':
            dest_stack[-1] = 'colortbl'
            continue

        if dest == 'colortbl':
            if word == 'red':
                colors.append([n, 0, 0])
            elif word == 'green' and colors:
                colors[-1][1] = n
            elif word == 'blue' and colors:
                colors[-1][2] = n
            continue
        if dest != 'body':
            continue

        if word == 'u' and n is not None:
            cur_run['text'] += chr(n + 65536 if n < 0 else n)
            skip = uc
            continue
        if word == 'uc':
            uc = n if n is not None else 1
            continue
        skip = 0
        if word == 'pard':
            cur_para['align'] = 'left'
            cur_para['li'] = cur_para['ri'] = cur_para['fi'] = cur_para['sb'] = cur_para['sa'] = 0
            cur_para['sl'] = cur_para['slmult'] = 0
            cur_para['tabs'] = []
            cur_para['tab_leaders'] = {}
            cur_para['pagebb'] = break_next   # a pending \\page survives Word's "\\page\\pard"
            tab_kind = 'left'
            tab_leader = None
        elif word == 'pagebb':
            cur_para['pagebb'] = (n != 0)
        elif word in ('page', 'sect'):
            # Straight after a \\par there is nothing to end; otherwise
            # this ends the paragraph. After \\page the next one starts a
            # page; after \\sect it starts the next section, whose own page
            # it is (rtf_sections).
            if cur_run['text'] or cur_para['runs']:
                if cur_run['text']:
                    cur_para['runs'].append(cur_run)
                paragraphs.append(dict(cur_para, section=section))
                cur_para = _new_para()
                cur_run = _new_run()
            if word == 'page':
                cur_para['pagebb'] = True
                break_next = True
            else:
                section += 1
        elif word == 'tab':
            cur_run['text'] += '\t'
        elif word == 'sl':
            cur_para['sl'] = n or 0
        elif word == 'slmult':
            cur_para['slmult'] = n or 0
        elif word in ('tqr', 'tqc', 'tqdec'):
            tab_kind = {'tqr': 'right', 'tqc': 'center', 'tqdec': 'decimal'}[word]
        elif word in ('tldot', 'tlmdot'):
            tab_leader = 'dot'
        elif word == 'tlhyph':
            tab_leader = 'hyphen'
        elif word in ('tlul', 'tlth', 'tleq'):
            tab_leader = 'underscore'
        elif word == 'tx':
            if n:
                cur_para['tabs'] = sorted(cur_para['tabs'] + [(n, tab_kind)])
                if tab_leader:
                    # Beside the (position, kind) pairs, which stay pairs.
                    leaders = dict(cur_para.get('tab_leaders') or {})
                    leaders[n] = tab_leader
                    cur_para['tab_leaders'] = leaders
            tab_kind = 'left'
            tab_leader = None
        elif word == 'plain':
            if cur_run['text']:
                cur_para['runs'].append(cur_run)
            cur_run = _new_run()
        elif word == 'ql':
            cur_para['align'] = 'left'
        elif word == 'qr':
            cur_para['align'] = 'right'
        elif word == 'qc':
            cur_para['align'] = 'center'
        elif word == 'qj':
            cur_para['align'] = 'justify'
        elif word == 'li':
            cur_para['li'] = n
        elif word == 'ri':
            cur_para['ri'] = n
        elif word == 'fi':
            cur_para['fi'] = n
        elif word == 'sb':
            cur_para['sb'] = n
        elif word == 'sa':
            cur_para['sa'] = n
        elif word == 'b':
            cur_run['b'] = True
        elif word == 'i':
            cur_run['i'] = True
        elif word == 'ul':
            cur_run['ul'] = True
        elif word == 'ulnone':
            cur_run['ul'] = False
        elif word == 'strike':
            cur_run['strike'] = True
        elif word == 'outl':
            cur_run['outl'] = True
        elif word == 'super':
            cur_run['super'] = True
        elif word == 'sub':
            cur_run['sub'] = True
        elif word == 'fs':
            cur_run['size_twips'] = n * 10
        elif word == 'f':
            font_select(cur_run, n)
        elif word == 'cf':
            if n is not None and 0 <= n < len(colors):
                cur_run['color'] = tuple(colors[n]) if n else None
        elif word == 'par':
            if cur_run['text']:
                cur_para['runs'].append(cur_run)
            paragraphs.append(dict(cur_para, section=section))
            cur_para = _new_para()
            cur_run = _new_run()
            break_next = False
        # anything else: ignored (forward compatible, matches the C importer)

    return paragraphs


# ---------------------------------------------------------------------
# paragraph model -> PDF bytes (CONVERT_EXPORT, format=PDF, M7 T7.3;
# font embedding tier T13.3)
#
# Unlike ODT (which only carries already-tagged structured text), PDF
# needs THIS module to do its own text layout: word-wrap, pagination,
# and explicit per-line/per-run positioning in a content stream. US
# Letter, 1in margins. Two font tiers, chosen independently per style
# slot (regular/bold/italic/bolditalic): Tier 0 is the 4 standard
# Type1 Helvetica variants below (zero dependencies, always available,
# every PDF viewer has them built in); Tier 1 (below _pdf_tier1_slot_
# info) is Liberation Sans, Serif or Mono embedded (ttf_embed.py), used
# wherever the face's file is on this host, falling a given slot back to
# Tier 0 alone if not. Tier 1 sets any character the face has -- Greek
# among them -- and Tier 0 Latin-1 and Windows-1252's quotes and dashes.
# ---------------------------------------------------------------------

# Real Adobe Core 14 AFM widths (ASCII 32-126, 1000-unit em), extracted
# from matplotlib's bundled pdfcorefonts/Helvetica*.afm during
# development -- not guessed or approximated. Helvetica-Oblique and
# Helvetica-BoldOblique share exactly these same widths as their
# upright counterparts (italic is a shear of the same glyphs, not a
# separate width table) -- verified against the real AFM files. Tier
# 0's fallback whenever Tier 1 isn't available for a given style slot.
def _rtf_group_at(rtf_bytes, start):
    """The bytes of the group opening at rtf_bytes[start] ('{'), braces
    balanced, escaped braces respected."""
    depth, i = 0, start
    while i < len(rtf_bytes):
        c = rtf_bytes[i:i + 1]
        if c == b'\\':
            i += 2
            continue
        if c == b'{':
            depth += 1
        elif c == b'}':
            depth -= 1
            if depth == 0:
                return rtf_bytes[start:i + 1]
        i += 1
    return rtf_bytes[start:]


def _rtf_margin_text(group):
    """One header/footer group as the engine keeps it (docmodel.h): a tab
    is a part break '|', \\chpgn or a PAGE field the page number '#',
    \\chdate or a DATE field the date '#D'. A
    \\uN's fallback characters (\\ucN of them, 1 by default) are dropped,
    as the body's reader drops them."""
    out = []
    depth = 0
    skip_depth = None
    field = None
    pending_skip_next = False
    uc, skip = 1, 0
    for m in _RTF_TOKEN_RE.finditer(group):
        hexval, word, num, brace, text, sym = m.groups()
        if brace == '{' or brace == b'{':
            depth += 1
            continue
        if brace == '}' or brace == b'}':
            if skip_depth is not None and depth == skip_depth:
                skip_depth = None
            depth -= 1
            continue
        if sym == b'*':
            pending_skip_next = True
            continue
        if word is not None:
            w = word.decode('ascii')
            if pending_skip_next:
                pending_skip_next = False
                if w == 'fldinst':
                    rest = group[m.end():m.end() + 40]
                    kind = re.search(rb'(?<![A-Za-z])(PAGE|DATE)(?![A-Za-z])', rest.split(b'}')[0])
                    field = kind and {b'PAGE': '#', b'DATE': '#D'}[kind.group(1)]
                skip_depth = depth
                continue
            if skip_depth is not None:
                continue
            if w == 'fldrslt' and field:
                out.append(field)
                field = None
                skip_depth = depth
            elif w == 'tab':
                out.append('|')
            elif w == 'chpgn':
                out.append('#')
            elif w in ('chdate', 'chdpl', 'chdpa'):
                out.append('#D')
            elif w in ('par', 'line'):
                out.append(' ')
            elif w == 'u' and num:
                n = int(num)
                out.append(chr(n + 65536 if n < 0 else n))
                skip = uc
                continue
            elif w == 'uc':
                uc = int(num) if num else 1
            skip = 0
            continue
        if skip_depth is not None:
            continue
        if hexval is not None:
            if skip > 0:
                skip -= 1
                continue
            b = int(hexval, 16)
            out.append(chr(b) if b < 0x80 or b >= 0xA0 else chr(_CP1252_TO_UNICODE.get(b, ord('?'))))
        elif text is not None:
            t = text.decode('cp1252')
            if skip > 0:
                t, skip = t[skip:], max(0, skip - len(t))
            out.append(t)
    # A letter straight after the date would make it a page number and a
    # word: a space between, as the engine's own reader puts.
    return ''.join(t + ' ' if t == '#D' and k + 1 < len(out) and re.match('[0-9A-Za-z\x80-\U0010ffff]', out[k + 1])
                   else t for k, t in enumerate(out)).strip()


def rtf_margin_texts(rtf_bytes, missing=''):
    """(header, footer) the way the engine keeps them, `missing` for one
    with no group at all: the first \\header (or \\headerr) and \\footer
    (or \\footerr) group."""
    texts = [t for t, _ in _rtf_margin_groups(rtf_bytes)]
    return tuple(missing if t is None else t for t in texts)


def _rtf_margin_groups(rtf_bytes):
    """[(header, its group), (footer, its group)], (None, None) for one
    with no group."""
    found = {}
    for m in re.finditer(rb"\{\\(header|headerr|footer|footerr)(?![a-z])", rtf_bytes):
        kind = 'header' if m.group(1).startswith(b'header') else 'footer'
        if kind not in found:
            group = _rtf_group_at(rtf_bytes, m.start())[len(m.group(0)):-1]
            found[kind] = (_rtf_margin_text(group), group)
    return [found.get('header', (None, None)), found.get('footer', (None, None))]


def _rtf_tables(rtf_bytes):
    """The file's font and colour tables and generator, whole: what a
    piece of it needs in front to be read by itself."""
    out = b''
    for word in (rb"\{\\fonttbl", rb"\{\\colortbl", rb"\{\\\*\\generator"):
        m = re.search(word, rtf_bytes)
        if m:
            out += _rtf_group_at(rtf_bytes, m.start())
    deff = re.search(rb"\\deff-?[0-9]+", rtf_bytes)
    return b'{\\rtf1\\ansi' + (deff.group(0) if deff else b'') + out


def _rtf_margin_looks(tables, group):
    """The format of each of a header's or footer's parts: its first
    letter's, as the engine keeps it, by the body's own reader."""
    group = re.sub(rb"\\ch(pgn|date|dpl|dpa)(?![a-z])", rb"\\~x", group)   # these show something too
    looks, k = [None, None, None], 0
    for p in rtf_bytes_to_paragraphs(tables + b'\\pard\\plain ' + group + b'\\par}'):
        for r in p['runs']:
            for j, piece in enumerate(r['text'].split('\t')):
                k = min(2, k + (1 if j else 0))
                if looks[k] is None and piece.strip(' \u00a0'):
                    looks[k] = dict(r, text='')
    return looks


_RTF_DATE_RE = re.compile(rb"\\fldinst\s*DATE(?![A-Za-z])([^{}]*)\}\s*\{\\fldrslt ([^{}\\]+)\}")


def _rtf_today(rtf_bytes):
    """The date and form the document's own machine gave its date field,
    or None: a header's '#D' is shown as there."""
    m = _RTF_DATE_RE.search(rtf_bytes)
    if m is None:
        return None
    shown = m.group(2).decode('cp1252').strip()
    said = re.search(rb'"([^"]*)"', m.group(1))
    form = said.group(1).decode('cp1252') if said else ''
    if form not in [f for f, _ in _DATE_FORMS]:
        form = next((f for f, rx in _DATE_FORMS if rx and re.fullmatch(rx, shown)), _DATE_FORMS[0][0])
    return shown, form


_RTF_PAGE_RE = re.compile(rb"\\(paperw|paperh|margl|margr|margt|margb)(-?[0-9]+)")
_RTF_SECT_RE = re.compile(rb"\\sect(?![a-z])")
_RTF_PLACE_RE = re.compile(rb"\\(header|footer)y([0-9]+)")
_RTF_TITLEPG_RE = re.compile(rb"\\titlepg(-?[0-9]+)?(?![a-z])")
_RTF_SECT_PAGE_RE = re.compile(rb"\\(pgwsxn|pghsxn|marglsxn|margrsxn|margtsxn|margbsxn)(-?[0-9]+)")


def rtf_sections(rtf_bytes):
    """Every section's (page, header, footer): the RTF split at each
    top-level \\sect, each part read for its own page setup (\\pgwsxn...,
    the first part's \\paperw... being the document's) and header and
    footer -- each carried on from the section before unless the part
    sets its own, \\sectd putting the page back to the document's, as the
    engine's reader does. The paragraphs' 'section' indexes this list."""
    chunks = _RTF_SECT_RE.split(rtf_bytes)
    doc_page = rtf_page_setup(chunks[0])
    out = []
    page, header, footer, title = doc_page, '', '', False
    tables = _rtf_tables(rtf_bytes)
    looks, dists = [None, None], [None, None]
    today = _rtf_today(rtf_bytes)
    for k, chunk in enumerate(chunks):
        if k == 0:
            page = doc_page
        else:
            sectd = re.search(rb"\\sectd(?![a-z])", chunk)
            base = doc_page if sectd else page
            if sectd:
                title = False
                dists = [None, None]
            found = {}
            for m in _RTF_SECT_PAGE_RE.finditer(chunk):
                found.setdefault(m.group(1).decode('ascii'), int(m.group(2)) / 20.0)
            page = (found.get('pgwsxn', base[0]), found.get('pghsxn', base[1]),
                    found.get('marglsxn', base[2]), found.get('margrsxn', base[3]),
                    found.get('margtsxn', base[4]), found.get('margbsxn', base[5]))
        (h, hgroup), (f, fgroup) = _rtf_margin_groups(chunk)
        header = header if h is None else h
        footer = footer if f is None else f
        looks = [look if group is None else _rtf_margin_looks(tables, group)
                 for look, group in zip(looks, (hgroup, fgroup))]
        for m in _RTF_PLACE_RE.finditer(chunk):
            dists[0 if m.group(1) == b'header' else 1] = int(m.group(2)) / 20.0 or None
        for m in _RTF_TITLEPG_RE.finditer(chunk):
            title = m.group(1) is None or int(m.group(1)) != 0
        out.append(Section(page, header, footer, title, looks, dists, today))
    return out


def rtf_page_setup(rtf_bytes):
    """The page an RTF file asks for, in points: (width, height, left,
    right, top, bottom). The first of each control word wins (the
    document-wide values come before any section's); a file that says
    nothing gets US Letter with one-inch margins, RTF's own defaults."""
    found = {}
    for m in _RTF_PAGE_RE.finditer(rtf_bytes):
        found.setdefault(m.group(1).decode('ascii'), int(m.group(2)))
    tw = lambda k, d: max(0, found.get(k, d)) / 20.0
    w, h = tw('paperw', 12240), tw('paperh', 15840)
    if w < 144 or h < 144:          # nonsense: keep a usable page
        w, h = 612.0, 792.0
    return (w, h, tw('margl', 1440),
            tw('margr', 1440), tw('margt', 1440), tw('margb', 1440))


_HELV_WIDTHS = {32: 278, 33: 278, 34: 355, 35: 556, 36: 556, 37: 889, 38: 667, 39: 222, 40: 333, 41: 333, 42: 389, 43: 584, 44: 278, 45: 333, 46: 278, 47: 278, 48: 556, 49: 556, 50: 556, 51: 556, 52: 556, 53: 556, 54: 556, 55: 556, 56: 556, 57: 556, 58: 278, 59: 278, 60: 584, 61: 584, 62: 584, 63: 556, 64: 1015, 65: 667, 66: 667, 67: 722, 68: 722, 69: 667, 70: 611, 71: 778, 72: 722, 73: 278, 74: 500, 75: 667, 76: 556, 77: 833, 78: 722, 79: 778, 80: 667, 81: 778, 82: 722, 83: 667, 84: 611, 85: 722, 86: 667, 87: 944, 88: 667, 89: 667, 90: 611, 91: 278, 92: 278, 93: 278, 94: 469, 95: 556, 96: 222, 97: 556, 98: 556, 99: 500, 100: 556, 101: 556, 102: 278, 103: 556, 104: 556, 105: 222, 106: 222, 107: 500, 108: 222, 109: 833, 110: 556, 111: 556, 112: 556, 113: 556, 114: 333, 115: 500, 116: 278, 117: 556, 118: 500, 119: 722, 120: 500, 121: 500, 122: 500, 123: 334, 124: 260, 125: 334, 126: 584}
_HELV_BOLD_WIDTHS = {32: 278, 33: 333, 34: 474, 35: 556, 36: 556, 37: 889, 38: 722, 39: 278, 40: 333, 41: 333, 42: 389, 43: 584, 44: 278, 45: 333, 46: 278, 47: 278, 48: 556, 49: 556, 50: 556, 51: 556, 52: 556, 53: 556, 54: 556, 55: 556, 56: 556, 57: 556, 58: 333, 59: 333, 60: 584, 61: 584, 62: 584, 63: 611, 64: 975, 65: 722, 66: 722, 67: 722, 68: 722, 69: 667, 70: 611, 71: 778, 72: 722, 73: 278, 74: 556, 75: 722, 76: 611, 77: 833, 78: 722, 79: 778, 80: 667, 81: 778, 82: 722, 83: 667, 84: 611, 85: 722, 86: 667, 87: 944, 88: 667, 89: 667, 90: 611, 91: 333, 92: 278, 93: 333, 94: 584, 95: 556, 96: 278, 97: 556, 98: 611, 99: 556, 100: 611, 101: 556, 102: 333, 103: 611, 104: 611, 105: 278, 106: 278, 107: 556, 108: 278, 109: 889, 110: 611, 111: 611, 112: 611, 113: 611, 114: 389, 115: 556, 116: 333, 117: 611, 118: 556, 119: 778, 120: 556, 121: 556, 122: 500, 123: 389, 124: 280, 125: 389, 126: 584}
# The Times family's, from the same bundled AFMs (Times-Roman, -Bold,
# -Italic, -BoldItalic): unlike Helvetica's, Times's italics are their
# own designs with their own widths. Courier is 600 for every glyph in
# every style -- it is a monospace -- so it needs no table.
_TIMES_WIDTHS = {32: 250, 33: 333, 34: 408, 35: 500, 36: 500, 37: 833, 38: 778, 39: 333, 40: 333, 41: 333, 42: 500, 43: 564, 44: 250, 45: 333, 46: 250, 47: 278, 48: 500, 49: 500, 50: 500, 51: 500, 52: 500, 53: 500, 54: 500, 55: 500, 56: 500, 57: 500, 58: 278, 59: 278, 60: 564, 61: 564, 62: 564, 63: 444, 64: 921, 65: 722, 66: 667, 67: 667, 68: 722, 69: 611, 70: 556, 71: 722, 72: 722, 73: 333, 74: 389, 75: 722, 76: 611, 77: 889, 78: 722, 79: 722, 80: 556, 81: 722, 82: 667, 83: 556, 84: 611, 85: 722, 86: 722, 87: 944, 88: 722, 89: 722, 90: 611, 91: 333, 92: 278, 93: 333, 94: 469, 95: 500, 96: 333, 97: 444, 98: 500, 99: 444, 100: 500, 101: 444, 102: 333, 103: 500, 104: 500, 105: 278, 106: 278, 107: 500, 108: 278, 109: 778, 110: 500, 111: 500, 112: 500, 113: 500, 114: 333, 115: 389, 116: 278, 117: 500, 118: 500, 119: 722, 120: 500, 121: 500, 122: 444, 123: 480, 124: 200, 125: 480, 126: 541}
_TIMES_BOLD_WIDTHS = {32: 250, 33: 333, 34: 555, 35: 500, 36: 500, 37: 1000, 38: 833, 39: 333, 40: 333, 41: 333, 42: 500, 43: 570, 44: 250, 45: 333, 46: 250, 47: 278, 48: 500, 49: 500, 50: 500, 51: 500, 52: 500, 53: 500, 54: 500, 55: 500, 56: 500, 57: 500, 58: 333, 59: 333, 60: 570, 61: 570, 62: 570, 63: 500, 64: 930, 65: 722, 66: 667, 67: 722, 68: 722, 69: 667, 70: 611, 71: 778, 72: 778, 73: 389, 74: 500, 75: 778, 76: 667, 77: 944, 78: 722, 79: 778, 80: 611, 81: 778, 82: 722, 83: 556, 84: 667, 85: 722, 86: 722, 87: 1000, 88: 722, 89: 722, 90: 667, 91: 333, 92: 278, 93: 333, 94: 581, 95: 500, 96: 333, 97: 500, 98: 556, 99: 444, 100: 556, 101: 444, 102: 333, 103: 500, 104: 556, 105: 278, 106: 333, 107: 556, 108: 278, 109: 833, 110: 556, 111: 500, 112: 556, 113: 556, 114: 444, 115: 389, 116: 333, 117: 556, 118: 500, 119: 722, 120: 500, 121: 500, 122: 444, 123: 394, 124: 220, 125: 394, 126: 520}
_TIMES_ITALIC_WIDTHS = {32: 250, 33: 333, 34: 420, 35: 500, 36: 500, 37: 833, 38: 778, 39: 333, 40: 333, 41: 333, 42: 500, 43: 675, 44: 250, 45: 333, 46: 250, 47: 278, 48: 500, 49: 500, 50: 500, 51: 500, 52: 500, 53: 500, 54: 500, 55: 500, 56: 500, 57: 500, 58: 333, 59: 333, 60: 675, 61: 675, 62: 675, 63: 500, 64: 920, 65: 611, 66: 611, 67: 667, 68: 722, 69: 611, 70: 611, 71: 722, 72: 722, 73: 333, 74: 444, 75: 667, 76: 556, 77: 833, 78: 667, 79: 722, 80: 611, 81: 722, 82: 611, 83: 500, 84: 556, 85: 722, 86: 611, 87: 833, 88: 611, 89: 556, 90: 556, 91: 389, 92: 278, 93: 389, 94: 422, 95: 500, 96: 333, 97: 500, 98: 500, 99: 444, 100: 500, 101: 444, 102: 278, 103: 500, 104: 500, 105: 278, 106: 278, 107: 444, 108: 278, 109: 722, 110: 500, 111: 500, 112: 500, 113: 500, 114: 389, 115: 389, 116: 278, 117: 500, 118: 444, 119: 667, 120: 444, 121: 444, 122: 389, 123: 400, 124: 275, 125: 400, 126: 541}
_TIMES_BOLDITALIC_WIDTHS = {32: 250, 33: 389, 34: 555, 35: 500, 36: 500, 37: 833, 38: 778, 39: 333, 40: 333, 41: 333, 42: 500, 43: 570, 44: 250, 45: 333, 46: 250, 47: 278, 48: 500, 49: 500, 50: 500, 51: 500, 52: 500, 53: 500, 54: 500, 55: 500, 56: 500, 57: 500, 58: 333, 59: 333, 60: 570, 61: 570, 62: 570, 63: 500, 64: 832, 65: 667, 66: 667, 67: 667, 68: 722, 69: 667, 70: 667, 71: 722, 72: 778, 73: 389, 74: 500, 75: 667, 76: 611, 77: 889, 78: 722, 79: 722, 80: 611, 81: 722, 82: 667, 83: 556, 84: 611, 85: 722, 86: 667, 87: 889, 88: 667, 89: 611, 90: 611, 91: 333, 92: 278, 93: 333, 94: 570, 95: 500, 96: 333, 97: 500, 98: 500, 99: 444, 100: 500, 101: 444, 102: 333, 103: 500, 104: 556, 105: 278, 106: 278, 107: 500, 108: 278, 109: 778, 110: 556, 111: 500, 112: 500, 113: 500, 114: 389, 115: 389, 116: 278, 117: 556, 118: 444, 119: 667, 120: 500, 121: 444, 122: 389, 123: 348, 124: 220, 125: 348, 126: 570}
_COURIER_WIDTHS = {c: 600 for c in range(32, 127)}
_PDF_FALLBACK_WIDTH = 556  # any char outside Tier 0's ASCII 32-126 AFM table -- an average-width approximation, never hit for a Tier-1 slot (real widths cover the full 32-255 WinAnsi range there)

_PDF_PAGE_WIDTH = 612.0   # US Letter, points
_PDF_PAGE_HEIGHT = 792.0
_PDF_MARGIN = 72.0        # 1 inch


# ---------------------------------------------------------------------
# Tier 1: Liberation Sans, Serif and Mono embedded, wherever the face's
# file is on this host. Liberation is metrically compatible with
# Helvetica, Times and Courier by design (Red Hat's own stated goal for
# the family) -- 'A' is 667 in Liberation Sans and in _HELV_WIDTHS -- so
# a document lays out the same on either tier. The face is embedded as a
# CIDFontType2 under a Type0 font with Identity-H: page text names
# glyphs by their two-byte number in the whole face, which reaches any
# character the face has (Greek, the quotes and dashes Word types)
# rather than the 224 a one-byte encoding can, and the subset's
# CIDToGIDMap says where each landed. Read and subset by ttf_embed.py,
# with the standard library: the gateway's Pi has the fonts and not
# fontTools.
# ---------------------------------------------------------------------

# Real install paths across the distros this project's real hosts (dev
# machine, Raspberry Pi gateway) realistically run: Arch, Debian/
# Ubuntu/Raspbian, Fedora. Checked in order; first hit wins.
# Three families, each of the four style slots: Sans (Helvetica, the
# default, and every face a run names that is not one of the other
# two), Serif (Times) and Mono (Courier) -- which is as many as a PDF
# has built in, and the RTF \\froman/\\fswiss/\\fmodern a document's font
# table says, or its face's name suggests (font_family_guess). Liberation
# Sans, Serif and Mono are metric twins of the three.
_PDF_FAMILIES = ('Sans', 'Serif', 'Mono')
_PDF_STYLE_NAMES = ('Regular', 'Bold', 'Italic', 'BoldItalic')


def _liberation_candidates(family, style):
    stem = 'Liberation%s-%s.ttf' % (family, style)
    return ['/usr/share/fonts/liberation/' + stem,
            '/usr/share/fonts/truetype/liberation/' + stem,
            '/usr/share/fonts/liberation-%s/%s' % (family.lower(), stem),
            '/usr/share/fonts/TTF/' + stem]


# Style slots shared by _pdf_run_slot, _pdf_tier1_slot_info, and
# _pdf_assemble: family * 4 + (0=regular, 1=bold, 2=italic, 3=bolditalic).
_PDF_SLOT_COUNT = 13
# The last: Japanese, one face for every family and style (M27 T27.6).
_PDF_SLOT_CJK = 12
_PDF_SLOT_TIER0_NAME = {0: 'Helvetica', 1: 'Helvetica-Bold', 2: 'Helvetica-Oblique', 3: 'Helvetica-BoldOblique',
                        4: 'Times-Roman', 5: 'Times-Bold', 6: 'Times-Italic', 7: 'Times-BoldItalic',
                        8: 'Courier', 9: 'Courier-Bold', 10: 'Courier-Oblique', 11: 'Courier-BoldOblique', 12: 'Helvetica'}
_PDF_SLOT_TIER0_WIDTHS = {0: _HELV_WIDTHS, 1: _HELV_BOLD_WIDTHS, 2: _HELV_WIDTHS, 3: _HELV_BOLD_WIDTHS,
                          4: _TIMES_WIDTHS, 5: _TIMES_BOLD_WIDTHS, 6: _TIMES_ITALIC_WIDTHS,
                          7: _TIMES_BOLDITALIC_WIDTHS,
                          8: _COURIER_WIDTHS, 9: _COURIER_WIDTHS, 10: _COURIER_WIDTHS, 11: _COURIER_WIDTHS,
                          12: _HELV_WIDTHS}
_PDF_SLOT_RESOURCE = {slot: '/F%d' % (slot + 1) for slot in range(_PDF_SLOT_COUNT)}


# A TrueType face with Japanese (ttf_embed reads glyf outlines, not a
# collection or CFF, which Noto CJK is): the first of these on the host,
# or the one RETROWP_CJK_FONT names. Droid Sans Fallback is what
# Raspberry Pi OS has; its Kanji are Chinese-cut, so an IPA face is better
# where there is one.
_CJK_FONTS = ('/usr/share/fonts/opentype/ipaexfont-gothic/ipaexg.ttf',
              '/usr/share/fonts/truetype/fonts-ipaexfont-gothic/ipaexg.ttf',
              '/usr/share/fonts/OTF/ipaexg.ttf',
              '/usr/share/fonts/truetype/vlgothic/VL-Gothic-Regular.ttf',
              '/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf',
              '/usr/share/fonts/droid/DroidSansFallbackFull.ttf')

# cjkbreak.c's kinsoku sets: what no line starts with, and ends with.
_CJK_NO_START = frozenset('!%),.:;?]}\u00bb\u2010\u2013\u2019\u201d\u203c\u2047\u2048\u2049'
                          '\u3001\u3002\u3005\u3009\u300b\u300d\u300f\u3011\u3015\u3017\u3019\u301c\u301f\u303b'
                          '\u3041\u3043\u3045\u3047\u3049\u3063\u3083\u3085\u3087\u308e\u3095\u3096\u309d\u309e'
                          '\u30a0\u30a1\u30a3\u30a5\u30a7\u30a9\u30c3\u30e3\u30e5\u30e7\u30ee\u30f5\u30f6'
                          '\u30fb\u30fc\u30fd\u30fe\uff01\uff05\uff09\uff0c\uff0e\uff1a\uff1b\uff1f\uff3d\uff5d'
                          '\uff60\uff61\uff63\uff64') | frozenset(chr(c) for c in range(0x31f0, 0x3200))
_CJK_NO_END = frozenset('([{\u00ab\u2018\u201c\u3008\u300a\u300c\u300e\u3010\u3014\u3016\u3018\u301d'
                        '\uff08\uff3b\uff5b\uff5f\uff62')


def _is_wide(ch):
    return ord(ch) >= 0x1100 and unicodedata.east_asian_width(ch) in ('W', 'F')


def _cjk_break_between(a, b):
    if not _is_wide(a) and not _is_wide(b):
        return False
    return b != '\u3000' and b not in _CJK_NO_START and a not in _CJK_NO_END


def _pdf_split_cjk(text, run):
    """[(text, run), ...]: the stretches of text the Japanese face sets,
    marked so, apart from the rest; the text whole when it has none or
    there is no such face (each is then a '?')."""
    if not any(_is_wide(ch) for ch in text) or _pdf_tier1_slot_info(_PDF_SLOT_CJK) is None:
        return [(text, run)]
    out, start = [], 0
    for i in range(1, len(text) + 1):
        if i == len(text) or _is_wide(text[i]) != _is_wide(text[start]):
            out.append((text[start:i], dict(run, cjk=True) if _is_wide(text[start]) else run))
            start = i
    return out


def _liberation_font_path(slot):
    if slot == _PDF_SLOT_CJK:
        for path in (os.environ.get('RETROWP_CJK_FONT', ''),) + _CJK_FONTS:
            if path and os.path.isfile(path):
                return path
        return None
    for path in _liberation_candidates(_PDF_FAMILIES[slot // 4], _PDF_STYLE_NAMES[slot % 4]):
        if os.path.isfile(path):
            return path
    return None


def _pdf_tier1_slot_info(slot):
    """Lazily loads and caches, per style slot, the face and what layout
    needs of it: widths for every character it has (1000-unit em) and
    the glyph each is drawn with. None where this slot's face isn't on
    this host or can't be read -- the caller falls that slot back to
    Tier 0."""
    if slot in _pdf_tier1_slot_info._cache:
        return _pdf_tier1_slot_info._cache[slot]

    info = None
    path = _liberation_font_path(slot)
    if path is not None:
        try:
            face = ttf_embed.Face(path)
            info = {
                'face': face,
                'gid': face.cmap,
                'widths': {cp: face.width1000(g) for cp, g in face.cmap.items()},
                'ascent': face.scale1000(face.ascent),
                'descent': face.scale1000(face.descent),
                'cap_height': face.scale1000(face.cap_height),
                'bbox': [face.scale1000(v) for v in face.bbox],
                'italic_angle': face.italic_angle,
                # bit 6 (nonsymbolic) always; bit 7 (italic) for the italic
                # slots; bit 1 (fixed pitch) for Mono, bit 2 (serif) for Serif
                'flags': (96 if slot % 4 in (2, 3) else 32) | (1 if slot // 4 == 2 else 0) |
                         (2 if slot // 4 == 1 else 0),
                # The face's own PostScript name: LiberationSans, -Bold, ...
                'font_name': 'Liberation%s%s' % (_PDF_FAMILIES[slot // 4],
                                                 '' if slot % 4 == 0 else '-' + _PDF_STYLE_NAMES[slot % 4])
                             if slot != _PDF_SLOT_CJK else
                             re.sub('[^A-Za-z0-9-]', '', os.path.splitext(os.path.basename(path))[0]),
            }
        except (OSError, ValueError, struct.error):
            info = None
    _pdf_tier1_slot_info._cache[slot] = info
    return info


_pdf_tier1_slot_info._cache = {}


def _pdf_tounicode(gid_to_text):
    """A ToUnicode CMap from glyph numbers (the page text's two-byte
    codes) to the characters they draw, for text a viewer copies or
    searches."""
    lines = ['/CIDInit /ProcSet findresource begin', '12 dict begin', 'begincmap',
             '/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def',
             '/CMapName /Adobe-Identity-UCS def', '/CMapType 2 def',
             '1 begincodespacerange', '<0000> <FFFF>', 'endcodespacerange']
    pairs = sorted(gid_to_text.items())
    for k in range(0, len(pairs), 100):
        chunk = pairs[k:k + 100]
        lines.append('%d beginbfchar' % len(chunk))
        for gid, ch in chunk:
            lines.append('<%04X> <%s>' % (gid, ch.encode('utf-16-be').hex().upper()))
        lines.append('endbfchar')
    lines += ['endcmap', 'CMapName currentdict /CMap defineresource pop', 'end', 'end']
    return '\n'.join(lines).encode('ascii')


def _pdf_tier1_text(slot, text):
    """text as this slot's face draws it: each character it has, a '?'
    for one it lacks."""
    gid = _pdf_tier1_slot_info(slot)['gid']
    return ''.join(ch if ord(ch) in gid else '?' for ch in text)


_PDF_COLUMN_WIDTH = _PDF_PAGE_WIDTH - 2 * _PDF_MARGIN
_PDF_CONTENT_TOP = _PDF_PAGE_HEIGHT - _PDF_MARGIN
_PDF_CONTENT_BOTTOM = _PDF_MARGIN

_PDF_SUPERSUB_SCALE = 0.65  # typographic convention: super/subscript glyphs render smaller


def _pdf_run_slot(run):
    """family * 4 + (0=regular, 1=bold, 2=italic, 3=bolditalic) -- the
    logical slots both font tiers key off of. The family is the run's
    own (RTF's \\froman is Serif, \\fmodern Mono) or its face's guessed
    one; everything else, the default face included, is Sans. Japanese
    text (_pdf_split_cjk) is its one face's."""
    if run.get('cjk'):
        return _PDF_SLOT_CJK
    b, i = run.get('b'), run.get('i')
    style = 3 if (b and i) else 1 if b else 2 if i else 0
    family = run.get('family') or (font_family_guess(run['font']) if run.get('font') else None)
    return {'roman': 4, 'modern': 8}.get(family, 0) + style


def _pdf_font_for_run(run):
    """Returns (resource_name, widths) for this run -- Tier 1's real
    Liberation Sans widths when that slot is actually available on this
    host, else Tier 0's AFM table. Both tiers use the SAME resource
    name per slot (a document only ever needs one font object per slot,
    whichever tier backs it), so nothing downstream of this needs to
    know which tier is active."""
    slot = _pdf_run_slot(run)
    tier1 = _pdf_tier1_slot_info(slot)
    widths = tier1['widths'] if tier1 is not None else _PDF_SLOT_TIER0_WIDTHS[slot]
    return _PDF_SLOT_RESOURCE[slot], widths


def _pdf_text_width_pt(text, widths, size_pt):
    # A character the face lacks prints as '?', and is that wide.
    missing = widths.get(63, _PDF_FALLBACK_WIDTH)
    return sum(widths.get(ord(ch), missing) for ch in text) * size_pt / 1000.0


def _pdf_effective_size_pt(run):
    """The size used for BOTH width measurement and Tf, so wrapping
    decisions and rendering never disagree about how wide super/
    subscript text is."""
    size_pt = run.get('size_twips', 240) / 20.0
    if run.get('super') or run.get('sub'):
        return size_pt * _PDF_SUPERSUB_SCALE
    return size_pt


def _pdf_text_rise_pt(run, size_pt):
    """PDF Ts (text rise), 0 for normal text. Proportional to the
    (already-reduced) super/sub size -- a reasonable typographic
    default, not a claim of matching any font's real, published super/
    subscript metrics (Helvetica has none)."""
    if run.get('super'):
        return size_pt * 0.4
    if run.get('sub'):
        return -size_pt * 0.2
    return 0.0


def _pdf_build_items(para):
    """Splits a paragraph into (is_space, [(text, run), ...]) items,
    merging consecutive same-kind fragments across run boundaries so a
    word split by a style change never breaks mid-word (the same
    property engine/src/linebreak.c's own token merging guarantees on
    the engine side, reimplemented here since this gateway does its own
    independent layout pass)."""
    items = []
    cur_is_space = None
    cur_fragments = []
    for run in para['runs']:
        text = run.get('text', '')
        i, n = 0, len(text)
        while i < n:
            if text[i] == '\t':
                # A tab is an item of its own, never merged: each goes to
                # its own stop. Marked 'tab' (truthy, so code that only
                # asks "is this a gap?" sees it as one).
                if cur_fragments:
                    items.append((cur_is_space, cur_fragments))
                items.append(('tab', [('\t', run)]))
                cur_is_space, cur_fragments = None, []
                i += 1
                continue
            is_space = (text[i] == ' ')
            j = i
            while j < n and text[j] != '\t' and (text[j] == ' ') == is_space:
                j += 1
            frag = (text[i:j], run)
            if cur_is_space is None:
                cur_is_space, cur_fragments = is_space, [frag]
            elif is_space == cur_is_space:
                cur_fragments.append(frag)
            else:
                items.append((cur_is_space, cur_fragments))
                cur_is_space, cur_fragments = is_space, [frag]
            i = j
    if cur_fragments:
        items.append((cur_is_space, cur_fragments))
    return _pdf_break_japanese(items)


def _pdf_break_japanese(items):
    """The items with each word's Japanese in fragments of its own face,
    and the word cut wherever a line may break in it."""
    out = []
    for kind, frags in items:
        if kind or not any(_is_wide(ch) for text, _ in frags for ch in text):
            out.append((kind, frags))
            continue
        cur, prev = [], None
        for text, run in frags:
            for piece, prun in _pdf_split_cjk(text, run):
                start = 0
                for i, ch in enumerate(piece):
                    if prev is not None and _cjk_break_between(prev, ch):
                        if i > start:
                            cur.append((piece[start:i], prun))
                        if cur:
                            out.append((False, cur))
                        cur, start = [], i
                    prev = ch
                cur.append((piece[start:], prun))
        if cur:
            out.append((False, cur))
    return out


def _pdf_next_stop(tabs, x_pt):
    """The stop a tab starting at x_pt (from the column's left edge)
    reaches, and its kind: the first explicit stop past x, else the next
    half inch -- the engine's rule (layout.h, wp_tab_next_stop)."""
    last = 0.0
    for pos_twips, kind in tabs:
        pos = pos_twips / 20.0
        if pos > x_pt + 0.01:
            return pos, kind
        last = pos
    x = max(x_pt, last)
    return (int(x // 36.0) + 1) * 36.0, 'left'


# A leader's character in the PDF, by its DOCX name (M30 T30.5).
_PDF_LEADER_CHARS = {'dot': '.', 'hyphen': '-', 'underscore': '_'}


def _pdf_line_tab_widths(line_items, x0_pt, tabs, stops_out=None):
    """Every tab's width on one line, now that the text after it is
    known: a right (or decimal) tab ends its segment on the stop, a
    centre tab centres it there, a left tab starts it there. stops_out,
    when given, gets each tab's stop, in points."""
    widths = []
    x = x0_pt
    for idx, (kind, frags) in enumerate(line_items):
        if kind == 'tab':
            stop, tkind = _pdf_next_stop(tabs, x)
            seg = 0.0
            for k2, f2 in line_items[idx + 1:]:
                if k2 == 'tab':
                    break
                seg += _pdf_item_width_pt(f2)
            if tkind in ('right', 'decimal'):
                w = stop - x - seg
            elif tkind == 'center':
                w = stop - x - seg / 2.0
            else:
                w = stop - x
            w = max(0.0, w)
            widths.append(w)
            if stops_out is not None:
                stops_out.append(stop)
            x += w
        else:
            x += _pdf_item_width_pt(frags)
    return widths


def _pdf_item_width_pt(frags):
    return sum(_pdf_text_width_pt(text, _pdf_font_for_run(run)[1], _pdf_effective_size_pt(run))
               for text, run in frags if text != '\t')


def _pdf_wrap_paragraph(para, column_width_pt):
    """Greedy word wrap, breaking BEFORE a word that doesn't fit and
    dropping a would-be trailing space at the break (standard word-wrap
    behavior). An overlong single word wider than the column overflows
    its line rather than breaking mid-word -- the same allowance
    docs/layout.md documents for the engine's own line breaker. Returns
    (lines, li, ri, fi) where each line is (line_items, is_first_line)."""
    items = _pdf_build_items(para)
    li = para.get('li', 0) / 20.0
    ri = para.get('ri', 0) / 20.0
    fi = para.get('fi', 0) / 20.0

    def avail(first_line):
        return max(0.0, column_width_pt - li - ri - (fi if first_line else 0.0))

    lines = []
    cur, cur_width, first_line = [], 0.0, True

    def flush():
        nonlocal cur, cur_width, first_line
        if cur and cur[-1][0] is True:
            cur_width -= _pdf_item_width_pt(cur[-1][1])
            cur = cur[:-1]
        lines.append((cur, first_line))
        first_line = False
        cur, cur_width = [], 0.0

    i = 0
    while i < len(items):
        is_space, frags = items[i]
        w = _pdf_item_width_pt(frags)
        a = avail(first_line)
        if is_space == 'tab':
            # Content, like a word (a tab can start a line), sized as a
            # left tab from where it starts; the render pass corrects
            # right and centre stops once the line is known.
            x = li + (fi if first_line else 0.0) + cur_width
            w = _pdf_next_stop(para.get('tabs', []), x)[0] - x
            if cur and cur_width + w > a:
                flush()
                continue
            cur.append((is_space, frags))
            cur_width += w
            i += 1
            continue
        if is_space:
            if cur and cur_width + w > a:
                flush()
                i += 1
                continue
            cur.append((is_space, frags))
            cur_width += w
            i += 1
        else:
            if cur and cur_width + w > a:
                flush()
                continue  # retry this word on the new line
            cur.append((is_space, frags))
            cur_width += w
            i += 1

    if cur or not lines:
        flush()
    return lines, li, ri, fi


def _pdf_escape_str(text):
    """A Tier 0 (WinAnsiEncoding) string's body: Latin-1 as itself,
    Windows-1252's quotes, dashes and the rest in 0x80-0x9F, else '?'."""
    out = []
    for ch in text:
        cp = ord(ch)
        if ch in '()\\':
            out.append('\\' + ch)
        elif cp < 0x80 or 0xA0 <= cp <= 0xFF:
            out.append(ch)  # WinAnsiEncoding matches Latin-1 in this range
        elif cp in _UNICODE_TO_CP1252:
            out.append(chr(_UNICODE_TO_CP1252[cp]))   # the content stream goes out as Latin-1
        else:
            out.append('?')
    return ''.join(out)


def _pdf_show(slot, text, size_pt, word_space, gids_used):
    """The operator that draws text in this slot's font: a Tj for Tier 0,
    whose Tw spaces the words; for Tier 1 a TJ of two-byte glyph numbers,
    which Tw does not reach (it acts on the one-byte code 32 alone), so a
    justified line's extra space follows each space in the array.
    gids_used[slot] gains each glyph drawn (Tier 1) or character code
    (Tier 0) and the character it is."""
    info = _pdf_tier1_slot_info(slot)
    used = gids_used[slot]
    if info is None:
        for ch in text:
            used.setdefault(ord(ch), ch)
        return '(%s) Tj' % _pdf_escape_str(text)
    gid = info['gid']
    adjust = -word_space * 1000.0 / size_pt if word_space and size_pt else 0.0
    parts, cur = [], []
    for ch in _pdf_tier1_text(slot, text):
        g = gid[ord(ch)]
        used.setdefault(g, ch)
        cur.append('%04X' % g)
        if ch == ' ' and adjust:
            parts.append('<%s> %.1f' % (''.join(cur), adjust))
            cur = []
    if cur or not parts:
        parts.append('<%s>' % ''.join(cur))
    return '[%s] TJ' % ' '.join(parts)


def _pdf_margin_ops(sec, which, page_no, y, m_left, column_w, used_chars):
    """Section sec's header or footer on one page, each of its parts in its
    own look and all on the baseline y."""
    shown = {'page': str(page_no), 'date': margin_today(sec)[0]}
    ops = []
    for idx, (text, run) in enumerate(margin_slots(sec, which)):
        part = ''.join(shown.get(t[0]) or t[1] for t in margin_tokens(text))
        if not part:
            continue
        size = _pdf_effective_size_pt(run)
        r_, g_, b_ = (c / 255.0 for c in (run.get('color') or (0, 0, 0)))
        font_name = _pdf_font_for_run(run)[0]
        pieces = _pdf_split_cjk(part, run)
        w = sum(_pdf_text_width_pt(t, _pdf_font_for_run(r)[1], size) for t, r in pieces)
        x = m_left + (0.0 if idx == 0 else (column_w - w) / 2.0 if idx == 1 else column_w - w)
        # 0 Tw: word spacing is text state, which outlives a text object,
        # and a justified line's last setting must not space this one.
        ops += ['BT', '%s %.2f Tf' % (font_name, size), '0 Tw', '%.3f %.3f %.3f rg' % (r_, g_, b_), '%.2f %.2f Td' % (x, y)]
        for t, r in pieces:
            if len(pieces) > 1 or r.get('cjk'):
                ops.append('%s %.2f Tf' % (_pdf_font_for_run(r)[0], size))
            ops.append(_pdf_show(_pdf_run_slot(r), t, size, 0.0, used_chars))
        ops.append('ET')
        if run.get('ul'):
            ops += ['%.3f %.3f %.3f RG' % (r_, g_, b_), '%.2f w' % max(0.5, size / 20.0),
                    '%.2f %.2f m %.2f %.2f l S' % (x, y - size * 0.12, x + w, y - size * 0.12)]
    return ops


def paragraphs_to_pdf_bytes(paragraphs, page=None, header='', footer='', sections=None):
    """page: (width, height, left, right, top, bottom) in points, as
    rtf_page_setup returns it; None for US Letter with one-inch margins.
    header/footer: the running lines (rtf_margin_texts), drawn halfway
    into the top and bottom margins of every page. sections, when given
    (rtf_sections), is a (page, header, footer) per section in their
    place: a paragraph's 'section' picks one, and each section starts a
    page of its own, of its own size."""
    if not sections:
        sections = [(page, header, footer)]
    default_page = (_PDF_PAGE_WIDTH, _PDF_PAGE_HEIGHT, _PDF_MARGIN, _PDF_MARGIN, _PDF_MARGIN, _PDF_MARGIN)

    def geometry(si):
        pw, ph, ml, mr, mt, mb = sections[si][0] or default_page
        return pw, ph, ml, mr, mt, mb, max(72.0, pw - ml - mr), ph - mt, mb

    cur_sec = 0
    page_w, page_h, m_left, m_right, m_top, m_bottom, column_w, content_top, content_bottom = geometry(0)
    pages = []
    page_secs = []      # each page's section, for its size, header and footer
    cur_ops = []
    cur_y = content_top
    cur_tw = None
    cur_font = cur_size = None
    cur_color = (0, 0, 0)
    used_chars = {slot: {} for slot in range(_PDF_SLOT_COUNT)}  # per style slot: _pdf_show's glyphs drawn

    def new_page():
        nonlocal cur_ops, cur_y, cur_tw, cur_font, cur_size, cur_color
        pages.append(cur_ops)
        page_secs.append(cur_sec)
        cur_ops = []
        cur_y = content_top
        cur_tw = None
        cur_font = cur_size = None
        cur_color = (0, 0, 0)

    def ensure_room(leading):
        if cur_y - leading < content_bottom:
            new_page()

    for pi, para in enumerate(paragraphs):
        psec = min(max(0, para.get('section', 0)), len(sections) - 1)
        if psec != cur_sec:
            # A new section: its own page, at its own size and margins.
            if cur_ops or pages:
                new_page()
            cur_sec = psec
            (page_w, page_h, m_left, m_right, m_top, m_bottom,
             column_w, content_top, content_bottom) = geometry(cur_sec)
            cur_y = content_top
        lines, li, ri, fi = _pdf_wrap_paragraph(para, column_w)
        tabs = para.get('tabs', [])
        sl, slmult = para.get('sl', 0), para.get('slmult', 0)
        sb = para.get('sb', 0) / 20.0
        sa = para.get('sa', 0) / 20.0
        align = para.get('align', 'left')

        if para.get('pagebb') and cur_ops:
            new_page()   # the paragraph asks to start a page, and this one has text
        if pi > 0:
            ensure_room(sb)
            cur_y -= sb

        for line_idx, (line_items, is_first) in enumerate(lines):
            is_last_line_of_para = (line_idx == len(lines) - 1)
            max_size_pt = 12.0
            for _, frags in line_items:
                for _, run in frags:
                    max_size_pt = max(max_size_pt, run.get('size_twips', 240) / 20.0)
            leading = max_size_pt * 1.2
            # The engine's line spacing (docmodel.h): a multiple in 240ths,
            # or "at least" so many twips.
            if sl > 0 and slmult:
                leading = leading * sl / 240.0
            elif sl:
                leading = max(leading, abs(sl) / 20.0)
            ensure_room(leading)

            indent = li + (fi if is_first else 0.0)
            tab_stops = []
            tab_widths = _pdf_line_tab_widths(line_items, indent, tabs, tab_stops)
            tab_leaders = para.get('tab_leaders') or {}
            line_width = (sum(_pdf_item_width_pt(frags) for k, frags in line_items if k != 'tab') +
                          sum(tab_widths))
            col = column_w - li - ri - (fi if is_first else 0.0)
            has_tab = bool(tab_widths)

            extra_per_space = 0.0
            x0 = m_left + indent
            if align == 'right':
                x0 += max(0.0, col - line_width)
            elif align == 'center':
                x0 += max(0.0, (col - line_width) / 2.0)
            elif align == 'justify' and not is_last_line_of_para and not has_tab:
                space_count = sum(1 for is_space, _ in line_items if is_space is True)
                if space_count > 0 and col > line_width:
                    extra_per_space = (col - line_width) / space_count

            cur_y -= max_size_pt  # baseline sits max_size_pt below the line's top (ascent-ish approximation)

            cur_ops.append('BT')
            cur_ops.append('%.2f %.2f Td' % (x0, cur_y))
            if extra_per_space != cur_tw:
                cur_ops.append('%.3f Tw' % extra_per_space)
                cur_tw = extra_per_space
            cur_font = cur_size = None
            cur_rise = 0.0
            # Tracked independently (not relying on Tj's own auto-advance)
            # so underline/strikethrough segments land exactly where the
            # SAME AFM widths say the text does -- as long as this uses
            # those same widths, it can't drift from where Tj itself draws.
            running_x = x0
            deco = []  # (x_start, x_end, y) segments to stroke AFTER this ET
            tab_i = 0
            last_run = None   # the text before a tab: its leader's face
            for is_space, frags in line_items:
                if is_space == 'tab':
                    # Never drawn: the text after it starts at its stop,
                    # in a text object of its own -- but a leader (M30
                    # T30.5) fills the gap, half a character clear of the
                    # text after it, as on the machines (layout.h).
                    lead = _PDF_LEADER_CHARS.get(tab_leaders.get(int(round(tab_stops[tab_i] * 20))))
                    if lead and last_run is not None:
                        lfont, lwidths = _pdf_font_for_run(last_run)
                        lsize = _pdf_effective_size_pt(last_run)
                        cw = _pdf_text_width_pt(lead, lwidths, lsize)
                        gap = tab_widths[tab_i]
                        n = int((gap - cw) // cw) if cw > 0 else 0
                        if n > 0:
                            lcolor = last_run.get('color') or (0, 0, 0)
                            cur_ops.append('ET')
                            cur_ops.append('BT')
                            cur_ops.append('%.2f %.2f Td' % (running_x + gap - cw / 2.0 - n * cw, cur_y))
                            cur_ops.append('%s %.2f Tf' % (lfont, lsize))
                            cur_font, cur_size = lfont, lsize
                            if lcolor != cur_color:
                                cur_ops.append('%.3f %.3f %.3f rg' % (lcolor[0] / 255.0, lcolor[1] / 255.0,
                                                                      lcolor[2] / 255.0))
                                cur_color = lcolor
                            cur_ops.append(_pdf_show(_pdf_run_slot(last_run), lead * n, lsize, 0.0, used_chars))
                    running_x += tab_widths[tab_i]
                    tab_i += 1
                    cur_ops.append('ET')
                    cur_ops.append('BT')
                    cur_ops.append('%.2f %.2f Td' % (running_x, cur_y))
                    continue
                for text, run in frags:
                    last_run = run
                    font_name, widths = _pdf_font_for_run(run)
                    size_pt = _pdf_effective_size_pt(run)
                    if font_name != cur_font or size_pt != cur_size:
                        cur_ops.append('%s %.2f Tf' % (font_name, size_pt))
                        cur_font, cur_size = font_name, size_pt
                    rise = _pdf_text_rise_pt(run, size_pt)
                    if rise != cur_rise:
                        cur_ops.append('%.2f Ts' % rise)
                        cur_rise = rise
                    color = run.get('color') or (0, 0, 0)
                    if color != cur_color:
                        cur_ops.append('%.3f %.3f %.3f rg' % (color[0] / 255.0, color[1] / 255.0, color[2] / 255.0))
                        cur_color = color
                    # The Japanese face has one weight: bold is filled and
                    # stroked.
                    # Outline text is stroked and not filled (Tr 1).
                    heavy = run.get('cjk') and run.get('b')
                    outl = run.get('outl')
                    if heavy or outl:
                        cur_ops.append('%d Tr %.2f w %.3f %.3f %.3f RG' % (
                            1 if outl else 2, size_pt * (0.04 if outl else 0.03),
                            color[0] / 255.0, color[1] / 255.0, color[2] / 255.0))
                    cur_ops.append(_pdf_show(_pdf_run_slot(run), text, size_pt,
                                             extra_per_space if is_space else 0.0, used_chars))
                    if heavy or outl:
                        cur_ops.append('0 Tr')

                    w = _pdf_text_width_pt(text, widths, size_pt)
                    if is_space and extra_per_space:
                        w += extra_per_space * text.count(' ')
                    if run.get('ul'):
                        deco.append((running_x, running_x + w, cur_y - size_pt * 0.08, color))
                    if run.get('strike'):
                        deco.append((running_x, running_x + w, cur_y + size_pt * 0.3, color))
                    running_x += w
            cur_ops.append('ET')

            for x_start, x_end, y, color in deco:
                if x_end <= x_start:
                    continue
                cur_ops.append('%.3f %.3f %.3f RG' % (color[0] / 255.0, color[1] / 255.0, color[2] / 255.0))
                cur_ops.append('1 w')
                cur_ops.append('%.2f %.2f m %.2f %.2f l S' % (x_start, y, x_end, y))

            cur_y -= (leading - max_size_pt)

        cur_y -= sa

    pages.append(cur_ops)
    page_secs.append(cur_sec)
    media = []
    for k, ops in enumerate(pages):
        pw, ph, ml, mr, mt, mb, cw, _, _ = geometry(page_secs[k])
        sec = sections[page_secs[k]]
        paper = (pw, ph, ml, mr, mt, mb)
        # A title page: none on the section's first.
        if not (title_page_of(sec) and (k == 0 or page_secs[k - 1] != page_secs[k])):
            top = ph - margin_place(sec, 0, paper) - MARGIN_ASCENT * margin_size(sec, 0)
            foot = margin_place(sec, 1, paper) + (MARGIN_LINE - MARGIN_ASCENT) * margin_size(sec, 1)
            ops += _pdf_margin_ops(sec, 0, k + 1, top, ml, cw, used_chars)
            ops += _pdf_margin_ops(sec, 1, k + 1, foot, ml, cw, used_chars)
        media.append((pw, ph))
    return _pdf_assemble(pages, used_chars, media)


def _pdf_assemble(pages, used_chars, media=(_PDF_PAGE_WIDTH, _PDF_PAGE_HEIGHT)):
    # media: one (width, height) for every page, or a list of one each.
    """Builds the final PDF byte stream: Catalog, Pages tree, one Page +
    one content-stream object per page, and one font object per style
    slot -- Tier 0's standard Type1 font (Helvetica/-Bold/-Oblique/-
    BoldOblique, no embedding, no /Widths array needed: every viewer
    already knows the standard 14 fonts' real metrics, which is exactly
    why this module used the SAME real AFM widths for its own layout)
    for whichever slots Tier 1 isn't available for, and for those it is,
    the face's subset as a Type0 font (Identity-H over a CIDFontType2,
    with its /W, /CIDToGIDMap and /ToUnicode -- see _pdf_show)."""
    objects = []

    next_obj = 14
    font_res_parts = []

    for slot in range(_PDF_SLOT_COUNT):
        resource_name = _PDF_SLOT_RESOURCE[slot][1:]  # strip the leading '/'
        # The Sans slots are always declared (objects 10-13, as they
        # always were); a Serif or Mono slot only when some text uses it.
        if slot >= 4 and not used_chars.get(slot):
            continue
        # Embedding an unused slot would be pure waste (a real font
        # subset costs real KB even for zero glyphs actually drawn) --
        # a slot with nothing in used_chars falls back to Tier 0's
        # free standard font regardless of Tier 1's availability.
        tier1 = _pdf_tier1_slot_info(slot) if used_chars.get(slot) else None

        if tier1 is None:
            base_name = _PDF_SLOT_TIER0_NAME[slot]
            if slot < 4:
                num = 10 + slot
            else:
                num, next_obj = next_obj, next_obj + 1
            objects.append((num, ('<< /Type /Font /Subtype /Type1 /BaseFont /%s '
                                   '/Encoding /WinAnsiEncoding >>' % base_name).encode('ascii')))
            font_res_parts.append('/%s %d 0 R' % (resource_name, num))
            continue

        used = used_chars[slot]
        fontdata, new_gid = tier1['face'].subset(sorted(used))
        # The subset's glyph for each of the whole face's (the page text's
        # codes), two bytes each, 0 for those not kept.
        top = max(used) if used else 0
        cid_to_gid = b''.join(struct.pack('>H', new_gid.get(g, 0)) for g in range(top + 1))
        # /W: each glyph drawn and its width, glyphs that run on sharing a list.
        w_parts, run_start, run_ws = [], None, []
        for g in sorted(used) + [None]:
            if g is not None and run_start is not None and g == run_start + len(run_ws):
                run_ws.append(tier1['face'].width1000(g))
                continue
            if run_start is not None:
                w_parts.append('%d [%s]' % (run_start, ' '.join(str(w) for w in run_ws)))
            if g is not None:
                run_start, run_ws = g, [tier1['face'].width1000(g)]
        cmap = _pdf_tounicode(used)

        fontfile_num, descr_num, cidfont_num, map_num, tounicode_num, font_num = range(next_obj, next_obj + 6)
        next_obj += 6
        descr = ('<< /Type /FontDescriptor /FontName /%s /Flags %d '
                 '/FontBBox [%d %d %d %d] /ItalicAngle %g /Ascent %d /Descent %d '
                 '/CapHeight %d /StemV 80 /FontFile2 %d 0 R >>' %
                 (tier1['font_name'], tier1['flags'], tier1['bbox'][0], tier1['bbox'][1], tier1['bbox'][2], tier1['bbox'][3],
                  tier1['italic_angle'], tier1['ascent'], tier1['descent'], tier1['cap_height'], fontfile_num))
        packed = zlib.compress(fontdata, 9)
        objects.append((fontfile_num, b'<< /Length %d /Length1 %d /Filter /FlateDecode >>\nstream\n' %
                         (len(packed), len(fontdata)) + packed + b'\nendstream'))
        objects.append((descr_num, descr.encode('ascii')))
        objects.append((cidfont_num, ('<< /Type /Font /Subtype /CIDFontType2 /BaseFont /%s '
                                      '/CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> '
                                      '/FontDescriptor %d 0 R /DW 0 /W [%s] /CIDToGIDMap %d 0 R >>' %
                                      (tier1['font_name'], descr_num, ' '.join(w_parts), map_num)).encode('ascii')))
        packed = zlib.compress(cid_to_gid, 9)
        objects.append((map_num, b'<< /Length %d /Filter /FlateDecode >>\nstream\n' % len(packed) +
                         packed + b'\nendstream'))
        packed = zlib.compress(cmap, 9)
        objects.append((tounicode_num, b'<< /Length %d /Filter /FlateDecode >>\nstream\n' % len(packed) +
                         packed + b'\nendstream'))
        objects.append((font_num, ('<< /Type /Font /Subtype /Type0 /BaseFont /%s /Encoding /Identity-H '
                                   '/DescendantFonts [%d 0 R] /ToUnicode %d 0 R >>' %
                                   (tier1['font_name'], cidfont_num, tounicode_num)).encode('ascii')))
        font_res_parts.append('/%s %d 0 R' % (resource_name, font_num))

    font_res = ' '.join(font_res_parts)

    page_obj_nums, content_obj_nums = [], []
    for _ in pages:
        page_obj_nums.append(next_obj)
        next_obj += 1
        content_obj_nums.append(next_obj)
        next_obj += 1

    kids = ' '.join('%d 0 R' % n for n in page_obj_nums)
    objects.append((1, b'<< /Type /Catalog /Pages 2 0 R >>'))
    objects.append((2, ('<< /Type /Pages /Kids [%s] /Count %d >>' % (kids, len(pages))).encode('ascii')))
    if media and not isinstance(media[0], (tuple, list)):
        media = [media] * len(pages)
    for page_num, content_num, ops, (mw, mh) in zip(page_obj_nums, content_obj_nums, pages, media):
        objects.append((page_num, ('<< /Type /Page /Parent 2 0 R /MediaBox [0 0 %g %g] '
                                    '/Resources << /Font << %s >> >> /Contents %d 0 R >>' %
                                    (mw, mh, font_res, content_num)).encode('ascii')))
        # Compressed: page text is the bulk of a PDF and packs four- or
        # five-fold, which is what lets a real document fit the link's
        # 64 KB response at all.
        stream = zlib.compress(('\n'.join(ops) + '\n').encode('latin-1', errors='replace'), 9)
        objects.append((content_num, b'<< /Length %d /Filter /FlateDecode >>\nstream\n' % len(stream) +
                         stream + b'\nendstream'))

    objects.sort(key=lambda o: o[0])
    out = bytearray(b'%PDF-1.4\n%\xe2\xe3\xcf\xd3\n')
    offsets = {}
    for num, body in objects:
        offsets[num] = len(out)
        out += ('%d 0 obj\n' % num).encode('ascii') + body + b'\nendobj\n'

    xref_start = len(out)
    max_num = max(offsets)
    out += ('xref\n0 %d\n' % (max_num + 1)).encode('ascii')
    out += b'0000000000 65535 f \n'
    for n in range(1, max_num + 1):
        off = offsets.get(n)
        out += (b'0000000000 00000 f \n' if off is None else ('%010d 00000 n \n' % off).encode('ascii'))
    out += ('trailer\n<< /Size %d /Root 1 0 R >>\nstartxref\n%d\n%%%%EOF' %
            (max_num + 1, xref_start)).encode('ascii')
    return bytes(out)


# ---------------------------------------------------------------------
# Request dispatch + server loop
# ---------------------------------------------------------------------

def _is_odt(body):
    """An OpenDocument package: its first entry, uncompressed, is the
    mimetype (ODF 1.2, section 3.3)."""
    try:
        with zipfile.ZipFile(io.BytesIO(body)) as zf:
            names = zf.namelist()
            return bool(names) and names[0] == 'mimetype' and \
                zf.read('mimetype').startswith(b'application/vnd.oasis.opendocument')
    except zipfile.BadZipFile:
        return False


def handle_convert_import(payload):
    if len(payload) < 1:
        return STATUS_ERR, b''
    format_id, body = payload[0], payload[1:]
    if format_id not in (FORMAT_ODT, FORMAT_DOCX):
        return STATUS_UNSUPPORTED, b''
    try:
        if format_id == FORMAT_DOCX and _is_odt(body):
            # A machine that found a ZIP by its content (a .DOC on an 8.3
            # disk, a Mac file with no extension) cannot tell which.
            format_id = FORMAT_ODT
        if format_id == FORMAT_DOCX:
            paragraphs, sections = docx_bytes_to_paragraphs(body, _new_para, _new_run,
                                                            font_family_guess, _zip_read)
        else:
            paragraphs = odt_bytes_to_paragraphs(body)
            sections = odt_sections(body, paragraphs)
        return STATUS_OK, paragraphs_to_rtf_bytes(paragraphs, sections=sections)
    except Exception:
        return STATUS_ERR, b''


def handle_convert_export(payload):
    if len(payload) < 1:
        return STATUS_ERR, b''
    format_id, rtf_bytes = payload[0], payload[1:]
    if format_id not in (FORMAT_ODT, FORMAT_PDF, FORMAT_DOCX):
        return STATUS_UNSUPPORTED, b''
    try:
        paragraphs = rtf_bytes_to_paragraphs(rtf_bytes)
    except Exception:
        return STATUS_ERR, b''
    try:
        sections = rtf_sections(rtf_bytes)
        page, header, footer = sections[0]
        if format_id == FORMAT_ODT:
            return STATUS_OK, paragraphs_to_odt_bytes(paragraphs, page, header, footer, sections)
        if format_id == FORMAT_DOCX:
            return STATUS_OK, paragraphs_to_docx_bytes(paragraphs, sections, margin_slots, margin_tokens, margin_today, margin_place)
        return STATUS_OK, paragraphs_to_pdf_bytes(paragraphs, page, header, footer, sections)
    except Exception:
        return STATUS_ERR, b''


# Where OFFLOAD_PRINT goes, set from the command line in main(): a
# printer through the print command (CUPS's lp), or a directory each
# printout is written into as a PDF -- for tests, and for a Pi whose
# "printer" is a folder shared out to something else.
PRINT_TO = {'dir': None, 'command': 'lp', 'printer': None, 'options_command': 'lpoptions',
            'disc_printer': None, 'disc_host': None}

COPIES_CHOICES = ('1', '2', '3', '4', '5', '10')


def _pretty_choice(name):
    """A PPD choice name as a writer reads it: ManualFeed is "Manual
    feed", Tray1 is "Tray 1", Auto is "Automatic"."""
    if name == 'Auto':
        return 'Automatic'
    words = re.sub(r'(?<=[a-z])(?=[A-Z0-9])', ' ', name).split(' ')
    return ' '.join([words[0]] + [w.lower() if w.isalpha() else w for w in words[1:]])


# lpoptions must answer inside the client's PRINT_OPTIONS deadline
# (actions.c asks with 10 s) or the writer sees no options at all, and
# the late reply is for a request the client has stopped waiting for.
QUEUE_OPTIONS_TIMEOUT_S = 7


def _queue_options(printer=None, host=None):
    """A printer queue's own options, from lpoptions -l: {key: (label,
    default, [choices])}; {} when there is no printer to ask. The
    gateway's printer unless another (and its CUPS host) is named."""
    if printer is None:
        printer = PRINT_TO['printer']
    if printer is None:
        return {}
    cmd = [PRINT_TO['options_command']]
    if host:
        cmd += ['-h', host]
    cmd += ['-l']
    if printer:
        cmd += ['-p', printer]
    try:
        done = subprocess.run(cmd, capture_output=True, timeout=QUEUE_OPTIONS_TIMEOUT_S)
    except (OSError, subprocess.TimeoutExpired):
        return {}
    found = {}
    for line in done.stdout.decode('utf-8', 'replace').splitlines():
        head, sep, rest = line.partition(':')
        if not sep:
            continue
        key, _, label = head.partition('/')
        choices, default = [], None
        for word in rest.split():
            if word.startswith('*'):
                word = word[1:]
                default = word
            choices.append(word)
        if choices:
            found[key.strip()] = (label.strip() or key.strip(), default or choices[0], choices)
    return found


def printer_options():
    """What a writer may choose for this printer: a short, fixed set of
    options every program can show, mapped from whatever the queue calls
    them. Each is (key, label, default, [(name, label)], to_lp) where
    to_lp(name) is the lp arguments for that choice. Printer-specific
    extras (halftones, edge control) are left out on purpose."""
    q = _queue_options()
    opts = [('copies', 'Copies', '1', [(c, c) for c in COPIES_CHOICES],
             lambda n: ['-n', n])]
    if 'Duplex' in q:
        default = {'DuplexNoTumble': 'two-sided-long-edge',
                   'DuplexTumble': 'two-sided-short-edge'}.get(q['Duplex'][1], 'one-sided')
        opts.append(('sides', 'Two-sided', default,
                     [('one-sided', 'Off'), ('two-sided-long-edge', 'Long edge'),
                      ('two-sided-short-edge', 'Short edge')],
                     lambda n: ['-o', 'sides=' + n]))
    if 'HPPJLColorAsGray' in q:
        default = 'gray' if q['HPPJLColorAsGray'][1] == 'on' else 'color'
        opts.append(('color', 'Colour', default, [('color', 'Colour'), ('gray', 'Gray')],
                     lambda n: ['-o', 'HPPJLColorAsGray=' + ('on' if n == 'gray' else 'off')]))
    elif 'ColorModel' in q:
        names = q['ColorModel'][2]
        gray = next((c for c in names if c.lower().startswith('gray')), None)
        colour = next((c for c in names if not c.lower().startswith('gray')), None)
        if gray and colour:
            default = 'gray' if q['ColorModel'][1] == gray else 'color'
            opts.append(('color', 'Colour', default, [('color', 'Colour'), ('gray', 'Gray')],
                         lambda n, g=gray, c=colour: ['-o', 'ColorModel=' + (g if n == 'gray' else c)]))
    if 'InputSlot' in q:
        label, default, names = q['InputSlot']
        opts.append(('tray', 'Paper feed', default, [(n, _pretty_choice(n)) for n in names],
                     lambda n: ['-o', 'InputSlot=' + n]))
    if 'Collate' in q:
        default = 'on' if q['Collate'][1] == 'True' else 'off'
        opts.append(('collate', 'Collate', default, [('off', 'Off'), ('on', 'On')],
                     lambda n: ['-o', 'Collate=' + ('True' if n == 'on' else 'False')]))
    return opts


def handle_print_options(payload):
    """OFFLOAD_PRINT_OPTIONS: one line an option -- key, label, default,
    then name=label choices, tab-separated (docs/formats/offload-protocol.md)."""
    lines = []
    for key, label, default, choices, _ in printer_options():
        lines.append('\t'.join([key, label, default] + ['%s=%s' % c for c in choices]))
    return STATUS_OK, ('\n'.join(lines) + '\n').encode('utf-8')


def _print_args(chosen):
    """lp arguments for the writer's choices, each checked against what
    printer_options() offers; None, and the reason, for one that is not."""
    args = []
    for key, label, default, choices, to_lp in printer_options():
        name = chosen.get(key, default)
        if name not in [c[0] for c in choices]:
            return None, '%s cannot be %s on this printer' % (label, name)
        if key == 'copies' or name != default:
            args += to_lp(name)
    return args, None


def _reply(text):
    return text.encode('utf-8')[:200]


# A printable CD/DVD's page: the disc's 120 mm square, in points (the
# engine's paper.h CD/DVD label), within a few points either way.
DISC_POINTS = 120 * 72 / 25.4


def is_disc_page(page):
    return abs(page[0] - DISC_POINTS) < 3 and abs(page[1] - DISC_POINTS) < 3


def disc_print_args():
    """lp arguments that print on the disc printer's tray: its CD feed, a
    5-inch disc page and a disc media type, each as that queue names it
    (Gutenprint's Canon PIXMA queues: InputSlot=CD, PageSize=CD5Inch,
    MediaType=DiscCompat); None and the reason when it has no tray."""
    q = _queue_options(PRINT_TO['disc_printer'], PRINT_TO['disc_host'])
    if not q:
        return None, 'The disc printer did not answer'

    def pick(key, *wants):
        names = q.get(key, (None, None, []))[2]
        for want in wants:
            for n in names:
                if n.lower() == want.lower():
                    return n
        for want in wants:
            for n in names:
                if want.lower() in n.lower():
                    return n
        return None
    slot = pick('InputSlot', 'CD', 'Disc')
    if slot is None:
        return None, 'The disc printer has no disc tray'
    args = ['-o', 'InputSlot=' + slot]
    size = pick('PageSize', 'CD5Inch', 'CD', 'Disc')
    if size:
        args += ['-o', 'PageSize=' + size]
    media = pick('MediaType', 'DiscCompat', 'Disc', 'CD')
    if media:
        args += ['-o', 'MediaType=' + media]
    return args, None


def handle_print(payload):
    """OFFLOAD_PRINT: a copy count then the document's RTF; or, with a 0
    first byte, the writer's options (key=value lines) between them. Printed
    from the same PDF CONVERT_EXPORT would answer; the reply is one line for
    the writer either way, with STATUS_ERR when nothing was printed."""
    if len(payload) < 2:
        return STATUS_ERR, _reply('Nothing to print')
    chosen = {}
    if payload[0] == 0:
        if len(payload) < 5:
            return STATUS_ERR, _reply('Nothing to print')
        n = struct.unpack('>H', payload[2:4])[0]
        for line in payload[4:4 + n].decode('utf-8', 'replace').splitlines():
            key, sep, value = line.partition('=')
            if sep:
                chosen[key.strip()] = value.strip()
        chosen.setdefault('copies', str(max(1, min(payload[1], 99))))
        rtf_bytes = payload[4 + n:]
    else:
        chosen['copies'] = str(max(1, min(payload[0], 99)))
        rtf_bytes = payload[1:]
    try:
        paragraphs = rtf_bytes_to_paragraphs(rtf_bytes)
        sections = rtf_sections(rtf_bytes)
        page, header, footer = sections[0]
        pdf = paragraphs_to_pdf_bytes(paragraphs, page, header, footer, sections)
    except Exception:
        return STATUS_ERR, _reply('The gateway could not lay that out')
    # A disc label goes to the disc printer's tray, the writer's copies
    # kept; its other choices are the main printer's and do not apply.
    disc = bool(PRINT_TO['disc_printer']) and not PRINT_TO['dir'] and is_disc_page(page)
    if PRINT_TO['dir']:
        copies = int(chosen['copies']) if chosen['copies'].isdigit() else 1
    elif disc:
        lp_args, why = disc_print_args()
        if lp_args is None:
            return STATUS_ERR, _reply(why)
        # The tray holds one disc: each copy is another disc to load, so
        # no more than the main printer's largest choice.
        n = int(chosen['copies']) if chosen['copies'].isdigit() else 1
        n = max(1, min(n, int(COPIES_CHOICES[-1])))
        lp_args = ['-n', str(n)] + lp_args
    else:
        lp_args, why = _print_args(chosen)
        if lp_args is None:
            return STATUS_ERR, _reply(why)
    pages = pdf.count(b'/Type /Page ')
    what = '1 page' if pages == 1 else '%d pages' % pages

    if PRINT_TO['dir']:
        try:
            # Past the highest number there, so a printout someone has
            # since deleted never has its successor written over.
            taken = [int(m.group(1)) for m in
                     (re.match(r'print-(\d+)\.pdf$', n) for n in os.listdir(PRINT_TO['dir']))
                     if m]
            name = 'print-%04d.pdf' % (max(taken, default=0) + 1)
            # One file, whatever the copies: they are the reader's to print.
            with open(os.path.join(PRINT_TO['dir'], name), 'wb') as f:
                f.write(pdf)
            return STATUS_OK, _reply('Printed %s to %s' % (what, name))
        except OSError:
            return STATUS_ERR, _reply('The gateway could not save the printout')

    cmd = [PRINT_TO['command'], '-t', 'RetroWP'] + lp_args
    if disc:
        if PRINT_TO['disc_host']:
            cmd += ['-h', PRINT_TO['disc_host']]
        cmd += ['-d', PRINT_TO['disc_printer']]
    elif PRINT_TO['printer']:
        cmd += ['-d', PRINT_TO['printer']]
    try:
        done = subprocess.run(cmd, input=pdf, capture_output=True, timeout=60)
    except (OSError, subprocess.TimeoutExpired):
        return STATUS_ERR, _reply('The gateway could not reach its printer')
    if done.returncode != 0:
        err = done.stderr.decode('utf-8', 'replace').strip().splitlines()
        return STATUS_ERR, _reply(err[-1] if err else 'The printer refused the document')
    if disc:
        return STATUS_OK, _reply('Printed %s on the disc tray of %s' % (what, PRINT_TO['disc_printer']))
    where = (' on ' + PRINT_TO['printer']) if PRINT_TO['printer'] else ''
    return STATUS_OK, _reply('Printed %s%s' % (what, where))


STORE = {'store': None}


# The Pi's AI, when asked for (--llm-url, --dictate): set by main().
AI = {'llm': None, 'dictate': None, 'kana': None}


def handle_request(op, payload):
    if op in (OP_THESAURUS, OP_GRAMMAR_CHECK, OP_CHAT, OP_TRANSLATE) and AI['llm'] is not None:
        return AI['llm'].handle(op, payload)
    if op == OP_DICTATE and AI['dictate'] is not None:
        return handle_dictate(payload, AI['dictate'])
    if op == OP_KANA and AI['kana'] is not None:
        return AI['kana'].handle(payload)
    if STORE['store'] is not None:
        if op == OP_STORE:
            return STORE['store'].store(payload)
        if op == OP_LIST:
            return STORE['store'].list(payload)
        if op == OP_FETCH:
            return STORE['store'].fetch(payload)
    if op == OP_CONVERT_IMPORT:
        return handle_convert_import(payload)
    if op == OP_CONVERT_EXPORT:
        return handle_convert_export(payload)
    if op == OP_PRINT and (PRINT_TO['dir'] or PRINT_TO['printer'] is not None):
        return handle_print(payload)
    if op == OP_PRINT_OPTIONS and (PRINT_TO['dir'] or PRINT_TO['printer'] is not None):
        return handle_print_options(payload)
    return STATUS_UNSUPPORTED, b''


def main():
    args = parse_gateway_args(__doc__, [
        (('--printer',), {'default': None, 'metavar': 'NAME',
                          'help': 'answer OFFLOAD_PRINT on this CUPS printer ("" for '
                                  'the default one), through --print-command'}),
        (('--print-command',), {'default': 'lp',
                                'help': 'what prints a PDF from stdin, lp\'s flags '
                                        '(default: lp)'}),
        (('--print-options-command',), {'default': 'lpoptions',
                                        'help': 'what lists the printer\'s options, '
                                                'lpoptions\' -l and -p (default: lpoptions)'}),
        (('--disc-printer',), {'default': None, 'metavar': 'NAME[@HOST]',
                               'help': 'print CD/DVD labels (a 120 mm square page) on this '
                                       'CUPS printer\'s disc tray, on HOST\'s CUPS if given'}),
        (('--print-dir',), {'default': None, 'metavar': 'DIR',
                            'help': 'answer OFFLOAD_PRINT by writing each printout '
                                    'into DIR as print-NNNN.pdf instead'}),
        (('--store',), {'default': None, 'metavar': 'DIR',
                        'help': 'keep the documents machines send (OFFLOAD_STORE, '
                                'LIST, FETCH) in DIR, one folder a machine'}),
        (('--store-versions',), {'default': DEFAULT_VERSIONS, 'type': int, 'metavar': 'N',
                                 'help': 'how many versions of each document to keep '
                                         '(with --store-git: to list; all are kept) '
                                         '(default %d)' % DEFAULT_VERSIONS}),
        (('--store-git',), {'action': 'store_true',
                            'help': 'keep the store as a git repository, every copy '
                                    'a commit (DIR new or already one)'}),
        (('--dictate',), {'action': 'store_true',
                          'help': 'answer OFFLOAD_DICTATE: record on this machine\'s '
                                  'microphone and transcribe with whisper.cpp (the '
                                  '--whisper-* and --audio-* flags)'}),
    ] + LLM_ARGS + DICTATE_ARGS + KANA_ARGS)
    PRINT_TO['dir'] = args.print_dir
    PRINT_TO['command'] = args.print_command
    PRINT_TO['options_command'] = args.print_options_command
    if args.printer is not None and not args.print_dir:
        if shutil.which(args.print_command) is None:
            print('odt-gateway: no %s here, so no printing' % args.print_command,
                  file=sys.stderr, flush=True)
        else:
            PRINT_TO['printer'] = args.printer
    if args.disc_printer and not args.print_dir and PRINT_TO['printer'] is not None:
        name, _, host = args.disc_printer.partition('@')
        PRINT_TO['disc_printer'] = name
        PRINT_TO['disc_host'] = host or None
    ops_supported = (1 << OP_CONVERT_IMPORT) | (1 << OP_CONVERT_EXPORT)
    if args.store:
        try:
            os.makedirs(args.store, exist_ok=True)
            if args.store_git:
                STORE['store'] = GitDocStore(args.store, args.store_versions)
            else:
                STORE['store'] = DocStore(args.store, args.store_versions)
            ops_supported |= (1 << OP_STORE) | (1 << OP_LIST) | (1 << OP_FETCH)
        except (OSError, GitStoreError) as e:
            print('odt-gateway: cannot use %s for the store (%s)' % (args.store, e),
                  file=sys.stderr, flush=True)
    if PRINT_TO['dir'] or PRINT_TO['printer'] is not None:
        ops_supported |= (1 << OP_PRINT) | (1 << OP_PRINT_OPTIONS)
    AI['llm'] = llm_setup(args, 'odt-gateway')
    if AI['llm'] is not None:
        ops_supported |= AI['llm'].ops_supported()
    AI['kana'] = kana_setup(args, 'odt-gateway')
    if AI['kana'] is not None:
        ops_supported |= 1 << OP_KANA
    if args.dictate:
        cfg = dictate_setup(args, 'odt-gateway: dictate')
        if cfg['available']:
            AI['dictate'] = cfg
            ops_supported |= 1 << OP_DICTATE
    return run_gateway_with_args(args, handle_request, ops_supported, 'odt-gateway')


if __name__ == '__main__':
    sys.exit(main() or 0)
