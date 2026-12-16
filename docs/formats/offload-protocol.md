# Offload Protocol

> Seeds the fuller `protocol.md` that M7 (offloaded ODT/PDF formats) will
> need. Covers everything implemented as of M6: the wire frame, the
> HELLO/CAPS handshake, and the THESAURUS/SPELL_CHECK payload shapes.

## Transport

The protocol is transport-agnostic: it runs identically over `pipe:`
(host self-test), `tcp:host:port` (host, and the mock gateway), and
`serial:device:baud[:flow]` (Atari RS232 over the AUX BIOS device,
implemented in T6.3; `flow` is `none` or `hard`, default `none`).

Two constraints on the serial transport are worth stating here rather
than leaving to be rediscovered:

* **19200 baud is the ceiling**, and it is a BIOS limit, not a wiring or
  cable one: "while some ports support transfer rates of greater than
  19200 baud, this is the limit of the `Rsconf()` call. Other rates must
  currently be set in hardware (or with the `Fcntl()` when MiNT is
  present)" (Atari Compendium, XBIOS serial port configuration). A faster
  adapter on the other end changes nothing by itself -- going above 19200
  means bypassing `Rsconf`, via HSMODEM or direct SCC programming on the
  machines that have an SCC (Mega STE, TT, Falcon). Neither is in scope
  for the plain-TOS baseline.
* **XON/XOFF flow control is not offered, deliberately.** It is in-band
  CTRL-S/CTRL-Q, and these frames are binary -- the length, sequence and
  CRC fields all take arbitrary values, so those bytes occur naturally in
  normal traffic and would be swallowed by the UART. `hard` (RTS/CTS) is
  out-of-band and safe; `soft` and `both` are refused by the endpoint
  parser rather than silently corrupting frames.

Both ends must be told the same thing. The Atari's 4th endpoint field and
the gateway's `--serial-flow` select the same behaviour, and a mismatch
wedges the link in a way neither side can diagnose alone: if the ST asks
for `hard` while the gateway leaves RTS/CTS off, the gateway never
asserts RTS, `Bcostat()` never reports ready, and every write times out.
Framing, CRC, and payload shapes below never change based on transport;
only `plat_transport_open`'s endpoint string does. See
`engine/include/platform.h` and `offload/transport/wire.h` for where this
seam lives.

## Wire Frame

All multi-byte fields big-endian (CLAUDE.md rule 3: never a raw struct
dump). Implemented in `offload/transport/wire.h`/`wire.c`.

```
offset  size  field
0       1     magic0     0x57 ('W')
1       1     magic1     0x50 ('P')
2       1     version    1
3       1     type       wire_msg_type: HELLO=0, CAPS=1, REQUEST=2, RESPONSE=3, ERROR=4,
                          RESPONSE_PART=5, REQUEST_PART=6
4       1     op         offload_op (meaningful for REQUEST/RESPONSE, else 0)
5       1     status     offload_status (meaningful for RESPONSE/ERROR, else 0)
6       2     seq        matches a RESPONSE to the REQUEST that triggered it
8       4     length     payload byte length, <= 65536 (WIRE_MAX_PAYLOAD)
12      N     payload    N = length bytes, opaque to the framing layer
12+N    2     crc16      CRC16-CCITT-FALSE (poly 0x1021, init 0xFFFF) over
                          bytes [version .. end of payload]
```

Total frame size = 14 + length.

**Resync policy:** a frame that fails validation (wrong version, length
above the max, or a CRC mismatch) is discarded, and scanning resumes from
the next unread stream byte. `wire_read_frame` never seeks backward --
`plat_transport_read` is a forward-only, unbuffered read with no
pushback -- so a garbage `length` field can in principle cause part of a
following real frame to be skipped along with it; recovery happens as
soon as the next `magic0, magic1` pair is found in the stream. Two
independent budgets bound how long this can go on against a truly
garbage stream (total bytes skipped scanning for magic; total frames
rejected after a full header was read); exceeding either returns
`WP_ERR`, meaning "reconnect," not "keep retrying this stream." See the
comment above `wire_read_frame` in `wire.h` for the full contract.

**A response bigger than one frame** (since 2026-11-04) goes as
`RESPONSE_PART` frames of at most 32768 bytes (`WIRE_RESPONSE_PART_MAX`),
with the request's op and seq, then an ordinary `RESPONSE` carrying the
rest -- possibly nothing -- and the status. The receiver concatenates
the payloads in order. A gateway splits only a response over 65000
bytes, what a client's one-frame buffer holds, so a client that predates
parts never sees one on anything it could have read whole. The client
reads one frame at a time into the same buffer: `offload_submit_stream`
hands each part on as it arrives (an exported PDF or ODT is written to
its file that way, never held whole), and `offload_submit` gathers them
into one block.

**A request bigger than one frame** goes the same way, as `REQUEST_PART`
frames (type 6) of at most 32768 bytes then an ordinary `REQUEST` with
the rest -- but only to a gateway whose CAPS `protocol_version` is 2 or
more (`WIRE_CAPS_REQUEST_PARTS`): one that predates parts would take the
last part for the whole request. The Python gateways (`wire_protocol.py`'s
shared `serve`) say 2 and reassemble; the C ones say 1, and the client
refuses an oversized request to them with `WP_RANGE` before sending
anything. `offload_takes_large_requests()` tells a caller which it has:
the ODT/PDF file flow allows 512000 bytes with one, 60000 without.

**Bounds (T20.6, 2026-11-17).** The client:
- drops any frame whose seq or op is not its request's (a late reply to a
  request it gave up on) and keeps waiting, at most 16 such frames
  (`OFFLOAD_MAX_DROPPED`), then `WP_ERR`. The handshake skips non-CAPS
  frames the same way;
- gives each request ONE deadline, `timeout_ms` plus 2 ms for every byte
  sent or received (`OFFLOAD_MS_PER_BYTE`, a 4800-baud line). Every read
  and write takes what is left, so a peer trickling bytes cannot keep a
  request alive read by read. Elapsed time is `now - start` in u32, which
  survives the tick counter's wrap;
- refuses a response past 4 MB in all (`OFFLOAD_MAX_RESULT`) with
  `WP_RANGE`.

The Python gateways (`wire_protocol.py`'s `serve`):
- answer a reassembled request past 16 MB (`REQUEST_MAX_TOTAL`;
  `RETROWP_GATEWAY_REQUEST_MAX` lowers it for tests) with one
  `STATUS_ERR`, holding none of it;
- drop held parts when a frame of another seq arrives;
- answer `STATUS_ERR`, and stay up, when a handler raises.

The ODT gateway refuses a `content.xml` or `styles.xml` inflating past
32 MB. The image gateway refuses a source over 24 megapixels before
decoding it. A disc-tray print is capped at the main printer's largest
copies choice (10). Each gateway's own timeouts sit inside the client's:
lpoptions gets 7 s against PRINT_OPTIONS' 10 s, and whisper.cpp gets
90 s against DICTATE's 120 s.

## Handshake: HELLO / CAPS

Immediately after `plat_transport_open` succeeds, the client
(`offload_init` in `engine/src/offload_client.c`) sends a zero-payload
`HELLO` frame and waits for a `CAPS` response.

`CAPS` payload (42 bytes, big-endian), implemented by
`offload/transport/caps_codec.h`/`.c` -- shared verbatim by the client
and the gateway so neither has to depend on the other's build:

```
offset  size  field
0       2     protocol_version
2       4     ops_supported      bitmask, bit (1uL << offload_op)
6       4     max_payload_bytes
10      32    gateway_name       UTF-8, NUL-padded
```

If the handshake fails for any reason (no device, connection refused,
timeout, malformed CAPS), `offload_init` returns the underlying error and
`offload_available()` reports false from then on -- the engine remains
fully functional (CLAUDE.md "Offload Rules"): offload features are
enhancements, never a hard dependency.

## Request / Response Payloads

`offload_request.payload`/`offload_response.result` are opaque `u8*`
blobs as far as `offload_client.c` and the wire layer are concerned --
neither parses op-specific shapes. The shapes below are the CONTRACT
between a caller of `offload_submit` and whatever gateway is on the other
end (the mock gateway today; a real dictionary/LLM-backed gateway is
M8).

### `OFFLOAD_THESAURUS`

- **Request payload:** the UTF-8 word, no framing beyond the wire
  frame's own `length` field.
- **Response payload:** a length-prefixed word list --
  ```
  offset  size  field
  0       2     count
  2       ...   count x (u16 len, len bytes of UTF-8)
  ```
  An unknown word gets `count == 0` (an empty list), not an error --
  "no synonyms found" is a valid answer.

### `OFFLOAD_SPELL_CHECK`

- **Request payload:** the UTF-8 word, same as THESAURUS.
- **Response payload:**
  ```
  offset  size  field
  0       1     is_correct   0 or 1
  1       2     count        suggestion count
  3       ...   count x (u16 len, len bytes of UTF-8)
  ```
  Same length-prefixed word-list shape as THESAURUS, after the
  `is_correct` byte.

### `OFFLOAD_CONVERT_IMPORT` / `OFFLOAD_CONVERT_EXPORT` (M7)

**Design decision: RTF is the wire-level interchange format, not the
internal document model.** `format_rtf_import`/`format_rtf_export`
already exist, are tested, and cross-compile for every real target
(M5) -- reusing them means CONVERT_IMPORT/EXPORT need no new engine-side
serialization of `wp_document` at all. The engine always sends/receives
RTF bytes across this op; only the GATEWAY needs to know how to turn a
foreign format into RTF and back. This also bounds what a gateway needs
to preserve on a round trip to exactly the subset `docs/formats/rtf.md`
already documents (alignment, indents, spacing, bold/italic/underline/
strike/super/sub, size, color) -- the same honest, narrow contract every
other format in this project has, not a new one invented for M7.

- **`CONVERT_IMPORT` request payload:**
  ```
  offset  size  field
  0       1     format_id (1 = ODT, 3 = Word .docx)
  1       ...   the foreign file's raw bytes (e.g. a whole .odt file)
  ```
  Word (`format_id=3`, `docs/formats/docx.md`) goes both ways since M24
  T24.6 (2026-11-27; import-only before, `CONVERT_EXPORT` answering
  `OFFLOAD_UNSUPPORTED`). A ZIP sent as Word that is an ODT inside (its first entry the ODF
  `mimetype`) is read as the ODT it is -- a machine that found a ZIP by
  its content, a `.DOC` on an 8.3 disk, cannot tell the two apart.
  **Response payload (status `OFFLOAD_OK`):** RTF bytes, exactly the
  shape `format_rtf_import` accepts. The engine's own Open-ODT flow (a
  future task) is therefore just: ship the file's bytes with
  `format_id=1`, then feed the response straight into
  `format_rtf_import()` -- no new engine-side parsing at all.
- **`CONVERT_EXPORT` request payload:**
  ```
  offset  size  field
  0       1     format_id (1 = ODT, 2 = PDF, 3 = Word .docx)
  1       ...   RTF bytes, produced by the engine's OWN format_rtf_export()
  ```
  **Response payload (status `OFFLOAD_OK`):** the foreign format's raw
  bytes (a whole `.odt`, `.pdf` or `.docx` file) -- write directly to
  disk, no further engine-side work.
  PDF is **export-only**: there is no `format_id` for "import a PDF" --
  PDF has no general, reliable text-reconstruction guarantee (real-world
  PDFs range from clean text to scanned images with no text layer at
  all), and nothing in this project needs to read one back in.
- A gateway that implements CONVERT_IMPORT/EXPORT only needs to
  understand RTF in the ONE shape `format_rtf_export` actually produces
  (documented exactly in `docs/formats/rtf.md`'s "Export" section) and
  only needs to PRODUCE RTF in the shape `format_rtf_import` actually
  accepts -- not general third-party RTF in either direction, since the
  wire contract above guarantees which side of the conversion always
  touches this project's own RTF code. `offload/gateway/odt_gateway.py`
  (below) takes advantage of this deliberately.

### `OFFLOAD_GRAMMAR_CHECK` (M8 T8.1)

**Design decision: the gateway proposes, the gateway itself verifies --
never trust a model's claimed position.** An LLM asked for "the issue"
in a paragraph is good at picking out a real, verbatim phrase and good
at explaining what's wrong with it, but is NOT reliably able to count
bytes/characters to produce a correct numeric offset (this is a well
known weak spot for token-based models, not specific to any one model
tried here). So the wire response's `start_offset` is never a number
the model produced -- the gateway asks the model to quote the exact
offending text instead, then finds that quote in the ORIGINAL request
paragraph itself via a real, deterministic byte-for-byte substring
search, computing the offset/length from that match. A quote the
gateway can't find verbatim in the original text (a paraphrase, or an
outright hallucination) is silently dropped, never forwarded -- the
same "don't propagate garbage" convention `parse_word_list` already
uses for THESAURUS. This means every issue the client ever receives is
guaranteed to point at real text that is genuinely present in the
paragraph it was asked about, independent of how faithfully any given
model followed instructions.

- **Request payload:** the UTF-8 paragraph text, no framing beyond the
  wire frame's own `length` field -- same convention as THESAURUS/
  SPELL_CHECK.
- **Response payload:** a length-prefixed issue list --
  ```
  offset  size  field
  0       2     issue_count
  2       ...   issue_count x issue record:
                  2     start_offset    byte offset into the request
                                        paragraph (from the real
                                        substring search above, never
                                        the model's own count)
                  2     span_len        byte length of the flagged span
                  2     message_len
                  ...   message_len bytes of UTF-8 (short explanation)
                  2     suggestion_len
                  ...   suggestion_len bytes of UTF-8 (replacement
                                        text; suggestion_len == 0 means
                                        "flagged, no fix offered")
  ```
  A clean paragraph gets `issue_count == 0`, not an error -- "no issues
  found" is a valid answer, same convention as an empty THESAURUS/
  SPELL_CHECK list.
- Byte offsets, not codepoint offsets (`skills/encoding.md`'s policy --
  bytes are the wire/storage unit; codepoint-aware stepping is a
  presentation-layer concern). Safe by construction here: `span_len`
  bytes starting at `start_offset` are always an exact copy of
  contiguous bytes from the original (valid UTF-8) paragraph, so the
  span can never land mid-codepoint.

### `OFFLOAD_CHAT` (M8 T8.3)

The simplest payload shape in this protocol -- there is no structure to
encode beyond the text itself, unlike GRAMMAR_CHECK's issue list or
THESAURUS's word list.

- **Request payload:** the UTF-8 prompt text, no framing beyond the
  wire frame's own `length` field -- same convention as every other
  text-in op. `platform/atari/app_shell.c`'s Tools > Chat sends the
  CURRENT PARAGRAPH as the prompt (reusing `extract_current_paragraph_text()`,
  the same paragraph-extraction piece GRAMMAR_CHECK already built), not
  a purpose-built free-text input field -- this project's own toolchain
  note (`docs/atari-platform.md`) already calls a hand-built multi-field
  GEM dialog "not needed yet" for anything this app has built so far,
  and CHAT doesn't change that: reusing an already-proven extraction
  path costs nothing new, where inventing a real text-entry dialog would
  be genuinely new, nontrivial GEM UI machinery for a "T8.3" whose own
  AC is about capability GATING, not input ergonomics.
- **Response payload:** the UTF-8 reply text, no framing, shown
  read-only via `form_alert()` -- CHAT never mutates the document
  (unlike Grammar Check's Apply/Skip/Stop), matching Thesaurus's
  existing "look something up, show it, done" pattern rather than
  inventing a new insert-into-document flow for this milestone.

**This is the first op whose client actually uses the CAPS handshake's
`ops_supported` bitmask before submitting**, not just after a failed
request. Every earlier feature (Thesaurus, Grammar Check, ODT/PDF)
submits the request unconditionally and only handles
`OFFLOAD_UNSUPPORTED` reactively, after a full round trip -- functionally
fine, but it wastes a request against a gateway that could have said no
immediately. T8.3's own AC ("present only when the gateway advertises
it") is specifically about USING the capability bit this project has
had since M6's HELLO/CAPS handshake (`offload_query()`) but never
actually consulted before now. `do_chat()` calls `offload_query()` and
checks `caps.ops_supported & (1uL << OFFLOAD_CHAT)` BEFORE building a
request -- a gateway that doesn't advertise CHAT gets an immediate,
honest "this gateway doesn't offer Chat" alert with no network round
trip at all.

### `OFFLOAD_IMAGE` (M15 T15.4)

M8's own milestone text paired CHAT and IMAGE ("Optional CHAT / IMAGE
ops behind capability flags"), but at that point this project had no
image type anywhere -- not in the document model, not in any format
importer/exporter, and not in any backend's draw layer -- so IMAGE
stayed a reserved, unimplemented op ID (`engine/include/offload.h`)
until M15 gave the document model a real, minimal image concept
(`wp_image_desc`, `WP_PARA_IMAGE` -- `docs/document-model.md`'s Image
section) to put the resulting bytes into.

**Design decision, unchanged from the M8-era note that predates this
op's real implementation:** what a Pi/LLM-side image source would
naturally produce (modern compressed formats, truecolor or high color
counts) isn't what any of this project's real targets can display.
Atari ST low-res is 16 colors; Amiga/Mac/DOS have their own, different,
and in some cases far more constrained ceilings. So the GATEWAY
downconverts to a small, low-color, palette-indexed bitmap matched to
the REQUESTING target's own real color ceiling, not a one-size-fits-all
modern format -- the client says what it can display, the gateway
decides how to get there (real Pillow decode + resize + adaptive
palette quantization, or real Floyd-Steinberg dithering for a
monochrome target -- `offload/gateway/image_gateway.py`).

- **Request payload:**
  ```
  offset  size  field
  0       1     target_max_colors     1..16 (Atari low-res: 16; Amiga:
                                       the real, runtime-queried screen
                                       depth, capped 16; Mac: 2, paired
                                       with target_flags bit 0)
  1       1     target_flags          bit 0: TARGET_GRAYSCALE (ask for
                                       real dithering, not a generic
                                       palette quantization); bits 1-7
                                       reserved, must be 0
  2       2     target_max_width_px   big-endian; gateway never exceeds
                                       this OR WP_IMAGE_MAX_WIDTH_PX (320,
                                       the ST low-res ceiling), whichever
                                       is smaller
  4       2     target_max_height_px  big-endian; same clamp against
                                       WP_IMAGE_MAX_HEIGHT_PX (200)
  6       ...   source image bytes -- whatever Pillow's Image.open can
                                       decode (PNG/JPEG/GIF/BMP); capped
                                       client-side at ~65000 bytes before
                                       ever being sent (the wire frame's
                                       own WIRE_MAX_PAYLOAD ceiling minus
                                       this 6-byte header) -- a hard cap,
                                       not a chunked-transfer mechanism;
                                       a multi-MB source needs pre-
                                       resizing before insert
  ```
- **Response payload (status `OFFLOAD_OK`):**
  ```
  offset  size  field
  0       2     width_px       big-endian; actual delivered width,
                                <= the request's own max
  2       2     height_px      big-endian; likewise for height
  4       1     palette_count  1..16 -- MAY be smaller than
                                target_max_colors (a valid, honest
                                answer, the same "fewer results than
                                requested is fine" convention THESAURUS's
                                empty-list case already established)
  5       ...   palette_count x 3 bytes (R,G,B); palette[N] is the color
                                for a pixel whose packed nibble equals N
  5+3*pc  ...   ceil(width_px/2) * height_px packed 4-bit indexed pixel
                                bytes, row-major, 2 pixels/byte (high
                                nibble = even x); an odd width_px leaves
                                each row's final low nibble unused
  ```
  `WP_IMAGE_MAX_WIDTH_PX`/`HEIGHT_PX` (320x200) exist specifically so
  the worst case -- a full-size, full-16-color response -- fits under
  `OFFLOAD_MAX_RESPONSE_PAYLOAD` (32768 bytes, `engine/src/
  offload_client.c`) with ZERO changes needed to the wire protocol
  layer itself: `5 + 48 + 160*200 = 32053` bytes, comfortably under the
  existing ceiling. This is why IMAGE needed no `wire.h`/`caps_codec.h`/
  `offload_client.c` changes at all, unlike CONVERT_IMPORT/EXPORT's own
  M7 history (which genuinely did need `OFFLOAD_MAX_RESPONSE_PAYLOAD`
  raised from 4096 to 32768) -- IMAGE's format was chosen backward from
  that already-established ceiling instead.
- `OFFLOAD_ERR` for an undecodable/malformed source or a malformed
  request (payload shorter than the 6-byte header, or a zero-sized
  target box after clamping); `OFFLOAD_UNSUPPORTED` for a gateway with
  no Pillow installed (`image_gateway.py` never sets its CAPS bit in
  that case -- an honest, structural degrade).
- **Deliberately out of scope for this op** (M15's own plan, not a
  silent gap): no RTF `\pict`/ODT `draw:frame` import of pre-existing
  embedded images; no round-trip image export back into RTF/ODT (an
  image paragraph is skipped on save, in this pass); no text-wrap-
  around-image (a fixed-size, non-flowing block only); no chunked
  transfer for a source image above the client-side cap; no real pixel
  rendering on the DOS backend at all (pure text mode, no addressable
  graphics -- see `docs/dos-platform.md`; DOS still performs the real
  round trip and shows a bracketed text placeholder instead).

### `OFFLOAD_DICTATE` (T174)

Speech to text. The editor says "listen"; the gateway records on **its
own** microphone, transcribes locally, and returns UTF-8.

**The audio never crosses the link.** This is the entire reason the op is
viable on a 1MB Atari ST over a 9600-baud serial line, and it is worth
stating explicitly because the obvious design — capture on the target,
send PCM to be transcribed — is not merely slower, it is impossible
here: 16kHz mono S16_LE is 32000 bytes/second, roughly 17x more than
19200 baud can carry, so a real-time capture stream could never keep up
no matter how the framing were arranged. Putting the microphone on the
gateway side turns an unbounded audio stream into a 4-byte request and a
few hundred bytes of reply.

Request payload (fixed, 4 bytes):

```
  off  size  field
  0    1     max_duration_s   1..60; 0 means "gateway default" (15)
  1    1     flags            bit0 = TRIM_SILENCE (stop early once
                              trailing silence follows detected speech)
                              bits 1-7 reserved, must be 0
  2    2     language         two ASCII letters, e.g. "en";
                              0x0000 = auto-detect
```

Response payload: **the UTF-8 transcript itself**, with no header and no
length prefix — the frame's own length field already delimits it. A
backend hands the bytes straight to `wp_edit_insert_text` with no
intermediate decode step.

`status = OFFLOAD_OK` with an **empty** payload is a normal, expected
outcome meaning "listened, heard nothing" — not an error. The caller
inserts nothing and says so on the status line. Distinguishing this from
`OFFLOAD_ERR` matters: silence is the single most likely outcome of a
mis-aimed push-to-talk, and treating it as a failure would train the
writer to distrust a feature that is working correctly.

`OFFLOAD_ERR` is reserved for a genuinely failed request: a payload
shorter than 4 bytes, a non-ASCII language field, or a transcription
process that died or timed out.

Sizing: a dictated sentence is on the order of 100 bytes, and even a
sustained minute of speech lands in the low thousands — far under
`OFFLOAD_MAX_RESPONSE_PAYLOAD` (32768). No `wire.h`/`caps_codec.h`
change was needed for this op, the same as `OFFLOAD_IMAGE`.

Deliberately out of scope in this pass, stated rather than implied: no
streaming/partial transcripts (one request, one complete answer); no
speaker diarization; no punctuation or formatting commands ("new
paragraph", "comma"); no push-to-talk *stop* signal from the target,
because the protocol is strictly request/response and a second op would
be needed — `TRIM_SILENCE` exists precisely so the writer does not have
to sit out the full timeout after every sentence.

### `OFFLOAD_PRINT` (op 8)

File > Print on the gateway's printer (`wp_action_file_print`,
platform/common/actions.c). The engine sends the document the way
`CONVERT_EXPORT` does, as its own RTF; the gateway lays it out as the
same PDF `CONVERT_EXPORT` with `format_id=2` would answer, and prints that.

- **Request payload,** one of two shapes. The first byte tells them
  apart, since a copy count is never 0:
  ```
  offset  size  field
  0       1     copies     1..99 (a gateway clamps anything else)
  1       ...   RTF bytes, from format_rtf_export()
  ```
  or, carrying the writer's options (from `OFFLOAD_PRINT_OPTIONS`, below):
  ```
  offset  size  field
  0       1     0          (the options form)
  1       1     copies     1..99
  2       2     length     big-endian, of the options text
  4       n     options    "key=value" lines, LF-ended: the choices that
                           differ from the printer's defaults
  4+n     ...   RTF bytes
  ```
  The gateway checks every value against what it offered and refuses one
  it did not (`OFFLOAD_ERR`, "Two-sided cannot be sideways on this
  printer"); an unknown key is ignored.
- **Response payload:** one line of UTF-8 for the writer, no newline --
  `"Printed 3 pages on Office"` -- whatever the status. `OFFLOAD_OK`
  means the printout was handed to the printer (or the folder, below);
  `OFFLOAD_ERR` means nothing was printed, and the line says why, from
  the print command's own last line of stderr where there is one. The
  program shows the line as it came, cut to a status line's length.

The CAPS bit is set only by a gateway that has somewhere to print, so a
program offers the gateway's printer only when it is there.
`odt_gateway.py` answers it when started with `--printer NAME` (CUPS's
`lp -d NAME`; `--printer ""` is lp's default printer, and
`--print-command` names a program taking lp's flags `-t`, `-n` and
`-d`) and that command exists, or with `--print-dir DIR`, which writes
each printout into DIR as `print-NNNN.pdf`, numbered past the highest one
already there -- for tests, and for a Pi whose "printer" is a folder
something else picks up. Without either the bit is clear and a request
anyway is `OFFLOAD_UNSUPPORTED`. Payloads past one frame go in request
parts, as for `CONVERT_EXPORT`.

With `--disc-printer NAME[@HOST]` as well, a CD/DVD label -- a document
whose first page is the disc's 120 mm square (the engine's paper.h) --
prints on that printer's disc tray instead: `lp -h HOST -d NAME` with its
CD feed, a 5-inch disc page and a disc media type as that queue's own
`lpoptions -l` names them (a Gutenprint Canon PIXMA queue's
`InputSlot=CD`, `PageSize=CD5Inch`, `MediaType=DiscCompat`), the writer's
copies kept and their other choices -- the main printer's -- left out.
The reply says which tray: "Printed 1 page on the disc tray of NAME"; a
printer with no disc feed refuses, saying so. Nothing on the program's
side changes: it prints a disc label as it prints anything.

### `OFFLOAD_PRINT_OPTIONS` (op 9)

What the gateway's printer lets a writer choose, for File > Print's
options. The request is empty. The reply (`OFFLOAD_OK`) is UTF-8 text, one
line per option, tab-separated:

```
key<TAB>label<TAB>default<TAB>name=label<TAB>name=label...<LF>
```

for example

```
sides	Two-sided	one-sided	one-sided=Off	two-sided-long-edge=Long edge	two-sided-short-edge=Short edge
```

The set is small and fixed, so every program can show it with a choice
dialog: `copies` (1-5, 10), `sides` (when the queue has a Duplex
option), `color` (Colour or Gray, from the queue's ColorModel or HP's
HPPJLColorAsGray), `tray` (its InputSlot choices, named for reading) and
`collate`. `odt_gateway.py` maps them from `lpoptions -l` on the queue
(`--print-options-command` names another program taking its flags) and
turns the choices back into lp arguments -- `sides=` as CUPS's own,
the rest as the queue's PPD options. Printer-specific extras (halftones,
edge control, media weights) are left out on purpose. The CAPS bit is set
alongside `OFFLOAD_PRINT`'s; a gateway without it gets the copy-count
form and the printer's defaults.

A machine's own printer port is not this op: that printout is made on
the machine, by `format_prn` (docs/formats/prn.md).

### `OFFLOAD_DRAWING` (op 10, T16.4)

Request: an SVG file's bytes, whole (at most 65000). Response: a
**placeable Windows metafile** -- its header's units-per-inch keeps the
drawing's size -- of `SetWindowOrg`/`SetWindowExt`, pens and brushes
(`CreatePenIndirect`, `CreateBrushIndirect`, `SelectObject`,
`DeleteObject`) and `Polygon`/`Polyline`, which the client reads with
engine/src/drawfile.c as it would a .WMF from disk. The longer side is
8000 units where the result fits 60000 bytes, else 4000, 2000 or 1000
with coarser curves; `STATUS_ERR` for a file that is not SVG, has
nothing drawable, or will not fit. Served by image_gateway.py through
svg_drawing.py (standard library only, so offered whether or not Pillow
is). What of SVG is read is in svg_drawing.py's docstring; a path's
subpaths are one even-odd polygon, joined by seams that cancel, so
holes stay holes.

The client sends it from Insert Image when the file chosen is an SVG
(platform/common/actions.c, `wp_action_insert_picture_file`); a GEM or
Windows metafile is read on the machine without the gateway.

### `OFFLOAD_SET_SPEED` (op 11)

A serial link opened at a safe speed (the endpoint's, usually 9600),
moved up to the fastest both ends can do. `offload_init` does it after
the handshake; nothing else sends it.

- **Who offers it.** A gateway sets op bit 11 in its CAPS only when it
  is serving a real tty, one fd both ways (`wire_protocol.py`'s
  `serve`); over TCP or FIFOs it never appears. A client asks only when
  the bit is set and its transport lists faster rates
  (`plat_transport_speeds`). Old gateways never set the bit and old
  clients never ask, so neither breaks the other; CAPS itself is
  unchanged.
- **Request:** the rates the client's line can be switched to that are
  faster than now, fastest first, a u32 BE each (at most 8).
- **Response**, at the OLD speed: `OFFLOAD_OK` and a u32 BE, the rate the
  gateway picked -- the first offered that it can do and that is no
  faster than its `--serial-max-baud` (default 115200) -- or
  `OFFLOAD_UNSUPPORTED` with nothing, and the link stays as it is.
- **The switch.** The gateway drains its output and switches. The client
  switches (`plat_transport_set_speed`, which lets what it wrote go out
  first), waits 100 ms, and sends HELLO at the new speed. CAPS back
  within 1.5 s and the new speed holds. Otherwise the client goes back
  to the old speed, waits until 3.2 s after its switch, and shakes hands
  there again; the gateway waits 3 s for that HELLO at the new speed and
  then goes back too. A line that will not carry the new speed, or a
  machine that cannot keep up, costs a few seconds once and leaves the
  link where it was.
- **Starting over.** The new speed outlives the session: a client idle
  past the gateway's 120 s session timeout comes back at it and is still
  heard. A client that starts over -- the program run again, another
  machine on the cable -- opens at the line's own speed, and its HELLO
  reaches a raised gateway as noise. At a raised speed, 8 skipped bytes
  with no good frame (`SPEED_NOISE_BYTES`; a 14-byte HELLO at the wrong
  speed is a dozen or more, a glitch on a working line one or two) send
  the gateway back to the speed it was started at. The client, on a line
  that has speeds, asks a second time when its first HELLO goes
  unanswered (`offload_init`), and that one is heard; the speed is then
  negotiated again as usual.
- **What each machine offers** (retroplat, each backend's
  `plat_transport_speeds`):
  - Plain ST/STE: 19200 (the MFP's Timer D ceiling).
  - Falcon or Mega STE on MODEM2, or a TT on SERIAL2 (TOS 5's RSVF
    cookie, or HSMODEM's, listing the port AUX is mapped to): 38400 and
    57600, plus 115200 and 230400 with RTS/CTS (`:hard`). A TT's MODEM2:
    38400. A TT's MODEM1 or SERIAL1 (MFP ports): 19200, cookie or not --
    there Rsconf's codes 10-13 still mean 200 to 110 baud. The cookie
    lists ports, not speeds, so the backend decides by port name and
    `_MCH` (transport_atari.c, `fast_codes`).
  - DOS: 115200 with a 16550's FIFO, 19200 without (the UART is polled).
  - Amiga: 38400 on a 68000, 115200 on a 68020 or better.
  - Mac: 57600 (the Serial Driver's table; a 2 KB SerSetBuf input
    buffer).
  - The host's `serial:` endpoint (a USB adapter, a pty): 115200.
  These ceilings are cautious. Each says so in its backend, and should be
  measured on the real machine before it is raised.

### Document store: `OFFLOAD_STORE`, `OFFLOAD_LIST`, `OFFLOAD_FETCH` (ops 12-14, T21.6)

The gateway keeps each machine's documents, the last N versions of
each, so a writer can put a copy on the Pi and get any of them back
(File > Save to Pi, File > Open from Pi, and Settings' "Copy to the Pi"
on every save; platform/common/pistore.c). Served by
`odt_gateway.py --store DIR [--store-versions N]` (default 5) through
`doc_store.py`; the three CAPS bits are set only with `--store`.

A **name** -- a machine's or a document's -- goes as a u8 length and that
many bytes: printable ASCII, 1 to 63 of them, with no `/`, `\` or `:`,
not starting with `.` or a space. The gateway refuses any other
(`OFFLOAD_ERR`, "The Pi refused that name") before it touches the disk,
so a name can never be `..`, absolute or hidden, and every path stays
in the store. The machine's name is Settings' `machine=`, or the port's
own (`ST`, `XE` for gem4xe, `AMIGA`, `DOS`, `MAC`). The store is

```
DIR/<machine>/<document>/000001, 000002, ...
```

- **`OFFLOAD_STORE`** (12). Request: machine, document name, then the
  file's bytes (the file as the machine just wrote it; request parts
  past one frame). The gateway writes a temporary file, `fsync`s it and
  its folder, renames it into place, then removes the versions past N --
  so `OFFLOAD_OK` means the copy is safe on the Pi's disk. Response:
  one line for the writer, either way: `"Kept LETTER.RTF on the Pi (3
  versions)"`, or why not.
- **`OFFLOAD_LIST`** (13). Request: machine, and optionally a document
  name. Without one, a line per document, the most recently stored
  first: `name<TAB>versions<TAB>bytes<TAB>YYYY-MM-DD HH:MM<LF>`, the size
  and time being its newest version's. With one, a line per version of
  it, newest first: `version<TAB>bytes<TAB>YYYY-MM-DD HH:MM<LF>`. A
  machine with nothing stored gets an empty `OFFLOAD_OK`.
- **`OFFLOAD_FETCH`** (14). Request: machine, document name, a u32 BE
  version (0 = the newest). Response: the file's bytes (in parts past
  one frame); `OFFLOAD_ERR` with nothing for a version not kept.

**Kept in git** (`--store-git`, T21.8; `doc_store_git.py`). The same
three ops and the same answers, but DIR is a git repository and every
copy a commit, so nothing is ever removed:

```
DIR/.git
DIR/<machine>/<document>          the newest copy, a plain file
```

A document's versions are the commits that changed its file, numbered
from 1, so version n is always the same bytes. A copy identical to the
newest is no new version: `OFFLOAD_OK`, "NOTE.TXT is unchanged on the
Pi (2 versions)". `--store-versions` then says how many versions LIST
shows (the newest), not how many are kept; FETCH can name any. The
file is written, `fsync`ed and renamed as above, then committed with
`core.fsync` on, before the answer. The gateway commits as "RetroWP
gateway" with no global git configuration, hooks or signing, and never
pushes: clone the store elsewhere to read the documents or their
differences (`git log -p`), or add a remote and push it yourself. DIR
must be empty or already a git store; the numbered layout is refused
rather than mixed.

### `OFFLOAD_KANA` (op 15, M27 T27.4)

A kana reading to its Kanji, from a bigger dictionary than the machine
keeps (SKK-JISYO.L, 175,000 readings, where the machine has SKK-JISYO.M's
8,346). Served by `odt_gateway.py --kana-dict PATH` (an SKK dictionary in
EUC-JP) through `kana_gateway.py`; the CAPS bit is set only with it.

- Request: the reading, UTF-8 hiragana, as typed (no stem letter).
- Response: a u8, how many kana at the reading's end each candidate keeps
  (0 for a whole reading; 2 for たべる, found as たb), then the
  candidates as SKK writes them, `/食/` -- the same answer
  engine/src/kanaconv.c works out from its own WPSKK.DIC: the reading
  whole, else the longest stem with an ending of up to three kana, keyed
  by the ending's first romaji letter. `OFFLOAD_OK` with nothing when
  there is none, and the machine looks in its own.

The machine asks only when a link is already up and the bit is set --
Space is no time to dial -- with a 5 s timeout; one request a
conversion, a few dozen bytes each way, so 9600 baud is no hardship.

### `OFFLOAD_TRANSLATE` (op 16, M32 T32.1)

One paragraph (or a piece of one) into another language, by the
gateway's LLM. Served by `odt_gateway.py --llm-url` through
`llm_gateway.py`; the CAPS bit is set only when the server lists the
translate model (`--llm-translate-model`, else the chat model).

- Request: a language code in ASCII (`en fr de es it pt nl sv da no fi el
  ru uk ja`, the engine's `wp_translate_languages`), a NUL, then the text,
  UTF-8, at most 1500 bytes from the engine (`WP_TRANSLATE_PIECE_MAX`;
  the gateway reads up to 6000). The text carries the engine's marks:
  `<sN>`...`</sN>` round words in the paragraph's Nth other character
  format, `<xN/>` for something that must come back as it is (a
  footnote's number, a mail-merge field, a header's `#`).
- Response: the text in that language with the same marks, UTF-8.
  `OFFLOAD_ERR` for an unknown code, an empty text, or a model that
  failed or said nothing.

The model is asked to keep every mark. A reply whose marks differ from
the request's is asked for once more and the better of the two goes
back; a label ("Translation:") or quotes the original did not have are
taken off. A reply is never refused for its marks: the machine keeps the
words and, where the marks broke, loses only the formatting (every
`<xN/>` still comes back, at the end if the model dropped it).

The machine does one request a paragraph, with a 300 s timeout (a slow
model on the Pi's CPU), so a long document is many small requests and
9600 baud is no hardship: progress and Cancel come between paragraphs.

### Any other op

The mock gateway responds `RESPONSE` with `status = OFFLOAD_UNSUPPORTED`
and an empty payload for any op it doesn't implement (`CONVERT_IMPORT`/
`CONVERT_EXPORT`/`IMAGE`, since ODT/PDF conversion lives in
`odt_gateway.py` and image downconversion lives in `image_gateway.py`,
neither of which `mock_gateway.c` reimplements; `ollama_gateway.c` also
reports `OFFLOAD_UNSUPPORTED` for `SPELL_CHECK`/`IMAGE`, see below) --
exercising the "absent gracefully" capability-negotiation path every op
needs before (or instead of) a given gateway implements it.

## Mock Gateway (`offload/gateway/mock_gateway.c`)

A standalone POSIX executable, built to `bin/mock_gateway`, never linked
into the engine or app. It answers THESAURUS/SPELL_CHECK/GRAMMAR_CHECK/
CHAT from a small fixture table (`offload/gateway/fixtures.h`/`.c`) over
a real TCP socket, so `host/tests/test_offload.c` can prove the protocol
round-trips deterministically without a Pi or an LLM -- GRAMMAR_CHECK's
fixture table maps a small set of known fixture paragraphs to canned
issue lists (already-computed offsets, no substring search needed since
the fixture data is trusted by construction), CHAT's maps a small set of
known fixture prompts to canned reply strings (an unrecognized prompt
gets a fixed generic reply, never `OFFLOAD_ERR` -- "I don't have
anything to add" is a valid canned answer, the same "always answer,
never fail on unrecognized input" convention THESAURUS's unknown-word
case already established), covering the wire encode/decode shape
without needing a real model in the loop. It binds TCP port 0
(OS-assigned) and prints the assigned port as one line on stdout before
accepting, so `host/tests/gateway_harness.c` never has to guess a port
or poll for readiness.

Fault-injection CLI flags, each mapped to a specific client-observable
failure mode exercised by `test_offload.c`:

| Flag | Behavior | Exercises |
|---|---|---|
| `--corrupt-after=N` | Flips a byte in the CRC of every response after the Nth (0 = first response) | CRC rejection + resulting timeout, over a real socket |
| `--die-after=N` | `_exit(1)` after the Nth request instead of responding | Client detects a dead peer mid-request, doesn't hang |
| `--delay-ms=N` | Sleeps N ms before every response | Deterministic `WP_TIMEOUT` with no race on process timing |
| `--short-frame` | Sends a response header promising a large payload, writes a few bytes, then goes back to waiting for the next request | Client times out on a stalled/incomplete frame, distinct from CRC corruption |
| `--stale-reply` | Before each real response, sends a valid RESPONSE under the previous seq (once with another op, once with the same) | Client drops replies that are not its request's |
| `--trickle-ms=N` | Answers with a header promising 4000 bytes, then one byte every N ms | The one overall deadline, which a per-read timeout never reaches |
| `--endless-parts` | Answers with RESPONSE_PART frames (right seq and op) that never end | The 4 MB result cap (`WP_RANGE`) |

`OFFLOAD_IMAGE` gets the same fixture treatment (M15): a small, hand-
computed canned bitmap (a 4x4 checkerboard, 2 colors) rather than a
real Pillow-backed decode -- `mock_gateway.c` intentionally has no
Pillow dependency, so `host/tests/test_offload.c` gets deterministic,
Python-free wire-level coverage of IMAGE's encode/decode and capability
gating (advertised in this gateway's own CAPS response, alongside the
other four), while the real Pillow-backed decode path is proven
separately, against the real `image_gateway.py`, by `host/tests/
test_image_convert.c` (see below).

Real LLM/dictionary integration (Ollama/llama.cpp on a Pi) replacing
`fixtures.c` is explicit future scope (M8) -- **for a real full
SPELL_CHECK gateway** (GRAMMAR_CHECK and CHAT are now covered, see
below). `ollama_gateway.c` below is a narrower, already-implemented
slice of that scope: three real ops (THESAURUS, GRAMMAR_CHECK, CHAT),
not the full M8 feature set (SPELL_CHECK remains unimplemented by any
gateway in this repo, and IMAGE is real but lives entirely in
`image_gateway.py`, not `ollama_gateway.c` -- an LLM has nothing to add
to a deterministic decode/resize/quantize pipeline).

## Ollama Gateway (`offload/gateway/ollama_gateway.c`, post-M6)

A second standalone executable, built to `bin/ollama_gateway`, speaking
the exact same wire protocol/handshake as `mock_gateway.c` (both share
`gw_common.c` for the transport-agnostic plumbing -- frame send/receive,
FIFO opening, word-list encoding -- so the two never drift). The
difference is entirely in what backs one op:

- **`OFFLOAD_THESAURUS`** is answered by a real call to a local Ollama
  server (`http://127.0.0.1:11434` by default) instead of a fixture
  table -- genuine LLM-generated synonyms, not canned data. Default
  model `deepseek-coder-v2:16b` (`--model` to override), unchanged since
  M6 -- see below for why GRAMMAR_CHECK deliberately does NOT reuse this
  default.
- **`OFFLOAD_GRAMMAR_CHECK`** (T8.1) is answered by a real call to the
  same Ollama server, but with its OWN default model, `gemma2:9b`
  (`--grammar-model` to override, independent of `--model`). This was an
  empirical choice, not a guess: prompted with a paragraph containing
  several real errors (subject-verb agreement, "alot", "their" for
  "they're"), `gemma2:9b` reliably followed the rigid
  `QUOTE :: MESSAGE :: SUGGESTION` output line format this gateway's
  parser depends on, and every quote it produced was a genuine, exact
  substring of the source paragraph. `mistral:7b`, tried the same way
  (including a retry with a few-shot example line added to the prompt),
  never produced a clean 3-field line either time, and on the retry
  hallucinated words that do not appear anywhere in the source paragraph
  at all. Two different models loaded means paying Ollama's cold-load
  cost separately the first time each op is used after a gap -- an
  accepted cost of keeping Thesaurus's already-verified model choice
  untouched rather than picking one model to serve both tasks.
- **`OFFLOAD_CHAT`** (T8.3) is answered by a real call to the same
  Ollama server, sharing GRAMMAR_CHECK's `gemma2:9b` default
  (`--chat-model` to override, independent of both `--model` and
  `--grammar-model`) -- a general-purpose instruct model is the right
  fit for "freeform assist" the same way it was for grammar issues, and
  unlike GRAMMAR_CHECK's rigid line format, CHAT has no output shape to
  parse at all: the model's raw `"response"` field IS the reply,
  extracted the same way (`extract_json_string_field()`) and shipped
  back byte-for-byte, no further parsing or verification needed since
  there's no structure to get wrong.
- **Every other op, including `OFFLOAD_SPELL_CHECK`,** responds
  `OFFLOAD_UNSUPPORTED` -- a deliberate choice, not a missing feature.
  Tested against `deepseek-coder-v2:16b` during M6, a spelling probe for
  `teh` came back "Correct" -- a worse answer than `services/spell`'s
  deterministic on-device checker already gives for free, and the
  reason SPELL_CHECK stays on-device rather than getting the same
  offload treatment THESAURUS, GRAMMAR_CHECK, and CHAT just did.

**No libcurl.** `offload/gateway/http_client.c` hand-rolls the single
HTTP/1.1 POST this needs directly over a raw socket (`http_post_json()`):
build the request line/headers/JSON body, send, read until the peer
closes (`Connection: close`, so no chunked-encoding handling is needed),
split headers from body on the first blank line. Not a general HTTP
client -- no redirects, no keep-alive, no DNS (`--ollama-host` must be a
dotted-decimal IPv4 address). This keeps the same "no dependencies
beyond what's truly needed" posture the rest of `offload/gateway` and
the engine already hold, and mirrors `wire.c`'s own framing-only,
zero-I/O design philosophy.

**Prompting and parsing.** The request asks the model for "ONLY a
comma-separated list... no numbering, no explanation"; the response is
extracted from Ollama's `"response":"..."` JSON field (a small hand-
rolled extractor, not a JSON library -- `extract_json_string_field()`
handles the handful of escapes (`\"`, `\\`, `\n`, `\r`, `\t`) that can
appear in a plain-text answer and drops `\uXXXX` escapes rather than
decoding them, matching the ASCII-first scope `services/spell` already
established). The extracted text is then split on commas/newlines,
trimmed, and filtered to tokens that look like a single word (letters,
hyphen, apostrophe only) -- silently dropping anything else (a trailing
empty token, a stray sentence the model added despite instructions).
Verified against a live model (see below): `"happy"` reliably returns a
clean list like `cheerful, joyful, content, pleased, merry, ...`.

**Honesty note on "unknown word" behavior.** `fixtures.c`'s mock gateway
guarantees `count == 0` for a word it doesn't recognize (a static table
lookup). This gateway makes NO such guarantee: tested against a genuine
nonsense word (`zzqxwibble`), the model returned nothing usable on one
run (empty-token list, correctly decoded to `count == 0`) but
*hallucinated* eight plausible-looking "synonyms" on another run against
the same gateway build. Both are valid wire responses (the protocol
never required correctness, only a well-formed answer), but this is a
real, inherent difference from the deterministic fixture table, not a
bug in the parser -- worth knowing before wiring a UI action that
displays results uncritically.

**Resource cost, measured, not assumed.** In this project's own dev
environment, a cold model load (Ollama had unloaded it after its
`keep_alive` window) took ~20 real seconds for the default 8.9GB model
before the first token came back, even on an otherwise-idle GPU -- hence
`--ollama-timeout-ms` defaults to 60000, not something tuned for an
already-warm model. A 32B "thinking" model also present in that same
environment was tried first and abandoned for this default: under
concurrent load from an unrelated GPU-heavy process, a single request
did not return within several minutes and was killed rather than waited
out. `--model` is a plain CLI override precisely so a differently-
equipped machine, or a smaller/faster instruct model pulled later, isn't
locked to what happened to work in one environment.

**CLI flags:** `--ollama-host=` (default `127.0.0.1`), `--ollama-port=`
(default `11434`), `--model=` (default `deepseek-coder-v2:16b`),
`--ollama-timeout-ms=` (default `60000`), `--hello-timeout-ms=` (default
`5000`, same meaning as `mock_gateway.c`'s flag of the same name), and
the same `--serial-rx=`/`--serial-tx=` pair `mock_gateway.c` supports,
for driving this over a real Hatari RS-232 bridge exactly like T6.3.

**Verification.** Deliberately kept OUT of `make test`/`ci.sh`: LLM
output is not deterministic, and a contributor without Ollama installed
must still be able to run the automated suite. Instead:
- `host/tools/ollama_gateway_smoke.c` drives the REAL `offload_client.c`
  API (`offload_init`/`offload_query`/`offload_submit`/
  `offload_shutdown`) -- the same code any real menu action would call
  -- against a spawned `ollama_gateway`, asserting the structural
  properties that ARE deterministic (handshake succeeds, negotiated
  `gateway_name` is `"ollama-gateway"`, `OFFLOAD_THESAURUS` is
  advertised, the request returns `OFFLOAD_OK`) while printing the actual
  synonym list for a human to eyeball.
- `host/tools/run_ollama_smoke.sh` spawns `bin/ollama_gateway`, captures
  its OS-assigned port the same way `gateway_harness.c` already does for
  the mock gateway's tests, and runs the smoke tool against it. Run by
  hand: `host/tools/run_ollama_smoke.sh happy`.
- Also proven directly over the raw wire protocol (a throwaway Python
  client, the same style of tool used to isolate T6.3's SIGPIPE bug) for
  three cases in one session: a real word (`"happy"` &rarr; 8 real
  synonyms), an unsupported op (`SPELL_CHECK` &rarr; `OFFLOAD_UNSUPPORTED`,
  empty payload), and multiple sequential requests over one connection
  (proving the request/response loop, not just a single round trip).

## ODT Gateway (`offload/gateway/odt_gateway.py`, M7 T7.2)

A third gateway, answering `CONVERT_IMPORT`/`CONVERT_EXPORT` for
`format_id = FORMAT_ODT` by converting to/from the RTF interchange shape
described above. Unlike `ollama_gateway.c`, this one IS fully
deterministic and IS part of `make test` (`host/tests/test_convert.c`).
Full design, the two real parsing bugs found and fixed during
development, and the verification approach (both automated and manual
LibreOffice cross-validation) are in `docs/formats/odt.md` -- read that
before changing this gateway.

The same process also answers `CONVERT_EXPORT` for `format_id =
FORMAT_PDF` (M7 T7.3, `docs/formats/pdf.md`) -- a real, from-scratch PDF
writer with its own text layout (word-wrap, pagination, per-line
positioning against real Adobe AFM glyph metrics), since unlike ODT, a
PDF has no importer downstream to defer layout to. `FORMAT_PDF` is
export-only; there is no PDF import.

It answers `OFFLOAD_PRINT` too, from that same PDF, when it is given a
printer: `--printer NAME` (CUPS; `""` for the default printer) prints
through `--print-command` (default `lp`), and `--print-dir DIR` writes the
printouts into a folder instead. Without either it leaves the CAPS bit
clear. See the op's own section above. On a Pi with CUPS and a printer
set up, the serial gateway becomes a print server with, e.g.:

```
odt_gateway.py --serial-rx /dev/ttyAMA0 --serial-tx /dev/ttyAMA0 \
    --serial-baud 19200 --printer ""
```

## Shared Python gateway plumbing (`offload/gateway/wire_protocol.py`, M15)

Factored out of `odt_gateway.py` once `image_gateway.py` (below) became
a SECOND Python gateway process needing the exact same frame/CRC/HELLO/
CAPS/serve-loop boilerplate -- the same "share it once instead of
risking drift between two copies" reasoning `gw_common.c` already
applies on the C side for `mock_gateway.c`/`ollama_gateway.c`. Holds
the wire constants, `encode_frame`/`encode_caps`/`read_frame`/
`open_fifo_rdwr`, and two entry points every Python gateway's own
`main()` now just calls into: `serve()` (the HELLO/CAPS handshake plus
the request/response loop, parameterized on a `handle_request(op,
payload) -> (status, payload)` callback) and `run_gateway()` (the full
CLI: `--serial-rx`/`--serial-tx`/`--hello-timeout-ms` parsing, TCP-or-
FIFO transport setup, then `serve()`). `odt_gateway.py`'s own external
behavior (CLI flags, CAPS `gateway_name`, ops advertised) is unchanged
by this refactor -- confirmed by `host/tests/test_convert.c` staying
green with zero test-file changes.

## Image Gateway (`offload/gateway/image_gateway.py`, M15 T15.4)

A fourth gateway, answering the real `OFFLOAD_IMAGE` op (see that op's
own section above for the full wire shape and design rationale). Built
on `wire_protocol.py`, with its own single real dependency, Pillow,
optional: imported inside a `try/except ImportError`, with the
`OFFLOAD_IMAGE` CAPS bit set only when the import succeeded -- an
honest, structural "unsupported" for an environment with no Pillow
installed, not a crash. Fully deterministic (decode/resize/quantize or
dither -- no LLM in the loop, unlike `ollama_gateway.c`), so it belongs
in `make test` the same way `odt_gateway.py` does: `host/tests/
test_image_convert.c` drives the real `offload_client.c` API against a
spawned `image_gateway.py`, round-tripping a small hand-authored
black/white fixture PNG (`host/tests/fixtures/sample_image.png`) and
asserting exact palette/pixel content -- deterministic because the
fixture has only two flat colors, so neither the adaptive-palette
quantize path nor the Floyd-Steinberg dither path has any ambiguous
midtone to resolve differently across a Pillow version. A second case
forces the Pillow-unavailable path deterministically, independent of
whether this dev environment actually has Pillow installed, via a
test-only `--force-pillow-unavailable` CLI flag (the same fault-
injection-flag convention `mock_gateway.c`'s `--corrupt-after`/
`--die-after`/etc. already establish): the CAPS bit is unset and a
request gets `OFFLOAD_UNSUPPORTED`, exactly the structural degrade a
real Pillow-less environment would produce.
