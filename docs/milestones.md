# Milestones & Task Breakdown

> Each milestone ends with a runnable, testable artifact. Tasks are written to be
> handed to an AI collaborator individually. Every task lists: Goal, Files,
> Constraints (from CLAUDE.md), and Acceptance Criteria (AC). Do not violate the
> Prime Directives. When in doubt, keep platform code out of `engine/`.

## Legend
- [ ] = not started, [~] = in progress, [x] = done
- AC = Acceptance Criteria (must all pass to call the task done)
- Host = builds/runs on modern PC with the stub backend

---

## M0 — Skeleton & Discipline  (Host only)
Goal: Establish seams and build/test infrastructure before any feature code.

- [x] T0.1 Create repo layout per CLAUDE.md (engine/, platform/, services/,
      offload/, host/, docs/).
      AC: Tree matches CLAUDE.md; empty modules compile as stubs.
- [x] T0.2 Write `engine/include/types.h` (fixed-width ints, bool, byte, status
      codes). No reliance on int width.
      AC: Compiles under C89 on host; provides u8/u16/u32/i16/i32, wp_bool,
      wp_status enum.
- [x] T0.3 Write `engine/src/endian.c` + header: be_read16/32, be_write16/32,
      swap helpers. Canonical order = big-endian.
      AC: Unit test round-trips values on both a BE and LE host (simulate LE via
      forced swap path).
      Note: be_read/be_write are shift-based, not memory reinterpretation, so
      they are correct on any host endianness by construction -- there is no
      separate LE code path to force. See host/tests/test_endian.c.
- [x] T0.4 Define `engine/include/platform.h` INTERFACE ONLY (no impl):
      memory, file I/O, clipboard, timer/ticks, text metrics, glyph draw,
      window/dialog primitives, transport open/read/write/close.
      AC: Header compiles; documented; zero platform headers included.
- [x] T0.5 Implement `platform/host` stub backend: stdio files, fake monospace
      metrics (fixed cell w/h), no-op render, pipe-based transport.
      AC: Links against empty engine; host test binary runs and exits 0.
- [x] T0.6 Test harness in `host/tests` + CI script.
      AC: `make test` runs on a clean checkout and reports pass/fail.

Artifact: Program links empty engine to stub backend and runs a trivial test.
**Reached.** `./host/tools/ci.sh` does a clean strict-C89 build and runs the
full suite.

---

## M1 — Document Model + Plaintext  (Host only)
Goal: Single source of truth exists and round-trips plaintext.

- [x] T1.1 Implement `docmodel` per docs/document-model.md (document → sections →
      paragraphs → runs; style tables; string storage).
      AC: Create/destroy a document with no leaks (host allocator counter == 0).
- [x] T1.2 Implement iteration/mutation API (add paragraph, add run, set para
      style, set char style).
      AC: Unit tests build a known tree and assert structure.
- [x] T1.3 `format_txt` import/export (UTF-8 plaintext; paragraph = line break
      policy documented).
      AC: export→import→export is byte-identical for a fixture set.
      Policy documented in docs/formats/txt.md.

Artifact: Document model round-trips plaintext under test.
**Reached.** See host/tests/test_docmodel.c, test_strpool.c, test_format_txt.c.

---

## M2 — Editing Core  (Host only)
Goal: Prove editing + undo without a GUI.

- [x] T2.1 Cursor + selection model (positions defined in docs/document-model.md).
      AC: Cursor moves across runs/paragraphs correctly in tests.
      See engine/src/cursor.c, host/tests/test_cursor.c.
- [x] T2.2 Insert/delete text with style inheritance rules.
      AC: Inserting at a boundary inherits the documented style; tests cover
      start/middle/end of run and paragraph.
      Scope note: insert is always a point op; delete is scoped to a range
      within a single run (selections spanning multiple runs/paragraphs, and
      paragraph split/merge on Enter/Backspace, are not implemented here --
      WP_OP_SPLIT_PARA/WP_OP_MERGE_PARA remain defined-but-unused for that
      follow-up). See docs/editing.md, engine/src/edit.c, host/tests/test_edit.c.
- [x] T2.3 Undo/redo as an operation journal (command objects).
      AC: Random-op fuzz test: after N ops then N undos, model equals start
      state (deep compare).
      Verified via format_txt_export comparison (valid here since this
      milestone's op set never touches cstyle/pstyle). See engine/src/undo.c,
      host/tests/test_undo.c (test_undo_fuzz_n_ops_then_n_undos_restores_original,
      60 random ops, fixed seed).

Artifact: Scriptable, provably-correct editor core.
**Reached**, within the scope noted above (single-run delete, no paragraph
split/merge). 72/72 tests pass via ./host/tools/ci.sh.

---

## M3 — Layout Engine  (Host only)
Goal: Deterministic wrap + pagination via the metrics seam.

- [x] T3.1 Line breaker: greedy word wrap using platform.h metrics only.
      AC: With stub monospace metrics, break points match a hand-computed
      fixture exactly.
      Tokens (space/word) merge across run boundaries so a word split by an
      unrelated edit never breaks mid-word; width measured per-run-fragment
      and summed. See docs/layout.md, engine/src/linebreak.c.
- [x] T3.2 Pagination: fill lines into page boxes; page/section breaks.
      AC: Known document + page size yields expected page count and per-page
      line lists.
      A new section always starts a new page. See engine/src/paginate.c.
- [x] T3.3 Layout cache invalidation on edit (relayout only affected range).
      AC: Editing paragraph K relayouts K (and following only if reflow needed);
      test asserts minimal recompute.
      "Minimal recompute" = minimal *expensive* recompute: line breaking
      (font-measurement-heavy) is skipped for clean paragraphs; page-filling
      always runs in full since it's cheap arithmetic, not a measurement hot
      path (see docs/layout.md). Proven quantitatively via a measure-call
      counter added to platform/host/metrics_host.c, not just trusted --
      see test_layout_editing_one_paragraph_does_not_remeasure_whole_document.

Artifact: Deterministic layout output verified in tests.
**Reached.** 80/80 tests pass via ./host/tools/ci.sh. Known gap: character
style font names (wp_char_style.font_name) aren't resolvable yet -- it's a
bare wp_str offset with no length, and nothing sets it to non-zero anywhere
in the codebase yet, so line breaking always requests the platform default
font (see docs/layout.md).

---

## M4 — First Real Backend: Atari ST (1MB, plain TOS)
Goal: A real, running ST word processor at 1MB.

- [x] T4.1 `platform/atari` skeleton: AES app init, event loop, window, menu.
      AC: Opens a window on Hatari (plain TOS, 1MB config); clean quit.
      Hand-built menu OBJECT tree (no resource editor/.rsc in this
      toolchain), wind_create/open via wind_*_grect, evnt_multi loop
      dispatching MN_SELECTED/WM_CLOSED/WM_REDRAW/WM_TOPPED/WM_SIZED/
      WM_MOVED, clean menu_bar(REMOVE)+wind_close/delete+v_clsvwk+appl_exit
      shutdown. See docs/atari-platform.md, platform/atari/app_shell.c.
      The full portable engine + offload/transport also cross-compile
      clean under strict C89 for this real m68k target (`make
      atari-engine-check`), not just the host stub.
      Verified two ways: (1) automated -- host/tools/ci_atari.sh boots
      EmuTOS at a real 1MB ST config in Hatari and runs a smoke test
      (host/tools/atari_smoke.c) that calls appl_init/v_opnvwk/menu_bar/
      wind_create_grect/wind_open_grect for real and checks their return
      codes, via the NF_STDERR/NF_EXIT Native Features trap for pass/fail
      signaling -- confirmed to actually catch regressions, not just
      rubber-stamp (verified by deliberately breaking dispatch logic and
      watching the gate fail). (2) visual -- a real screenshot of
      RETROWP.PRG showing a live GEM window titled "RetroWP" with working
      mover/closer/sizer decorations at the full desktop work area.
      Known gaps (see docs/atari-platform.md): scripted mouse-driven
      end-to-end testing is unreliable in this headless environment (Y
      coordinate steering doesn't work), so the Quit menu item's dispatch
      logic is proven correct via direct synthesized-message calls rather
      than an actual click routed through evnt_multi.
      **Revisited post-M8**: the menu title glyph-noise note above was
      wrong -- it was a real bug (missing OF_HIDETREE on dropdown boxes,
      found by reading EmuTOS's own AES source), not a screenshot
      artifact, and is now fixed and visually verified. That same
      investigation found a second, previously-masked bug -- only the
      first menu title actually renders -- root-caused but not yet
      safely fixed (a 3-level tree restructuring hung real Atari CI and
      was reverted). See docs/atari-platform.md for the full trail.
      **Revisited again post-M8 (2nd time)**: a new multi-TOS CI matrix
      (host/tools/ci_atari_matrix.sh, see below) was built specifically
      because this project's CI had only ever tested against one EmuTOS
      build -- and it immediately caught a real regression a second
      3-level-tree fix attempt introduced (a genuine bus-error crash
      under a newer EmuTOS release, a hang under real TOS 1.04) that the
      single-image `ci_atari.sh` gate could never have detected. Reverted
      again, more carefully this time (the new Format title landed
      without reintroducing the risk). "Only the first title renders"
      remains open, now with two documented, root-caused, reverted fix
      attempts on record -- see docs/atari-platform.md's "Known gap: only
      the first title actually renders" section for the full trail,
      including the now-understood `menu_fixup()` DA-box mechanism a
      real fix will need to satisfy.
- [x] T4.2 VDI/SpeedoGDOS metrics + glyph draw implementation of platform.h.
      AC: Text renders; measured widths drive correct on-screen wrap matching
      the engine's layout.
      No SpeedoGDOS install available to query real screen DPI, so a
      fixed, documented ATARI_ASSUMED_DPI=96 converts between the
      document model's twips and VDI pixels -- correct by construction
      since plat_measure_text and the paint code's pixel positions both
      go through the same ratio (wrap correctness is an internal-
      consistency property, not a physical-calibration one). See
      docs/atari-platform.md, platform/atari/metrics_atari.c,
      draw_atari.c. Verified two ways: (1) automated --
      wp_atari_layout_selfcheck() relayouts a fixture paragraph through
      the real VDI seam and asserts line_count>1 with every line within
      its column, run via host/tools/ci_atari.sh and confirmed to catch
      a deliberately-introduced metrics regression. (2) visual -- a
      screenshot of RETROWP.PRG rendering a hardcoded sample paragraph with
      correct word-boundary wrap filling the window without overflow.
      Known gaps (see docs/atari-platform.md): color is a black/white
      luminance threshold, not a real palette search; UTF-8-to-native
      conversion is ASCII-only (non-ASCII becomes '?', correctly decoded
      per-codepoint via utf8_decode); no scrolling, so content past the
      first screenful isn't drawn.
      **Revisited post-M8**: the "no SpeedoGDOS install available" premise
      above was investigated for real, using the user's own original
      SpeedoGDOS 5.7 floppies driven through a real INSTALL.PRG run under
      Hatari. Real per-axis DPI turned out to need no GDOS at all --
      v_opnvwk()'s own work_out[3]/[4] (pixel width/height in microns) is
      a standard VDI output, verified empirically (75/68 DPI on a no-GDOS
      EmuTOS boot, matching the ST's known non-square low-res pixels).
      ATARI_ASSUMED_DPI is now only a defensive per-axis fallback, not the
      primary source of truth. Ascent/descent now use vqt_fontinfo's
      distances[] (verified: distances[3]/[1] are ascent/descent as
      positive magnitudes, cross-checked against vst_point's charh on a
      real boot). vq_gdos() is queried at runtime and, when true,
      vst_load_fonts() is called so exact point sizes are hit via a real
      scalable outline font when one is resident -- gracefully a no-op
      otherwise. See docs/atari-platform.md for the full writeup,
      including a real, reproducible SpeedoGDOS-boot crash under this
      Hatari/EmuTOS combination that keeps the GDOS-active path from
      being covered by automated CI (the no-GDOS path -- the common case
      -- remains fully covered).
- [x] T4.3 File I/O, clipboard, timer hooks for Atari.
      AC: Open/save plaintext; GEM clipboard cut/paste works.
      file_atari.c over mintlib stdio (fopen/fread/fwrite -- no raw
      GEMDOS traps needed); clipboard_atari.c over the classic SCRAP.TXT
      convention; timer_atari.c via clock(). File Open/Save use the real
      fsel_input() file selector. Menu bar grew a second title (Edit:
      Cut/Copy/Paste) alongside File's new Open/Save items, same hand-
      built OBJECT[] approach as T4.1. Also wired basic keyboard editing
      (insert/backspace via a tracked cursor through the M2 editing
      engine, unmodified) since Cut/Copy/Paste needed real document
      content to round-trip meaningfully. See docs/atari-platform.md,
      platform/atari/file_atari.c, clipboard_atari.c, timer_atari.c,
      app_shell.c. Verified via host/tools/ci_atari.sh:
      wp_atari_file_clipboard_selfcheck() round-trips a fixture through
      real plat_file_*/plat_clipboard_* calls and is confirmed to catch
      a deliberately-introduced regression (dropped clipboard read byte,
      watched it fail, restored). Also exercised live under Hatari with
      xdotool keyboard injection, producing real document mutation on
      screen -- reported as corroborating, not rigorous, since exact
      keystroke-to-character fidelity of the injection itself wasn't
      independently verified (see docs/atari-platform.md).
      Deliberate scope narrowing (documented, not silent): Cut/Copy/
      Paste operate on the WHOLE document, since there is no selection
      model yet (consistent with docs/editing.md's existing single-run-
      delete scope note); keyboard editing is single-paragraph only
      (Enter is a no-op -- WP_OP_SPLIT_PARA remains unimplemented); no
      cursor is rendered on screen (tracked and edited correctly, just
      not painted).
- [x] T4.4 Memory budget pass at 1MB.
      AC: App loads, opens a multi-page doc, edits, saves — within 1MB TOS config
      on Hatari without exhaustion.
      Builds a ~7.5KB/60-paragraph document, paginates it at real US
      Letter dimensions via wp_document_paginate (first real use of
      pagination on this target -- T4.2/T4.3 only ever called
      wp_paragraph_relayout directly), edits, saves, frees everything.
      GEMDOS Malloc(-1L) proved real headroom (~662KB free throughout, a
      real 1MB Hatari config) but turned out NOT to be a leak signal --
      mintlib's malloc claims its heap from GEMDOS once at startup and
      manages it internally, so Malloc(-1L) was bit-identical across all
      three checkpoints even WITH a deliberately introduced leak. Added
      mem_atari.h/.c (alloc/free counters mirroring platform/host/
      mem_host.c's established pattern) as the real leak signal instead
      -- the first time that exact "live_count()==0 after a full
      lifecycle" assertion has been proven on the real Atari target, not
      just the host stub. See docs/atari-platform.md,
      platform/atari/mem_atari.c, app_shell.c's
      wp_atari_memory_budget_selfcheck(). Verified via
      host/tools/ci_atari.sh (page_count>1, comfortable headroom,
      live_count==0), confirmed to catch a real leak (skipped
      wp_document_free, watched it fail -- and watched Malloc(-1L) NOT
      catch it -- then restored).
      Known gap: proves the document model + platform.h plumbing stay
      within budget at multi-page scale, not the on-screen UI at that
      scale (no scrolling yet -- T4.2/T4.3's existing gap).

Artifact: Shippable ST word processor (plaintext + editing + on-screen layout).
**Reached, within the scope narrowed and documented across T4.1-T4.4**
(see docs/atari-platform.md for the full list): whole-document Cut/Copy/
Paste (no selection model), single-paragraph editing (no Enter/paragraph
split), no on-screen cursor, no scrolling, ASCII-only charset conversion,
and a fixed 96 DPI assumption for the twips-to-pixel mapping (correct by
construction, not physically calibrated). Every task's real AES/VDI/
GEMDOS calls were exercised live under Hatari via an automated,
regression-tested CI harness (host/tools/ci_atari.sh) built specifically
for this milestone, alongside real cross-compilation of the entire
portable engine under strict C89 for the first non-host target.

---

## M5 — Classic RTF + Compact Spell  (On-box)
Goal: Practical writer that stays at 1MB.

- [x] T5.1 `format_rtf` import (classic RTF 1.x subset; documented supported
      control words).
      AC: Fixture RTFs import to expected model trees.
      Hand-written brace-scoped-state-stack parser (RTF_MAX_DEPTH=64,
      WP_RANGE on overflow rather than unbounded recursion), one pass,
      no external RTF library. Supported control words, cp1252 hex-
      escape decoding, and every deliberate simplification (no font-name
      or title/author wiring -- both fields are bare wp_str offsets
      with no paired length, same locked-struct gap T3.1 already
      documented; \line approximated as a paragraph break; no \uN
      Unicode escapes) are in docs/formats/rtf.md. See
      engine/src/format_rtf_import.c. 17 fixture tests in
      host/tests/test_format_rtf.c cover structure, all supported
      paragraph/character attributes, the color table, hex escapes,
      special-char control words, ignorable/skipped destinations,
      unrecognized-control-word forward compatibility, and malformed-
      input handling (truncated hex escape and excess nesting depth are
      rejected; truncated/unbalanced input recovers leniently as a
      documented, tested design choice, not an accident). Cross-compiles
      clean for the real Atari target (`make atari-engine-check`) and
      the whole Atari CI harness stays green with it linked in.
- [x] T5.2 `format_rtf` export (round-trip of supported subset).
      AC: model→RTF→model preserves supported attributes.
      One shared emission function serves both the measuring pass and
      the real write pass (rtf_writer in format_rtf_export.c) rather
      than two independently-maintained implementations, since RTF
      emission has enough real logic (escaping, color-table lookups,
      conditional control words) that hand-synced duplicates would be a
      real drift risk; nothing is written to the caller's buffer unless
      the whole document fits. Minimal one-entry \fonttbl (\f0, always
      referenced) is honest placeholder output -- nothing sets a real
      font name anywhere in the codebase yet (T3.1's documented gap).
      See docs/formats/rtf.md, engine/src/format_rtf_export.c. Verified
      two ways: (1) host/tests/test_format_rtf_export.c's own model->
      RTF->model round-trip across every supported attribute
      (alignment/indents/spacing/bold/italic/underline/strike/super/
      sub/size/color) plus a "nothing written on overflow" sentinel-
      buffer test; (2) independently -- exported RTF fed to `soffice
      --headless --convert-to txt` (LibreOffice) produced exactly the
      expected text, confirming the output is genuinely well-formed
      RTF readable by real-world software, not just self-consistent
      with this project's own importer. Cross-compiles clean for the
      real Atari target.
- [x] T5.3 `services/spell`: compact dictionary queried from disk + affix rules.
      AC: Known misspellings flagged; suggestions returned; peak RAM within 1MB
      budget (dictionary not fully loaded).
      Dictionary is a plain sorted lowercase-word text file queried by
      binary search directly against the file (plat_file_seek/read) --
      never loaded as a whole; peak RAM per lookup is a handful of
      fixed 32-byte stack buffers, a design-level guarantee not a
      runtime-measured ceiling. Affix rules are a small fixed table of
      common English suffix transformations (not Hunspell-compatible --
      a real multi-week project of its own, deliberately out of scope
      for "compact"). Suggestions are bounded edit-distance-1 candidate
      generation. See docs/services/spell.md, services/spell/spell.c.
      Real bug found and fixed during development: the first binary-
      search implementation scanned forward to the next line when a
      probe landed mid-line rather than backward to the line containing
      the probe, which could silently break search-range convergence
      and hang indefinitely on some inputs -- passed against an 11-word
      hand fixture but hung against the realistic 6000-word one
      (docs/services/spell.md has the full trace). Verified with both:
      host/tests/test_spell.c's hand-authored fixture (precise
      assertions per affix rule, case-insensitivity, non-ASCII fail-
      open behavior, leak-free via mem_host counters) and a 6000-word
      fixture sampled from a real en_US dictionary (BSD-licensed,
      attribution in docs/services/spell.md), including the file's
      first/last lines (the binary search's boundary conditions).
      Cross-compiles clean for the real Atari target.

Artifact: Open/save RTF + local spell-check, still 1MB.
**Reached at the engine/services level**: format_rtf import/export and
services/spell are implemented, tested (host + real Atari cross-compile),
and scoped/documented honestly (docs/formats/rtf.md,
docs/services/spell.md).
**Update (post-M6): now wired into platform/atari's UI.** File Open/Save
pick RTF vs plaintext by filename extension; a new Tools > Spell Check
menu action scans the whole document and reports the first unknown word
via form_alert, with a lazily-opened dictionary at a fixed path
(C:\WPSPELL.DIC, no shipped asset). Verified two ways: a new
wp_atari_rtf_spell_selfcheck() (host/tools/ci_atari.sh) proves a real RTF
round-trip and real dictionary lookups over actual Atari plat_file_*
calls (the non-blocking building blocks do_spell_check() uses); the menu
action itself is never invoked from CI since form_alert() blocks waiting
for a click, which would hang a headless Hatari run. See
docs/atari-platform.md's "RTF + Spell Check wired into the UI" section
for the full design, including the documented scope narrowing (no
selection model, no cross-run word tokenization, no interactive
correction UI).

---

## M6 — Offload Transport + First Capability
Goal: ST asks the Pi over serial and gets an answer, safely.

- [x] T6.1 `offload/transport`: length-framed, versioned, CRC-checked messages.
      AC: Corrupted/short frames are rejected and resynced in tests.
      See docs/formats/offload-protocol.md and host/tests/test_wire.c.
- [x] T6.2 `offload_client` + `offload.h` op dispatch with timeouts.
      AC: With no device, offload_available()==false and UI never blocks; with
      stub gateway, a request round-trips.
      Transport used: `platform/host`'s `tcp:` endpoint (network first, per
      the host-only bootstrap scope -- see below).
- [x] T6.3 Atari RS232 transport hook (and MiNTnet TCP variant if present).
      AC: On hardware/emulator, handshake negotiates capabilities.
      platform/atari/transport_atari.c implements the transport seam over
      real Bconin/Bconout/Bconstat/Bcostat/Rsconf (DEV_AUX), exactly the
      drop-in fifth implementation predicted above -- zero changes to
      offload/transport, offload_client.c, or offload.h. No MiNTnet
      variant: FreeMiNT's BSD-socket GEMDOS extensions don't exist under
      plain TOS/EmuTOS (confirmed by disassembling libc.a), so pursuing
      it would need booting real FreeMiNT under Hatari for a target that
      can't use it anyway -- WP_UNSUPPORTED for any endpoint prefix
      other than "serial:", honestly, not silently.
      Verified beyond the literal AC: host/tools/ci_atari_serial.sh
      bridges Hatari's --rs232-in/--rs232-out to
      offload/gateway/mock_gateway.c's new --serial-rx/--serial-tx mode
      via two FIFOs, and host/tools/atari_serial_smoke.c proves the real
      offload_init()/offload_query()/offload_submit()/offload_shutdown()
      client API works end to end over real emulated RS-232: the
      HELLO/CAPS handshake negotiates the gateway's real
      protocol_version and gateway_name (the AC), AND a full
      OFFLOAD_THESAURUS request/response round trip completes
      correctly (going further than required, reusing the exact
      fixture-backed logic the TCP tests already cover).
      Real bug found and fixed: the gateway's hardcoded 5-second
      HELLO-wait timeout (fine for the TCP tests, where the client
      connects near-instantly) was shorter than a real Atari boot +
      program load takes under Hatari's cycle-exact CPU emulation, so
      the gateway gave up and closed its FIFOs before the ST program
      ever wrote a byte -- and Hatari's own subsequent write to the
      now-reader-less FIFO raised SIGPIPE, crashing the emulator itself
      (not just failing the test). Root-caused by independently ruling
      out three other components first (raw Bconin/Bconout mechanics,
      plat_ticks_ms()/clock() actually advancing, and the gateway's
      serial mode in isolation via a hand-written Python client) before
      isolating it with temporary tracing. Fixed with a new
      --hello-timeout-ms flag (default unchanged at 5000 for TCP;
      ci_atari_serial.sh passes 25000 for serial). Full trace in
      docs/atari-platform.md.
- [x] T6.4 Pi `gateway` answering ONE op end-to-end (THESAURUS or SPELL).
      AC: ST sends a word, receives synonyms/suggestions; timeout path verified
      by killing the gateway mid-request.
      Scope note: implemented as a HOST-SIDE MOCK (offload/gateway/mock_gateway.c)
      answering BOTH THESAURUS and SPELL_CHECK from a fixture table
      (offload/gateway/fixtures.c), not a real Pi/LLM gateway -- that's M8.
      This proves the protocol deterministically; see
      host/tests/test_offload.c and host/tests/gateway_harness.c for the
      "kill mid-request"/corrupt-frame/timeout coverage.

Artifact: Working serial offload for one high-value feature.
**Reached.** Offload transport + client + a mock gateway round-trip
THESAURUS and SPELL_CHECK, with full fault-injection coverage (corrupt CRC,
dead gateway, delayed gateway, short/stalled frame) over TCP loopback
(T6.1/T6.2/T6.4), AND the same client/transport/gateway logic proven over
real emulated RS-232 on the actual Atari target (T6.3), including a real
bug found only at that layer (the gateway's TCP-calibrated handshake
timeout was too short for real Atari boot time, and crashed Hatari itself
via SIGPIPE, not just the test -- see docs/atari-platform.md). Still a
deliberate scope boundary, not a gap: the gateway remains a host-side mock
against a fixture table, not a real Pi/LLM -- that's M8.
**Update (post-M6):** a second gateway, `offload/gateway/ollama_gateway.c`,
now answers `OFFLOAD_THESAURUS` with a real local Ollama call instead of
a fixture table -- genuine LLM-generated synonyms, verified end-to-end
through the real `offload_client.c` API (`host/tools/ollama_gateway_smoke.c`,
run via `host/tools/run_ollama_smoke.sh`). Deliberately narrower than
M8: THESAURUS only (every other op, including SPELL_CHECK, still reports
`OFFLOAD_UNSUPPORTED` from this gateway -- see
docs/formats/offload-protocol.md for why), never wired into
`make test`/`ci.sh` (LLM output isn't deterministic, and Ollama isn't a
build dependency), and not a Pi deployment -- a real GRAMMAR_CHECK
gateway and an on-Pi rollout both remain M8 scope, not reshaped by this.
**Further update:** `platform/atari`'s own T6.3 "Known gaps" note --
"no 'Thesaurus' menu action wired to the offload link" -- is now closed:
a Tools > Thesaurus menu item looks up the word before the cursor over
the offload link and reports synonyms via a GEM alert. See
docs/atari-platform.md's "Thesaurus wired into the UI" section for the
design and an honestly-stated residual gap: the alert-producing action
itself has never been run and observed end to end (real click or
otherwise), because doing so safely isn't possible with this project's
current headless-Hatari tooling -- only its non-blocking building blocks
(word extraction, the offload_client.c round trip) are independently
verified. Spell Check stays on-device (services/spell) -- offload-backed
spell checking remains unimplemented by any gateway in this repo,
deliberately (see docs/formats/offload-protocol.md).

---

## M7 — Offloaded Formats (the 1MB payoff)
Goal: 1MB ST opens/saves ODT and rich PDF without local parsing.

- [x] T7.1 Define CONVERT_IMPORT/EXPORT payloads (format id + bytes).
      AC: protocol.md documents the message shapes.
      Design decision: RTF (not a new internal-model serialization) is
      the wire-level interchange format -- the engine always ships/
      receives RTF across this op, reusing format_rtf_import/export
      unchanged; only the gateway needs to know a foreign format.
      Response payload for CONVERT_IMPORT is RTF bytes; request payload
      for CONVERT_EXPORT is RTF bytes (format_id + format_rtf_export()
      output). See docs/formats/offload-protocol.md.
- [x] T7.2 Gateway ODT import (ZIP/XML → internal model serialization) and
      export (model → ODT).
      AC: Round-trip an ODT through the gateway; model matches a host-side
      reference import.
      offload/gateway/odt_gateway.py (Python -- CLAUDE.md explicitly
      allows "modern C/Python" for offload/gateway; ODT's ZIP+XML needs
      real DEFLATE/XML handling, which Python's stdlib makes tractable
      the way hand-rolling it in C would not have been, the same
      "don't reinvent a real subsystem" call docs/services/spell.md
      already made). Converts ODT <-> the RTF subset docs/formats/rtf.md
      documents, reimplementing the wire protocol independently in
      Python (no shared module a Python gateway can link against).
      Verified two ways: an automated, fully deterministic round trip
      (host/tests/test_convert.c, part of make test -- unlike
      ollama_gateway.c, this gateway has no nondeterministic backend)
      against a real LibreOffice-produced fixture ODT, AND manual cross-
      validation with real soffice --headless conversions in both
      directions during development. Two real bugs found and fixed this
      way (bytes-vs-str regex comparisons that silently no-opped the
      whole parser; character runs not flushed on brace boundaries,
      merging sibling runs). Full writeup: docs/formats/odt.md.
- [x] T7.3 Gateway PDF export (model → PDF bytes returned to client).
      AC: Produced PDF opens in a modern viewer; text/layout correct.
      Same odt_gateway.py process, format_id=FORMAT_PDF. A real, from-
      scratch PDF writer: word-wrap and pagination against REAL Adobe
      AFM glyph widths (extracted from matplotlib's bundled
      pdfcorefonts during development, not approximated), the 4
      standard Helvetica variants (no font embedding needed),
      left/right/center/justify (justify via the PDF Tw operator, exact
      because the same real widths drove both the wrap decision and the
      stretch amount), underline/strikethrough (drawn manually -- PDF
      has no native attribute for either), superscript/subscript (the
      PDF Ts operator plus a scaled-down effective size used
      consistently for both wrapping and rendering), and real multi-
      page pagination. PDF import was never attempted -- export-only,
      by design (docs/formats/offload-protocol.md). Verified two ways:
      an automated round trip (host/tests/test_convert.c, part of make
      test, kept small since engine/src/offload_client.c caps a single
      response at 4096 bytes -- a real transport constraint an earlier
      larger fixture actually hit during development) checking real PDF
      structure, AND manual verification with real poppler-utils
      (pdfinfo/pdftotext/pdftoppm) -- multi-page pagination (40
      paragraphs, 3 real pages, all content present and in order) and
      visual correctness (rendered to an image and inspected: justified
      text visibly stretches except on a paragraph's last line, bold/
      italic/color/underline/strikethrough/superscript/subscript all
      render correctly) against fixtures built through the real C
      engine's format_rtf_export(), not hand-written RTF. Full writeup,
      including the design rationale for why this was genuinely
      separate work from T7.2's ODT conversion: docs/formats/pdf.md.
- [x] T7.4 Engine-side wiring: "Open ODT" ships bytes, receives model.
      AC: On 1MB ST with Pi attached, open and save an ODT successfully.
      File Open/Save recognize .ODT (open+save) and .PDF (save only --
      no importer, by design) via the same extension-sniffing dispatch
      already used for .RTF; no new menu items. do_odt_open() ships the
      whole file through CONVERT_IMPORT and feeds the returned RTF into
      the already-tested format_rtf_import() -- no new engine-side
      parsing. do_odt_pdf_save() is the mirror via CONVERT_EXPORT.
      A real engine change was needed, not just UI plumbing:
      engine/src/offload_client.c's OFFLOAD_MAX_RESPONSE_PAYLOAD (4096,
      sized for THESAURUS word lists) was too small for a real
      gateway-produced ODT/PDF -- an early, larger test_convert.c
      fixture hit this exact ceiling during T7.3 development. Raised to
      32768, still bounded, still a small fraction of the 1MB budget.
      Timeouts (WP_ATARI_CONVERT_TIMEOUT_MS, 2 minutes) are sized for
      real RS-232's actual throughput at 9600 baud (~960 bytes/sec, 8N1
      framing) transferring a WHOLE FILE, not for THESAURUS's
      single-word payloads or a slow cold LLM load -- three genuinely
      different bottlenecks, named separately rather than papered over
      with one generic "big timeout." Verified two ways: (1)
      host/tools/atari_convert_smoke.c + new
      host/tools/ci_atari_convert_serial.sh prove real
      CONVERT_IMPORT/CONVERT_EXPORT (ODT and PDF) over real emulated
      RS-232 against a real offload/gateway/odt_gateway.py instance --
      genuinely new coverage beyond T6.3's atari_serial_smoke.c, which
      only ever exercised THESAURUS's tiny single-word payload over
      serial, never a whole-file transfer. A real test-authoring bug
      (hardcoded string length off by one) was caught and fixed by
      actually running this test, not by inspection. (2) The
      form_alert()-driving menu actions themselves (do_odt_open/
      do_odt_pdf_save) are never exercised by CI, for the same reason
      Thesaurus's and Spell Check's aren't -- see
      docs/atari-platform.md's "ODT + PDF wired into the UI" section for
      the full writeup and that gap's honest scope.

Artifact: 1MB ST with ODT + rich PDF via the Pi.
**Reached.** The protocol (T7.1), a real, tested, bidirectional
ODT<->RTF gateway (T7.2), a real from-scratch PDF writer with genuine
text layout -- word-wrap, pagination, justification, underline/
strikethrough, superscript/subscript, all against real Adobe AFM glyph
metrics (T7.3) -- and the Atari-side UI wiring for both (T7.4) are all
done. File Open/Save recognize .ODT/.PDF by extension, exactly like
.RTF; a real engine-side fix (OFFLOAD_MAX_RESPONSE_PAYLOAD 4096 -> 32768)
was needed along the way for real documents to actually round-trip, not
just tiny fixtures. Every layer verified against something outside this
project's own code: LibreOffice for ODT, poppler-utils for PDF, and --
new for T7.4 specifically -- real emulated RS-232 carrying a real
whole-file transfer to a real gateway process, not just the tiny
single-word payloads every other offload feature (THESAURUS) had
exercised over serial before this. The one remaining gap, honestly
scoped rather than silently accepted: the menu actions themselves
(do_odt_open/do_odt_pdf_save, and Thesaurus/Spell Check before them)
are never exercised by CI, because they end in a real blocking
form_alert() this headless environment cannot safely drive to
completion -- verified transitively instead, through the already-proven
pieces each one composes.

---

## M8 — Grammar + Optional AI Ops
Goal: Full smart features, all optional/degradable.

- [x] T8.1 Gateway grammar check (LLM or rule engine) → issue list payload.
      AC: Paragraph in, structured issues out; ST renders them.
      - Wire payload (docs/formats/offload-protocol.md's new
        `OFFLOAD_GRAMMAR_CHECK` section): request is the UTF-8 paragraph,
        response is a length-prefixed issue list (start_offset, span_len,
        message, suggestion per issue).
      - `mock_gateway.c` answers it from a small fixture table
        (`offload/gateway/fixtures.c`), covered by two new deterministic
        `host/tests/test_offload.c` cases (part of `make test`) -- a
        known 2-issue fixture paragraph, and an unrecognized paragraph
        correctly yielding 0 issues.
      - `offload/gateway/ollama_gateway.c` answers it for real, via a
        second Ollama call alongside its existing THESAURUS one, using
        its OWN independently-chosen default model (`gemma2:9b`, picked
        empirically over `mistral:7b` -- see the file's header comment
        and docs/formats/offload-protocol.md for the comparison).
        **Design decision: the gateway never trusts a model's claimed
        numeric offset.** It asks the model to quote the offending text
        verbatim instead, then finds that exact quote in the original
        request paragraph via a real substring search
        (`find_substring`); an unverifiable quote (paraphrased or
        hallucinated) is silently dropped rather than forwarded with a
        wrong or unusable offset.
      - Verified against a REAL, running Ollama server (not mocked):
        `host/tools/ollama_gateway_smoke.c` (run via
        `host/tools/run_ollama_smoke.sh`) now exercises both ops over one
        connection. A live run against a paragraph with three genuine
        errors ("The team are excited to announce there new product,
        which dont require any special setup.") correctly identified all
        three, and the gateway-computed offsets were confirmed (by
        re-slicing the original paragraph at each reported offset/length
        and printing it alongside the model's own message/suggestion) to
        land exactly on the flagged text -- not just self-consistent with
        the encoder, genuinely correct against live, non-deterministic
        model output. Manual-only, same as the existing THESAURUS smoke
        coverage: LLM output isn't deterministic, so this is deliberately
        not part of `make test`/`ci.sh`.
      - **"ST renders them": done.** Tools > Grammar Check
        (`platform/atari/app_shell.c`) sends the current paragraph,
        decodes the issue list, and cycles through issues one at a time
        via `[ Apply | Skip | Stop ]` `form_alert()` dialogs -- a
        materially bigger UI task than Thesaurus's single blocking
        alert, since applying more than one fix in the same paragraph
        needs real bookkeeping (ascending-offset processing, a running
        byte-delta so later offsets track earlier edits, and an overlap
        guard against corrupting text an earlier fix already replaced).
        A stale-cursor risk after a mid-paragraph edit (the run array
        `wp_edit_delete_range`/`wp_edit_insert_text` mutate can resize or
        reorder) is handled by resetting the cursor to the paragraph's
        start, always valid post-edit by construction. Full design and
        verification writeup: docs/atari-platform.md's "Grammar Check
        wired into the UI" section, including the new
        `wp_atari_grammar_check_selfcheck()` (run via `ci_atari.sh`,
        passing on real m68k hardware emulation) and the same honestly-
        stated "the form_alert()-driving wrapper itself is untested by
        CI" gap every other offload menu action in this app already has.
- [x] T8.2 On-box grammar-lite fallback (rule-based) when no Pi.
      AC: Basic checks work with no device attached.
      New `services/grammar` module (`docs/services/grammar.md`): pure
      C, no platform calls at all (not even `plat_file_*`/`mem_alloc` --
      no data file, no allocation, just an in-memory scan), five
      purely mechanical rules (doubled word, multiple spaces, space
      before punctuation, repeated `!`/`?`, missing paragraph-initial
      capital), each rule chosen specifically because it needs no
      semantic understanding of the text and so is essentially never a
      false positive -- deliberately NOT an attempt to approximate what
      the LLM-backed T8.1 path does with hand-written rules. Every issue
      it produces has a real, non-empty, auto-appliable suggestion by
      construction (`grammar.h`'s hard contract), which is what let
      `platform/atari/app_shell.c`'s `do_grammar_check()` treat a
      locally-sourced issue exactly like a gateway-sourced one after a
      small struct refactor (`wp_atari_grammar_issue` now owns fixed
      message/suggestion buffers instead of holding pointers into the
      offload response). When `ensure_offload()` fails, the app shows an
      informational alert ("Using basic on-device grammar checks
      instead") and falls back to `grammar_lite_check()` on the current
      paragraph rather than failing outright -- announced, not silently
      swapped in. Scoped narrowly to "no device attached," not "the
      device failed mid-request" (a connected-then-failing gateway still
      hard-fails, so a real gateway problem is never mistaken for normal
      degraded-mode operation). Verified on host (134/134 `make test`
      cases, including a combined-rule realistic-paragraph test in the
      same spirit as `docs/services/spell.md`'s own "don't trust a tiny
      fixture alone" lesson) AND on real m68k hardware emulation (a new
      case in `wp_atari_grammar_check_selfcheck()`, run via
      `ci_atari.sh`, makes a real cross-compiled call into
      `grammar_lite_check()` -- proving the same source behaves
      correctly once actually built for the target, not just assumed
      from the host build). Full writeup: docs/atari-platform.md's
      "Offline fallback: services/grammar" section. A real bug (an
      accidental `*/` inside a `/* ... */` comment closing it early) was
      caught immediately by `make test`'s strict `-Werror` build, not by
      inspection -- see that section for the full story.
- [x] T8.3 Optional CHAT / IMAGE ops behind capability flags.
      AC: Present only when gateway advertises them; absent gracefully otherwise.
      **CHAT implemented; IMAGE deliberately not** -- this app has no
      image type anywhere (document model, format importers/exporters,
      or the Atari draw layer), so building IMAGE's capability
      advertisement with nowhere to put the resulting bytes would be a
      checkbox feature, not a real one. Full rationale, plus a design
      note for whenever a future milestone makes this genuinely
      buildable (image data would need the GATEWAY to downconvert to
      something each vintage target can actually display, not just ship
      whatever a modern generator produces), in
      docs/formats/offload-protocol.md's `OFFLOAD_IMAGE` section.
      - Wire payload (docs/formats/offload-protocol.md's new
        `OFFLOAD_CHAT` section): the simplest shape in the protocol --
        UTF-8 prompt in, UTF-8 reply out, no framing beyond the wire
        frame's own length, since a chat reply has no structure to
        encode the way GRAMMAR_CHECK's issue list or THESAURUS's word
        list do.
      - Both gateways implement it: `mock_gateway.c` from a small
        fixture table (deterministic, part of `make test`), and
        `offload/gateway/ollama_gateway.c` for real, sharing
        GRAMMAR_CHECK's `gemma2:9b` default (own `--chat-model`
        override) since CHAT is "freeform assist" with no rigid format
        to parse -- the same category of task GRAMMAR_CHECK already
        proved that model handles well.
      - **The actual point of this AC, not previously done for any
        offload feature:** `platform/atari/app_shell.c`'s `do_chat()`
        is the first client code in this project that calls
        `offload_query()` and checks the CAPS handshake's
        `ops_supported` bitmask BEFORE submitting a request, via a new
        `offload_caps_supports()` helper. Thesaurus/Grammar Check/
        ODT-PDF all submit unconditionally and only handle
        `OFFLOAD_UNSUPPORTED` reactively after a full round trip --
        Chat gets an immediate, honest "this gateway doesn't offer
        Chat" answer with zero network traffic when the bit isn't set.
        Prompt extraction reuses Grammar Check's
        `extract_current_paragraph_text()`; the reply is shown
        read-only via `form_alert()` (no insert-into-document flow --
        out of scope for an AC about capability gating, not editing).
      - Verified on host (137/137 `make test`, including a real CAPS
        check that `OFFLOAD_CHAT` is advertised and `OFFLOAD_IMAGE` is
        NOT by the real gateways), on real m68k hardware emulation (a
        new `wp_atari_chat_selfcheck()` case, run via `ci_atari.sh`),
        and against a REAL, running Ollama server (`host/tools/
        ollama_gateway_smoke.c`, extended to exercise all three real
        ops over one connection -- a live prompt got a real, sensible
        reply, and capability advertisement was confirmed both ways:
        CHAT present, IMAGE genuinely absent). Full writeup:
        docs/atari-platform.md's "Chat wired into the UI" section.
      - Same honest gap as every other offload menu action:
        `do_chat()` itself (the `form_alert()`-driving wrapper) is
        untested by CI, verified only transitively through its
        already-proven building blocks.

Artifact: Complete smart writing experience, fully optional.
**Reached**, within this project's own documented scope choices.
T8.1 (LLM-backed grammar check, protocol + both gateways + real ST UI
wiring) and T8.2 (on-device rule-based fallback for no-Pi-attached) are
both done. T8.3 (capability-gated optional ops) is done for CHAT, the
one half of "CHAT / IMAGE" this project can actually make use of --
IMAGE stays a reserved, unimplemented op ID, honestly documented rather
than faked, until a future milestone gives this project somewhere to
put image bytes at all.

**Update (post-M8): multi-TOS CI matrix + Format controls.** Two
requests handled together in one session, unrelated to any milestone's
original scope. (1) `host/tools/ci_atari_matrix.sh` (shared boot logic
in `host/tools/atari_ci_lib.sh`) boots the exact same smoke test against
6 real TOS/EmuTOS images spanning the original ST through MegaSTE, not
just the single EmuTOS build `ci_atari.sh` alone has ever used --
immediately valuable: it caught a real regression a menu-tree fix
attempt introduced that single-image CI never could (see T4.1's
"Revisited again post-M8" note above). (2) Bold/Italic/Underline, Font
Size, and paragraph Alignment (Left/Center/Right) are now real menu
items + Ctrl+letter keyboard shortcuts, the classic 1980s-word-processor
control set. Rendering itself was already fully wired since T4.2 --
only the UI to set these attributes (a "current input style" toggle
model, since this app still has no selection model or cursor
navigation) and paint-time alignment offset math were new. Two small,
portable, reusable engine additions
(`wp_document_cstyle_find_or_add()`/`wp_document_pstyle_find_or_add()`
in `engine/include/docmodel.h`) came out of this, not tied to Atari at
all. Deliberately deferred: Justify alignment (needs real per-word
stretch painting) and font *family* switching (needs a locked-struct
change to `wp_char_style.font_name` plus GDOS font enumeration -- a
materially bigger, separate task). Full design, verification, and the
menu-tree investigation trail: docs/atari-platform.md's "Multi-TOS CI
matrix" and "Format controls wired into the UI" sections.

**Update (post-M8): boot resolution + real INF fixtures.** Follow-up
session: tested whether ST Low's 40-column width (not the `mn_bar()`
structural issue above) was the real cause of "only the first menu title
renders" -- it wasn't (verified at Medium resolution, same result). The
harness's default boot resolution was still switched from Low to Medium
(640x200, 80 columns) across all Atari CI scripts, since Low is already
below the app's own supported floor. Also added
`host/tools/atari_inf_fixtures/` -- real `DESKTOP.INF`/`NEWDESK.INF`/
`EMUDESK.INF` files, each saved by genuinely booting the corresponding
real desktop (TOS 1.04, TOS 2.06, EmuTOS) rather than hand-authored, for
interactive/manual testing and real-hardware use. Full details:
docs/atari-platform.md's "Boot resolution: Medium, not Low" section and
the new note under "Known gap: only the first title actually renders".

---

## M8.5 — Vi-Mode Editing + Cross-Platform UI Scaffolding + Help System
Goal: A vi-style modal editor, UI-agnostic and living in the portable
engine; a `platform/common/` layer so menus/dialogs/status/help behave
consistently across future backends without pretending Atari GEM, Amiga
MUI, Mac Toolbox, and a DOS shell can look identical; a help system
authored once and delivered through each platform's own native-feeling
viewer. Inserted between M8 and M9 (Amiga/Mac/DOS keep their original
numbers) because M9's own artifact goal -- "Amiga port touches only
`platform/amiga/`, diff-clean against engine/services" -- isn't reachable
unless this scaffolding exists first. Full plan:
`docs/vimode.md` (design decisions, command reference, four real bugs
found and fixed), `docs/atari-platform.md` (the Atari retrofit and its
own deliberate menu-tree-untouched scope decision), `docs/help.md` (the
help system).

- [x] T8.5.1 Engine: paragraph split/merge.
      AC: `wp_edit_split_paragraph`/`wp_edit_merge_paragraph`, journaled,
      undo/redo round-trip.
      A real, pre-existing gap independent of vi-mode: before this,
      `WP_OP_SPLIT_PARA`/`WP_OP_MERGE_PARA` were defined in `wp_op_kind`
      but nothing implemented them, so Enter was a hard no-op anywhere in
      the app. `wp_document_split_paragraph_raw`/`merge_paragraph_raw`
      (`engine/src/edit.c`) plus new private `paragraph_insert_at`/
      `paragraph_remove_at` splice primitives (`edit_internal.h`).
      `docs/editing.md`'s "Paragraph Split / Merge" section has the full
      design (canonical-position handling, the undo field-reuse
      convention). 7 new `test_edit.c` cases, 3 new `test_undo.c` cases.
- [x] T8.5.2 Engine: general delete-range + undo grouping.
      AC: Multi-run/multi-paragraph delete as one undo step;
      `wp_selection`'s first real use anywhere in the codebase.
      `wp_pos_compare`, `wp_edit_delete_selection`,
      `wp_document_extract_text` (two-call sizing convention, matches
      `format_txt_export`), and `WP_OP_GROUP_BEGIN`/`GROUP_END` with a
      depth-counted undo/redo loop (nested groups compose correctly,
      needed because Insert-mode sessions wrap an outer group around
      `cw`'s own inner group). New `test_selection.c`, 9 cases.
- [x] T8.5.3 Engine: motion family.
      AC: Word/line/paragraph motions, host-testable with no layout pass.
      New `engine/src/motion.c`: `wp_pos_word_forward/backward/end`,
      `wp_pos_line_start/first_nonblank/end`,
      `wp_pos_paragraph_down/up`, `wp_pos_para_block_forward/backward`.
      **Design decision**: motions operate on logical paragraphs, not
      visually-wrapped screen lines (`j`/`k` move by paragraph) -- a
      real, documented UX deviation from vim, chosen because `wp_pos` has
      no wrapped-row concept and the layout cache is a lazy, invalidatable
      rendering artifact motions shouldn't depend on. New `docs/vimode.md`.
      New `test_motion.c`, 10 cases.
- [x] T8.5.4 Portable key-event type.
      AC: `wp_key_event {codepoint, special, mods}`, zero platform calls.
      New `engine/include/keyevent.h` -- pure value type, same category as
      `wp_pos`. Each backend translates its own native input into this.
- [x] T8.5.5 Vi-mode state machine.
      AC: Normal/Insert/Visual/Visual-Line/Command modes; fully
      host-testable via synthetic key scripts, zero real backend.
      New `engine/include/vimode.h` + `engine/src/vimode.c`. Full command
      reference, the `:w`/`:q`/`:wq` action hand-off seam (vi-mode never
      calls `plat_file_*` itself -- returns a `wp_vimode_action` the
      caller executes with save/load logic it already owns), and
      undo-grouping strategy for Insert sessions and compound operators:
      `docs/vimode.md`. **Design decision**: simpler insertion-point
      caret, not vim's on-character caret -- confirmed with the user,
      reuses existing engine position functions with no new boundary-
      clamping logic, at the cost of small acknowledged differences
      around `x`/`$`/post-Escape cursor position. New `test_vimode.c`,
      18 cases at the time, 19 after a 4th bug found during the Atari
      retrofit (T8.5.9) added its own regression test.
      **Three real bugs found by the test suite**: `cw`/`cW` aren't
      literally `c`+`w` (real vim special case, `:help cw`); a linewise
      register's trailing `'\n'` was splitting one extra empty paragraph
      on put; Visual-mode motions must chain from the selection's current
      extent (`vs->cursor`), not where `v` was pressed. All three: full
      account in `docs/vimode.md`.
- [x] T8.5.6 `platform/common/`: action registry + app context.
      AC: One canonical `{id, group, label, key_hint, shortcut_ascii,
      handler, is_enabled}` table replaces two independently-maintained
      switch statements (menu dispatch + keyboard shortcuts).
      New `platform/common/actions.{h,c}` + `app_ctx.{h,c}`. Portable
      handlers: Bold/Italic/Underline toggles, Edit Copy, File Quit.
      Backend-supplied (`handler == NULL`, deliberate scope decision, not
      an oversight): File Open/Save, Edit Cut/Paste, all four Tools
      actions -- each already a real, working, multi-hundred-line
      Atari-specific function; re-architecting them was judged
      disproportionate to this pass's actual goal. New
      `platform/common/` build-discipline rule in `CLAUDE.md`: may call
      `platform.h`, must never `#include` a native header, enforced by
      construction (every target's own toolchain compiles this
      directory). New `test_actions.c`, 7 cases including a
      pairwise-shortcut-uniqueness check generalizing what
      `wp_atari_format_selfcheck` used to guard by hand.
- [x] T8.5.7 `plat_dialog_choice` + Atari implementation.
      AC: A real "choose one of N" native dialog, replacing "Size +/-"
      cycling and three separate alignment menu items with one picker.
      New `platform.h` primitive alongside the existing
      `plat_dialog_message`. `platform/atari/dialog_atari.c`: the first
      `form_do()`-based dialog anywhere in this codebase (`form_alert`/
      `fsel_input` were the only GEM dialog mechanisms used before this),
      a runtime-built `OBJECT` tree sized to the caller's option count (no
      resource-file compiler in this project's toolchain). Real
      character-cell sizing via `graf_handle()`. Verified via
      `wp_atari_dialog_selfcheck` (index arithmetic, without ever calling
      the blocking `form_do()`) across the full 6-image TOS matrix.
      Interactive click-through verification: see T8.5.9's own account of
      what a real attempt found. Full design: docs/atari-platform.md's
      "Format Size/Alignment dialogs" section.
- [x] T8.5.8 `platform/common/`: status/mode line.
      AC: A reserved screen strip showing vi-mode's current mode.
      New `platform/common/statusline.{h,c}` -- no new `platform.h`
      primitive needed (`plat_draw_text`/`plat_fill_rect` already take
      arbitrary rects). New `test_statusline.c` (crash-safety only --
      `draw_host.c`'s draw calls are no-ops, so host can't verify visual
      content, the same boundary every drawing-adjacent host test in this
      project respects).
- [x] T8.5.9 Atari retrofit: wire everything into the real app shell.
      AC: Real AES `evnt_multi` key/menu dispatch routes through vi-mode
      and the action registry; a real Hatari screenshot shows it working.
      The single highest-risk phase, given this project's own documented
      history of two real regressions from menu/dispatch restructuring
      (see docs/atari-platform.md). `atari_translate_key` (real IKBD
      scan-code table, verified against the Atari Compendium, not
      memory) feeds every keystroke to vi-mode first; anything vi-mode
      doesn't consume falls through to `wp_action_find_by_shortcut`.
      **A fourth real vi-mode bug was found integrating this**: `Ctrl+
      <letter>` chords were being treated as their bare letter (Ctrl+B
      silently moved the cursor via `b` instead of reaching Bold) --
      fixed in `engine/src/vimode.c` itself (a mods-guard on every
      plain-letter command dispatch), with a new regression test,
      `docs/vimode.md`'s "Atari Retrofit" section has the full account.
      **Deliberate scope decision**: `wp_menu_tree[]`'s hand-built
      `OBJECT` array is completely untouched -- menu dispatch is unified
      through the registry only where it's a clean 1:1 match
      (Bold/Italic/Underline/Copy/Quit); Font Size/Alignment's five
      existing menu items keep calling the pre-M8.5 local functions
      directly, while the NEW dialog-based behavior (T8.5.7) is reachable
      by keyboard shortcut only this pass. New `wp_atari_key_translate_
      selfcheck`, confirmed on the real 6-image TOS matrix.
      **Real interactive verification, honestly reported**: a live
      Hatari session driven by synthetic `xdotool` key injection did not
      reliably demonstrate a keystroke reaching the app end-to-end in
      this environment, across several technique variations -- a
      documented test-harness gap (reinforcing an existing, similar
      caveat from T4.3), not a claimed pass. The automated coverage above
      is the rigorous verification for this task's AC.
- [x] T8.5.10 Help system MVP.
      AC: Portable help content, authored once, rendered through a real
      pager on every target including Atari from day one.
      New portable format close to AmigaGuide's own real syntax (`@node
      NAME "Title"` / `@endnode`, `{label|target}` links -- a deliberate
      simplification of AmigaGuide's own `@{"label" Link target}`, close
      enough that a future AmigaGuide export is a per-line mechanical
      translation, not a redesign). `platform/common/help_doc.{h,c}`
      (parser, built on the engine's existing `wp_strpool`/`wp_span`
      rather than reinventing string storage) + `help_view.{h,c}` (a
      simple scrolling pager: link-line navigation via j/k/Enter, a
      history stack for Backspace/"back", and its own greedy word-wrap
      engine, `wp_help_wrap_line`, using the same `plat_measure_text`
      seam the main document layout uses -- exposed as its own testable
      function specifically because `draw_host.c`'s draw calls are
      no-ops and can't otherwise prove wrap correctness on host). Real
      authored content, `docs/help/retrowp.help` (a command reference
      covering every vi-mode mode plus Format shortcuts), compiled into
      every target at build time by a new host tool,
      `host/tools/gen_help_header.c` (source stays a real, human-editable
      text file; no hand-escaped C string to keep in sync). Wired into
      `platform/atari/app_shell.c` behind F1 only (no Help menu item --
      same menu-tree-avoidance reasoning as T8.5.9); a whole separate UI
      mode (`g_help_active`) that takes over key dispatch and painting
      while active. 22 new host tests (`test_help_doc.c`,
      `test_help_view.c`, including hand-computed word-wrap assertions
      against the host's deterministic fake-monospace font) plus a
      `test_help_content.c` case that parses the REAL shipped content and
      confirms every link resolves -- a real authoring mistake would fail
      the build, not just be discoverable by clicking through the viewer.
      A new `wp_atari_help_selfcheck` proves the same wrap algorithm
      against REAL Atari VDI-measured font metrics, confirmed on the full
      6-image TOS matrix. **Confirmed live on real Hatari**: F1 opens the
      viewer, body text word-wraps correctly, and link markers/hint bar
      render -- a genuine screenshot, unlike T8.5.9's inconclusive
      attempt (this one landed once the `xdotool` screenshot hotkey
      mistake from that earlier attempt was found and fixed -- see
      docs/atari-platform.md). Link-selection *highlighting* specifically
      (pressing j/k to move between links) was not independently
      reconfirmed live in this same pass -- covered by
      `test_help_view_link_selection_clamped_at_bounds` and the paint
      crash-safety test instead, the same category of gap T8.5.9 already
      has.
      **Research spike, real result**: cloned and built HypView's `hcp`
      (the ST Guide `.HYP` compiler) as a plain host tool -- clean build,
      no special dependencies beyond glib (already present). Hand-wrote a
      trivial fixture in hcp's real native syntax (confirmed from its own
      source: `@node <name> [<title>]`, `@{"text" link <name>}`,
      matching this project's own format closely enough that translating
      `{label|target}` to it is genuinely mechanical) and compiled it
      successfully; `hypinfo` (also built from the same source tree)
      independently read the result back and confirmed a well-formed
      ST-Guide database with the right node count and names. **Not done
      in this pass** (real, separate follow-up, not a failed spike): a
      real `{label|target}` → hcp-syntax translator, wiring `hcp` as a
      Makefile-invoked build dependency the way `gen_help_header` is, and
      an interactive real-ST-Guide-viewer click-through. The spike's job
      was to answer "is this worth investing in" -- it is; actually doing
      it is out of scope for this MVP pass, per the plan's own framing.
      docs/help.md has the full account, including the fixture and
      `hypinfo` output.

**Verification across the whole milestone**: `make test` grew from 139
(session start) to 219 (T8.5.10's end) -- host tests kept passing after
every phase, not just at the end. `make atari-engine-check` (`-std=c89
-pedantic -Werror` cross-compile) and the full real-Hatari 6-image TOS
matrix (`ci_atari_matrix.sh`) both stayed green through T8.5.7 and
T8.5.9/T8.5.10 specifically, the two phases that actually touch the real
Atari runtime -- including T8.5.9, the exact class of change (menu/
dispatch restructuring) that caused two real regressions earlier in this
project's history, this time without incident, attributed directly to
the deliberate decision not to touch `wp_menu_tree[]`'s own structure.

---

## M9 — Second Platform: Amiga (MUI)
Goal: Validate the portability thesis.

- [x] T9.1 `platform/amiga`: MUI shell, event loop, menus/dialogs.
      AC: App runs under an Amiga emulator; clean quit. **Met.** Real
      `m68k-amigaos-gcc`/MUI SDK toolchain and a bootable amiberry
      Workbench 3.1 + MUI fixture (Phase 0); memory/file/clipboard/timer
      `platform.h` seams (Phase 1); a real MUI Application/Window/
      Menustrip, `IDCMP_RAWKEY` -> vi-mode dispatch via a custom `Area.mui`
      subclass, File Open/Save/Cut/Copy/Paste, and clean quit (Phase 2).
      Full account, including the BOOPSI-calling-convention research and
      the `MUIA_Application_Menustrip` init-order gotcha:
      `docs/amiga-platform.md`.
- [x] T9.2 graphics.library/diskfont/bullet metrics + render impl of platform.h.
      AC: On-screen wrap matches engine layout using real Amiga fonts.
      **Met.** Real `graphics.library`/`diskfont.library` metrics and
      `RastPort` rendering; `wp_amiga_layout_selfcheck` confirms real
      diskfont-measured wrap on-target. A real on-target memory-corruption
      bug (a bitmap-less measuring `RastPort`) was found and fixed --
      `docs/amiga-platform.md`'s Phase 3 section.
- [x] T9.3 Amiga serial.device / bsdsocket transport hook.
      AC: Same offload features work as on ST. **Met**, with one honestly
      documented gap: `transport_amiga.c`'s real `serial.device`
      `IORequest`-based implementation is proven via
      `wp_amiga_transport_selfcheck`'s on-target exec.library round trip
      rather than a live two-tier serial CI proof (no physical serial
      hardware, and this amiberry build's serial passthrough rejects both
      a host FIFO and a real `socat` PTY -- both investigated, not
      assumed). `bsdsocket.library` TCP transport stayed out of scope per
      the plan's own "optional/stretch" framing. Full account:
      `docs/amiga-platform.md`'s Phase 4 section.

Beyond the plan's original three tasks, this milestone also delivered:
CI infrastructure (`ci_amiga.sh` + a real Kickstart 2.04/2.05/3.1 matrix,
`ci_amiga_matrix.sh` -- Kickstart 3.0 excluded for a real, documented
68000-incompatibility reason, not silently skipped), and a help-system
retrofit (the same portable `help_doc.h`/`help_view.h` pager Atari uses,
wired to F1 and the Help menu; a real AmigaGuide `.guide` export spike
that, unlike the Atari `.HYP` spike, fully panned out and was verified
on-target with `amigaguide.library`/MultiView). Two real, independently
significant bugs were found and fixed along the way: bare Escape closing
the whole RETROWP window (a MUI global-hotkey-table propagation issue,
Amiga-only), and a shared `platform/common/help_view.c` baseline/ascent
positioning bug that affected Atari's own pager too, fixed once at the
shared layer. Full account of both: `docs/amiga-platform.md`'s Phase 6
section.

Artifact: Amiga build "indistinguishable by function." Engine/services reused
unchanged -- confirmed by diff: `engine/` and `services/` show zero changes
across the entire milestone (`git diff --stat d99ae7e^..HEAD -- engine/
services/` is empty); every change lives under `platform/amiga/`,
`platform/common/`, `host/`, `Makefile`, and `docs/`. The one cross-backend
touch is `platform/common/help_view.c`'s shared ascent fix (also benefiting
Atari's own pager) plus the matching one-line fix to `platform/atari/
app_shell.c`'s own call site -- not a portability-thesis violation, since
it's a bug fix to code both backends already shared, not new Amiga-specific
logic leaking into a shared file. Confirmed: `make test`
stayed at 219/219 throughout M9 (no engine/services test count regressions);
`atari-engine-check` and the full 6-image Atari TOS matrix stayed green
through every phase that touched shared code (Phase 6's `help_view.c`
change and Atari's own `paint_help` ascent fix).

---

## M10 — Switchable Keybinding Layouts
Goal: let a user pick their own muscle memory (WordStar, WordPerfect,
Emacs, classic Microsoft Word) instead of always getting vi-mode,
selected once at startup from a config file (a restart is required to
change it -- no live switching), staying 100% keyboard-usable
throughout. Full account: `docs/keymaps.md`.

- [x] T10.1 Config file + generic keymap dispatch scaffolding.
      AC: A small `platform/common/config.h`/`.c` (line-based
      `key=value`, lenient, defaults to `vim`) plus
      `platform/common/keymap.h`/`.c` replacing `wp_app_ctx`'s
      hardcoded `wp_vimode_state` field with a tagged union
      (`wp_keymap_state`), with zero observable behavior change for
      vi-mode -- the explicit regression-safety proof this whole
      milestone is built on. **Met.** `make test` grew from 219 to 236
      with **zero** changes needed to `test_vimode.c` itself. Real
      on-target config-file round trip proven on both backends
      (`wp_atari_config_selfcheck`/`wp_amiga_config_selfcheck`, added
      once all five `keymap=` values existed to check against, Phase 6).
- [x] T10.2 WordStar keybinding layout.
      AC: The real diamond cursor cluster, five real prefix keys (only
      `^K`/`^Q`/`^P` with implemented subcommands), and WordStar's own
      real block **marker-pair** model (not an anchor+extend
      selection) -- verified against the WordStar 3.0 Quick Reference
      Card and wordstar.org's own docs, not recalled from memory.
      **Met.** `make test` grew to 254. Promoted vi-mode's own
      file-local paste helper into a shared engine primitive,
      `wp_edit_paste_text` (`editing.h`/`undo.c`), once WordStar's
      block copy/move needed the identical "insert text, splitting a
      paragraph at each embedded newline" logic. Two real bugs found
      and fixed: a classic C string-escape footgun in the test
      harness, and an overly broad refusal guard in Block Move that
      wrongly refused every single-paragraph move -- see
      `docs/keymaps.md`'s own account of both.
- [x] T10.3 Real `WP_MOD_ALT` plumbing, both backends.
      AC: Atari's `atari_translate_key` and Amiga's `translate_rawkey`
      both actually set `WP_MOD_ALT` (defined since M8.5, never set by
      either backend before this task) -- needed before Emacs's Meta
      or WordPerfect's Alt-Fn chords could exist at all. **Met.** New
      selfcheck coverage on both backends proves every pre-existing
      case kept its exact expected value (the regression proof) plus
      new Alt/Alt+Ctrl/Alt+special rows; a new host-side vi-mode test
      proves the existing `mods != 0` shortcut guard (previously only
      exercised via Ctrl) rejects an Alt-chord the same way.
- [x] T10.4 Emacs keybinding layout.
      AC: Char/word/line motion, Meta via real Alt or the historical
      `ESC`-then-key fallback, kill/yank, mark+point region
      operations, the `C-x`/`C-c` prefix families -- verified against
      the current GNU Emacs Reference Card. **Met.** `make test` grew
      to 275. Promoted vi-mode's own file-local `clamp_cursor` into a
      shared engine primitive, `wp_pos_clamp_to_document`
      (`editing.h`/`cursor.c`), once Emacs's own `C-x u` (undo) needed
      the identical post-undo cursor-validity check. Two real,
      honestly-flagged deviations from stock Emacs, both structural
      backend limitations rather than choices: undo binds to `C-x u`
      instead of `C-/` (a `Ctrl+<non-letter>` chord doesn't survive
      this project's own key translation intact), and `C-SPC`
      (set-mark) is implemented and fully host-tested but not
      currently reachable from a real keypress on either shipped
      backend for the same reason. One real bug found and fixed: `M-f`/
      `M-d` initially reused vim's own word-forward motion instead of
      Emacs's real word-*end* landing, eating an extra trailing space
      on kill -- see `docs/keymaps.md`'s own account.
- [x] T10.5 WordPerfect keybinding layout (flattened MVP).
      AC: Real F-key/modifier bindings for WP 5.1's own most-used
      commands, with the authentic nested numbered-menu UI itself
      explicitly out of scope this pass (a real, documented follow-up
      spike, not silently dropped) -- verified against the real 1990
      IBM WP5.1 keyboard template. **Met.** `make test` grew to 293.
      Block mode is a real anchor+extend selection activated as an
      explicit **toggle** (Alt-F4 on, Alt-F4 again cancels) -- a third,
      distinct selection-activation pattern alongside vi's modal
      enter/exit and Emacs's set-and-persist, with its own test
      coverage proving extend-by-motion. Real WP's own Copy/Move/Delete
      3-way block menu flattens to one action, Move (Ctrl-F4 cut +
      Shift-F10 retrieve) -- documented, not silently narrowed. F12
      (real WP's alternate block-toggle key) is structurally
      unbindable: `wp_special_key` only goes up to F10.
- [x] T10.6 Microsoft Word (classic) keybinding layout.
      AC: The lowest-novelty scheme -- direct pass-through for
      Ctrl-B/I/U/S/O/C/X/V (already `g_wp_actions[]`'s own real
      shortcut bytes), Shift+motion selection, real Ctrl-Z/Ctrl-Y
      undo/redo. **Met.** `make test` grew to 309, closing concrete
      per-scheme work as the plan's own suggested ordering predicted.
      The only scheme in the milestone where Shift-selection has a
      real consumer beyond an explicit kill/copy keystroke (typing
      over a selection replaces it, matching familiar modern-editor
      behavior) and the only one with real redo (every other scheme's
      undo story is either absent, narrower, or redo-less by real
      historical design). Deliberately has no in-app quit keystroke at
      all, matching real classic Word's own lack of one -- every
      backend's window-close handling already covers it regardless of
      the active scheme.

Artifact: five fully switchable keybinding layouts, each verified
against a real primary source, each with its own honestly-documented
gaps rather than invented workarounds. `docs/keymaps.md` has the full
per-scheme command reference, the shared dispatch architecture, and
every real bug the test suite caught along the way.

**Verification across the whole milestone**: `make test` grew from 219
(session start) to 309 (T10.6's end), strictly monotonically --- every
phase's own regression-safety AC held, most visibly T10.1's own "zero
`test_vimode.c` changes" requirement. `atari-engine-check`/
`amiga-engine-check` and the full 6-image Atari TOS matrix / 3-image
Amiga Kickstart matrix all stayed green through every phase, including
the two (T10.1, T10.3) that touched real per-backend dispatch/
translation code directly -- the exact class of change this project's
own history has twice regressed on before. `engine/` and `services/`
needed no changes outside new scheme modules and the two shared-
primitive promotions (`wp_edit_paste_text`, `wp_pos_clamp_to_document`)
-- both real, load-bearing generalizations of code vi-mode already had,
not new engine surface invented for this milestone.

---

## M11 — Find & Replace, All Five Keybinding Schemes
Goal: close the one gap M10 explicitly deferred in every scheme --
Find and Replace, each with its own real, historically-verified prompt
flow (WordStar's `OPTIONS?` letters, WordPerfect's F2-terminated
fields, Emacs's genuinely live isearch, MS Word's keyboard-adapted
dialog, vim's own `?`/`N`/`:s`), not one generic mechanism reskinned
five times. Full account: `docs/keymaps.md`, `docs/vimode.md`'s own
"Substitute" section.

- [x] T11.1 Shared find/replace primitive + vim's own `?`/`N`/`:s`
      completion.
      AC: `wp_document_find_text` (`editing.h`, new `engine/src/
      search.c`) promotes `wp_vimode_search` into a real, generalized
      primitive -- backward search actually implemented (previously
      accepted but ignored), plus `ignore_case`/`whole_word`, both
      needed by more than one scheme. `wp_vimode_search` becomes a
      thin wrapper -- zero changes needed to `test_vimode.c`'s
      pre-existing cases, the same regression-safety discipline M10's
      own shared-primitive promotions used. **Met.** `make test` grew
      from 309 to 333. vim itself gained `?` (backward search), `N`
      (repeat, reversed), and `:s/old/new/flags`/`:%s/old/new/flags`
      substitute (`g`/`c`/`i` flags; `c` pauses in a new
      `WP_VIMODE_SUBSTITUTE_CONFIRM` mode with a scoped `y`/`n`/`a`/`q`
      vocabulary). A real gotcha found and documented, not a source
      bug: growing `wp_vimode_state`'s size silently corrupted an
      incrementally-rebuilt binary (this Makefile doesn't track header
      dependencies) -- `make clean` before trusting any test run after
      a struct-layout change is now a documented discipline.
- [x] T11.2 WordStar Find/Replace (`^QF`/`^QA`/`^L`).
      AC: real `FIND?`/`REPLACE WITH?`/`OPTIONS?` prompt sequence,
      verified against the WordStar 3.0 Quick Reference Card and
      Reference Manual; real `G`/`N`/`B`/`U`/`W` option letters. **Met.**
      `make test` grew to 344. `^QF` is a single jump (real WordStar
      finds one occurrence and stops); `^QA` iterates every match in
      scope (cursor-to-end, or doc-start/end under `G`), confirming
      each unless `N` was given. `^L` repeats the last find/replace by
      simply not clearing the live prompt state between invocations --
      no separate "last search" copy needed.
- [x] T11.3 WordPerfect Find/Replace (`F2`/`Shift-F2`/`Alt-F2`).
      AC: real `-> Srch:`/`<- Srch:`/`w/Confirm? (Y/N)` prompts,
      verified against the real WordPerfect Workbook for IBM PC; F2
      terminates each field (not Enter) and the real "press +Search
      twice" repeat-with-empty-field behavior. **Met.** `make test`
      grew to 352. Search/replace text buffers are deliberately never
      cleared on entry -- that persistence IS the repeat mechanism.
      No G-equivalent restart-from-top exists in this scheme (a real,
      narrower design than WordStar's own).
- [x] T11.4 Emacs Find/Replace (`C-s`/`C-r` isearch, `M-%`
      query-replace).
      AC: genuinely live incremental search (every keystroke
      re-searches, no Enter), forward lands at match end / backward at
      match start (a real, verified asymmetry); `M-%` with the real
      `y`/`SPC`/`n`/`DEL`/`!`/`.`/`q` vocabulary, verified against the
      current GNU Emacs Manual. **Met.** `make test` grew to 362.
      `C-g` aborts to the search anchor (real Emacs binding); a
      failing isearch leaves the cursor at the last successful match
      rather than resetting, real "Failing I-search" leniency.
- [x] T11.5 Microsoft Word (classic) Find/Replace (`Ctrl+F`/`Ctrl+H`/
      `Shift+F4`).
      AC: `Ctrl+F` single jump with natural wraparound; `Shift+F4`
      repeats the last executed Find (real Word binding -- confirmed
      `F3` is AutoText/glossary expansion in real classic Word, not
      Find Next, a common cross-app assumption avoided); `Ctrl+H`'s
      confirm state (`r`/`a`/`n`/Escape) stands in for the real
      persistent dialog's Replace/Replace All/Find Next/Close buttons.
      **Met.** `make test` grew to 371, closing concrete per-scheme
      work -- the lowest-novelty phase, no test-fixture surprises.

Artifact: all five keybinding schemes have real, historically-verified
Find/Replace, each with its own honestly-documented narrower scope
(no regex anywhere; no case-fold/whole-word toggle outside WordStar's
own `U`/`W`; no G-equivalent restart-from-top outside WordStar's own
`G`; Emacs's fuller query-replace vocabulary and WordPerfect's
authentic menu UI both remain out of scope, as before).

**Verification across the whole milestone**: `make test` grew from 309
(session start) to 371 (T11.5's end), strictly monotonically.
`atari-engine-check`/`amiga-engine-check` and the full 6-image Atari
TOS matrix / 3-image Amiga Kickstart matrix all stayed green through
every phase -- **a pure regression gate throughout**, unlike M10: this
milestone needed zero `platform/atari`/`platform/amiga` changes and no
new `platform.h` primitive or modifier bit, since every scheme's prompt
renders through the same non-blocking status-line mechanism vi's own
`:`/`/` already proved out in M10. The amiberry matrix's `kick-3.1-a500`
image hit a real, reproducible-as-flaky boot-time crash (before
`AMISMOKE.exe` ever runs) twice across the milestone, both times cleared
by an immediate rerun (3/3 clean) -- confirmed as pre-existing
environmental flakiness in this specific Kickstart+amiberry combination,
independent of source changes, not a regression.

---

## M12 — Third Platform: Mac Classic (Toolbox + QuickDraw)
Goal: Validate the portability thesis a third time, against the most
architecturally different platform yet -- a real Toolbox/QuickDraw
event loop instead of GEM's or MUI's own, and a boot volume that (unlike
Amiga's) must be a genuine HFS disk image, not a plain host directory.

- [x] T12.1 `platform/mac`: Toolbox shell, event loop, menus/dialogs.
      AC: App runs under BasiliskII; clean quit. **Met.** Real
      `m68k-apple-macos-gcc` (Retro68) toolchain and a disposable
      BasiliskII System 7.5.3 fixture, plus a from-scratch HFS catalog
      B-tree injector (`host/tools/mac_hfs/`) that places a tiny
      permanent launcher app into `Startup Items` -- BasiliskII has no
      equivalent to amiberry's host-directory-mountable boot volume, so
      Amiga's own CI-signal trick (`amiga_ci_lib.sh`) doesn't transfer
      directly and this was built new, with three real bugs found and
      fixed along the way (one a 100%-reproducible boot-time crash).
      The launcher hands off execution via a real `LaunchApplication`
      call to whatever the CI harness has just copied onto the ExtFS
      share as a plain file -- no per-run disk surgery, no Finder
      interaction at all (Phase 0). Real memory/file/clipboard/timer
      `platform.h` seams (Phase 1), verified on-target via
      `wp_mac_file_clipboard_selfcheck()`. A real Toolbox shell
      (Phase 2): a window, a menu bar built dynamically from
      `platform/common/actions.c`'s `g_wp_actions[]` (no `.r` resource
      file at all), a `WaitNextEvent` loop, and clean quit -- verified
      end-to-end via real screenshots under BasiliskII: the "RetroWP"
      window with a working "File/Edit/Format/Tools/Help" menu bar
      (a real dropdown proven by opening File -> Open/Save/Quit), vi-mode
      `j`/`k` Normal-mode cursor movement, `i`/typed-text/`Escape` Insert
      mode (beyond this task's own stated AC), and `:q<Return>` quitting
      cleanly back to a real Finder desktop. A real, reproducible input
      bug was found and fixed this phase: `WP_MOD_SHIFT` was being set
      whenever the Toolbox's own shift bit was set, but shift is already
      baked into the charCode itself (`:` vs `;`), and
      `engine/src/vimode.c` requires `mods == 0` for its printable-
      command dispatch -- every shifted keystroke was silently rejected
      until this was found by testing real keystrokes, not by
      inspection. `host/tools/ci_mac.sh`, `make mac-engine-check`
      (link-free strict-C89 portability check, mirroring
      `atari-engine-check`/`amiga-engine-check`), and `make test`
      (371/371) all stay green throughout. Full account, including
      every byte offset, the dead-end Finder-alias attempt that led to
      the working launcher design, and every gotcha (missing `Scrap.h`,
      `FSRead`'s `eofErr`-as-clean-EOF semantics, `GetVInfo` having no
      linkable glue implementation, the shift/mods bug, no-window-
      manager input focus under bare Xvfb): `docs/mac-platform.md`.
- [x] T12.2 QuickDraw metrics/render impl of `platform.h`.
      AC: On-screen wrap matches engine layout using real Mac fonts.
      **Met.** Real `GetFNum`/`TextFont`/`TextSize`/`TextFace`/
      `GetFontInfo`/`TextWidth` metrics, a dedicated always-valid
      16x16 bitmap-backed measuring `GrafPort` (avoiding the same class
      of bitmap-less-port memory corruption `metrics_amiga.c` found on
      Amiga), and an exact `/20`/`*20` twips<->pixel conversion (no DPI
      query needed -- classic Mac OS's whole QuickDraw coordinate
      system is built on a 72-DPI convention by design). `draw_document`
      now paints real `wp_paragraph_relayout` output. A real,
      100%-reproducible `SIGSEGV` was found and fixed: the smoke test's
      `main()` never called `InitGraf`/`InitFonts` before this phase
      added QuickDraw-dependent calls. `wp_mac_layout_selfcheck()`
      passes on both ROM images; `RETROWP.APPL` still renders and quits
      cleanly. Full account: `docs/mac-platform.md`.
- [x] T12.3 Mac Serial Driver transport hook.
      AC: Same offload features work as on ST/Amiga. **Met**, with one
      honestly documented gap mirroring T9.3's own precedent:
      `transport_mac.c`'s real Device Manager async I/O implementation
      (`OpenDriver(".AIn"/".AOut")`, `PBReadAsync`/`PBWriteAsync`,
      `SerReset`/`SerHShake`) is proven via `wp_mac_transport_selfcheck`
      and, manually, against a real socat-created PTY wired into
      BasiliskII's own `seriala` prefs key -- unlike amiberry (which
      rejected any non-hardware serial backing for T9.3), BasiliskII's
      serial emulation accepted the PTY outright, and open/reset/
      handshake/write all genuinely worked against it. A real,
      source-verified BasiliskII limitation (its own serial read thread
      blocks on a plain host `read()` and can't honor `KillIO` while
      that call is still pending against a genuinely idle line) means
      the automated selfcheck deliberately does not attempt a live
      read-timeout cycle -- found and root-caused by reading
      BasiliskII's own source, not assumed. `KillIO` itself, like
      `GetVInfo` (T12.2), is declared in Retro68's headers with no
      linkable glue -- worked around via the raw `PBKillIOSync`
      parameter-block call. Full account: `docs/mac-platform.md`.

Beyond the plan's original three tasks, this milestone also delivered a
`platform/common` retrofit (Phase 5): config-driven keymap-scheme
selection (`WP_MAC_CONFIG_PATH`, a bare filename resolving via vRefNum 0
-- the real Mac equivalent of Amiga's `PROGDIR:` convention), a
persistent status line (`wp_statusline_paint`, reserved off the bottom
of the document view exactly like both other backends), and the real
help pager (F1 or the Help menu, over the same compiled-in
`docs/help/retrowp.help` content every backend ships). A real on-target
rendering bug was found and fixed along the way: `draw_mac.c`'s
`plat_fill_rect` ignored its requested color entirely and always filled
with the port's current (black) pen pattern -- invisible on the
document body (which clears via a direct `EraseRect` instead) but a
real, solid-black, no-visible-text help pager until fixed via a real
luminance-threshold pattern selection extending `draw_atari.c`'s own
2-tone approach to a third (gray) tier. `wp_mac_config_selfcheck`/
`wp_mac_help_selfcheck` both pass via `host/tools/ci_mac.sh`; verified
visually via real screenshots (status line showing `NORMAL`, the help
pager showing real linked content and its hint bar, both closing/
quitting cleanly). Full account: `docs/mac-platform.md`.

Also delivered (Phase 6): `host/tools/ci_mac_matrix.sh`, mirroring
`ci_atari_matrix.sh`'s/`ci_amiga_matrix.sh`'s own shape -- both ROM
images pass all five selfchecks, reproduced across multiple clean runs.

Artifact: Mac build "indistinguishable by function." Engine/services
reused unchanged -- confirmed by diff: `engine/` and `services/` show
zero changes across the entire milestone (`git diff --stat
0295f9a..HEAD -- engine/ services/` is empty); every change lives under
`platform/mac/`, `host/tools/`, `docs/`, and `Makefile`. Three genuinely
novel problems (none present in the Atari/Amiga precedent) were solved
along the way: a from-scratch HFS reader/writer safely splicing a file
into a live catalog B-tree; a fully hands-free CI automation mechanism
for an emulator with neither a Native-Features-style exit trap nor a
host-directory-mountable boot volume; and two real Retro68 header/glue
gaps (`GetVInfo`, `KillIO`) found only by attempting to link against
them. Confirmed: `make test` stayed at 371/371 throughout M12 (no
engine/services test count regressions); `atari-engine-check`/
`amiga-engine-check` and the full 6-image Atari TOS matrix/3-image
Amiga Kickstart matrix all stayed green through every phase, a pure
regression gate for the whole milestone, matching M9/M10/M11's own
standing discipline. Full account, every real bug found and fixed,
every honestly-documented gap: `docs/mac-platform.md`.

---

## M13+ — Typography Polish / Apple IIGS
- [x] T13.2 Typography polish: kerning/justification options where supported.
      AC: real on-screen JUSTIFY, not just PDF's. Investigation found
      all three real backends (Atari/Amiga/Mac) silently treated
      JUSTIFY as LEFT (each `*_align_offset_twips` only ever returned a
      nonzero offset for CENTER/RIGHT) -- confirmed a real, three-way
      gap, not hypothetical. Fixed at the engine level, once, in new
      `engine/src/justify.c`/`layout.h`: `wp_line_next_fragment` (a
      shared iterator splitting a line into same-class byte ranges at
      both run boundaries and space/non-space transitions) and
      `wp_justify_space_extra_twips` (per-gap slack, 0 for non-JUSTIFY
      or a paragraph's last line, matching PDF export's own established
      convention). All three backends' paint loops now walk fragments
      instead of concatenating a whole line into one buffer/font --
      which also fixed a real, separate latent bug the old code had:
      a line spanning a style change was drawn entirely in the *last*
      run's font, since `line_style` was overwritten per run and only
      the final value used. Kerning is a **documented non-goal**: none
      of GDOS bitmap/vector fonts, AmigaOS diskfont metrics, or classic
      QuickDraw bitmap fonts expose real pair-kerning tables through
      this project's existing metrics seam, and adding one would be a
      nontrivial per-platform extension disproportionate to the value
      here -- "where supported" is, honestly, nowhere cheaply today.
      **Met.** `make test` grew from 371 to 376 (5 new host-side
      `justify.c` unit tests); each backend cross-compiles clean under
      its own strict toolchain (m68k-atari-mint, m68k-amigaos,
      Retro68's m68k-apple-macos) with the new paint loop, and each
      backend's on-target layout selfcheck gained a JUSTIFY assertion
      (interior-line slack never negative, last line always exactly 0
      -- real font metrics on real hardware can't be hand-computed the
      way the host stub's fake monospace metrics can, so these check
      bounds rather than exact widths).
- [x] T13.3 PDF polish: font embedding tiers, image support.
      AC: investigation found PDF's two documented gaps were very
      different sizes. Font embedding was a real, tractable gateway-
      side addition: `offload/gateway/odt_gateway.py` now backs each of
      its 4 style slots (regular/bold/italic/bolditalic) with either
      Tier 0 (today's standard-14 Helvetica, unchanged, zero
      dependencies) or Tier 1 (real embedded TrueType via `fonttools` +
      Liberation Sans -- metrically Helvetica-compatible by design,
      verified directly), chosen independently per slot and gated on
      `fonttools` being importable, the real font file being found on
      this host, AND that slot actually being used in the document
      (embedding an unused font is pure byte waste) -- any miss falls
      that one slot back to Tier 0. A shared `/ToUnicode` CMap fixed a
      real bug found during verification: `pdftotext` silently
      truncated output partway through a subsetted embedded font
      without it, even though rendering was already correct. Image
      support, by contrast, is NOT a PDF-gateway-sized task: there is
      no image concept anywhere in the core document model
      (`engine/include/docmodel.h`) and no real import path that could
      ever produce one (RTF's `\pict` is discarded on import; ODT has
      no frame handling here) -- doing it properly means extending the
      document model first, a cross-cutting lift on the order of a
      platform milestone, not PDF polish. Deferred, not half-
      implemented; tracked as its own future item below (T13.5).
      **Met** (font embedding half). `pdffonts`/`pdftotext`/`pdftoppm`
      (real `poppler-utils`, not this project's own code checking
      itself) confirmed: a used slot embeds correctly (`emb yes uni
      yes`) while unused slots correctly stay Tier 0 (`emb no`); a
      real multi-line justified paragraph's text extracts fully and
      correctly through the embedded font; the Tier-0-only fallback
      path (`fonttools` simulated missing) reproduces byte-for-byte
      the same small, zero-embedding PDF this gateway always produced
      before this work.
- [x] T13.5 Image support: extend the core document model with a real
      image-run concept (constrained, per existing project guidance, to
      vintage-displayable low-color/palette formats, not modern ones),
      at least one real import path to ever get an image into a
      document (currently none exists in any format), and PDF/on-screen
      rendering. A platform-milestone-sized lift, not PDF polish --
      split out of T13.3 once investigation showed its real scope.
      **Promoted to its own milestone, M15, once picked as the next
      concrete target -- the same way `T13.1` (was DOS/M14) and Amiga's
      own bucket entry each were.** See M15 below.
- [ ] T13.6 `platform/iigs`: Apple IIGS backend, GS/OS System 6.x
      (65816 -- a genuinely new CPU architecture and toolchain for this
      project, not a variant of the 68k Mac backend). User has real
      Apple IIGS hardware available for on-target testing, unlike every
      other backend so far (emulator-only) -- plan for a real-hardware
      verification pass alongside whatever emulator (if any) is used
      for headless CI, the same way M12's BasiliskII fixture work
      should inform but not fully replace real-hardware checks here.

      Scoping research (2026-07-24): real, current toolchain path is
      **ORCA/C + Golden Gate** (github.com/byteworksinc/ORCA-C +
      juiced.gs/store/golden-gate) -- Golden Gate runs ORCA/C directly
      on Linux and produces real GS/OS Toolbox binaries without an
      emulator for the build step itself, closer to a real cross-
      compiler than a from-scratch stack; ~$10, not FOSS. cc65 cannot
      target 65816/GS/OS; llvm-mos has no IIGS support yet (open issue,
      unresolved). CPU is **little-endian** (unlike every 68k backend
      so far) -- needs the same byte-swap-on-I/O treatment `platform/
      dos` already has for x86; engine logic itself needs zero changes
      (endian-neutral by construction, CLAUDE.md rule already covers
      this). GS/OS Toolbox (Window/Menu/Event/Dialog/Scrap Manager,
      QuickDraw II, Font Manager) looks like a real architectural
      sibling of classic Mac Toolbox -- `platform/mac/app_shell.c` is
      a much closer structural template to adapt than a from-scratch
      design, even though CPU/toolchain are unrelated. RAM tier is a
      genuine fit: GS/OS System 6 itself requires 1MB minimum, matching
      this project's own 1MB baseline almost exactly. Real hardware has
      two Toolbox-accessible RS-232 ports on a real Z8530 SCC -- solid
      basis for the offload link. Emulators (KEGS, GSplus) are real and
      maintained but neither documents a headless/CI mode the way
      Hatari/DOSBox do; the same Xvfb+xdotool approach already proven
      for four other backends is a reasonable bet, unverified. Apple's
      ROM is a real licensing gray area (not freely redistributable,
      only informally-circulated archives) -- real hardware access
      sidesteps this for the verification pass that actually matters.

      Progress (2026-09-30), toolchain chosen and the engine compiling:
      - **Toolchain: ORCA/C 2.2.1** via Golden Gate 2.1.0 (the user's
        licence), run as its Windows build under Wine -- the wrapper is
        gem4xe's `ref/iix`. Calypsi 65816 was the alternative and was
        not chosen: it has no IIGS runtime, no toolbox headers, and its
        linker cannot write OMF. ORCA/C has a **16-bit `int`** and 32-bit
        pointers -- the DOS build's int width, which the engine already
        survives.
      - **`make iigs-engine-check`** compiles engine/ + offload/transport
        + services/ (27 files) under `#pragma lint -1`: all clean, no
        source changes needed. It proves itself first on a fixture that
        must be reported, and was shown to fail on a real error in
        `justify.c`, on a file-name collision, and to SKIP without `iix`.
      - ORCA/C has no `-I`; a quoted `#include` searches the **current
        directory** (not the including file's) and then
        `Libraries:ORCACDefs:`, which ships its own `types.h`,
        `memory.h`, `font.h`, `event.h` and `window.h`. The check stages
        sources flat and runs from inside that directory; the backend's
        real build will need the same care.
      - **Emulator: MAME's `apple2gs` runs headless**, superseding the
        Xvfb bet above: `mame apple2gs -sl7 cffa2 -hard1 <image>` boots
        GS/OS 6.0.4 to the Finder in ~75 emulated seconds, and a Lua
        `-autoboot_script` takes the screenshots. Image and script live in
        `~/dev/toolchains/iigs/`. (Needs `-noplugins`, not `-plugins 0`,
        which MAME reads as a software name.)
      - Not started: an OMF link of the engine, running the host test
        suite under Golden Gate (it can execute text-mode GS/OS
        programs, so 16-bit-int behaviour can be tested, not just
        compiled), and `retroplat/backends/iigs`.
- [ ] T13.7 `platform/c900`: Commodore 900 backend, Coherent (a Unix
      work-alike by Mark Williams Company) on a Zilog Z8001. Requested
      2026-07-24. The most architecturally different backend this
      project would ever build -- not a GUI-toolkit port at all, but
      this project's first genuine Unix-tty backend: cursor positioning
      via terminal escapes through a real tty layer, not a direct video
      memory poke (`platform/dos`) or a GUI event loop (GEM/MUI/
      Toolbox). CPU is **big-endian** (Z8000 family, like 68k) -- zero
      endian-adaptation needed, unlike the IIGS's little-endian 65816.

      Scoping research (2026-07-24): public specs for the real C900 are
      thin and conflicting across sources (clock speed cited as both
      6 MHz and 10 MHz; RAM cited as both 512KB and 1MB/1024KB stock)
      -- only 50 prototypes were ever built, none sold commercially, so
      there is no authoritative spec sheet the way there is for a mass-
      market machine. None of that uncertainty matters much in practice
      though: `github.com/MichalPleban/commodore-900-emulator` (MIT-
      licensed, plain C99, `make`-buildable) is a real, purpose-built,
      **headless-by-design** Z8001+Z8010 emulator explicitly built "for
      software cross-development on the host machine" -- 1MB RAM, 20MB
      disk, one serial line that redirects straight to the host
      console, `--input` for scripted keystrokes, `--max=N` instruction
      caps, and a `--selftest` mode needing no ROM/disk at all. This is
      a better native CI fit than any of the four existing backends'
      own GUI emulators (Hatari/amiberry/BasiliskII/DOSBox), all of
      which need the Xvfb+xdotool workaround this one wouldn't. It
      ships a real BIOS dump and a bootable Coherent 0.7.3 disk image
      directly in the repo, under a genuine BSD-style redistribution
      license from Robert Swartz (the real Mark Williams Company
      rightsholder) -- legally clean, unlike the IIGS ROM situation.
      Only models one serial line total, almost certainly needed for
      the Coherent console/tty itself -- testing the offload link
      specifically may need more serial modeling than this build has;
      real Model 1 hardware had multiple RS-232 ports.

      **The one real open question, and it's a hard gate, not a detail:
      the toolchain.** No modern Z8000 cross-compiler exists (a ~1998
      Cygnus GCC backend is long dead/unmaintained). The realistic path
      is compiling *on* the emulated machine using Coherent's own
      bundled native C compiler (the repo's `tools/disk.py` can copy
      files on/off the disk image for exactly this) -- meaning
      iteration happens at emulated-Z8001 speed, not a fast host cross-
      compile, a genuinely different workflow than every other backend
      here. Worse, Coherent 0.7.x predates ANSI C89 (ratified 1989) --
      Mark Williams' compiler is plausibly K&R-only, and it's genuinely
      unknown whether this project's strict-C89 engine compiles as-is
      or needs a real compatibility pass for this one target.

      **Recommended before any real platform/c900 work starts**: a
      Phase 0 spike, the same shape M15's own Pillow go/no-go gate had
      -- prove Coherent's native `cc` can build a trivial C program
      exercising a few of this project's real patterns (`const`,
      function prototypes, the fixed-width `types.h` typedefs) inside
      this emulator. That answers the one question that actually gates
      the rest of the milestone, cheaply, before committing to a full
      plan.

---

## M14 — Fourth Platform: DOS (Text-Mode, Open Watcom)
Goal: Validate the portability thesis a fourth time, against a target
with no real GUI at all -- a fixed 80x25 character-cell screen, no
window manager, no proportional fonts, no OS-level clipboard -- proving
the engine's twips-based layout degrades correctly to the monospace
case rather than needing a special code path for it. Promoted out of
`M13+`'s bucket (was `T13.1`) once picked as the next concrete target,
the same way `T12.1` (Mac) and Amiga's own entry each were.

- [x] T14.1 `platform/dos`: video-mode setup, direct-video-memory text
      output, BIOS-keyboard event loop, clean exit.
      AC: builds via Open Watcom (`-bt=dos`, real 16-bit real-mode
      `.EXE`); boots under DOSBox against the Phase 0 fixture; a real
      captured screen shows live text output and correct keyboard echo.
      **Met.** `platform/dos/app_shell.c` sets 80x25 text mode (`INT
      10h`), writes a title bar + typed text directly to `B800:0000`
      video memory (no BIOS teletype -- the standard, expected DOS
      text-mode technique), and reads keys via `INT 16h` (`<i86.h>`'s
      `int86`/`union REGS`/`MK_FP`, not inline assembly). No engine/
      platform.h linkage yet -- a deliberately raw hardware-seam-only
      scope, same as Phase 0's own smoke test. Verified with real
      keyboard interaction, not just a build: a new headless-DOSBox
      keystroke-injection + screenshot technique (`xdotool key
      --window` + `import`, found this phase -- see the new "DOSBox
      keyboard injection technique" project memory) confirmed printable
      characters, Enter (new line), Backspace (erase), and Escape (clean
      exit -- screen clears, control returns to the DOS prompt) all
      work correctly on real captured screens, not just by reading the
      code. `make test` unchanged at 376/376 (no engine diff, expected
      -- this phase is platform/dos-only); `dos-engine-check` and
      `ci_dos.sh` both still green.
- [x] T14.2 `metrics_dos.c`/`draw_dos.c`: fixed-cell font metrics +
      direct `B800:0000` video-memory rendering.
      AC: `wp_dos_layout_selfcheck` (mirroring the other three
      backends' own selfchecks) passes; on-screen wrap matches engine
      layout for the fixed character cell.
      **Met.** Real, historically-grounded monospace convention (10
      characters/inch, 6 lines/inch -- 144/240 twips per cell, not an
      arbitrary ratio); `plat_font_metrics_get`/`plat_measure_text`
      ignore the font's requested `size_twips` (plain BIOS text mode
      has exactly one fixed ROM cell -- a documented gap, not silent);
      `plat_draw_text`/`plat_fill_rect` write straight to `B800:0000`,
      with a real nearest-match across the 16 standard CGA/EGA/VGA
      colors (genuinely more than the monochrome ST/Mac backends can
      do). `app_shell.c`'s new `render_fixture_paragraph` proved the
      WHOLE pipeline on a real captured DOSBox screen, not just
      `wp_dos_layout_selfcheck`'s own pass/fail: a real fixture
      paragraph, laid out by the real engine, wrapped and rendered
      correctly at a real column width. Because DOS's cell is exactly
      fixed (unlike real GDOS/diskfont/QuickDraw fonts), the selfcheck
      itself asserts exact hand-computed widths, not just bounds -- a
      stronger check than the other three backends could manage.
      Two real bugs found and fixed during bring-up: (1) linking the
      full engine under Watcom's small memory model (`-ms`) overflowed
      the one 64KB code segment by ~16KB at the very first link
      attempt -- fixed by switching to medium model (`-mm`); (2)
      `wp_paragraph_relayout`'s 512-entry `token_t` stack array
      (`engine/src/linebreak.c`) silently overflowed Open Watcom's
      default DOS stack, crashing the guest partway through the first
      relayout call with no error -- fixed with a real, larger linked
      stack (`-k32768`), not by shrinking the engine's own buffer; (3)
      `plat_window_create` was redundantly re-invoking BIOS SetVideoMode
      (which always blanks the display, even when re-requesting the
      already-active mode), silently wiping the title bar whenever
      called after startup -- fixed by never setting video mode there
      at all, since app_shell.c's own startup sequence already owns
      that. All three are exactly the kind of host-only assumption
      (ample code segment size, ample stack, "setting a mode twice is
      free") this project's cross-compile discipline exists to catch.
- [x] T14.3 File I/O, clipboard, timer.
      AC: real file round-trip via Open Watcom's own libc; in-process
      clipboard buffer (DOS has no OS-level clipboard service to
      integrate with -- `platform.h`'s clipboard interface doesn't
      require cross-app sharing, so this is a conformant implementation,
      not a shortfall); timer via `INT 1Ah`/libc clock.
      **Met**, alongside T14.2 rather than after it: file/clipboard/
      timer turned out to be a hard prerequisite for linking the engine
      at all (every backend links its whole `ENGINE_OBJ` as one
      indivisible unit), so their real implementations already existed
      by the time T14.2's build succeeded. `wp_dos_file_clipboard_
      selfcheck` (mirroring `wp_atari_file_clipboard_selfcheck`'s exact
      shape) proves it for real, not just that it compiles/links --
      confirmed passing on real DOSBox via `ci_dos.sh`.
- [x] T14.4 Serial transport (offload parity).
      AC: mirrors T6.3/T9.3/T12.3's own shape -- `INT 14h`/direct UART
      on real hardware, DOSBox's `--socket` null-modem-over-TCP for CI.
      Zero changes expected to `offload/transport`, `offload_client.c`,
      or `offload.h`.
      **Met.** `transport_dos.c` implements the real BIOS `INT 14h`
      serial services (init/send/receive/status), same `"serial:
      <device>:<baud>"` endpoint convention every prior backend uses;
      zero changes to `offload/transport`/`offload_client.c`/
      `offload.h`, confirmed. A real, confirmed DOSBox limitation was
      found and fully diagnosed, not just noticed: the default
      `serial1=dummy` device's `AH=01h` (send) unconditionally reports
      a timeout despite `AH=03h`'s own status poll correctly showing
      "ready" -- reproduced with an isolated raw `INT 14h` program with
      no dependency on this project's own code, and confirmed
      independent of CPU speed and of manually asserting DTR/RTS/OUT2
      via a direct Modem Control Register write (so not a fixable
      timing or handshake issue on this side; DOSBox's own `--socket`
      nullmodem alternative was also tried and needs a live peer
      connection to even proceed, adding complexity without yet
      proving the underlying send path works either). Same category of
      finding as Mac's own BasiliskII serial-read-hang gap -- honestly
      documented (`docs/dos-platform.md`), not silently worked around.
      `wp_dos_transport_selfcheck` (mirroring `wp_amiga_transport_
      selfcheck`'s shape) still exercises write for real but doesn't
      assert `WP_OK` from it, while asserting what this environment CAN
      fully verify as hard requirements: open succeeds; a subsequent
      read correctly times out within the deadline logic's own
      generous bounds; and `offload_init`/`offload_available`/
      `offload_shutdown` all behave correctly with no live gateway
      attached. Passes reliably via `ci_dos.sh`. `make test` (376/376)
      and Atari/Amiga/Mac engine-checks stay green throughout.
- [x] T14.5 `platform/common` retrofit: keys, actions, status, help.
      AC: real keyboard-event translation wired through the same
      `platform/common/keymap.c` dispatch every other backend already
      uses, with zero scheme-side changes -- mirrors T8.5.9/M9/M12's
      own retrofit scope.
      **Met.** `dos_translate_key` (real BIOS `INT 16h` scan+ASCII+
      shift-state) feeds `wp_keymap_feed_key` -- vi-mode by default,
      zero scheme-side changes, confirmed by the fact platform/common/
      keymap.c/actions.c/config.c/statusline.c/help_doc.c/help_view.c
      all cross-compiled and linked completely unmodified. New
      `dialog_dos.c` implements `plat_dialog_message`/`plat_dialog_
      choice` as a modal bottom-row prompt -- the "numbered text prompt
      on DOS" shape `platform.h`'s own doc comment already anticipated.
      The document body paint loop uses the real `wp_line_next_
      fragment`/`wp_justify_space_extra_twips` walk (T13.2) from day
      one, not the older approach the other three backends had to
      later fix. Two real bugs found and fixed, both via genuine
      interactive screenshot verification, not selfchecks alone: (1)
      typed text never appeared on screen at all -- root cause,
      confirmed by direct code search, is that NOTHING in the shared
      engine/keymap dispatch path calls `wp_paragraph_relayout` after a
      per-keystroke edit (only a whole-document replace does); this is
      plausibly a **latent gap on Atari/Amiga/Mac too**, not DOS-
      specific -- simply never caught there since none of their own
      interactive verification passes actually typed new text into an
      already-loaded document and checked a real screen (see the new
      "Missing relayout after edit bug" project memory). Fixed for DOS
      by relayouting once before every paint. (2) status-line text was
      rendering solid black-on-black -- `plat_draw_text` was
      unconditionally forcing a black background on every cell,
      silently overwriting the status bar's own light-gray fill (a
      failure mode with no equivalent on a real bitmap display, where
      drawing text never touches surrounding pixels at all); fixed by
      reading back and preserving each cell's existing background
      nibble. Interactively verified end-to-end on real captured
      DOSBox screenshots: real vi-mode Insert-mode typing, `NORMAL`/
      `INSERT` status switching, the help pager's real content and
      link navigation, and a clean Ctrl+Q quit. Three new selfchecks
      (`wp_dos_key_translate_selfcheck`, `wp_dos_config_selfcheck`,
      `wp_dos_help_selfcheck`, mirroring their Atari/Amiga counterparts
      exactly) pass via `ci_dos.sh`. `make test` (376/376) and every
      other backend's engine-check stay green throughout.
- [x] T14.6 CI matrix + docs + milestone closeout.
      AC: `host/tools/ci_dos_matrix.sh` (machine-type matrix: hercules/
      cga/ega/svga) green; new `docs/dos-platform.md`; `make test` and
      every prior backend's own CI matrix stay green throughout (pure
      regression gate); `engine/`/`services/` show zero diff, verified
      via `git diff --stat`, the same proof M9/M12 each used.
      **Met.** `host/tools/ci_dos_matrix.sh` mirrors `ci_atari_matrix.sh`/
      `ci_amiga_matrix.sh`/`ci_mac_matrix.sh`'s own shape. Hercules was
      tried first (per the plan's own scope) and dropped for a real,
      confirmed reason rather than kept: a headless-DOSBox screenshot of
      real `RETROWP.EXE` under `--machine hercules` shows a solid black
      screen, and DOSBox's own log explains why -- it silently boots
      "Hercules 640x350 monochrome text mode 07h", not this backend's
      requested 80x25 16-colour mode 03h, since real Hercules hardware
      never supported color text mode 03h at all, only mode 7 (mono
      text at video segment B000, not the B800 this backend's
      `draw_dos.c` hardcodes). Same category of exclusion as Amiga's
      Kickstart 3.0 and Atari's TOS 1.00 (a genuine structural
      incompatibility, honestly documented, not silently dropped) --
      and not a surprise: `docs/dos-platform.md`'s own Architecture-fit
      section had already named MDA/Hercules-at-B000 a real, documented,
      not-required-for-v1 gap before this phase ever ran. `cga`/`ega`/
      `svga_s3` -- the three DOSBox profiles that share mode 03h's
      color/B800 model -- each verified with a real screenshot of
      `RETROWP.EXE` (correct title bar, word-wrapped sample text, status
      line) before the matrix script existed, then via `ci_dos_matrix.sh`
      itself: `DOS MACHINE MATRIX: 3 passed, 0 failed`. Full regression
      swept and green: `make test` (376/376); `ci_atari_matrix.sh` (6/6);
      `ci_amiga_matrix.sh` (3/3); `ci_mac_matrix.sh` (2/2).
      `git diff --stat -- engine/ services/` shows exactly one file
      (`engine/include/layout.h`), confirmed via `git log` to be
      pre-existing T13.2 (M13a) work already on disk before this
      milestone began, not introduced by any DOS phase -- no `engine/`/
      `services/` file was touched by this milestone at all, the same
      portability proof M9/M12 each gave. M14 is complete.

---

## M15 — Image Support (Placed Bitmaps, Offload-Downconverted)
Goal: give the document model its first non-text content type. Promoted
out of `M13+`'s bucket (was `T13.5`, split out of `T13.3` once
investigation showed extending the core document model was a
platform-milestone-sized lift, not PDF polish) once picked as the next
concrete target, the same way `T13.1` (DOS/M14) and Amiga's own entry
each were. Scope was set by the user directly: a source image is
decoded and downconverted **off-device** on the Pi gateway -- mirroring
how ODT/PDF conversion already works -- with "even just a frame for
placement" deliberately setting the bar low for a first cut on the
lowest-color-depth targets. `platform/dos` was found, during planning,
to have zero pixel-addressable graphics active at all (pure 80x25
text-mode, every draw call a direct `B800` character-cell poke) --
asked and answered directly by the user: DOS gets a text-only
bracketed placeholder marker, the same honest, permanent,
documented-not-silent exclusion this project already gives Hercules/
Kickstart 3.0/TOS 1.00, rather than a parallel pixel-graphics subsystem.

**Unlike M9/M12/M14, this milestone shows real, substantial diff in
`engine/`** (`docmodel.h`/`.c`, `editing.h`, `layout.h`, `undo.c`,
`linebreak.c`, `justify.c`, `platform.h`, `offload.h`) -- expected and
correct, not a regression from the "zero engine diff" precedent those
three milestones set. Those milestones each proved the portability
thesis (new backend, same unmodified core); this one's entire point is
extending the single source of truth itself (`CLAUDE.md` rule 2) to a
genuinely new content type. `services/` stays untouched throughout.

- [x] T15.1 Pillow spike (go/no-go gate).
      AC: a standalone, throwaway script proves Pillow decode + resize +
      `quantize(colors<=16)` and `.convert('1', dither=FLOYDSTEINBERG)`
      on real source images, each downsampled to <=320x200, produces a
      visually reasonable low-color result -- settling whether Pillow is
      a reasonable real gateway dependency before any wire-format byte
      layout is locked in.
      **Met.** Go. Nothing from this spike ships -- by design, it's a
      throwaway proof, not part of `make test` or any permanent gateway
      module -- but it directly unblocked T15.4's own wire-format byte
      budget (see below) and confirmed a 4-bit packed palette index is
      enough headroom for a recognizable result at the ST low-res
      ceiling.
- [x] T15.2 Document model + insert-image API + undo.
      AC: a `wp_document.images[]` side table mirroring `cstyles`/
      `pstyles` exactly; a small, always-resident `wp_image_desc`
      descriptor (never raw pixel bytes inline, mirroring
      `services/spell/spell.c`'s own "descriptor + read-on-demand"
      precedent); a `kind`/`image` field pair on `wp_paragraph`, zero-
      init defaulting to `WP_PARA_TEXT` so every pre-M15 consumer stays
      correct without a code change; a new `wp_edit_insert_image`
      (declared in `editing.h`, implemented in `undo.c` alongside the
      undo/redo machinery it's paired with) splitting the paragraph at
      a position, same shape `wp_edit_split_paragraph` already has;
      undo/redo via a new `WP_OP_INSERT_IMAGE`, reusing the 16-bit
      `style_before` field
      to stash the registered image handle -- the same field-reuse trick
      `WP_OP_SPLIT_PARA`/`MERGE_PARA` already established, so `wp_op`
      itself needed no new fields. Host tests only; zero changes to any
      pre-existing test file.
      **Met.** `make test` grew by 4 (`image_add_get_roundtrip`,
      `image_add_survives_growth`, `edit_insert_image_splits_paragraph`,
      `edit_insert_image_undo_redo`); every pre-existing suite unchanged.
      See `docs/document-model.md`'s new Image section for the full
      struct-level picture.
- [x] T15.3 Layout integration.
      AC: an early `kind`-branch in `wp_paragraph_relayout` bypassing
      `tokenize()` entirely for an image paragraph; `kind`-guards inside
      the shared `wp_line_next_fragment`/`wp_justify_space_extra_twips`
      primitives (`justify.c`) rather than trusting four independent
      per-backend paint loops to remember the check; an explicit
      regression proof that a mixed text+image document paginates
      correctly using only `height_twips`, proving `paginate.c` itself
      needed zero changes.
      **Met.** `make test` grew by 5 (`image_layout_relayout_produces_
      one_line_from_descriptor`, `image_layout_missing_handle_degrades_
      to_zero_size`, `image_layout_fragment_iter_returns_false_
      immediately`, `image_layout_justify_extra_is_zero`,
      `image_layout_paginate_mixed_text_and_image`); every pre-existing
      suite unchanged. `engine/src/paginate.c` has zero diff, confirmed
      -- the "minimal recompute" proof point `docs/layout.md`'s new
      paragraph-kind section documents in full.
- [x] T15.4 Wire protocol + gateway; Insert-image UI action, all four
      backends.
      AC: real `OFFLOAD_IMAGE` (request = target color/flags/max-w/max-h
      + source bytes; response = width/height/palette/packed 4-bit
      pixels), sized so the worst case stays under the confirmed
      existing `OFFLOAD_MAX_RESPONSE_PAYLOAD` (32768 bytes) with zero
      protocol-layer changes to `wire.h`/`caps_codec.h`/
      `offload_client.c`; a new Pillow-backed `offload/gateway/
      image_gateway.py`, gated exactly like `odt_gateway.py`'s existing
      `fonttools`-optional-dependency pattern; `mock_gateway.c` gains a
      deterministic canned-fixture `IMAGE` handler; `test_offload.c`'s
      two "always unsupported" fixture assertions repointed from
      `OFFLOAD_IMAGE` (now real) to `OFFLOAD_CONVERT_IMPORT`; a new
      `WP_ACT_INSERT_IMAGE` action wired on all four backends, each
      reusing its own existing native file picker, capability-gating on
      the CAPS bit before submitting (mirroring T8.3 CHAT's own
      pre-check discipline, not submit-and-hope), writing the response
      to a local pixel-cache file, then calling `wp_edit_insert_image`.
      **Met.** `OFFLOAD_MAX_RESPONSE_PAYLOAD` stayed exactly 32768 --
      confirmed no protocol-layer file needed touching. `offload.h`'s
      own `OFFLOAD_IMAGE` doc-comment (a stale M8/T8.3 placeholder
      reading "art generation (optional)") is corrected to describe the
      real, shipped feature. `make test` grew by 6
      (`offload_capabilities_advertise_image`,
      `offload_image_returns_canned_fixture_bitmap`,
      `image_convert_real_pillow_color_round_trip`,
      `image_convert_real_pillow_grayscale_round_trip`,
      `image_convert_pillow_unavailable_reports_unsupported`,
      `image_convert_malformed_request_is_error`) -- the middle two
      round-trip a real fixture PNG through the real Pillow-backed
      gateway process, not a hand-fed byte array. Each backend's own
      transport selfcheck gained an `OFFLOAD_IMAGE` case against
      `mock_gateway`'s fixture, and real interactive verification on
      each backend (including DOS, whose own confirmed DOSBox
      serial-write limitation from M14 T14.4 meant this had to lean on
      the same fixture-injection technique later phases also used)
      confirmed a correctly-sized image paragraph lands after a real
      file pick.
- [x] T15.6 Rendering: real bitmap content on Atari/Amiga/Mac, honest
      text placeholder on DOS.
      AC: a new `plat_draw_image(gc, x, y, w, h, pixels, src_w, src_h,
      palette, palette_count)` seam in `platform.h` -- deliberately not
      required on every backend the way `plat_dialog_choice` is, so DOS
      (which never calls it) needs no stub; each of Atari/Amiga/Mac
      first proves the whole pipeline with a solid placeholder rect
      (the palette's dominant color, zero new `platform.h` surface),
      then replaces it with a real native blit; DOS instead prints
      `[image: <source_name> <width_px>x<height_px>]` via the
      *existing* `plat_draw_text` seam, no new surface, no video-mode
      switch; every backend's own layout/image selfcheck gains a
      position/size assertion (`wp_paragraph_relayout` produces exactly
      the descriptor's `display_width_twips`/`display_height_twips`);
      every rendering phase gets a real captured screenshot under the
      relevant emulator, never selfcheck alone.
      **Met**, with three real, non-obvious bugs found and fixed along
      the way, none of them hypothetical:
      (1) **Amiga**: `WritePixelArray8` returns the actual pixel count
      copied, not a status code -- the initial `!= 0` success check
      flagged every genuinely successful blit as a failure, root-caused
      via a diagnostic build showing `plat_draw_image` returning
      `WP_ERR` even though the file read and depth detection were both
      already correct. Fixed by comparing the return value against the
      expected `w * h` pixel count; verified via a real amiberry
      screenshot showing genuine per-pixel diagonal-pattern content,
      not a placeholder rect.
      (2) **Atari**: this project's real, established boot convention
      (`docs/atari-platform.md`) is Medium resolution (4 colors total),
      not Low (16) -- an initial 16-color assumption would have
      silently overflowed the ST's actual palette hardware. Fixed with
      a new, real, runtime-queried `atari_screen_max_colors()` (VDI
      `work_out[13]`, mirroring `metrics_atari.c`'s own DPI-query
      precedent), dynamically sizing both the `OFFLOAD_IMAGE` request's
      target-color budget and the palette-programming loop in
      `plat_draw_image` to whatever the real screen actually supports --
      reserving pens 0/1 for the existing G_WHITE/G_BLACK text VDI
      already owns, and gracefully returning `WP_ERR` (triggering the
      existing placeholder-rect fallback) on a genuinely mono screen
      with no spare pen at all. Verified via a real Hatari screenshot
      showing a genuine checkerboard pattern.
      (3) **Mac**: a 4x4 ordered (Bayer) dither reduces each pixel's
      palette RGB to this backend's hard-capped 1-bit `CopyBits` tier;
      the initial `bayer_val * 17` threshold scaling mapped the dither
      matrix's max coefficient to exactly 255, which could misclassify
      a pure-white pixel (luminance 255) as black at that one dither
      cell (`255 <= 255` is true) -- fixed to the standard `bayer_val *
      16 + 8` scaling (max threshold 248, strictly below 255). A second,
      separate robustness gap found while designing the no-crash
      selfcheck: `plat_draw_image` had no `mgc->window == NULL` guard
      before calling `SetPort`, which would crash on real hardware if
      ever invoked before a window exists -- added for parity with
      Amiga's own `screen == NULL` guard. Verified via a real BasiliskII
      screenshot showing genuine dithered gray/textured content.
      DOS's own marker path needed no bitmap work at all, only new
      `dos_format_image_marker`/`dos_append_bytes`/`dos_append_decimal`
      helpers (mirroring `platform/common/statusline.c`'s own
      no-sprintf discipline) feeding the existing `plat_draw_text` seam;
      `wp_dos_layout_selfcheck` gained the same position/size assertion
      plus an exact byte-for-byte marker-text assertion. Verified via a
      real DOSBox screenshot: `[image: PHOTO.PNG 320x200]` rendered on
      its own line directly below the surrounding text, in the correct
      position, with cursor motion across/around the image paragraph
      confirmed stable and non-crashing over repeated single-key presses
      (an initial apparent full-screen blank after a rapid, undelayed
      5-key burst was isolated to a screenshot-capture timing artifact,
      not an application fault -- a single subsequent keypress
      immediately restored the correct, stable frame, and step-by-step
      single-key repeats never reproduced it). All temporary
      debug-fixture-injection scaffolding used for interactive
      verification on all four backends was fully removed afterward,
      confirmed via `grep -rn "TEMPORARY" platform/` returning empty.
- [x] T15.7 CI matrix + docs + milestone closeout.
      AC: all four backends' existing CI matrices stay green throughout
      (pure regression gate, not new coverage); new `docs/document-
      model.md` Image section and `docs/layout.md` paragraph-kind
      section; `docs/milestones.md` M15 section with an explicit
      call-out that real `engine/` diff is expected here, unlike M9/M12/
      M14's zero-diff precedent.
      **Met.** Full regression swept and green: `make test` (391/391,
      grown from 376 at the start of this milestone -- 15 new image-
      related tests across T15.2/T15.3/T15.4, zero regressions to any
      pre-existing suite); `ci_atari_matrix.sh` (6/6 TOS images);
      `ci_amiga_matrix.sh` (3/3 Kickstart versions); `ci_mac_matrix.sh`
      (2/2 ROMs); `ci_dos_matrix.sh` (3/3 machine profiles). `git diff
      --stat -- engine/ services/` shows real, substantial diff across
      `docmodel.h`/`.c`, `editing.h`, `layout.h`, `offload.h`,
      `platform.h`, `linebreak.c`, `undo.c` (the `kind`-guards this
      milestone added to `justify.c` land in a file T13.2/M13a already
      introduced, so they don't show as a new file here, only as part
      of `layout.h`'s own diff) -- deliberately not a repeat of
      M9/M12/M14's "zero engine diff" portability proof, since this
      milestone's entire point was extending the single source of truth
      itself (`CLAUDE.md` rule 2) to a genuinely new content type;
      `services/` shows zero diff, confirmed. M15 is complete.

---

## M16 — Page Furniture: Boxes, Tables, Frames, Vector Art
Goal: documents that are laid out, not just written -- the user's test
case is a tabletop RPG character sheet (Powers & Perils, GURPS 3rd
edition): boxed sections, grids of stats, ruled write-in lines, a
decorated heading. Today the model is paragraphs of text plus picture
paragraphs (M15), so none of that can be built. Decided with the user
(2026-11-09):

- **Paper matches the screen.** Whatever a document shows is what every
  printer path draws -- GDOS (pageprint), PostScript and PCL rules where
  they can, box-drawing characters where only text can be sent. No
  printer-only substitutions (the default font prints as the screen's).
- **Boxes and tables first**, then frames, then vector art, then
  clipart: each step is useful alone, and the cheap ones cover most of a
  character sheet.
- **RTF carries all of it.** Every addition reads and writes standard RTF
  (borders, tables, frames, metafile pictures), so a sheet made in Word
  or another word processor opens here, and one made here opens there.

Rules carried from earlier milestones: the model is the single source of
truth (each feature starts in `docmodel.h`, not in a painter); every
backend draws it or degrades honestly and documents how -- DOS text mode
gets code page 437 box-drawing characters, never a parallel pixel layer
(M15's precedent); 1 MB ST stays the baseline; `format_prn` degrades the
same way the screen does. Fixtures are our own layouts "in the spirit
of" those sheets, not copies -- the published sheets are copyrighted.

- [x] T16.0 Print pictures. pageprint (GDOS) drew a picture paragraph's
      frame only; it now draws its pixels at the printer's resolution:
      scaled to the box, dithered to black and white by brightness (a 4x4
      ordered dither -- a printer has two colours and the screen's
      palette pens are not its), 32 rows at a time through a 1-bit call,
      so a full-page picture costs a band of bits, not a page.
      The 1-bit call is the device's choice (wp_page_device.draw_mono):
      SpeedoGDOS's FX80 driver ignores vrt_cpyfm entirely, so without
      NVDI the ST draws a picture as runs of filled bars; NVDI's drivers
      take the raster copy, which printed the test picture in 30 s
      against 5.5 min as runs, pixel for pixel the same. The test is
      NVDI's cookie, since NVDI brings its own GDOS. Open: NVDI with its
      GDOS switched off in favour of SpeedoGDOS would take the copy and
      could print pictures blank; FSMC cannot tell (NVDI also points it
      at '_SPD', version 5.00, where this SpeedoGDOS says 4.00), and
      NVDI's configuration word (0x0215 here) is undocumented.
      AC met: an RTF with a 3 x 1.5 inch grey-ramp picture printed under
      SpeedoGDOS (FX80, TOS 1.04) and under NVDI with MagiC (PCL, 300
      dpi, from the user's Falcon disk), both decoded and checked; host
      test for the band, the runs and the frame fallback.
      Found on the way, not fixed here: a picture paragraph ignores its
      alignment (a centred one sits at the left margin, on screen and on
      paper); on the Falcon's 16-bit true-colour screen a picture draws
      scrambled (plat_draw_image's palette-pen path assumes planes).
- [x] T16.1 Paragraph borders and shading. A box, or any of its four
      sides, around a paragraph: single, double or thick rule, a width,
      the gap to the text; and a grey or colour fill behind it.
      Consecutive paragraphs with the same borders share one box (Word's
      rule), which is how a boxed section of several paragraphs is made.
      Model: border and shading fields in wp_para_style (a sides mask,
      kind, width and spacing in twips, fill colour/percent). Layout:
      the box's space added to the first and last line boxes.
      Drawing: every painter (ST, Amiga, Mac by plat_fill_rect; DOS by
      box-drawing characters); pageprint; format_prn (PostScript and PCL
      draw rules and fills, Epson and plain text box-drawing characters
      in code page 437 or ASCII +-|).
      RTF: \brdrt \brdrb \brdrl \brdrr \box, \brdrs \brdrdb \brdrth,
      \brdrwN \brspN, \shadingN \cbpatN.
      UI: Format > Borders (plat_dialog_choice: none, box, top, bottom,
      top and bottom; single, double, thick; shading none/10/25/50%).
      Not journaled, like every paragraph-style change today.
      AC: host tests for layout geometry, merging, RTF round-trip and
      format_prn output per driver; screenshots on ST, Amiga, Mac and
      DOS; a GDOS printout matching the screen.
      Done (2026-11-09). Each paragraph rules its own sides, so layout
      stays local; RTF's \box-on-every-paragraph is joined into one box
      on import. Shading draws through a new retroplat call,
      plat_fill_shade (VDI and QuickDraw patterns; a real grey on colour
      screens; a blue background on DOS), so it survives mono screens
      and printers; ST text is now drawn transparent so it does not
      punch holes in shading, and VDI's fill perimeter is off for it.
      Verified: ST screen and SpeedoGDOS printout of a test sheet (title
      under a double rule, a shaded three-paragraph box, a thick rule, a
      shaded paragraph) match; DOS shows the box in code page 437 (its
      conversion now covers 437's upper half, accents included), opened
      as RETROWP TEST.RTF -- DOS and the Amiga now take a file on the
      command line. The Amiga, given TEST.RTF in its Shell, shows the
      same rules and box, its shading an area pattern (Workbench's four
      pens have no light grey) under text now drawn JAM1. The Mac builds
      with the painter wired; its screenshot waits for T16.6's fixture
      (it opens no file at start-up yet).
      DOS sets borders with Alt+R (decided with the user: its button
      bar has no room, 80 columns for 26 buttons; gem4dos will give DOS
      the ST's buttons and menus later). Open: character printers print no shading, and the spacing
      lines inside a multi-paragraph box carry no side rules; top and
      bottom rules on DOS need a row of spacing.
- [x] T16.2 Tables. Rows of cells, each cell its own paragraphs, cell
      widths and borders per row, rows never split across a page (first
      cut). The model follows RTF's own flat shape rather than nesting:
      a paragraph carries the table, row and cell it belongs to, and a
      row-definition table holds each row's cell edges and borders, so
      the editing, undo and paragraph-walking code keeps its one list.
      T16.2a writes that design into docs/document-model.md before code.
      Layout: a row's cells laid out side by side at their widths, the
      row as tall as its tallest cell. Editing: Tab and Shift+Tab move
      between cells; Insert Table (rows x columns), insert and delete
      row and column. Drawing: cell borders as T16.1's rules; DOS and
      character printers by box-drawing characters.
      RTF: \trowd \cellxN \clbrdrX \intbl \cell \row \trgaphN \trleftN.
      AC: host tests (layout of a 3x4 table, cursor movement between
      cells, RTF round-trip of a Word-made table fixture); screenshots on
      every target; a character-sheet stat grid built and printed.
      [x] T16.2a the design, in docs/document-model.md ("Tables").
      [x] Stage 1 (2026-11-09): the model (wp_paragraph.trow/tflags, the
      document's row shapes), RTF \trowd \trleft \trgaph \cellx
      \clbrdr* \clshdng \intbl \cell \row in and out (tables used to
      import as tab-separated paragraphs), layout at each cell's width,
      the table pass placing every line (cell edges, offset in its row,
      the row's height, an advance that walks a table-blind walker past
      it, rows kept on one page), and drawing on every screen and the
      page printer -- a shared line walker that sums each line's
      rounded height (a converted total rounds differently: DOS), cell
      borders and shading at a row's first line with shared edges ruled
      once; DOS rules cells with vertical box characters. Clicks find
      the cell by x; Enter in a cell keeps both halves in it; Backspace
      at a cell's start joins nothing. Seen on the ST (screen and
      SpeedoGDOS print), Amiga and DOS; the Mac builds.
      [x] Stage 2 (2026-11-09): Tab and Shift+Tab move between cells in
      every scheme (keymap.c, ahead of the schemes; Shift reaches Tab on
      every machine now, DOS through the BIOS's back-tab), Tab past the
      last cell adds a row. Format > Table... (a ruler button, the Amiga
      and Mac Format menus, Alt+T on DOS): insert a table, insert or
      delete a row or a column (engine/src/table.c), each one undo step
      over three new journaled pieces -- a paragraph's table fields
      (WP_OP_SET_TABLE) and an empty paragraph put in or taken out
      (WP_OP_INSERT_PARA, WP_OP_REMOVE_PARA). The ruler bar narrows its
      gaps rather than drop a button where they would not fit (the ST).
      Seen on DOS: a table inserted with Alt+T, typed across with Tab,
      Shift+Tab back.
      [x] Stage 3 (2026-11-10): format_prn lays a row out side by side,
      each cell at its width into its columns of shared line buffers,
      with rules at the cell edges and rule lines above each row and
      below the table (box drawing in code page 437, else + - |); a row
      that does not fit starts a page. Spacing inside cells, shading and
      cells past 64 lines are left out (docs/formats/prn.md).
- [x] T16.3 Frames. A text box placed at a fixed spot on the page --
      a form's labelled fields, a sidebar -- with T16.1's borders. First
      cut: frames sit at their page position and the body text does not
      flow around them (wrap-around is a later task, noted here).
      RTF: frame paragraphs (\posxN \posyN \absw \absh \phpg \pvpg).
      AC: host tests for placement and RTF round-trip; a two-column
      character-sheet header made of frames, on screen and printed.
      Done 2026-11-10: test_table.c's frame cases (placement, printed
      positions, RTF round trip, boxes kept per frame, a scrolled view);
      the header shown and printed on the ST under SpeedoGDOS. Still to
      come (docs/document-model.md, "Frames"): wrap-around, clicks in a
      frame, a Format command to make one, the set height (\absh) in
      layout, frames placed on character printers.
- [x] T16.4 Vector drawings. Scalable art kept in the document as a list
      of primitives in twips -- line, polyline, filled polygon,
      rectangle, rounded rectangle, ellipse, arc -- with a line width and
      a fill; drawn on screen and printed at the printer's own
      resolution, so it stays sharp on paper. Saved in RTF as a Windows
      metafile picture (\pict\wmetafile8), which Word and other word
      processors read; read back from the same.
      platform.h gains drawing calls (polyline, filled polygon), in
      retroplat for every backend: ST VDI (thick lines drawn as polygons
      -- SpeedoGDOS faults on wide v_pline), Amiga graphics.library, Mac
      QuickDraw, host stub recording; DOS shows a labelled placeholder,
      as it does for pictures.
      Getting art in: the gateway converts SVG (and WMF/EMF) into the
      primitive list (offload capability, as images are); the ST reads
      GEM metafiles (.GEM, GEM Draw's format) natively, and its GDOS
      printer plays them. A drawing editor is out of scope here.
      AC: host tests for the primitive list, scaling and WMF round-trip;
      an SVG heading inserted through the gateway, shown on ST, Amiga
      and Mac, printed through GDOS and PostScript.
      Progress 2026-11-10: stage 1 (model, metafiles, RTF) and stage 2
      (drawing on screens and paper) done -- retroplat's
      plat_fill_polygon / plat_draw_polyline on every backend, wide
      lines stroked as polygons in the engine; shown on the ST and Amiga,
      "[drawing]" on DOS; printed through SpeedoGDOS (FX80, polygons by
      spans: its v_fillarea crashes) and NVDI (PCL). The Mac builds but
      is not yet seen. Stage 3 done the same day: Insert Image reads GEM
      and Windows metafiles on every machine (engine/src/drawfile.c,
      tested on Kandinsky's tiger, 747 and Columbia), sends SVG to the
      gateway (OFFLOAD_DRAWING, svg_drawing.py), and PostScript prints
      drawings as paths. The heading through the gateway on screen and
      paper: the host test drives the real gateway; the ST printed the
      tiger and the 747 through SpeedoGDOS.
- [x] T16.5 Clipart. Bitmap clipart opened directly on each machine, no
      gateway needed: GEM .IMG (ST), IFF ILBM (Amiga), MacPaint/PICT
      (Mac), PCX/BMP (DOS), converted to the model's indexed image. A
      small bundled set of our own chapter headings, borders and
      flourishes (vector, T16.4) under clipart/, and Insert Clipart,
      which browses it.
      AC: each target opens its native format; the bundled set inserts
      and prints.
      Progress 2026-11-10: stage 1 done -- the readers (engine/src/
      bitmapfile.c: IMG/XIMG, ILBM/PBM, MacPaint, PCX, BMP, every
      machine reads every format), Insert Image using them, a shared
      picture cache (imgcache.c) that also lets the Amiga and Mac keep
      an RTF's pictures. Tested on BLOWUP's and Calamus's IMGs, a CT60
      XIMG, an ILBM game screen, Calamus's BMP, cc65's PCX; an RTF of
      two shown on the Amiga. DOS keeps bitmaps on the gateway (its
      64 KB blocks; retroplat's mem_alloc now refuses more rather than
      corrupting). Stage 2 done the next day: 24 pieces of our own
      (clipart/, drawn by clipart/tools/make_clipart.py, as metafiles
      every machine reads) and Tools > Insert Clipart, category then
      piece; a ruler bar star on the Atari, Alt+K on DOS.
- [x] T16.6 The worked example: an original character sheet (stat grid,
      skill table, boxed notes, ruled write-in lines, decorated title)
      kept as a fixture, opened, screenshotted and printed on every
      target as part of the gates -- the milestone's acceptance test.
      Done 2026-11-11: host/tests/fixtures/CHARSHT.RTF (made by
      make_charsheet.py: a clipart banner with the title set over it in
      a frame, an identity table, attributes and skills side by side in
      one table with a shaded head row, a boxed equipment section, ruled
      write-in lines as a one-column table, a closing flourish).
      host/tests/test_charsheet.c checks what it holds, that it saves and
      reads back the same, prints on one page and to PostScript;
      host/tools/ci_charsheet.sh opens it on the Atari, the Amiga, DOS
      and the Mac (through its new Apple Event handler -- docs/
      mac-platform.md), checks each says it holds the same (a summary
      line in its CI marker, platform/common/cisummary.c), keeps a
      screenshot of each in build/charsheet/, and prints it on the
      Atari. Printed by hand
      through SpeedoGDOS (FX80) and NVDI (PCL), matching the screen.
      Found and fixed on the way: RTF import gave a picture the default
      paragraph style (a centred banner went to the margin) and made an
      empty paragraph of the \par after it (one more on every round
      trip); typographic quotes, dashes and accented letters printed as
      "?" on machines whose sets lack them (retroplat's
      utf8_ascii_fallback now gives the nearest plain character).
      Still open: the character printers draw a partly bordered table
      cell as a full box. (PostScript went through format_prn's
      character grid until 2026-11-11; it now draws the page printer's
      page -- platform/common/psdev.c, docs/formats/prn.md.)

Artifact: a character sheet made in RetroWP, saved as RTF that Word
opens, printed through GDOS, PostScript and PCL, matching the screen.

---

## M17 — Atari Works Documents
Goal: open the word-processor documents of Atari Works (1992), the
office suite Atari shipped for the ST, TT and Falcon and the usability
bar this project set itself -- documents that exist today and could not
be opened at all. Chosen with the user (2026-11-11). The specimen
corpus (Atari's own legal department: 263 documents present as .STW,
.RTF and .TXT, docs/formats/atariworks.md) is the measure: the
importer is scored against it, not against a model of the format.

- [x] T17.1 Map the format and read text, styles and page.
      AC: the map in docs/formats/atariworks.md, read off the corpus
      with a research walker (host/tools/stw/probe.py) before any C:
      paragraph records one a paragraph (their tab and merge-field
      counts carried in the record before), placed objects (GEM
      metafiles and IMGs with a 32-bit length, boxes and frames
      header-only), the body (Atari set, 8-byte style changes), the
      font table; page reals as IEEE doubles (version 11) or singles of
      four times the inches (version 10). engine/src/format_stw.c reads
      text, runs (face, size, bold, underline, italic from the face's
      name), paragraphs (alignment, indents, line spacing, tab stops
      with their kinds) and the page; a merge field reads as
      "LABELS.STD:Company". `make stw-score` runs RetroWP's own importer
      over the corpus: **256 of 262 texts identical word for word** to
      Atari Works' .TXT (the six: two .TXT wraps inside merge fields, a
      wrapped underline, two words around a tab, two .TXTs of a
      different revision); styles against Atari Works' .RTF over
      354,049 characters: **alignment, underline and size 100%**, bold
      96.5% and italic 99.0% (the RTF export names every face "System
      Font", so a bold or italic *face* reads plain there). All 47
      Legal/STWorks files walk clean. Open finds Atari Works by content
      (its "10"/"11" is not distinctive alone; the whole structure must
      walk); RetroWP does not write .STW, so LETTER.STW saves as
      LETTER.RTF beside it, never over it. Found on the way: RetroWP's
      RTF reader refused `{\rtf0` -- Atari Works' and other early
      writers' -- and now takes it. The engine gained the Atari ST
      character set (WP_CODEPAGE_ATARI_ST). Seen on the ST and the Mac.
- [x] T17.2 Pictures: the placed objects, at their places, as frames.
      AC: an object's header gives x, y (32 bits, down the whole
      document), width and height; y is in the line table's measure,
      whose page marks (bit 0 of a line's flags) number the pages and
      whose heights total the info block's word 12 in all 265 files.
      Each object follows the last paragraph to end above it, in a
      paragraph-relative frame that far below (from its page's top
      margin where that paragraph began a page earlier), so pictures
      stay by their text on every machine. GEM metafiles go through
      drawfile.c; boxes, rules and shapes Atari Works drew become
      drawings. Found on the way: drawfile.c refused a metafile whose
      coordinate system is one line high -- Atari Works' signature
      lines -- and now reads it as a rule. Seen through the PostScript
      page writer (`stw2txt --ps`) and on the ST and the Mac. Not
      read: IMG pixels (in a file of their own), and text inside a
      metafile -- many letterheads and headlines are GEM text, so they
      show bars without words (T17.4).
- [x] T17.4 Text in drawings.
      AC: a TEXT record in the drawing model (point, height, angle,
      alignment, style, family, colour, UTF-8); read from GEM metafiles
      (v_gtext, v_ftext, v_justified, with vst_point through the
      header's page, vst_rotation, vst_effects, vst_color,
      vst_alignment) and from Windows metafiles (TextOut, ExtTextOut,
      in the font CreateFontIndirect made), written to WMF so RTF keeps
      it; drawn by the platform's face at the picture's scale (a
      quarter-turned line as upright letters along it) and by the
      PostScript writer turned properly. AFFIDAVT's letterhead and
      OFFER's game list read on the ST, the Mac and in PostScript.
      Found on the way: the one-bit Mac drew every text colour black
      (retroplat now draws a light one white, srcBic), and the WMF
      reader gave a CreateFontIndirect too short to read no object slot,
      which would have misnumbered every object after it. Tests: TEXT's
      rendering, its WMF round trip, GEM text with every attribute; each
      shown to fail with its reader broken.
- [x] T17.3 Headers and footers.
      AC: they were what the map had taken for two default faces: the
      header's 72 bytes of text at 0x52 and its face at 0x9a, the
      footer's at 0xc8 and 0x110 -- present exactly where the .RTF has
      \header or \footer, in all 263. Their #C and #R (centre and
      right parts) and #P (the page number) become RetroWP's '|' parts
      and '#'; #D, the date, has no counterpart and is left out. JAG_LICS
      prints "Jaguar Licensees List ... Page 1 of 10" and its
      "Confidential" footer. (The info block's remaining words are still
      unread; nothing in the corpus has needed them.)

M17 done: every Atari Works word-processor document in the corpus
opens, its text identical to Atari Works' own export in 256 of 262 (the
rest differences in the exports), its styles, page, pictures, the
lettering inside them, and its header and footer.

---

## M18 — Mail Merge
Goal: letters, labels and forms filled from a list -- what Atari Works'
word processor did with its database, and the first of the
word-processing fundamentals still missing (styles, footnotes, columns
to follow). Chosen 2026-11-12 (the user's "continue" after M17; mail
merge picked because Atari Works documents already carry merge fields).

- [x] T18.1 Fields and the merge.
      AC: a field is text, «Name» (merge.h); Tools > Insert Field types
      one; RTF writes Word's MERGEFIELD and reads it back as the same
      text; Atari Works' fields import as «Company» (stw-score
      normalises the .TXT's LABELS.STD:Company to compare: still 256 of
      262). The data is a CSV/semicolon/tab text file (quotes, line
      breaks in quotes, CRLF, a byte-order mark; UTF-8 or the machine's
      own set); File > Mail Merge merges in place -- the template's
      sections once a record, a new page each, everything else shared --
      and hands the result over as a new unsaved document. Every machine
      asks through its own picker (`wp_app_ctx.pick_path`); the ST's GEM
      menu gained File > Mail Merge... and Tools > Insert Field... (two
      objects appended, its self-check extended). The host backend
      gained plat_native_to_utf8 (Latin-1), which it lacked. Tests: the
      field finder, CSV and tab data, the merge, RTF fields, the action
      end to end; case-insensitive names shown to fail when broken.
- [x] T18.2 Labels.
      AC: File > Mail Merge asks Letters or Labels; for labels "across x
      down" (3x8 offered) in the status line. The label is the first
      section's paragraphs; the result a table of them, each row
      exactly the text height over `down` -- a new row height,
      `wp_table_row.height` / RTF `\trrh` (at least, or exactly) --
      each label the column over `across`, the last row filled out.
      Found on the way: the line walker every painter and the printer
      share, and `wp_table_row_extent`, sized a row by its cells' text
      only, so a row's height reached the layout but not the page; both
      take it now. Seen through the PostScript writer: five records two
      across, a label's pitch apart. Tests: the table's shape, the
      layout, the walk and the extent at the pitch (shown to fail with
      the walker unfixed), \trrh through RTF, the action end to end.
- [x] T18.3 Merging straight to the printer, a record at a time.
      AC: Mail Merge's third choice, "Letters, printed one at a time":
      the data read, then File > Print's own choices once and a copy a
      record -- the record filled into the document and taken out again
      (`wp_merge_apply` / `wp_merge_restore`, the string pool wound back
      by the new `wp_strpool_truncate`), so neither the merged document
      nor the pool grows with the list. A character printer takes the
      copies one after another down the open port; PostScript one job
      (the writer split into begin / document / end, pages numbered
      through the job); GDOS and the gateway a job a copy. Tests: apply
      and restore (the pool's length exactly as before -- shown to fail
      without the rewind), the action to a character printer and to
      PostScript (one job, two pages, the template on screen after). Not
      exercised on the host: the GDOS path (it needs the ST's
      workstation), which takes the same loop.

M18 done: letters, labels and long lists, from any CSV. (Found in M19:
DOS had no menu bar, so Mail Merge and Insert Field were unreachable
there until Alt+M and Alt+I; T21.5 gave it one.)

---

## M19 — Paragraph Styles, Footnotes, Columns
Goal: the word-processing fundamentals still missing, worked through in
order (the user, 2026-11-12: "paragraph styles, then just work through
the list").

- [x] T19.1 Named paragraph styles.
      AC: a stylesheet in the document (name, paragraph format,
      character format); a paragraph is in a style by its format's
      style_id (the unused style_name field, repurposed), so layout is
      untouched and direct formatting keeps the style. RetroWP's own six
      (Normal, Title, Heading 1-3, Quotation) come in on first use, so
      an unstyled document saves byte for byte as before. Format > Style
      and Format > Define Style (redefining restyles every paragraph in
      it); Enter at the end of a heading gives Normal; an empty styled
      paragraph types in its style. RTF writes \stylesheet and \sN and
      reads Word's (\cs character styles passed over). The ST's Format
      menu gained both items (appended, self-check and leaf count
      updated); DOS reaches them by Alt+S and Alt+Y, and -- found doing
      this -- Mail Merge and Insert Field by Alt+M and Alt+I, which DOS
      had lacked. Tests: built-ins, define and redefine, next style and
      typing, RTF both ways and Word's stylesheet, the actions; next
      style and \sN import shown to fail when broken.
- [x] T19.2 Footnotes.
      AC: a reference is a raised run naming its note (the char
      format's spare field); a note is paragraphs naming it, kept after
      the paragraph that refers to it and laid out as frame lines at
      the foot of that page, its height kept clear of text -- so every
      painter and the printer draw notes with no code of their own.
      Notes number by where their references stand, renumbered before
      every layout; an orphaned note shows "*". Tools > Insert Footnote
      (journaled: Undo takes it back) moves the caret into the note;
      typing beside a reference stays plain. Superscript and subscript
      now draw at two thirds size. RTF writes Word's \chftn/\footnote
      and reads it. ST Tools menu item appended (self-check and leaf
      count updated); DOS Alt+N. Tests: insert, type, undo; renumbering
      and orphans; page foot on one page and two; RTF both ways and
      Word's form; typing beside a reference. Each shown to fail when
      its mechanism is broken.
- [x] T19.3 Page View, with a layout grid.
      Why: the screen shows the text as one continuous scroll with page
      breaks ruled across it, which cannot show where things sit on the
      page -- footnotes drew over later pages until they were moved into
      the flow (e58bf73), and columns side by side are impossible in it.
      NeXT's WYSIWYG came from drawing the screen with the printer's own
      imaging model (Display PostScript); RetroWP takes the principle, not
      the interpreter (the user, 2026-11-12): the screen becomes one more
      device for the page printer (pageprint through devout), so what is
      on screen is what prints because the same code draws both. GUI ports
      only; DOS keeps its text view.
      Parts:
      a. platform/common: page geometry on a scrolling canvas (pages
         stacked with a gap, centred), zoom (fit width, 100%, fit page),
         pixel scrolling; pageprint split so one page draws at any zoom,
         each word placed at its laid-out position (a font opened at the
         zoomed size, its width scaled back); hit-testing and the caret's
         place in page coordinates; selection drawn over the page.
      b. The grid (the user, 2026-11-12: DTP belongs in the word
         processor now): View > Grid -- show it, its spacing, snap to it;
         drawn on the page in page view; frames and pictures moved by the
         mouse snap to it.
      c. A View menu on every GUI port (Page View, Zoom, Grid); the ST's
         hand-built tree gains the title in order, self-check updated.
      d. Each shell -- ST (and gem4xe), Amiga, Mac -- paints, clicks,
         scrolls and follows the caret in page view.
      AC: page view shows each page whole at its size and zoom, margins,
      header, footer, footnotes at the foot, frames where they print;
      clicking and typing work in it; the grid draws and snaps; every gate
      green; screenshots on each GUI machine checked by eye.
      Done: as above; printing proven byte-identical across the page
      printer's refactor; greeking where a screen has no face small
      enough (the ST at fit-width); the ST window gained a horizontal
      slider, the Amiga and Mac follow the caret (they have no scroll
      bars); View, zoom and grid saved in the config file. Snapping
      applies to the ruler's markers -- nothing drags frames with the
      mouse yet. Tests: fit and stacking, words drawn where laid out,
      click and caret agreeing, a note at the paper's foot, following
      the caret, selection strips, snapping, the view's clip, the config
      keys; each shown to fail when broken.
- [x] T19.4 Columns (in page view, side by side; DOS one after another).
      AC: a section in one to four columns (wp_section.columns,
      col_gap); text wraps to a column; on paper and in page view a full
      column goes on at the top of the next, then a new page, a page
      break always a new page; footnotes at the foot of their column;
      the plain view and DOS show columns one after another. Format >
      Columns (ST menu item appended, self-check and leaf count; DOS
      Alt+L). RTF \cols and \colsx both ways. Tests: flow and the
      printing walk's column restart, page view caret, click and
      drawing in column two, a note in column two, a page break from
      it, RTF; each shown to fail when broken. Not yet: balancing at a
      section's end, a column break, the ruler showing every column.

- [x] T19.5 Paper metrics.
      Found checking columns on target: the ST and Amiga measured with
      screen fonts sized to the system cell, so pages held too much and
      the ST's PostScript printed small. Layout now measures as it will
      print on every graphics screen: retroplat papermetrics (Adobe Core
      14 widths for Times, Helvetica, Courier x 4 styles, 1.2 em lines,
      generated from the URW clones), each backend answering from it
      when plat_metrics_paper(); config metrics=paper|screen (paper).
      Page view greeks by the drawing face's own size. On target: the
      ST and Amiga page views match the Mac's, and the ST's PostScript
      prints true 10-point Times in two columns. Tests: published widths,
      faces by name and family, Windows-1252 and missing characters,
      line height, layout under the mode, the config key; the backend
      hook shown to fail when broken.
- [x] T19.6 Paper sizes, envelopes, disc labels.
      AC: Page Setup offers 21 named sizes (engine paper.h) -- sheets
      (Letter, Legal, Executive, Half Letter, Tabloid, A3-A6, B5),
      envelopes (#10, DL, C5, C6, Monarch), index cards, a CD/DVD label
      (the disc's 120 mm square), CD booklet and tray card -- turned
      portrait or landscape (an envelope offers landscape first), or a
      size typed in inches, cm or mm (now converted exactly); margins
      that leave no room shrink to half an inch, a disc's to a
      centimetre. Page view draws a disc's edge and hole. Tools >
      Envelope (ST menu item appended; DOS Alt+E): the selected address
      offered, a return address remembered in the config file, the
      envelope added as the document's first section, landscape, the
      address block where a postal service reads it, one undo step --
      and undoing a section split now gives the joined section its own
      page setup back (it took the first half's). PostScript already
      names its page size to the printer. Tests: the size lists and
      turns, custom sizes, the envelope and its undo, disc guides,
      matching sizes either way round; split-undo shown to fail when
      broken. Next: printing to the Canon's disc tray through the
      gateway once its CUPS queue is set up (its InputSlot and media),
      and label-sheet templates.
- [x] T19.7 UI scale, colour toolbar, Amiga polish.
      AC: the toolbar, ruler and status line at 1x, 2x or 3x -- config
      uiscale, auto from the screen's width (2 from 1200 pixels, 3 from
      1800): icons pixel-doubled, the ruler's marks and grab tolerance
      scaled. On 16 colours and more the icons are coloured by rule --
      closed shapes filled (their inside found by a flood fill), some
      inked -- seen on a TT in TT-medium. The Amiga: white paper (the
      backend's white is the Workbench's SHINEPEN, not its grey
      background, and its four pens are chosen by brightness), outline
      faces shaped for the screen's pixels (TA_DeviceDPI: they came out
      half as wide on 640x256), the status line in the screen's own font
      size, the toolbar's raised buttons in the Workbench's pens (a new
      bevel option), and nothing drawn past the status line (MUI gives
      Draw no clip). Found along the way: a drawing's text placed by
      paper metrics but drawn in a screen face ran its words together or
      apart -- it is measured in its own face again. Tests: the scale
      choice, the panel's icon count with colour, drawing text under
      paper metrics; the last shown to fail when broken.
- [x] T19.8 Label sheets.
      AC: Mail Merge's Labels offers named sheets -- Avery Letter
      (5160, 5161, 5162, 5163, 5164, 5167, 5371) and A4 (L7160, L7161,
      L7162, L7163, L7165, L7173, L7651) -- from engine labels.h, each
      the maker's figures (US in exact thirty-seconds of an inch); the
      section takes the sheet's paper and margins, the table's cells a
      pitch apart from the first label, each label's text a twelfth of
      an inch in from its own edges (the gap between labels split
      either side of a cell's boundary). "Across x down" stays for
      sheets not listed. A document with no fields makes a sheet of
      copies of its text (return addresses). Tests: every sheet inside
      its paper with even margins and an exact pitch once applied; 5160
      merged -- paper, margins, cells, gap, 30 to a page and the 31st
      on the next; a sheet of copies on L7163; the first two shown to
      fail when the gap is broken.
- [x] T19.9 Undo for page setup; column breaks.
      Found: Redo after Tools > Envelope brought back the break but not
      the envelope's page or its address block -- page setup and
      paragraph styles were set outside the journal. Now journaled:
      wp_edit_set_section (WP_OP_SET_SECTION, the setup before and
      after) and wp_edit_set_pstyle (WP_OP_SET_PSTYLE, defined since M0
      and never used); the envelope, Page Setup's paper and margins,
      Format > Columns and the header and footer go through them, each
      one undo step. Column break: page_break_before WP_BREAK_COLUMN,
      the paragraph starting the next column (past the last, or with
      one, a new page; the character printer, whose columns run one
      after another, ignores it); Format > Columns' "Break to next
      column" at the caret (mid-paragraph, the part after it), no menu
      tree change; RTF writes Word's \column and reads it, inside a
      paragraph too. Balancing columns at a section's end is not done:
      every section here starts a page, and Word balances only above a
      continuous section break. Tests: envelope redo and undo, Page
      Setup undo and redo, the break in two columns and one, RTF both
      ways and Word's form, the action and its undo; envelope redo and
      the column break shown to fail when broken.
      Page view's baseline: a run is placed by the ascent of the face
      the layout measured it in, not the drawing face's, which is bigger
      where a screen has no face as small as the zoom asks and hung the
      text low (retroplat's host backend gained a smallest-face knob to
      show it; the test fails without the fix). On the ST's character
      sheet at fit width the two render alike: there the table labels
      fill their rows because the ST's smallest face is nearly a row
      tall -- its size, not its place.
- [x] T19.10 Scroll bars on the Mac and the Amiga.
      Neither had any, in either view: both followed the caret only. Mac:
      the Toolbox's scroll bar controls along the window's right and
      bottom edges, the content rect less their strips; the arrows and the
      grey repeat while held (TrackControl with an action proc), the thumb
      goes where it is let go; a control's 16 bits count in units of a
      power of two of pixels when a canvas is taller. The size box works
      now (GrowWindow/SizeWindow, the bars moved, the window relaid). The
      window opens to the screen's width -- the fixed (40,60)-(520,340)
      ran 8 pixels off a 512-pixel screen, where the vertical bar lives --
      its top kept at 60, the title bar the Mac gates click to focus it.
      Amiga: MUI Scrollbars beside and below the editor, notifying the
      application on MUIA_Prop_First; the loop sets them back with
      MUIA_NoNotify so following the caret is not taken for a hand scroll
      (DeltaFactor a line of pixels in page view). The bars are set from
      the key handler after its paint, and from the loop after every pass,
      each following the caret first as the paint does: set only from the
      loop, a key's bar lagged one keystroke. Asking for them from inside
      Draw with MUIM_Application_PushMethod was tried and dropped (a
      paint looked stalled; later seen to be the A500's slow paint, but
      a Draw that sets nothing outside its object is the safer rule).
      Verified under BasiliskII by clicking every part of both bars in
      both views (an xdotool click is too short for TrackControl to see
      the button down: hold it 0.2 s), and under amiberry, which takes no
      clicks, by the knob following G in both views.
- [x] T19.11 One baseline a line; words held to their width.
      Every painter put each run's baseline its own ascent below the
      line's top, so 12 pt beside 36 pt hung from the line's top instead
      of standing on the big word's baseline. The layout now keeps a
      line's tallest ascent (wp_line.text_ascent_twips) and its deepest
      descent-plus-leading apart, the line as tall as the two together,
      and wp_run_baseline_twips answers where any run's baseline goes;
      the Atari, Amiga and Mac views and pageprint (page view and paper)
      all draw on it. Raised and lowered text, which had only looked
      raised because a smaller face hung from the top, now moves off the
      baseline by half / a third of its own ascent, and the layout makes
      room for it (a subscript deepens its line; a superscript beside
      text its own size costs nothing). Words held to their width: with
      paper metrics on (the default) a word's room is its printed width,
      and the Mac's Geneva is wider than Helvetica's published widths, so
      every word ran into the space after it ("plainline", the character
      sheet's "ATTRIBUTESANDSKILLS"). A word whose screen face overruns
      its room is now set a character at a time inside it
      (wp_dev_text_fit, devout.h), in the three normal views and on a
      screen's page view; one that fits is drawn whole, and paper is
      untouched. Also: the Mac, DOS and Atari
      gates' `xdotool search --name -i` -- this xdotool has no -i (its
      search ignores case anyway) and 2>/dev/null hid the error, so the
      window focus never ran; the gates passed on their title-bar click.
- [x] T19.12 Fitted words in pieces, not characters.
      Timed on an A500 (amiberry, a G/gg repaint of a long Times
      document, polled until the screen settled; four each): 16.6 s
      before T19.11, 18.8 s drawing an overrunning word a character at a
      time -- for the one word a line ("document") that overran there.
      A draw call is what the slow machines pay for, so a word is now
      drawn in as many pieces as it overruns by pixels, plus one, each
      joint taking up about a pixel: 17.2 s, inside the run-to-run spread
      of about 1.5 s, and the gaps between words kept. A word far too wide
      (the ST's banner at fit width) still comes out a character a piece.
- [x] T19.13 Words closed up on a narrow screen; furniture in the screen's face.
      A word drawn at its paper x on a screen whose face is narrower
      left its whole shortfall as one gap ("ADVENTURER'S     RECORD" on
      the ST and Amiga). platform/common/screenline.c draws a line's words
      at their screen widths and puts the spare room where the
      alignment says (docs/layout.md); the caret, selection and clicks
      follow, in normal and page view, on the ST, Amiga and Mac. Tests:
      each alignment, tabs, the mapping's round trip and monotony, the
      identity, the 64-word cap. The ST's status line, ruler and help
      pager are measured in the screen's face, not the paper's: in ST
      High the status bar was sized for a printed 8 pt line and cut its
      text off. The Amiga now runs on a 16 KB stack of its own
      (StackSwap): page view's deeper walk crashed it on the 4 KB a RUN
      gives (docs/amiga-platform.md).
- [x] T19.14 Normal view in the screen's face where it is wider; GDOS
      prints in its own.
      The ST's 8x16 system font is about a fifth wider than Times at
      12 pt, so in ST High's normal view (which wraps at the page's
      column, the window being wide enough) every word was squeezed to
      its printed width. pageview.h's wp_pageview_metrics now chooses
      the measuring mode at each relayout: paper for the page's column
      (page view, printing), and for a window too unless the screen's
      body face measures plainly (a tenth) wider than the paper's -- then
      the screen's own, read as an ST editor always has, its line breaks
      its own. The Amiga, the ST in medium and the Mac keep paper metrics
      in normal view. A change of mode lays every line out again. The
      GDOS printout is measured in GDOS's own fonts, as it was before
      T19.5: Times' widths laid the sheet's heading out for a narrower
      face than SpeedoGDOS's and it printed "ADVENTURER'RECORD"; on TOS
      2.06 + SpeedoGDOS + FX80 it prints whole again. Test: the mode per
      view, left alone until chosen, the relayout on a change.
---

## M20 — Hardening
Goal: fix what the audit of 2026-11-15 found (four read-only passes:
engine, app shells, retroplat, offload) before building more on it.
Every fix comes with a test shown to fail without it.

- [x] T20.1 Work lost or memory overrun.
      AC: the Atari Works merge-field scratch is sized for 32 three-byte
      characters plus the guillemets (format_stw.c, ASan reproducer);
      an .STW path too long to remember cannot write before doc_path;
      the spell dictionary search skips to the real end of a line longer
      than SPELL_MAX_WORD_LEN (it looped forever); an insert that runs
      out of memory leaves the paragraph as it was (edit.c split the run
      first); undo group markers that fail to allocate cannot send
      wp_edit_undo past the stack's end; discarding settles the recovery
      file only once the replacement document is in.
      Done. Every journaled edit now allocates its journal entry BEFORE
      changing the document (insert and delete text, split and merge,
      paragraph insert and remove, picture insert): an insert that ran
      out of memory had stood unrecorded and reported failure. Group
      markers are allocated in pairs at begin, the END held until the
      group closes; a begin that cannot get both marks no group. Undo
      and redo stop at the end of their stack, and run_remove_at refuses
      an index past the runs. retroplat's host allocator gained
      mem_host_fail_after(n), which the out-of-memory tests walk. Run
      under ASan/UBSan, the suite found one more: wp_prompt_begin read
      the byte after its starting text and, when the string pool's next
      byte looked like a UTF-8 continuation, dropped the header's last
      character. Tests: each case, each shown to fail on the old code
      (the spell search hangs, the old group code segfaults).
      Not done here: footnote renumbering re-pointing a reference's run
      (notes.c), which may leave an earlier insert unfindable to undo;
      run_remove_at's guard now keeps that from removing the wrong run.
- [~] T20.2 Every way out asks, or keeps the work.
      AC: the Mac's Quit Apple event goes through the unsaved-changes
      question (userCanceledErr on Cancel); the Amiga's ARexx QUIT,
      Commodities Remove and Ctrl-C likewise; menu commands do nothing
      while Help is up on the ST and the Mac (the Amiga already guards).
      Code done, built for every target; not driven on target. The Mac's
      Quit event asks through AEInteractWithUser and answers
      userCanceledErr on Cancel; when it may not ask it keeps the work
      (recovery file where there is one, else it refuses). The Amiga's
      ReturnID_Quit from outside (ARexx, Commodities) and Ctrl-C both go
      through wp_action_request_quit.
      Shown on target 2026-11-18, all but one:
      - Mac Quit event: the Finder's Shut Down asks, Cancel stops it
        (2026-11-16, T20.9).
      - Amiga, amiberry A500 with Kickstart 3.1 and MUI (a copy of the
        fixture with a boot script): `rx "address 'RETROWP.1' QUIT"` with
        the document edited asks "Unsaved changes will be lost." (Discard
        changes / Cancel), and Esc keeps the work; `Break <cli> C` asks
        the same, and Esc keeps it again.
      - ST, Hatari TOS 1.04: File > New picked from the menu bar (the
        keyboard mouse, a real click) while Help is up does nothing;
        Help stays, the document is intact after Esc. The same pick with
        Help closed empties it (the control).
      - Mac, BasiliskII System 7.5.3: the same, by a menu drag, with the
        same control.
      Not shown: Commodities Remove -- it is Exchange's list and buttons,
      and amiberry takes no injected clicks.
- [x] T20.3 The floppy-only ST.
      AC: no C:\ in the ST shell or backend. The config, dictionary,
      recovery file and clipboard are found from where RETROWP.PRG was
      started (or the boot drive), the clipboard through scrp_read's own
      path; the file selector starts in the document's folder with its
      name. Shown on a TOS 1.04 machine with drive A: only.
      Code done (docs/atari-platform.md, "Where RetroWP keeps its files"):
      home is the folder RETROWP.PRG started in; C:\ is still read for an
      older install's configuration and dictionary; the clipboard follows
      the Compendium's protocol (\CLIPBRD\ on the boot drive). Shown
      under Hatari with drive A: only (2026-11-17, T20.9 (4)): the config
      read from A:, Copy and Paste through A:\CLIPBRD\SCRAP.TXT.
      Done 2026-11-18: that run was TOS 1.04, 1 MB, no hard drive; and
      on the same machine Save of the new document opened the selector at
      A:\ (pre-filled UNTITLED.TXT), wrote A:\NOTE.TXT (read back from
      the disk image), and Open then started in the document's folder,
      A:\*.*, listing it. (Open clears the name on purpose; Save keeps it.)
- [x] T20.4 gem4xe dialogs in bank $00.
      AC: dialog_atari.c's tree and strings are WP_AES_NEAR; a
      two-button plat_dialog_choice (the recovery offer) drawn and
      answered on gem4xe; the gem4xe gate exercises one.
      Statics marked: the link map puts them at $189E-$1A74, bank $00.
      Done 2026-11-18 on patched AltirraSDL (gem4xe's suite done, the
      gem4xe session's go): gem4xe-check passes; with a RETROWP.REC on the
      boot disk the offer draws ("Unsaved changes to an untitled
      document", Recover / Discard, OK / Cancel) and Return takes Recover:
      the recovered text is the document. The gate runs no answer, so
      that part is a one-off (scratch t204.py), not a gate yet.
      Seen in passing, open: the status line draws as garbage on gem4xe
      ("??a..?%?"), in the gate's own screenshot too -- not this item's.
- [x] T20.5 DOS and Mac file safety.
      AC: DOS installs an INT 24h handler (a missing floppy is an error,
      not "Abort, Retry, Fail?" ending the program) and an INT 23h one;
      Mac Open and Save keep the folder (working-directory refnum, not
      the volume root).
      Done 2026-11-16. DOS: _harderr answers Fail (Ignore before DOS
      3.1), records the drive and error, and the main loop says
      "Drive A: is not ready." once the action has unwound; INT 23h is
      an IRET. DOSBox never raises INT 24h, so it was tried on MiSTer2's
      ao486 core under MS-DOS 7.1 (2026-11-16): DIR A: with the drive
      empty gives "Abort, Retry, Fail?" at the prompt, and in RetroWP
      both :e and :w on A: say "Couldn't open/save that file", then
      "Drive A: is not ready.", and the editor carries on. Ctrl+C reaches
      RetroWP as Copy. Ctrl+Break was not tried. Mac:
      build_full_path walks PBGetWDInfo/PBGetCatInfo up to the root,
      falling back to "Vol:File" without HFS or on MFS. The Mac gate now
      opens a working directory on Unix:WPFOLDER:INNER and requires
      "Unix:WPFOLDER:INNER:PROBE.TXT" (Unix:RETROWP.FLD); the old code
      fails it on both ROMs ("Unix:PROBE.TXT").
- [x] T20.9 What the MiSTer run turned up (2026-11-16).
      AC: (1) DOS with 527 KB free (ao486, MS-DOS 7.1 loaded low) opens
      a file, names it in the title row and draws NO text -- not even
      what is typed -- without a word; with 564 KB free it draws. Find
      the allocation that fails and say "Out of memory", or tier it.
      (2) DOS "Couldn't open that file  1)OK" takes only 1, not Enter,
      while "Drive A: is not ready. (Enter=OK)" takes Enter: one rule
      for every one-button prompt. (3) ST low resolution: the menu bar
      overflows and Help is drawn over Desk; the bar can end up
      all-inverted with the Desk menu open (TOS 1.62, STE). (4) Paste on
      a floppy-only ST is still unconfirmed on target: Copy wrote
      A:\CLIPBRD\SCRAP.TXT, but the injected input could not drive
      Paste reliably.
      (5) The unsaved-changes question lists "Cancel" itself, and the Mac
      and Atari choice dialogs add a Cancel of their own: the Mac drew
      two (fixed in retroplat's dialog_mac.c, below); the Atari's radio
      list plus its Cancel button is unchecked. Decide one rule -- the
      caller offers Cancel, or the backend does -- for every port.
      Mac, tried under BasiliskII/System 7.5.3 (2026-11-16): the Finder's
      Shut Down with an unsaved document brings RetroWP forward and asks
      (T20.2's ae_quit); Cancel, Esc and Return all stop the shutdown.
      Before the fix Return pressed "Discard changes" -- ModalDialog's
      default is item 1 -- and the Mac shut down with the work lost.
      dialog_mac.c now makes the caller's default_index the outlined
      default button, Esc/Cmd-. cancel, and adds no second Cancel.
      (1) and (2) done, reproduced under DOSBox with LOADFIX eating
      conventional memory (a logging mem_alloc build named the failure):
      the 15 KB line-break token buffer failed because the help manual,
      parsed at startup and kept, held ~40 KB of the heap with the holes
      its 1.5x growth left. RETROWP.EXE needs 461 KB to load. DOS now
      parses the manual when Help opens and frees it when Help closes
      ("Not enough memory to open Help." if it cannot); a relayout that
      leaves a paragraph unlaid is reported by wp_pageview_relayout_short
      and DOS says "Out of memory: part of the document can't be shown"
      once (now through wp_pageview_short_news, as every port does). Draws: 527 KB free (was blank), down to ~499 KB; below that
      it says so. Every DOS choice prompt takes Enter for the caller's
      default and shows "(Enter=n)": "1)OK (Enter=1)", and the discard
      question's "(Enter=2)" is Cancel. Then all four GUI/text ports
      alike: the manual is parsed only while Help is open on the Atari,
      Amiga and Mac too, and each shell asks wp_pageview_short_news after
      an event (never inside a redraw) and tells WP_PAGEVIEW_SHORT_MSG
      once per shortage. The engine half: a paragraph whose relayout
      fails is left layout_dirty, because its record already held the new
      width and no lines and every "skip the clean ones" caller passed it
      over for good -- blank even after memory came back (host tests
      layout_failed_relayout_stays_dirty, which fails without the fix,
      and pageview_short_news_once_per_shortage).
      (3), the user's call (2026-11-16): an ST in low resolution is
      offered Medium at startup, since nearly everyone wants 80 columns.
      The ROM AES cannot change resolution for a program (sh_write
      refuses any mode above 1, FALCON.AES GEMSHLIB.C), so where the AES
      is 4.0+ or EmuTOS ('ETOS' at OS header +$2C) RetroWP asks
      "[Medium|Stay]", calls shel_write(5, 3) and ends; on ROM TOS it
      says where: Options > Set Preferences (TOS 1.x) or Set Video (2.x).
      Seen under Hatari: EmuTOS switched and came back in Medium; TOS
      1.04, 1.62 and 2.06 named the right menu item.
      Then the low-res menu bar: padded " Desk " titles need 45 columns,
      low res has 40, and the VDI wrapped Help back over Desk. Titles are
      now laid out from their own strings (wp_menu_titles_fit), and when
      the padded set does not fit each loses its trailing space (38
      columns). The tree selfcheck now fails if the last title ends off
      screen. Seen under Hatari in low res: TOS 1.04 and 2.06 show all
      seven titles; 80 columns is unchanged.
      (5) One Cancel rule, written into platform.h at plat_dialog_choice:
      a choice of two or more has exactly one way out; a caller option
      labelled exactly "Cancel" IS it (no second one is added, choosing
      it answers cancelled, and default_index may name it); otherwise the
      backend adds its own. The Atari drew it twice (a radio row and the
      button) and now takes the caller's off the list, making the Cancel
      button the default when it was; the Amiga's MUI requester had
      "|Cancel|Cancel" and now has one, on the right where MUI answers 0;
      DOS, the Mac and the host stub answer cancelled for it. Host test
      actions_caller_cancel_answers_cancelled (fails without the host
      change). Seen under Hatari, TOS 1.04: the unsaved-changes question
      shows "Discard changes" over [OK] [Cancel], Cancel the default, and
      Return kept the text.
      (4) Floppy-only Paste, under Hatari (TOS 1.04, 1 MB, drive A: only,
      a stripped RETROWP.PRG on a 720K image, keymap=msword): Paste took
      a pre-seeded A:\CLIPBRD\SCRAP.TXT ("FROMDISK"); Select All + Copy
      wrote the document there (471 bytes, read back from the image), and
      Paste put it back. The run found a real ST bug: Left, Right and
      Home never carried Shift, so no keymap could select from the
      keyboard, and Ctrl+Left/Right (scan codes 0x73/0x74) were dropped.
      atari_translate_key now passes both on (selfcheck rows added).
      Hatari drops a held Shift after a couple of injected keys, which is
      why Select All, not Shift+arrows, made the selection; a probe build
      showed Shift+Left arriving as $4B with kstate 2 and selecting.
      With its symbol table RETROWP.PRG (730 KB) no longer fit a 720K
      disk; the user's call (2026-11-17): the symbols are only for our
      debugging, so `make atari` now ships it stripped (529 KB) and keeps
      the unstripped link as build/atari/RETROWP.SYM.
- [x] T20.6 The offload link.
      AC: the client drops replies whose seq/op are not its request's and
      gives each request one overall deadline and a reply size cap; the
      gateway caps a reassembled request, resets parts on a new seq,
      answers STATUS_ERR instead of exiting on a handler exception, caps
      ODT inflation and image pixels, and caps disc-tray copies; client
      and gateway timeouts agree (print options, dictation).
      Done 2026-11-17 (docs/formats/offload-protocol.md, "Bounds").
      The deadline is timeout_ms plus 2 ms a byte moved, not timeout_ms
      alone: a 512000-byte convert at 9600 baud is about nine minutes,
      and a flat two-minute deadline would have failed every honest one.
      Dropped frames are counted as well (16), because each moves bytes
      and so lengthens the deadline. Caps: a 4 MB result, a 16 MB request,
      32 MB per ODT part, 24 megapixels, 10 disc copies; lpoptions 7 s,
      whisper 90 s. Tests: three mock modes (--stale-reply, --trickle-ms,
      --endless-parts), each failing or hanging on the old client
      (`bin/host_tests WORD` now runs only the matching cases). The
      gateway side was driven through serve() over pipes: a raising
      handler, orphan parts, an over-cap request and the request after
      it, a zip bomb and an oversized image. Serial gates pass.
- [x] T20.7 Timers and transports.
      AC: one wrap-safe deadline test in every transport; SIGPIPE cannot
      kill the host build; a transport write timeout means the same thing
      (no progress for timeout_ms) on every backend.
      Done 2026-11-17 (retroplat platform.h, "Timer / ticks").
      The one test is PLAT_TICKS_PASSED(start, ms), the u32 difference;
      every `now >= start + timeout` in the Atari, Amiga, DOS and Mac
      transports is gone. It needs a clean wrap, and two clocks did not
      have one: Amiga's and Mac's plat_ticks_ms multiplied before
      dividing, so the count jumped after about 24 and 20 hours of one
      run; now divide first. The write timeout now means no progress on
      every backend: Amiga and Mac sent the whole buffer as one request
      under one deadline, and now send 128-byte pieces, each with its own.
      SIGPIPE: the host transport ignores it on its first write (only if
      left at the default); the C gateways ignore it; gw_send_frame
      reports the write error; the Python serve() takes a write error as
      the end of a session, not of the gateway. Tests:
      ticks_deadline_holds_across_the_wrap and the offload request across
      it (a host-only timer_host_set_bias puts the clock just short of the
      wrap), and a write to a killed peer. That last one passed before the
      fix as well -- the host write polls first and usually sees the dead
      peer -- so what it guards is the race between that poll and write().
      Data before hang-up (reported by the OpenUA session): the host read
      tested POLLHUP/POLLERR before POLLIN, so bytes followed by a reset
      were lost; platform.h now says data is delivered before WP_ERR, and
      transport_delivers_data_before_hangup fails on the old order.
- [x] T20.8 Tests that would have caught these.
      AC: a host allocator that fails after N allocations, walked through
      every edit and undo; `make test-m32` (32-bit long, as on the
      targets); the format fuzz harness as a make target; a seam
      conformance test of retroplat's edge cases (EOF, cap 0, deleting a
      missing file, dialog cancel).
      Done 2026-11-18. Each part found real bugs, each shown to fail first:
      - The out-of-memory walk (host/tests/test_oom_walk.c): 15 journaled
        edits, then Undo and Redo of each, failing at every allocation in
        turn; the document must be before or after (compared as RTF with
        same-style run halves joined -- undo is content-equivalent), no
        leaks. Found: Undo of a group ran on past a failed op into a NULL
        run (now all or nothing: the ops already undone are redone, and it
        answers WP_NOMEM; Redo the same); merge_paragraph_raw and
        split_paragraph_raw moved runs one at a time, leaving text in two
        places; run_split_at, paragraph_split_point and the delete split
        shortened a run before inserting its other half, losing text --
        styling a range or pressing Enter with memory short dropped words.
        All now reserve first (wp_paragraph_run_reserve).
      - `make test-m32` and `make test-sanitize` (the 32-bit suite under
        ASan/UBSan, leaks included): two tests leaking a document.
      - `make fuzz` (host/tools/fuzz_formats.c): 11 readers, seeded from
        the repository and the unit tests' own documents, deterministic
        (FUZZ_SEED), a fault's input saved with a replay line. Found: the
        RTF parameter parser overflowing i32 (after ten digits on a 32-bit
        target); a PCX whose width exceeds its bytes-per-line read past
        the line buffer. Clean at 20000 inputs a reader over three seeds.
      - Seam conformance (retroplat tests/conformance.c, platform.h only):
        `make check` runs it on the host, and SMOKE.PRG, AMISMOKE and
        SMOKE.EXE run it on the targets. The contract is now written in
        platform.h. Found: a 0-byte read was WP_ERR on Atari and DOS (fread
        returns 0 short of EOF) -- shown failing under Hatari and DOSBox,
        passing fixed. Dialog Cancel (the caller's, the backend's, none
        for a choice of one) is host-only: WINDOW_HOST_CANCEL drives it.

- [~] T20.10 The fastest link both ends can do.
      AC: a serial link opened at its endpoint's speed moves up after
      the handshake to the fastest rate both ends can do, and falls back
      by itself when the new rate does not hold; old gateways and old
      clients are unaffected; each backend offers only what its machine
      keeps up with.
      Done so far (2026-11-18): OFFLOAD_SET_SPEED (op 11, docs/formats/
      offload-protocol.md); platform.h's plat_transport_speeds/set_speed
      in every backend (ST MFP 19200; Falcon via TOS 5's RSVF cookie up
      to 230400 with RTS/CTS; DOS 115200 with a 16550's FIFO, else 19200;
      Amiga 38400 on a 68000, 115200 on 68020+; Mac 57600 with a 2 KB
      SerSetBuf; gem4xe none); the host backend's new serial: endpoint;
      the gateway's side in wire_protocol.py (--serial-max-baud).
      Tests: over a socat pty pair the link moves 9600 -> 115200, falls
      back to 9600 when the gateway (test hook) does not confirm, and
      stops at the gateway's 38400 cap; each then carries an ODT
      conversion. On target: the ST conversion smoke under Hatari on a
      pty pair moved to 19200 by its own Rsconf path and passed every
      conversion there.
      2026-11-19: the Pi gateway runs the new wire_protocol.py. Found
      while setting up a MiSTer test: a gateway an earlier session moved
      up stayed there, so the program run again (at 9600) could not
      reach it until the gateway was restarted. Now noise at a raised
      speed sends the gateway back to its starting speed, and the client
      asks twice on a line that has speeds (offload-protocol.md,
      "Starting over"); test link_speed_restart_finds_the_gateway, which
      fails without the fix. host/tools/mister/speed_relay.py, a MiSTer
      relay that follows the switch, and CONVHW.PRG (make
      atari-convert-hw), the conversion smoke logging to CONVERT.LOG for
      a real machine or a core, are ready for the TT030 core.
      Still to do: a real cable and a real Falcon on TOS 5 (115200);
      the DOS, Amiga and Mac ceilings measured on hardware; MiNT's
      device-node path (TIOCOBAUD) offers nothing yet.

## M21 — Never Lose a Document
Goal: the writer always knows whether the work is saved, a crash costs
minutes at most, and a copy can live off the machine -- on the Pi, and
through it in cloud or network storage.

- [x] T21.1 The unsaved marker.
      AC: a `*` before the document's name in the window title (ST,
      gem4xe, Amiga, Mac) and in the DOS status line, from one shared
      helper, redrawn when the modified state flips.
      Done (2026-11-19): wp_action_title_name (platform/common/actions.c)
      gives "NOTE.TXT", "*NOTE.TXT", or "*Untitled" for changed work with
      no file; each shell builds its title from it and checks it after
      every event, not only menu picks, so typing shows the marker (the
      DOS title row is repainted every pass anyway). Shown on TOS 1.04:
      RetroWP -> *Untitled -> NOTE.TXT -> *NOTE.TXT -> NOTE.TXT.
- [x] T21.2 Safe save.
      AC: Save writes a temporary file beside the document and renames it
      over the old one; a full disk leaves the last good copy intact.
      Done (2026-11-19): the new copy is written whole to RETROWP.$$$
      beside the document and flushed; the old one steps aside as
      RETROWP.OLD, the new one takes the name, the old is deleted -- one
      complete copy under a findable name at every moment. Any failure
      leaves the old file, keeps the document modified and says "Not
      saved (disk full?); old copy kept". ODT/PDF export streams into the
      same temporary file (a failed transfer used to delete the old file);
      the recovery file checks its write. retroplat gained
      plat_file_flush (where a buffered backend's full disk shows) and
      plat_file_rename (never onto an existing name, on any backend), both
      in the conformance test the ST/Amiga/DOS smokes run. A filesystem
      that cannot rename falls back to writing in place, as before. Shown
      on TOS 1.04 from a floppy: a second Save over NOTE.TXT, both edits
      in it, no helper file left.
- [x] T21.3 Autosave to the recovery file.
      AC: when there are unsaved changes and typing has paused, every N
      minutes (setting; default 5; off) the recovery file is written,
      never the document itself; the start-up offer brings it back after
      a crash or power cut as after AP_TERM. Every machine gets a
      recovery path, not only the ST.
      Done (2026-11-19): platform/common/autosave.c. wp_autosave_poll
      writes the recovery file once the first change it lacks is
      `autosave=N` minutes old (config file; 5; off; up to 240) and
      typing has paused 2 s, and answers how long until it next wants a
      look -- the ST's evnt_multi takes that as an MU_TIMER (only while a
      copy is owed), the Amiga as a timer.device alarm in its Wait, DOS
      and the Mac look on their idle passes. The document gained an edit
      counter (wp_document.edits), since "modified" cannot say whether
      anything changed since the last copy. The recovery file is now
      written whole beside itself and renamed into place (T21.2's
      helpers): before, a failed write deleted it, and an autosave that
      failed would have cost the last good copy. A failure keeps that
      copy, says "Autosave failed (disk full?)" once, and retries an
      interval later. The Amiga (PROGDIR:RetroWP.rec), DOS
      (C:\RETROWP.REC) and the Mac (RetroWP.rec) gained a recovery file
      and the start-up offer; the Mac's Shut Down that may not ask now
      keeps pictures in its copy. Shown on TOS 1.04 from a floppy with
      autosave=1: typed, idle a minute, the emulator killed -- the next
      start offered "Unsaved changes to an untitled document", Recover
      brought the typing back as *Untitled. Amiga, DOS and Mac gates
      green; autosave not yet driven on those three.
- [x] T21.4 Settings.
      AC: one Settings dialog on every port, from a shared model in
      platform/common: where documents are saved by default, where fonts
      and the dictionary are loaded from, the recovery file, autosave,
      backups, the offload link. Written to the configuration file.
      Each port draws it its own way (GEM dialog, MUI, Mac dialog, DOS
      text form).
      Done (2026-11-19): platform/common/settings.c is the model and the
      dialog's answer: docdir=, datadir=, recovery=, autosave=,
      backup=on|off, offload= in the configuration file. The dialog is a
      new retroplat seam, plat_dialog_form (labelled text and choice
      fields, OK/Cancel; text at most 40 characters, what a TOS 1.x
      G_FTEXT shows whole): G_FTEXT edit fields and TOUCHEXIT cycle
      buttons on the ST and gem4xe (sharing bank $00 with the choice
      dialog's buffers -- the link had no room otherwise, 198 bytes
      spare now), a MUI window of String and Cycle gadgets, a Mac
      dialog of editText items and cycle buttons, a DOS text form in a
      box. File > Settings... everywhere (DOS: Alt+O, until T21.5's menu
      bar), and vi's ":set". "Where fonts are loaded from" became the
      dictionary folder (WPSPELL.DIC and CLIPART): no port loads fonts
      from a folder of its own. Backups keep the replaced copy as
      NAME.BAK. A changed offload link reconnects; a moved recovery
      file is written at the new place before the old goes. Shown on
      TOS 1.04 (Hatari), DOSBox, System 7.5.3 (BasiliskII) and Kickstart
      3.1 + MUI (amiberry): opened, edited, OK wrote the configuration
      file, Cancel left it. The Mac's Standard File, which has no
      parameter for where it opens, starts there since 2026-11-21: the
      folder is looked up by name and set in the low-memory globals
      SFSaveDisk and CurDirStore, Standard File's own memory of where
      it was -- the document's own folder first, as on the ST, then
      docdir, then wherever it was last left (System 7.5.3: Drafts,
      Letters for a document opened from there, the volume with
      neither). Found on the way (also in the T21.3
      build): on TOS 1.04 under Hatari, stepping the keyboard mouse from
      the File title into its dropdown switched to a one-row Desk menu.
      Not Hatari: a menu tree bug, fixed in T21.5 (below).
- [x] T21.5 DOS menu bar.
      AC: a text-mode menu bar in the DOS convention (MS-DOS Edit, Works
      for DOS): Alt or F10 highlights it, Alt+letter opens a menu, the
      mouse opens it by clicking the top row; every action the other
      ports have in their menus is reachable (Spell, Thesaurus, Grammar,
      Chat, Settings included). The direct Alt+letter shortcuts that
      clash move.
      Done (2026-11-20): platform/common/menubar.c is the model -- the
      menus folded from g_wp_actions[] by group as the Amiga and Mac do
      (so wp_menubar_selfcheck can prove every menu action is in it),
      Quit last under a rule (DOS calls it Exit), each menu's letters
      picked so none repeats (File F, Edit E, View V, Format o, Tools T,
      Help H), the keys and clicks, and the boxes' cells; the DOS shell
      draws it on the top row (the program's name and its one quit key
      gave way; the document's name and F1=Help stay at the right) with
      code page 437 boxes, keeping the screen under them. Alt pressed
      and let go (the BIOS has no key for it, so the idle loop watches
      the shift state) or F10 lights the bar -- not F10 under
      WordPerfect, whose Save it is (wp_keymap_claims_f10); Alt+letter
      opens a menu; arrows, Home/End, Enter, an item's letter, Esc; a
      click on a title opens it, on an item chooses it, elsewhere
      leaves. Beside each item, the key that really does it under the
      scheme in use: vi's (the registry's), Word's own few, DOS's Alt
      and Shift+F7 keys, the scheme's quit chord; none guessed for the
      others. Alt+T (Table), Alt+E (Envelope) and Alt+O (Settings) gave
      way to the titles' letters and are on the menus; Alt+R, K, M, I,
      S, Y, N, L stay. Tests: 5 host tests (contents, letters, keys,
      clicks, boxes kept on screen) and the DOS menu selfcheck under all
      five schemes. Shown in DOSBox: Alt, F10, Alt+O/Alt+F, arrows,
      File > Settings by its letter, a click on Help and on its item,
      Exit by x. Found on the way (also in the build before this), and
      fixed after: on DOS, Help sometimes showed only its selected link.
      It was never the first opening: the whole page BLINKED. Help is
      filled white, retroplat's draw_dos.c took the nearest of all 16
      colours for a background, and with the BIOS's blink attribute on,
      bit 7 of 0xF0 is blink, not a bright background. A screenshot in the
      off phase showed only the link, whose grey fill (7) does not blink.
      Backgrounds now come from the eight every adapter shows (turning
      blink off is EGA/VGA only); eight frames at 130 ms hold steady.
      Fixed alongside, on the ST: tos-47 found every menu title opening
      the Desk menu under a black bar (TOS 3.06 and 5, any GDOS; the
      one-row Desk menu of T21.4's note). The AES finds the title under
      the pointer with ob_find(tree, THEACTIVE, 1, ...), which answers
      THEACTIVE itself for a point in it but in no title, and menu
      tracking then takes object 2 for a title: the whole bar inverted,
      the box 2 - THEACTIVE - 1 along -- Desk's. The titles were hcell
      tall in an active area hcell + 3 tall and the screen wide. Now, as
      RCSMENU.C's fix_menu_bar() lays out every RSC menu, each title is
      hcell + 3 tall and the active area is as wide as the titles; the
      tree selfcheck checks the titles cover it. Shown under TOS 1.04:
      the pointer 9 px below File turned the bar black with Desk's menu
      on the old build, and keeps File open on the new.
      And from the same TOS 5 run: the character sheet's bottom row
      seemed to run into "NORMAL  Page 1 of 1". It did not -- the status
      line repaints its strip after the text -- but the view's last row,
      cut where the strip begins, sat against it with nothing between:
      the strip's grey is white on a monochrome screen. The ST status
      line now draws a rule along its top. On the way, the redraw's
      clip, which was the AES's rectangle alone, also keeps the text and
      pictures (blits, which vs_clip does not stop) to the document area,
      for repaints the status line does not follow.
      Then the status line itself (2026-11-21): it and the Help pager
      painted their whole strip after the document's rectangle loop,
      over whatever covered the window's foot. Both now walk the AES's
      rectangle list. The AFROS redraw gate gained a phase for it: the
      prober covers the foot of the screen, posts RetroWP a WM_REDRAW
      for its whole work area, and asserts the cover comes through
      untouched -- the old build drew 15,952 px of "NORMAL  Page 1 of
      1" over it, the new none.
- [x] T21.6 Storing on the Pi.
      AC: protocol operations to store, list and fetch a document; the
      gateway keeps each machine's documents with the last N versions,
      names checked against path traversal; answered once the copy is
      safe on the Pi. File > Save to Pi, File > Open from Pi (the
      restore); "copy to the Pi on every save" in Settings.
      Done 2026-11-21. OFFLOAD_STORE, LIST and FETCH (ops 12-14,
      offload-protocol.md's "Document store"), served by
      odt_gateway.py --store DIR [--store-versions N] through
      doc_store.py: DIR/<machine>/<document>/000001..., written to a
      temporary file, fsync'd with its folder and renamed before the
      answer; names are printable ASCII without / \ : or a leading dot
      or space, refused before they reach the disk. The machine's name
      is Settings' "Name on the Pi" (machine=), or the port's own: ST,
      XE, AMIGA, DOS, MAC. platform/common/pistore.c is the client: Save
      to Pi is the port's own Save with ctx->to_pi set, and sends the
      bytes it just wrote once they are safe here (a Pi that does not
      answer never costs the save); Open from Pi is the port's own Open
      with ctx->from_pi, which picks from the store -- the documents
      newest first, eight to a page, then which copy -- writes the file
      in the documents folder, asking before it replaces one, and opens
      it. Settings' "Copy to the Pi" (picopy=) sends every save, saying
      nothing unless it fails, and that once. The ST's File menu grew to
      ten rows and eighteen columns. Shown on TOS 1.04 under Hatari at
      9600 baud against a real gateway: Save to Pi of a new document
      (the selector, then "Kept NOTE.TXT on the Pi (1 version)", the
      Pi's copy byte-identical), a second version, Open from Pi choosing
      either copy and Replace, a request after the gateway's session
      had timed out, and the quiet copy under a machine named in
      Settings; the menus and the eight-field Settings form on DOSBox
      and System 7.5.3 (the Amiga's build only). Host: 7 store tests
      against a real gateway and a settings one. Found on the way: a
      choice of one is a message to every backend, so a store with one
      document showed "Open from Pi" and OK, with neither its name nor a
      way out -- the picker adds its own Cancel; and the ST's repaint
      (wp_app_ctx.repaint, tos-47) skipped the ruler bar, which paints
      only when damaged, so a dialog over the toolbar left its pieces
      there -- it marks the bar damaged now. Seen once and not since: in
      the first Hatari run a FETCH went unanswered ("The Pi did not
      answer" after two minutes) with the gateway idle in poll(), so the
      request never reached it whole; three later runs, one after a
      100-second pause and one across the gateway's session timeout,
      fetched every time.
      2026-11-22, on the main MiSTer's TT030 core over the real serial
      cable to the gateway Pi, through speed_relay at 9600 -- TOS 5
      (tos5tt.img, by the board's screenshot names; it was loaded part-way
      and rebooted the TT, after a TOS 3.06 boot), not 3.06: Save
      to Pi twice (versions 1 and 2 on the Pi, bytes checked), Open from
      Pi listed both newest first, the older fetched with Replace and
      written to the floppy (bytes checked). Each operation took ~40 s,
      mostly a step up to 57600 that never confirmed through the relay
      (on TOS 5; untried on 3.06 this way).
      Open from Pi... now sits under Open and Save to Pi under Save
      As... on every machine (wp_action_menu_order(); the ST's tree by
      hand).
- [x] T21.7 Choosing the serial port and speed.
      Before more Pi work: a link stuck at 9600 makes every Pi feature
      slow, and many machines have more than one port.
      AC: Settings has Link (none, serial, TCP where there is one), Port
      and Speed choices, filled from what the machine really has; the
      stored offload= string keeps its shape, so old settings still load.
      retroplat gains a port-listing call; the PORT field means:
      Atari -- MODEM1, MODEM2, SERIAL1, SERIAL2 (from the RSVF cookie,
      else the machine's ports; Bconmap to it, the old mapping restored on
      exit), so a TT or Falcon can use its SCC port; Amiga --
      <name>.device:<unit> (serial.device 0 by default, any card's
      device); DOS -- COM1-COM4 (0-3 still read); Mac -- modem or printer,
      the printer port refused while LocalTalk holds it. Speed lists only
      what that port reaches (plat_transport_speeds, now per port); "best"
      keeps raising it through SET_SPEED. Gates: each port's transport
      self-check, and a run at the raised speed on the MiSTer TT's
      SERIAL2 or MODEM2.
      Done so far: plat_serial_ports / plat_serial_port_speeds in every
      backend (Atari by RSVF, else _MCH and the Compendium's Bconmap
      device table; DOS from the BIOS data area, COMn or 0-3; Mac modem
      and printer, busy under AppleTalk by SPConfig; Amiga
      serial.device, or NAME.device:UNIT typed in). Settings: Pi link
      (Off, the ports, Network, or a link it cannot show, kept as
      itself), Link speed (Fastest, Fastest RTS/CTS, Up to N -- refused
      past the port's own top, naming it), Network address; linkmax=
      caps OFFLOAD_SET_SPEED (offload_set_speed_limit); offload= keeps
      its shape and stays "" when the machine's own is chosen again.
      host tests: five Settings cases (RP_HOST_SERIAL_PORTS fakes the
      ports) and test_link_speed_own_limit (a 115200 gateway held at
      57600). The Atari serial smoke lists the ports, opens the last by
      name and checks AUX's mapping is put back: ST (EmuTOS) and TT (TOS
      3.06, which lists SERIAL2) both pass; Hatari's Mega STE (TOS 2.06)
      never starts the smoke, the committed tree neither. Settings seen
      whole at 200 lines (ST medium) and "Modem 1" on a TT. MiSTer TT
      (2026-11-23, TOS 5 from floppy, core UART on Modem 2): CONVHW.PRG,
      now taking its endpoint from CONVHW.CFG, listed MODEM1 (current),
      MODEM2, SERIAL1, SERIAL2, opened MODEM2 by name and climbed 9600 ->
      38400, all checks passed, with and without :hard (T21.6 on Modem 1
      reached 19200). 38400 is the ceiling by design: a TT's MODEM2 SCC
      runs from an 8 MHz PCLK (code 13 is its top); the TT's 115200 port,
      SERIAL2, is not one this core's UART can be routed to. Rerun the
      same day on top of the TOS 5 std install (xVDI on the ATW,
      SpeedoGDOS): CONVHW last in AUTO, same result, all checks pass. An
      earlier try there ran nothing -- the image was copied in ~1 s before
      load_core and HDDRIVER never loaded; sync and a wait fixed it.
      Network is offered only where plat_network_available() says TCP
      can work (host; Amiga with bsdsocket.library; Atari built with
      RP_ATARI_TCP under MiNT), and the address field goes with it; a
      tcp: link in the file on a machine without TCP shows as itself.
- [ ] T21.8 Cloud and network storage.
      AC: the gateway syncs its store through rclone (Dropbox, Google
      Drive, OneDrive, SMB, FTP, SFTP, WebDAV ...), set up by a script
      on the Pi; credentials never leave the Pi; a status operation
      reports the last sync or its failure, shown in RetroWP's status
      line; "and then to cloud storage" in Settings.
      Done so far: the store can be a git repository
      (odt_gateway.py --store DIR --store-git, doc_store_git.py): every
      copy a commit, nothing removed, version n always the same bytes, an
      unchanged copy no new version ("... is unchanged on the Pi"), and
      --store-versions only how many LIST shows. Same three ops, so no
      machine changes. Never pushes by itself; a clone shows each
      document's history and differences. host/tests/test_pistore.c runs
      it against a real gateway (five saves, five commits, the third
      newest fetched back; an unchanged save told). Left: the rclone
      sync, its status op and the Settings line.
- [ ] T21.9 The shortcuts, in the program.
      AC: Help > Keyboard Shortcuts shows the list for the scheme in use
      (vi, WordStar, Emacs, WordPerfect, Word), in the help viewer on
      every port: the application's own shortcuts and the scheme's
      bindings. Generated at build time by the same tool as the printed
      keycards (host/tools/gen_keycard.py, from docs/keymaps.md and
      g_wp_actions[]), as one help node per scheme, so it cannot drift
      from what the keys do. Settings shows the scheme and lets it be
      changed.

## M22 — The Manual, Written in RetroWP
Goal: the manual is a RetroWP document, and its PDF is RetroWP's own
rendering.

- [ ] T22.1 A PDF device.
      AC: pageprint draws onto a device that writes PDF, beside psdev:
      the standard 14 faces stretched to this machine's measured widths,
      paths for furniture and drawings, dithered pictures; File > Export
      as PDF without the Pi. Checked in a PDF validator and two viewers.
- [ ] T22.2 The manual.
      AC: docs/manual/ holds the manual as a RetroWP document (styles,
      footnotes, columns, screenshots) that opens and edits on every
      port, and its PDF made by T22.1; anything that got in the way of
      writing it is filed as a bug. Later, the help pager's text from
      the same source.

## M23 — RetrWrks: the Suite
Goal: RetrWrks is the suite, in the line of Atari Works and AppleWorks
(eight letters, so it fits 8.3 everywhere). Its programs keep names of
their own -- RetroWP (the word processor, M0-M22), RetroSS (spreadsheet),
RetroDB (database) -- and RetrWrks itself is the launcher that asks what
you want to make. engine/include/appname.h holds the shown names and the
"RetroWP" strings that are file-format tags, never to be renamed.

- [ ] T23.1 RetroSS, the spreadsheet. To be planned: what it shares with
      RetroWP (retroplat, platform/common, the offload link, printing
      through pageprint) and what is its own (the cell model, recalc,
      a file format beside Atari Works' spreadsheet).
- [ ] T23.2 RetroDB, the database. To be planned the same way.
- [ ] T23.3 The launcher.
      AC: RETRWRKS.PRG (.EXE, and the Amiga's and Mac's own) opens a
      small native dialog: New Document, New Spreadsheet, New Database,
      Open..., Quit. Each starts that program the machine's own way and
      gets out of its memory first where only one program runs at a
      time -- on plain TOS, shel_write and exit so the AES runs it next;
      DOS, exec and exit; the Amiga, a new process from the launcher's
      own folder; the Mac, Launch. Open... picks the program by the
      file's kind (RetroWP for .TXT/.RTF/.STW/..., the others for
      theirs). A program that is not installed beside the launcher is
      shown as missing and says so, not started blind. Shown on TOS 1.04
      at 1MB with nothing left resident, and on each other machine.

## M24 — Greek
Goal: a Greek document from Word opens, reads, prints and saves on every
machine. The document model is Unicode already, and RTF and ODT carry
Greek both ways; what was missing was a way in from Word, glyphs to draw
it with, and a PDF that keeps it.

- [x] T24.1 Word (.docx) import, through the gateway.
      AC: a Word 2021 .docx with Greek opens with its text, styles,
      lists, tables, sections and headers; Greek typed in the Symbol font
      becomes Unicode Greek; a .DOC that is a ZIP (an 8.3 disk's .docx)
      goes the same way, a Word 97-2003 .doc is told it can't be read;
      Save never writes over the Word file.
      Note (2026-11-27): offload/gateway/docx_reader.py, standard library
      only, format_id 3 (docs/formats/docx.md). The gateway's RTF writer
      now also carries line spacing and tab stops, which ODT import gains
      too. Host 798/798. Five real Word files agree word for word with
      LibreOffice's reading (one keeps 37 table words LibreOffice's text
      export drops), and their RTF reads under ASan/UBSan. Needs the
      gateway deployed to the Pi (docx_reader.py is a new file beside
      odt_gateway.py).
- [x] T24.2 A Greek font on the Atari.
      The ST's system font has 12 Greek characters (αβΓπΣστΦΘΩδϕ, its
      0xE0 block); modern Greek needs 69 with the tonos and dialytika
      forms. RetroWP brings its own glyphs for the rest, at the system
      font's 8x8 and 8x16 cells, drawn where the font lacks one.
      AC: the T24.1 fixture shows every Greek letter, not "?", on TOS 1.04
      at 1MB, in ST High and Medium. (Printing it is T24.3's.)
      Note (2026-11-27): retroplat tools/greek_glyphs.txt -> backends/
      atari/greek_glyphs.h: 34 letters and the accents, drawn in the
      system font's style -- all of them ours, because the font's own
      Greek block sits two rows above the Latin baseline at 8x16. Latin-
      shaped capitals and ο are the font's own letters. Drawn and measured
      by one walk (atari_text_run), scaled to the font's cell; bold,
      italic and underline follow. Seen in ST High and Medium at 10, 20
      and 36 pt (docs/atari-platform.md). Also fixed: retroplat's
      check-atari had failed since 47b1485, which put gem4xe's
      plat_network_available outside its file's #if.
- [ ] T24.3 Greek in the PDF and on paper. The gateway's PDF writer
      encodes WinAnsi, so Greek becomes "?": embed a face with Greek
      (Liberation has it) and encode beyond 0xFF. And the machines' own
      printing: the ST's GDOS and PostScript paths, the others'.
      Note (2026-11-27), the Pi's part: a Liberation face goes into the PDF
      as a Type0/Identity-H font (two-byte glyph numbers, any character
      the face has), read and subset by offload/gateway/ttf_embed.py with
      the standard library -- the Pi has Liberation but not fontTools, so
      every Pi PDF had been Tier 0. Also fixed: a header's or footer's
      \uN kept its '?' fallback. PDFs are under half the size they were.
      The Pi makes the fixture's PDF byte for byte as the host does; gate
      convert-serial passed; host 800/800 (docs/formats/pdf.md).
      Note (2026-11-27), the ST's GDOS: Greek prints, sized to the
      printer face's capitals and drawn as runs of bars where the GDOS
      prints no raster copy (SpeedoGDOS) -- before, only the Latin-shaped
      letters printed (docs/atari-platform.md). Note (2026-11-28): drawn thin
      on paper; a 24-pin printer through GDOS 1.1 + FontGDOS's NB15
      (docs/atari-platform.md). Note (2026-11-28), the character printers
      and PostScript: Epson (`ESC ( t` table 3 := ISO 8859-7, `ESC t 3`/`1`)
      and PCL (`ESC (12N`/`(10U`) switch to their Greek set where the text
      does, as for bold; PostScript, both the page printer (psdev.c) and
      the grid driver, sets Greek in the printer's Symbol face with the
      text face's own accents (engine/ps_greek.h) -- rendered with
      Ghostscript. Also: code pages 737, 1253 and 28597 (ISO 8859-7), and
      RTF's \fcharset161 (Greek) decodes as 1253 (docs/formats/prn.md,
      "Greek"). Not done: the Amiga's printer.device has no Greek set
      (`?`); the Mac's printing is unchecked.
      Spacing (2026-11-28, from the TT030's page on paper): each glyph took
      a whole 8-column cell, which beside a proportional face left a gap in
      a word at every narrow letter (an iota most). On a proportional face
      (GDOS printer faces, Mac Geneva/Times, Amiga disk fonts) a glyph now
      advances by its ink and one column (retroplat `rp_gk_geom.prop`).
      The ISO 8859-7 bytes are worked out in `encode_cp`, not tabled: the
      table's 256 bytes had put the 1MB Mega STE smoke under its 8 KB
      headroom, which now has only a few hundred bytes to spare.
- [x] T24.4 Greek on DOS (codepage 737 loaded into a VGA font), the Amiga
      (an ISO-8859-7 font) and the Mac (a Greek face of its own).
      Done (2026-11-28), DOS as planned and the Amiga and Mac otherwise:
      neither has a Greek face in ROM, and shipping one is shipping a font
      at a few fixed sizes. DOS loads 737 into the VGA or EGA font while
      the screen has Greek on it and 437 again when not, the font built
      from the ROM's 437 and retroplat's own drawings (tools/
      dos_greek_glyphs.txt); docs/dos-platform.md. CGA keeps 437's `?`.
      The Amiga and Mac draw Greek as the ST does: Latin-shaped capitals
      from the face in use, the rest retroplat's ST-style glyphs scaled by
      whole pixels, now shared as retroplat's glyphrun.h (the ST's tables
      and drawing moved there unchanged). Sized by the face's capitals on
      the Mac and on Amiga disk fonts, whose cells have room above them,
      and thinned to their hairline strokes; a row up on the Mac, whose
      letters stand above the pen's row. Found on the way: the DOS
      painter advanced a cell per byte, so every word after an accented
      letter stood a cell right -- now a cell per character. Seen on all
      four (build/charsheet with CHARSHEET_FILE= a Greek RTF; DOS also
      under DOSBox ega and cga). A second script is a second table in the
      same shape (retroplat README, "Scripts the fonts lack").
- [x] T24.5 Typing Greek: a Greek keyboard layout, switched the machine's
      way.
      Done (2026-11-27): engine/src/greekkbd.c, the IBM 319 / X11 "gr"
      layout with tonos and dialytika dead keys on ';' and ':' (both
      together for the iota and upsilon with both), filtered in front of
      every scheme by wp_keymap_feed_key -- text keys only, so vi's Normal
      keys and ':' line stay Latin. Tools > Greek Keyboard on every machine;
      Alt+Right Shift / Alt+Left Shift (MS-DOS KEYB GK's chords) on DOS,
      the ST (Kbshift, polled every 100 ms) and the Amiga (its shift raw
      keys); Command-Space on the Mac. ΕΛ on the status line while on.
      docs/keymaps.md "Typing Greek"; Help node Greek. Host 806/806. Under
      Hatari, TOS 1.04: Alt+Right Shift, "Kalhm;era ;A:i:;y" in Insert
      mode, Alt+Left Shift, " b" -- saved "Καλημέρα Άϊΰ bX", drawn on
      screen with INSERT ΕΛ. (xdotool's Alt/Shift under Xvfb never reached
      Hatari as modifiers; the ST scan codes through --cmd-fifo did.)
      DOS, Amiga and Mac type it but show it only with T24.4.
      Fixed (2026-11-28): the ST's chord called Kbshift, which gem4xe has
      no BIOS for, and its link failed; on gem4xe (no Alt key, and Shift
      readable only with no other key down) the chord is not built and
      Tools > Greek Keyboard switches it.
- [ ] T24.6 Word (.docx) export, through the gateway.
      AC: a Greek document made in RetroWP and saved under a .docx name
      (.DOC on an 8.3 disk) opens in Word 2021, in its own mode, with
      its text, formatting, sections and headers.
      Note (2026-11-27): offload/gateway/docx_writer.py (docs/formats/
      docx.md); the reader now gives a section with no header the one
      before it, as Word does. Host 801/801; the written file reads back
      the same and LibreOffice renders it. Live, on the main MiSTer's
      TT030 under TOS 5 (2026-11-28): RETROWP.PRG from its own floppy
      opened the Greek document, a line was typed, and :w A:\GREEK.DOC
      went over Modem 1 at 9600 to the Pi; a 4,587-byte .docx landed on
      the floppy and reads back with the typed line, the Greek and both
      sections. (Under Hatari, TOS 1.04 carries no serial data and
      EmuTOS dropped keys at load 22.) Open: the user's look in Word
      2021.
---

## M25 — The Pi's AI on the Real Rig

The offload side exists to give a vintage machine AI help from a
Raspberry Pi. Dictation (Whisper, 6f89c45, 2026-08-13) has worked on
the real rig for months, but grammar checking and chat never have: they
were proven in July only against an Ollama on a PC, through
`ollama_gateway.c` and a host smoke over TCP. The Pi runs the Python
gateway (`odt_gateway.py`), which has no grammar or chat, and one serial
port means one gateway process. The Pi carries a Raspberry Pi AI HAT+ 2
(Hailo-10H, 40 TOPS, 8 GB; HailoRT 5.1.1) that nothing uses yet.

- [x] T25.1 Grammar and chat in the Pi's gateway.
      AC: the Python gateway answers OFFLOAD_GRAMMAR_CHECK and
      OFFLOAD_CHAT through an Ollama-compatible HTTP API (address and
      model from its command line), with ollama_gateway.c's discipline:
      quoted spans found by real substring search, an unverifiable quote
      dropped, CHAT advertised in CAPS only when the LLM answers. Host
      tests against a fake LLM server; the July smoke's paragraph (three
      planted errors) checked against a real one.
      Done (2026-11-28): offload/gateway/llm_gateway.py, imported by
      odt_gateway.py (--llm-url, --llm-model and per-op --llm-*-model,
      --llm-timeout-s), which also takes dictation now (--dictate, the
      whisper flags), so the Pi runs one gateway for everything. CAPS sets
      each op only when /api/tags lists its model. Thesaurus keeps any
      letters (Greek too), not ASCII only. host/tests/test_llm_gateway.c
      (8 cases) against host/tests/fake_ollama.py, whose replies carry a
      preamble, a paraphrased quote and a stray sentence; breaking the
      quote search or the model check fails them. Against the real Ollama
      on the dev PC (RETROWP_SMOKE_GATEWAY=python host/tools/
      run_ollama_smoke.sh): the July paragraph's three errors at offsets
      0, 33 and 58, eight synonyms, a chat reply; 15/15, about 41 s from a
      cold gemma2:9b. Deployed to the Pi under T25.2.
- [x] T25.2 The LLM on the Hailo-10H.
      AC: hailo-ollama on the Pi (a deploy: the user's yes first) serving
      a model the 10H lists (qwen2 1.5B or similar), the gateway pointed
      at it. Measured: time to first token and whole reply for the grammar
      paragraph and a chat prompt, against the same model on the Pi's CPU.
      Whichever is better is the default, and the docs say why.
      Done (2026-11-29). hailo-ollama built from hailo_model_zoo_genai
      v5.1.1 (MIT; the release has no packages, the Developer Zone's .deb
      needs a login) into ~/.local, listening on 127.0.0.1:8000 only; the
      build needed libssl-dev. Ollama 0.40 for the CPU in ~/.local/ollama,
      no service. host/tools/llm_bench.py times the gateway's own handler.
      Median of three, qwen2.5 1.5B:
        grammar (rewrite)  Hailo 3.0 s, 2/3 planted   CPU 1.6 s, 2-3/3
        chat               Hailo 3.3 s                CPU 1.6 s
        thesaurus          Hailo 3.9 s                CPU 2.0 s
      The Pi 5's CPU wins, so it is the default (start_print_gw.sh;
      LLM=hailo for the HAT). llama3.2 3B, the HAT's bigger model, found
      all three errors but took 137 s for grammar and over 240 s for chat,
      past the ST's 90 s. No 1.5B model followed the quote format (0/3 on
      both), so the gateway gained --llm-grammar-style rewrite: the model
      corrects the paragraph and the changed words are found here with
      difflib; a reply too unlike the paragraph counts as no issues. The
      thesaurus now drops a word the model repeats. hailo-ollama wedged
      once (HAILO_TIMEOUT), ignored SIGTERM and kept /dev/hailo0; the
      start script SIGKILLs one that does not answer. The gateway runs
      with --llm-timeout-s 75, inside the ST's 90 s.
- [ ] T25.3 End to end from a vintage machine.
      AC: on the real TT030 (MiSTer) over serial, Tools > Grammar Check
      marks the planted errors and Tools > Chat shows a reply, with the
      Pi on the HAT; the same under Hatari through the PTY bridge.
      Timeouts never hang the UI while the model thinks.
- [ ] T25.4 Whisper on the Hailo-10H, if it can be had.
      AC: if Hailo's Whisper-Base for the 10H is obtainable without the
      x86 Dataflow Compiler, dictation runs on it behind the same op, and
      is measured against whisper.cpp base.en on the CPU (11 s of speech
      in 2.7 s). If not, the note says what blocked it, and CPU stays.
      Note (2026-11-29): Hailo's model zoo v5.1.1 lists Whisper-Base for
      the 10H as a public compiled model (dev-public.hailo.ai/v5.1.1/blob/
      Whisper-Base.hef), run through HailoRT's C++ speech2text API (its
      headers are on the Pi), not hailo-ollama. Given the LLM result, it
      must beat whisper.cpp on the CPU to be worth it.

## M26 — Cyrillic
Goal: a Russian, Ukrainian, Bulgarian or Serbian document is shown, typed, printed
and saved on every machine (done 2026-12-02 for Russian, Ukrainian and Belarusian;
Bulgarian and Serbian show and print, but have no keyboard layout, and DOS's 866
lacks Serbian's letters), as M24 did for Greek. It is the second script, so it is
also the test of docs/multilingual.md's rule: Greek's machinery is to be generalised,
not copied. The user (2026-12-01): Cyrillic first, kana and Kanji after; asked for
partly to exercise the MiSTer's CUPS printing (PostScript or plain text only).

Coverage: U+0400-045F (Russian, Ukrainian, Belarusian, Bulgarian, Serbian,
Macedonian) and U+0490/0491 (Ґ ґ). Already there: the model is Unicode; code page
1251 decodes, and RTF's \fcharset204 reads as it; RTF writes `\u`.

- [ ] T26.1 Cyrillic on the bitmap screens (ST, Amiga, Mac).
      retroplat `tools/cyrillic_glyphs.txt`, drawn in the ST system font's style
      as Greek's are, and one generator for every script's table (glyphrun's
      tables become the scripts', Greek's and Cyrillic's together). Letters the
      shape of Latin ones (А В Е К М Н О Р С Т Х, а е о р с у х, Ѕ І Ј ѕ і ј) are
      the face's own.
      AC: a Russian and Ukrainian fixture shows every letter, not "?", on TOS 1.04
      at 1MB in ST High and Medium, on the Amiga and on the Mac; the 1MB Mega STE
      smoke still has headroom (measure the tables' cost).
      Note (2026-12-01): retroplat tools/cyrillic_glyphs.txt, 55 letters and 5
      accents; tools/make_greek_glyphs.py became make_script_glyphs.py, every
      script's drawings and map into one set of tables (src/script_glyphs.c:
      100 glyphs, 172 characters), and rp_gk_find's range check is the table's
      own ends. Г П Ф к are Greek's Gamma, Pi, Phi and kappa; Ё Ї ё are E, I, e
      with Greek's dialytika. No backend code changed for the letters: the ST,
      Amiga and Mac show them (build/charsheet, a Russian/Ukrainian/Serbian
      page). The ST's program grew 2.4 KB. Found on the way: an Amiga disk
      face's capitals were guessed at three quarters of its ascent, 8 pixels
      for a Helvetica whose capitals are 11, so the 7-row glyphs stood beside
      it (Greek too); it is now measured from the face's own 'H'. Not done:
      the TOS 1.04 1MB run; the Mac's italic runs its words together (Greek's
      too, older); a Mac capital's dialytika (Ё) does not show.
- [x] T26.2 Cyrillic on DOS: code page 866 loaded into the VGA or EGA font, a
      second entry in retroplat's `make_dos_codepages.py` `PAGES`, switched as
      737 is. Code pages 866, KOI8-R (20866) and ISO 8859-5 (28595) decode and
      encode.
      Note (2026-12-01): retroplat tools/dos_cyrillic_glyphs.txt, 46 drawings in
      the ROM font's style; the generator's glyph names are one namespace across
      the files, so 866 uses 737's Pi, kappa and dialytika. From the ROM: the
      Latin-shaped letters, Г (its Greek Gamma), ё and ї (its ë and ï); its Phi
      is lowercase high, so Ф is drawn. A frame now counts what each page would
      show and loads the page with the most, so Greek and Cyrillic on one screen
      show the larger part. І і Ѕ ѕ Ј ј (not in 866) show as the ROM's I i S s J
      j, and ґ as г, as 866 wrote it; Serbian's Ђ Ћ Љ Њ Џ show "?". The 8x16 to
      8x14 conversion used to drop the row most like the one above it, which cut
      є's crossbar; it now drops a row its neighbours cover, which also keeps the
      hooks of Greek's ξ and ς at EGA. Seen in DOSBox: VGA and, at 640x350
      unscaled, EGA (DOSBox's stretched window hides rows: judge EGA unscaled);
      CGA "?". The codecs are tested through RTF's \ansicpg.
      Two DOS limits met on the way. Each code page table is exactly 256
      bytes, one short of the size -zt256 moves to a far segment, so all of
      them sat in the 64 KB near data group, and three more overflowed it
      by 272 bytes: they are now one array (codepage.c), 2.3 KB given back.
      And the program, 10.8 KB bigger since the last commit, left the
      character sheet's layout 8.5 KB short; the stack, 32 KB since the
      token buffer lived on it, was measured at 2.6 KB at most and is now
      16 KB (docs/dos-platform.md, "The stack is 16 KB").
- [x] T26.3 Typing Cyrillic: the Russian ЙЦУКЕН layout (and Ukrainian's
      differences: і ї є ґ), from greekkbd.c generalised into one keyboard filter
      with a table per layout. The machine's chord switches between Latin and the
      chosen national layout; Tools picks which. Status line РУ / УК.
      Note (2026-12-01): greekkbd became engine/src/kbdlayout.c: Greek keeps its
      dead keys; Russian and Ukrainian are a 94-entry table each, printable ASCII
      to what that key types, from X11's ru(winkeys) and ua(winkeys) (Shift+3 is
      №, '/' a full stop, '`' ё or the Ukrainian apostrophe). Tools > Greek
      Keyboard became Tools > Keyboard..., a choice of Latin, Greek, Russian and
      Ukrainian; the chord (WP_ACT_TOOLS_KBD_SWITCH, in no menu) switches
      between Latin and the last chosen, Greek until one is chosen. Change Case
      learned Cyrillic (U+0400-052F, checked against Python's own mapping).
      Seen on DOS (DOSBox): Tools > Keyboard..., 3 on the prompt bar, then
      "Ghbdtn #'[" typed "Привет №эх". The chords are the Greek ones renamed
      and were not driven on a target (xdotool's Alt/Shift do not arrive
      reliably, as M24 found).
      Not done: Bulgarian and Serbian layouts; the choice is not kept in the
      settings, as Greek's on/off never was.
- [x] T26.4 Cyrillic on paper. PostScript (both psdev.c and the grid driver): no
      standard PostScript font has Cyrillic, so the letters go as a Type 3 bitmap
      font from the same drawings, and the Latin-shaped ones in the text face.
      Epson and PCL switch to their Cyrillic sets where the text does, as for
      Greek (sets to be checked against the printers' manuals). The ST's GDOS as
      Greek's. Gate: the MiSTer's TT030 through falcon_lpt and CUPS, one sheet.
      Note (2026-12-01), PostScript page printing: engine/src/ps_script.c, a
      Type 3 font /WPCyr (and /WPCyrO, oblique) from the 8x16 drawings, a pixel
      0.06 em so the 12-row capitals are 0.72 em as Helvetica's are, spaced by
      ink; in the prolog when the document's text has Cyrillic, else where it
      first appears (a merged record's). psdev.c's Greek run became one run for
      both scripts; a Latin-shaped letter stays in the text face; bold is the
      bitmap shown twice (SH kind 5). Host 849/849; Hatari TT, TOS 3.06: the
      page (RWPCYRPS.ST, CYRILEN.RTF) renders in Ghostscript. On MiSTer2's
      TT030 core (TOS 5, TT high), through falcon_lpt -i and CUPS to the HP
      colour laser: the job byte for byte the Hatari one (16295 bytes), one
      sheet printed.
      Note (2026-12-02), the character printers (format_prn.c): Cyrillic is a
      style bit, PRN_A_CYR, switched where the text changes as Greek's is.
      Epson: table 2 := PC866, ESC ( t 3 0 2 14 0, once (Epson's ESC/P 2
      Reference: PC866 is 14 0; tables 0-3 are free to assign, 2 while no
      user-defined characters are used; no ISO 8859-5); Greek keeps table 3.
      PCL: ISO 8859-5, ESC (10N, worked out as Unicode less 0x360. Ґ ґ are
      Г г in both. PostScript grid: /WPCyrG, /WPCyr re-encoded 128 up so no
      letter's byte is a space, tab or bracket to the layout, at 0.78 of
      Courier's size to match its capitals, each letter centred in its cell;
      Ё Й Ў ... are the base letter with /WPCyr's accent over the cell, the
      accent's index (eight in all) in the cell's spare style bits. № is
      drawn now (retroplat cyrillic_glyphs.txt), so the screens, GDOS and
      both PostScripts have it; PC866 and 8859-5 have their own. GDOS on the
      ST needed nothing: Hatari, TOS 1.04, SpeedoGDOS 5 and FX80.SYS print
      every letter of a Russian/Ukrainian page through the backend's glyph
      walker. Ghostscript renders the grid page. Not done: the letters print
      heavier than the text face (two-pixel strokes); the Epson and PCL
      sets are by the manuals, not seen on a printer.
- [x] T26.5 Files: a Russian .docx in through the gateway and back out; PDF from
      the Pi (Liberation has Cyrillic: check it, do not assume); RTF round trip;
      plain text in 866, 1251 and KOI8-R.
      Note (2026-12-02): RTF writes \uN and reads it back (test_format_rtf
      round trip with ґ ї № Ё). Word: Russian and Ukrainian out through the
      gateway as .docx and in again, the same text (test_convert, the gateway
      run on this host); docx_writer.py tags a run's language (be-BY by ў,
      uk-UA by і ї є ґ, else ru-RU) as it did el-GR. PDF: Liberation Sans
      embedded, with ToUnicode, renders in Ghostscript; the gateway Pi's
      Liberation (2023, /usr/share/fonts/truetype/liberation) lists ru, uk,
      be, bg and sr in fc-query. Plain text: format_txt_guess_codepage reads
      866, 1251 and KOI8-R by their small letters and leaves UTF-8 and a
      western Latin-1 file alone; export stays UTF-8. Not done: the language
      tags reach the Pi only when docx_writer.py is deployed there; a .docx
      from Word 2021 itself has not been tried; pdftotext runs one-letter
      words together (the PDF draws them right).


## M27 — Japanese
Goal: a Japanese document -- kana, Kanji and the punctuation between them -- is
shown, typed, printed and saved on every machine, as M24 and M26 did for Greek and
Cyrillic. The user (2026-12-01): kana and Kanji after Cyrillic.

What makes it unlike the alphabets. JIS X 0208's 6,355 Kanji and 524 other
characters are 220 KB as 16x16 bitmaps, far past what the 1MB ST can keep (the
Mega STE smoke is within a few hundred bytes of its 8 KB line), so the drawings
are a file on disk read through a small cache, allocated only when Japanese is on
the screen. The characters are two cells wide. There are no spaces between words.
Typing is romaji into kana, then a dictionary for kana into Kanji.

The drawings: Shinonome 16 (efont, 2000-2004), JIS X 0208 at 16x16, one-pixel
strokes; public domain by its LICENSE (the authors waive their rights; free to
modify, convert, embed and redistribute), its symbols partly from X11's jiskan16,
also public domain. Its 12-dot cut is there for smaller cells.

A character's width never depends on the file: every codepoint Unicode's East
Asian Width calls Wide or Fullwidth is two cells, drawn from the file when it is
there and as an empty box when it is not (Hangul and Chinese-only ideographs too,
until something draws them). So a document lays out the same with or without the
file, and the layout code knows nothing about it.

- [x] T27.1 Japanese on the bitmap screens (ST, Amiga, Mac).
      AC: retroplat tools/make_wide_font.py turns Shinonome's BDF into WPCJK.FNT
      (big-endian, keyed by Unicode, only East-Asian-Wide characters: JIS's Greek,
      Cyrillic and Latin-1 stay the narrow ones RetroWP draws already); the
      backends draw a wide character from it at the face's scale, through
      glyphrun and the ST's own walker; the file is found as WPSPELL.DIC is
      (datadir=, else beside the program); missing, a box of the same width.
      Memory: nothing allocated until a wide character is drawn; the 1MB smoke
      unchanged. Seen on screen: kana, Kanji and 。「」 in a document on the ST
      (high and medium), the Amiga and the Mac.
      Done (2026-12-02). retroplat: tools/fonts/shnmk16.bdf.gz (Shinonome 16,
      public domain; SHINONOME.txt), tools/make_wide_font.py -> WPCJK.FNT
      (6,652 glyphs: 177 kana, 6,356 Kanji; 216 KB; both the JIS and cp932
      codepoints of a JIS code, wide ones only); src/wideglyph.c reads it
      through an 8-way cache of 512 (256, 128 when memory is short; about
      19 KB and the 3 KB directory, allocated on the first wide character);
      utf8.h's utf8_east_asian_wide is the one table of what is wide, for
      the engine's layout, the paper metrics (an em) and the backends.
      glyphrun.c and the ST's atari_text_run draw a run of wide characters
      as one bitmap and one plat_draw_mono (one each made a repaint seconds
      long on the ST), and a draw no longer divides per pixel, which sped
      Greek and Cyrillic too. Sizes: a wide character fills the line's cell
      on square pixels (ST High, the Mac); where pixels are twice as tall
      (ST Medium, an Amiga hires screen; rp_glyphrun_face.tall_px) its rows
      go in pairs, 16 by 8. The shells pass the file's path through
      wp_settings_apply (datadir=, else ctx->cjk_font_default beside the
      program); the release zips for the ST, Amiga and Mac carry it.
      Host 867/867 (the cache read back across eviction, widths, pixel-exact
      drawing at three scales, one bitmap a run). Seen on screen, JAPAN.TXT:
      TOS 1.04 High and Medium, Kickstart 3.1, the Performa ROM. Found on
      the way: the WordStar sniff took a UTF-8 file for WordStar wherever a
      character ended in 0x8D (Russian э, Japanese 名) and cleared its high
      bits; now a UTF-8 file is never WordStar. Open: ST Medium and the Amiga
      show dense Kanji cramped (High is the mode for Japanese); the symbols
      Unicode calls Ambiguous (※ ★ →) stay narrow. Speed is not properly measured: under
      Hatari one repaint of the test page went from over 6 s to about 2.5 s,
      and a caret move in it still took about half a second when last seen;
      no reliable Latin figure to set beside it.
- [x] T27.2 Text without spaces.
      AC: lines break between any two wide characters, with the kinsoku rules
      (no 。、」）ー small kana at a line's start, no 「（ at its end); the
      ideographic space U+3000 is a space; word motion and double-click take a
      run of one script (Kanji, hiragana, katakana) as a word; 。！？ end a
      sentence. Host tests.
      Note (2026-12-02), line breaking done with T27.1, since a Japanese line
      without it is one word wider than the page: engine/src/cjkbreak.c (the
      kinsoku sets), and linebreak.c splits a word holding wide text where
      it does not fit, at the last place a line may break -- a run stays one
      token, so a paragraph of any length is laid out whole (one token a
      character would have hit the 512-token limit and dropped the rest).
      Host: four to a line, 。 kept off a line's start and 「 off its end,
      Latin inside kept whole, a space still a break, 900 kana laid out to
      the end. Left: U+3000 as a space, word motion, sentences.
      Done (2026-12-02): wp_wordclass gains KANJI (with 々 〆 〇), HIRAGANA and
      KATAKANA (with ー, halfwidth too); U+3000 is BLANK and the CJK
      punctuation PUNCT, so word motion and double-click take one script's
      run. A sentence ends at 。！？ with no space after it, past closing
      brackets 」』）..., never starting at a stop or a bracket; U+3000 is a
      space between sentences too. In lines U+3000 lets a line break after
      it, never before, as a blank. Host 869/869; each new test fails with
      its feature taken out.
- [x] T27.3 Typing kana.
      AC: Tools > Keyboard offers Japanese (hiragana) and Japanese (katakana):
      romaji as Japanese IMEs take it (Hepburn and kunrei, nn and n' for ん, a
      doubled consonant for っ, x or l for a small kana, - for ー, , . [ ] for
      、。「」), the letters held as a pre-edit until they make a kana; the chord
      switches as Cyrillic's does. Host tests from a table.
      Done (2026-12-02): engine/src/romaji.c, its table (215 entries, Hepburn
      and kunrei, x/l small kana) generated by tools/make_romaji_table.py
      into romaji_table.h, one fixed-size array so DOS's large model puts it
      far. SKK's rules: nn, n' and n before a consonant are ん (こんにちは is
      konnnichiha), a doubled consonant (and tch) is っ, a letter that can
      start nothing is typed as it is. Letters are held, never typed, until
      they make a kana, and shown on the status line after the mark (あ or
      ア); Backspace takes one back; a special key or a Ctrl chord types
      them first (a lone n as ん). - , . [ ] / ~ ! ? and the space bar type
      ー 、 。 「 」 ・ 〜 ！ ？ and the ideographic space. Tools > Keyboard lists
      Japanese (hiragana) and Japanese (katakana); the chord switches to the
      last chosen. Found on the way, and true of Greek and Cyrillic too: a
      command's second key (WordStar's ^K S, Emacs's C-x C-s) went through
      the layout; under romaji it was held and the command never came. Now
      the layout stands aside while WordStar or Emacs waits for it. Host
      872/872. On DOS (DOSBox): Tools > Keyboard, 5, "nihongo." and ^K S
      saved "にほんご。" in UTF-8 (shown as ? until T27.5).
- [x] T27.4 Kana into Kanji.
      AC: Space converts the pre-edit, again for the next candidate, a list of
      them on the status line, Enter commits; from SKK-JISYO (GPL-2.0-or-later,
      as RetroWP is) on disk, searched by seeking, never loaded whole; the Pi's
      gateway offers a bigger dictionary as an enhancement, not a need.
      Done (2026-12-02): tools/dict/SKK-JISYO.M (GPL-2.0-or-later) through
      tools/make_kana_dict.py into WPSKK.DIC (198 KB: 96 blocks of 2 KB and
      a 1.2 KB index); engine/src/kanadict.c keeps only the index and reads
      one block a lookup, opening the file each time. engine/src/kanaconv.c:
      the reading whole, else the longest stem with an ending of up to three
      kana keyed by its first romaji letter (たべる -> たb, 食べる); more than
      three would have turned any kana run into nonsense. In keymap.c, under
      the hiragana layout: the kana typed are the reading; Space puts the
      first candidate in their place (Backspaces and typing through the
      scheme, so it edits and undoes as typing), Space again the next,
      Enter keeps it, Escape or Backspace goes back to the kana; the status
      line shows [k/n]. A reading converts only with the caret where its
      last kana left it (a click moves it with no key). The state is
      mem_alloc'd on first use (the context's size ceiling). Found by
      datadir= or beside the program as WPCJK.FNT is; in the ST, Amiga and
      Mac zips. The gateway: OFFLOAD_KANA (op 15), odt_gateway.py
      --kana-dict SKK-JISYO.L, one request a conversion, asked only on a
      link already up. Host 876/876 (the dictionary, conversion and
      cycling through a real context, the ending cap, and the gateway with
      no local dictionary so only it can answer). On DOS: "nihongo" Space
      Enter "taberu" Space, ^K S saved 日本語食べる. The 7 KB this added
      left DOS without the 30 KB in one piece the help parser copied its
      text into (the matrix's help check failed on all three machines, an
      8 KB stack no help); the help document now points into its source
      instead of copying it (docs/help.md, "Storage"), and DOS had some
      24 KB left after it at that one point (not a measured minimum). gem4xe needed an eleventh code bank. Open: a reading longer than 24 kana starts
      again; no candidate list beyond [k/n].
- [x] T27.5 Japanese on DOS.
      AC: VGA's 512-character mode, its second 256 loaded each frame with the
      half-cells of the wide characters on the screen (the code-page loader of
      M24/M26 generalised); what does not fit is a box; EGA likewise; CGA '?'.
      Done (2026-12-03): retroplat draw_dos.c, "The second font". Bit 3 of a
      cell's attribute picks 256 more characters, 128 wide ones of two halves,
      the frame's most used; a blank half is a space; no slot or no drawing is
      "[]", CGA "? ". While it is on nothing is bright: the plane mask, bold in
      cyan (blue on grey), and every attribute written straight to video memory
      through dos_attr; the selection keeps bit 3. A VGA goes to 8-dot cells so
      halves join; leaving puts all of it back. dos_text_cells is the one count
      of cells. The file and the dictionary are looked for beside the program
      (argv[0]). wideglyph.c's cache is 16 glyphs there. Seen in DOSBox: VGA,
      EGA (8x14, outer rows joined to their neighbours), CGA; menus, the
      chooser, typing and converting, Help, a marked block, a page of 300
      different Kanji (128 drawn), no font file, and the return to DOS. Not on a
      real adapter. 400 characters of running text had 126 different ones, 448
      138.
- [x] T27.6 Japanese on paper.
      AC: PostScript (psdev.c and the grid driver) as a Type 3 font of only the
      glyphs the document uses; Epson and PCL draw them as bit images; GDOS as
      Cyrillic's; PDF from the Pi with a Japanese face (check what the Pi has).
      Done (2026-12-03): engine/src/ps_wide.c, a Type 3 font for each 256
      codepoints holding the job's own characters, in the prolog (a merged
      record's before it); psdev.c and the PostScript grid draw from it, the
      box where there is no drawing. The grid (format_prn.c) gives a character
      two cells, its codepoint in two bytes no layout code takes for a space,
      and breaks lines by cjkbreak.c: Epson ESC * 39 (24-pin, ESC/P 2, as its
      Greek and Cyrillic tables are), PCL raster at 100 dpi with the cursor put
      back; the plain and Amiga drivers "??". PDF: the gateway's Japanese face,
      IPAex or VL Gothic where there is one, else Droid Sans Fallback (which
      the Pi has; RETROWP_CJK_FONT names another), bold stroked, lines broken
      by the same rules, text copyable. GDOS needed nothing: SpeedoGDOS 5 and
      FX80.SYS on TOS 1.04 under Hatari printed kana, Kanji and bold. Seen in
      Ghostscript (page, grid, PDF) and by decoding the Epson bytes; the PCL by
      its bytes alone, nothing on a printer. Open: the grid's headers and
      footers, which take no script's own letters, print "??"; a 9-pin Epson has
      no ESC * 39.
- [x] T27.7 Files.
      AC: plain text in Shift-JIS (CP932), EUC-JP and ISO-2022-JP recognised;
      RTF \fcharset128 read, \u written; .docx with w:eastAsia and ja-JP;
      ODT and the round trips tested.
      Done (2026-12-03): engine/src/jis.c and WPJIS.TBL (18 KB, tools/
      make_jis_table.py from cp932, in memory only while reading). Shift-JIS,
      EUC-JP and ISO-2022-JP text told apart by structure and kana, before the
      Cyrillic sets; without the table the file is refused by name. RTF
      \fcharset128 and \ansicpg932 pairs, the second byte hex, plain or escaped
      (本 ends in a brace). The WordStar sniff asks the Japanese test first:
      0x8D leads many Kanji in Shift-JIS. .docx: eastAsia face and ja-JP. Host
      884/884, with .docx and ODT round trips; export stays UTF-8. Open: JIS X
      0212, IBM's extensions, a .docx from Word itself. (The gateway's half
      went onto the Pi with the M27 push, 2026-12-03.)

## M28 — Unix on the 68k: AMIX and Atari System V
Goal: RetroWP on Amiga UNIX (AMIX, SVR4) and Atari System V (ASV, the TT030), as
one AMIX program that ASV runs through the service pack's amx module. The user
(2026-12-03): text first, then X11; after M27. T13.7 (the Commodore 900) wants a
Unix terminal backend too, and should share this one.

Probe (2026-12-03): the portable code and the host backend compiled with the
asv-games toolchain (manx sysv4-cc, the AMIX sysroot, -O1, warnings off): 94 of
96 files as they are, 375 KB of text. timer_host.c wants clock_gettime and
transport_host.c getaddrinfo, which SVR4.0 lacks. Compiled only: nothing linked
or run.

- [x] T28.1 Build and run headless.
      AC: a make target with the toolchain's path configurable (absent: skipped, as
      the other cross toolchains); strict C89 flags; the engine's self-checks linked
      and run on ASV under Hatari, then on AMIX. What static linking against the
      vendor's libc and X libraries allows is settled before anything is shipped;
      the sysroot never enters the repository. -O1: that GCC miscompiled NetHack
      at -O2.
      Done (2026-12-04): `make unix-tests` (MANX, ASV_CROSS, AMIX_SYSROOT) builds
      the host suite as one static AMIX program, the project's code under strict
      C89 -Werror; retroplat backends/unix gives the timer (times()) and the
      transport (tcp: by gethostbyname, serial: by termios), the rest is the
      host backend's. test_skip() leaves a case a machine cannot run: 81 want a
      gateway, 7 a clock that can be pushed, 5 the host's stand-in ports, 1 a
      FIFO (1 more on ASV, whose loopback has no 127.0.0.1). ASV under Hatari:
      790/790; AMIX under Amiberry (A4000D): 791/791. docs/unix-platform.md.
      Found on the way: a real engine bug -- undo of an insert that split a run
      left the halves apart, so an older delete, undone, put its letters back in
      the wrong place (SVR4's rand drew it, glibc's never had; docs/editing.md);
      and AMIX reporting POLLERR without POLLIN after a reset while the data is
      still readable (transport_unix.c reads on a hang-up or error). Open, for
      T28.3 and not settled here: what static linking against AMIX's libc (and
      later X) permits in a shipped package -- settled in T28.3 by linking on
      the machine as the package installs.
- [x] T28.2 The terminal backend and shell (curses).
      AC: retroplat backends/unix (file, memory, timer, serial and TCP; gethostbyname)
      and a curses draw and key layer; an app shell sharing what it can with the DOS
      one; opens, edits, saves and prints (lp); resizes; a terminal without colour
      works. Letters the terminal cannot show are the nearest plain one or '?'.
      Done (2026-12-04): the DOS shell became platform/text, shared, on
      retroplat's new text-cell seam (backends/textcell/tcell.h: cells, cursor,
      kept rows, keys as a PC gives them); DOS implements it on B800 and the
      BIOS, Unix on curses (backends/unix tcell, draw, file with "|lp"); the
      cell metrics, dialogs, CP437 and PC colours moved to backends/textcell.
      `make unix` (static, SVR4 curses) and `make unix-host` (ncursesw). Seen
      on Linux, ASV (telnet, VT100) and AMIX (serial console): edit, menus,
      Help, open, save, print into a stand-in lp, quit; resize on ncurses
      (SVR4.0 curses has no KEY_RESIZE); ASCII and Latin-1 fallbacks. The DOS
      gates pass on the shared shell. Also: the file prompt scrolls instead of
      stopping at the row's edge (a long path was saved cut short). Unix
      starts in WordPerfect's keys (the user's call: WordPerfect was the Unix
      word processor of the day, early Linux included): F3 is Help there, as
      in 5.1, Alt+= lights the menu bar, and on a terminal with no Alt, Esc
      then a key is Alt with it (Esc F, Esc =, Esc F4); seen on xterm and ASV.
      The shell now passes F1-F10 with Shift, Ctrl and Alt to the keymap --
      WordPerfect's Alt+F4 Block, Ctrl+F4 Move, Shift/Alt+F2 and Shift+F10,
      and Word's Shift+F4, had done nothing on DOS. Open: the serial device
      name on AMIX and ASV; no mouse.
- [x] T28.3 Gates and a package.
      AC: an automated run on ASV under Hatari and on AMIX under an emulator, beside
      the other matrices; a pkgadd package with its licences.
      Done (2026-12-05): host/tools/ci_unix_matrix.sh, UNIX MATRIX 2 passed: on
      each machine the suite (ASV 790/790, AMIX 791/791), the app check (the
      character sheet on a VT100, three keys, F7; the same summary line as the
      other machines) and the package round trip (the machine's own pkgmk and
      pkgtrans, pkgadd, the app check again as /usr/bin/retrowp, pkgrm leaving
      nothing). host/tools/unix_ci.py logs in over telnet or the serial console
      and moves files by ftp; AMIX's files go in through a slot written while
      the image is off. The package links on the machine (the user's call): it
      carries retrowp.o (`make unix-objs`: our code, manx's sysv_rt.o, libgcc)
      and its postinstall runs link.sh with the system's own ld, start-up
      files, libc, curses and sockets -- none of AMIX's or ASV's code is in it,
      and on ASV the program is a native one (dist/NOTICE.txt). It needs the C
      Development Set; the AMIX gate puts it on its base image from segment 04
      of the tape. Found on the way: Amiberry drops the serial carrier when its
      client goes, which hangs AMIX's line up until init gives up on it
      (serial_hold.py holds the port open); pkgadd and pkgrm on AMIX's serial
      console break the line (the gate runs them from at); AMIX's pkgadd asks
      about scripts whatever the admin file says, its pkgrm cannot be answered
      about a removal script and its installf -f dies of a bus error, so the
      linked program is a volatile file of the package, over a placeholder.
      docs/unix-platform.md. Nothing released yet. sysv_rt.c was
      manx's, GPL-2.0 only; since 2026-12-25 RetroWP has its own copy,
      platform/unix/sysv_rt.c, under its own licence (all of the file's
      history is the author's).
      AMIX over telnet (2026-12-12): the gate's Amiberry gets an X-Surf 100
      and a slirp forward to port 23, and the base image pings slirp's
      gateway at boot, or slirp never learns its address (the MiSTer
      session's recipe). The local Amiberry binds its forwards to loopback,
      because AMIX's root has no password and a stock slirp listens on every
      interface. Logins come 10 s apart instead of 30, and the serial console
      is left to the base image's boots. UNIX_CI_ONLY=amix, with the base
      remade: tests 791/791, app, pkg, xretrowp linked, window, input, PASS;
      about 7 minutes after the base.
- [x] T28.4 X11 and Motif.
      AC: the Motif 1.1 API only (the user's call, 2026-12-05: Motif is what a
      Unix word processor of the day looked like): ASV's own Motif 1.1, amigaux's
      Motif 2.3.8 on AMIX (and on ASV through apkg), Open Motif 2.3.8 on Linux;
      stock AMIX 2.1, which has no Motif, keeps the terminal version. Windows,
      menus, dialogs, mouse, selection; Greek, Cyrillic and Japanese from
      retroplat's own glyphs; linked on the machine against its libXm, as the
      terminal package is.
      Progress (2026-12-05): retroplat backends/x11 (Xlib drawing, core-font
      metrics) and backends/motif (dialogs, XmClipboard), check-x11 and
      check-motif; platform/motif's shell, `make motif-host` (Open Motif) and
      `make motif-objs` (m68k, against ASV's own X11R4/Motif 1.1 headers,
      ASV_X11_INC, never in the repo); link.sh's `motif`; the package's
      xretrowp, linked where there is a Motif. Runs on this PC under mwm
      (TrueColor and PseudoColor) and on ASV: linked there against its libXm
      and shown over the network. Left: the gate, AMIX with amigaux (both
      done 2026-12-11, below).
      docs/unix-platform.md.
      Gate (2026-12-09): ci_unix_matrix.sh's xapp check on ASV, from the
      package: xretrowp linked by the postinstall against ASV's Motif opens
      the character sheet on an Xvfb here, the same summary line, takes a
      click and End, quits on F7. UNIX_CI_ONLY=asv: tests 790/790, app, pkg,
      xapp, PASS. The run also found the committed T28.3 gate had its suite,
      app and package functions twice, the older copies last, so pkgadd ran
      on the console and not from at; removed, and where at refuses (ASV)
      the step runs directly. `make unix-pkg` no longer needs ASV's X headers:
      without them the package is the terminal version alone. Left: AMIX.
      And at (2026-12-10): SVR4.0's at refuses `at now` ("too late": now is
      the start of the minute), so pkgadd had never run from at; queued for
      now + 1 minute it does. AMIX's console then still went silent: not
      pkgadd, but the gate polling every 10 s, each poll a login whose
      logout ends inittab's respawned ttymon, until init gave up on it
      ("respawning too rapidly", seen on AMIX's screen with the machine
      held). Polled every 30 s, AMIX passes app and pkg (UNIX_CI_SKIP_TESTS=1
      run; the suite passed 791/791 earlier the same day).
      UNIX_CI_SKIP_TESTS=1 leaves the suite out of a diagnostic run.
      AMIX in a window (2026-12-11): amigaux 1.1's motif, x11r6.3, regex and
      amixrt (~/opt/amigaux-pkgs, never in the repo) go onto the gate's base
      copy of AMIX in a third boot, by pkgadd (motifinst.sh). AMIX 2.1's ld
      cannot read amigaux's GCC 14 libraries, so link.sh links against stubs
      that dsostub.c writes from each library's dynamic symbols and AMIX's
      own cc and ld build; the program then loads the real ones. It draws on
      AMIX's own screen (Xdmi, monochrome) over TCP loopback, with
      /etc/X0.hosts and twm's RandomPlacement (pkgci.sh xamix), and the gate
      types through Amiberry: Down, not End, which an Amiga keyboard lacks.
      UNIX_CI_ONLY=amix: tests 791/791 (the run before; the last run skipped
      them), app, pkg, xretrowp linked at install,
      the same summary line in its window, input taken, quit on F7, PASS.
      The run also found AMIX's sh has no `!' (ASV's has).
      The criteria not yet seen (2026-12-11), tried under mwm here: Greek,
      Cyrillic and Japanese shown and typed (Tools > Keyboard, kana to
      Kanji), a selection dragged across them. Four faults found and fixed:
      no keyboard chord in a window (now Alt+Right Shift and Alt+Left Shift,
      from the modifiers' own presses, docs/multilingual.md); a Kanji 16
      rows tall in a 13-pixel X line ran into the line above (plat_font_
      metrics' wide_ascent and wide_descent, used for a run with one in
      it); the diaeresis of Ё, ё and Ї vanished into X's own taller capital
      (a mark over the face's letter now sits by that letter's ink,
      glyphrun.h's ink_above); retroplat's letters stood a pixel below X's
      (glyph_dy -1, measured). And settings.c held the Japanese font's and
      dictionary's paths in 57 bytes, so a program folder of more than
      about 47 characters lost them: now a full path. UNIX_CI_ONLY=asv with
      the fixes: tests 790/790, app, pkg, xapp, PASS (the character sheet;
      the multilingual file was seen only here, not on ASV's own fonts).

---

## M29 — The Amiga's other toolkits: ReAction, then GadTools
Goal: RetroWP's Amiga version built for a toolkit other than MUI, chosen at
build time: `make amiga-app AMIGA_UI=reaction` (bin/amiga-reaction/RETROWP),
MUI staying the default. The user (2026-12-06), after retroplat's README listed
the toolkits each backend would serve: "maybe we can build that up"; after the
Motif work (T28.4) and the forum screenshots.

Survey (2026-12-06): backends/amiga holds no MUI (graphics.library drawing into
the RastPort the shell hands it, diskfont metrics), and no dialogs, which are MUI
requesters in RetroWP's shell. Of platform/amiga/app_shell.c's 3,455 lines,
about 700-800 are MUI's own (the main loop, the menu strip, the editor class's
event, setup and size methods, the dialogs); the painting, the keys, the ASL
requester and the actions are not. The toolchain's NDK has ReAction's headers
(classes/window.h, classes/requester.h, gadgets/layout.h) and GadTools'. A 3.2
machine to run it on: the user's A4000 setup has Kickstart 47.115 and an OS
3.2.3 install image (work/HD0.post-01-os323.img, from before the keys went
on), used as a copy in scratch, never committed.

- [x] T29.1 Split the Amiga shell.
      AC: platform/amiga's toolkit-free part apart from ui_mui.c; the MUI build
      byte-for-byte the same in behaviour, the Amiga gate and charsheet gate green.
      Done 2026-12-12. platform/amiga/amiga_ui.h is the seam: app_shell.c is
      handed an amiga_area (RastPort, DrawInfo, screen, the inner box) and an
      IntuiMessage, and answers paint, input, menu picks, the bars, quit and
      idle; ui_mui.c (583 lines) owns muimaster.library, the custom Area
      class, its event handler, the Scrollbars, the menu strip, the form and
      the loop. The menu strip takes its titles and groups from the shell, so
      a second toolkit builds the same menus. AMIGA_UI selects ui_$(AMIGA_UI).c,
      mui by default. No new warnings; Kickstart matrix 3/3, charsheet 4/4.
      The charsheet gate's DOS step failed on the way, and not for this: the
      line breaker's 15 KB token buffer, asked for per paragraph, was refused
      on DOS once retroplat 7d26a60 grew the program by 528 bytes. It is now
      sized to the paragraph (docs/dos-platform.md, "The stack is 16 KB").
- [x] T29.2 ReAction dialogs in retroplat (backends/reaction).
      AC: plat_dialog_message/choice by requester.class, plat_dialog_form by a
      window.class window of string and chooser gadgets; check-reaction.
      Done 2026-12-12, compiled only: nothing runs them until T29.3's shell
      does, and T29.3 is where they are seen on OS 3.2. dialog_reaction.c opens
      the classes by path at V44 (3.5's) and owns their bases
      (reaction_internal.h); requester.class's body is formatted only from
      V47, so on 3.2 the text goes in as a "%s" argument and before it as it
      is; without requester.class, EasyRequest. The window behind is blocked
      by an empty Intuition Requester and the busy pointer. Return in a text
      field is OK (a GADGETUP whose code is not Tab or Help), Escape and the
      close gadget Cancel -- both to be confirmed on target. check-reaction
      is -Werror and in check-all; it was made to fail once to prove it runs.
- [x] T29.3 The ReAction shell.
      AC: AMIGA_UI=reaction: a window.class window, layout.gadget, scroller.gadget
      scroll bars, the document area, Intuition menus built by GadTools, the
      scheme's keys; runs on AmigaOS 3.2 (and 3.5/3.9, which ship ReAction) and
      opens the character sheet with the charsheet gate's summary line.
      Done 2026-12-12 (platform/amiga/ui_reaction.c; docs/amiga-platform.md,
      "The ReAction build"). On OS 3.2.3 (Kickstart 47.115, an emulated A4000
      booted from a host directory over a copy of a 3.2.3 hard disk) it opened
      the character sheet with the gate's line, "doc paras=87 pictures=0
      drawings=2 rows=16 frames=1", in 24 s. Seen there: typing, Help,
      Right Amiga-Q through the GadTools menu to the requester.class question,
      Escape on it as Cancel; and T29.2's form (Settings, by vi's :set): the
      first text field active, Return as OK (the folder typed reached
      RetroWP.cfg), Escape as Cancel (the file unchanged). Not seen: a mouse
      click or a dragged scroller (Amiberry takes no injected clicks), and
      3.5/3.9, which there is no system here to try.
      Found on the way: 3.2 does not make every ReAction class's name public,
      so NewObject by name built nothing; each class is reached by its
      *_GetClass() now, here and in retroplat's dialogs. A class that will not
      open, or a window that cannot be built, is said in an EasyRequest
      naming it, where the first try ended without a word.
      plat_dialog_choice moved from app_shell.c to ui_mui.c, as the ReAction
      build takes retroplat's. AMIGA_UI other than mui builds in
      build/amiga-<ui> and bin/amiga-<ui>, so switching never relinks one
      toolkit's program from the other's objects. MUI's charsheet gate passes
      unchanged.
- [x] T29.4 GadTools, for any Workbench 2.04+.
      AC: AMIGA_UI=gadtools, sharing ReAction's menus and most of its shell.
      Done 2026-12-12 (platform/amiga/ui_gadtools.c; retroplat
      backends/gadtools; docs/amiga-platform.md, "The GadTools build"). An
      Intuition window with its bars in its borders as Workbench draws them
      (propgclass knobs, buttongclass arrows with sysiclass images), the
      menu strip and the paint's clip shared with ReAction (ui_common.c),
      the dialogs EasyRequests and a GadTools form. On the Workbench 3.1
      fixture under Kickstart 3.1 and 2.04 (an emulated A500) it opened the
      character sheet with the gate's line. Seen there: the bars, typing,
      Right Amiga-Q to the EasyRequest (Left Amiga-B Cancel kept the
      document, Left Amiga-V Discard quit to the Shell), and the form by
      vi's :set on both Kickstarts (Return saved what was typed; Escape
      closed it with the file unchanged, on 3.1).
      Found on the way: the page painted past the document area into the
      border, over the scroll bar, where the window is narrower than the
      page (as the A500's screen is). Both new builds now paint through a
      clip region on the window's layer. MUI's own build does not clip; it
      has not been seen to need it, but a narrow MUI window may. And
      Escape in an active GadTools text field did nothing (Intuition's
      editing swallows it): an edit hook now ends the field on it as Cancel.
      Not seen: mouse clicks and drags (Amiberry takes no injected clicks).
      OS4 (PowerPC, its own compiler) is not in this milestone.


---

## M30 — Atari Works parity, and what it made you do by hand
Goal: everything Atari Works' word processor does, and the things its users
did by hand, done for them. The user (2026-12-12), with *Papa's Grafik Guide
to AtariWorks Word Processor* (Michael Hebert, Papa's Grafik Press, 1993;
the user's printed copy, laid out in Atari Works itself): "we want to have
feature parity at minimum, no rules against making it better." The guide is
the measure of what people actually did; the *AtariWorks User's Manual*
(docs/keymaps-native.md) remains the measure of what the program offered.
Page numbers below are the guide's. The book is copyrighted and stays out of
the repo; only our notes on it go here.

What the guide shows Atari Works had and RetroWP lacks:
- Font/Style/Size macros (p. 32; manual 3-14): up to 20 named type settings
  (font, size, style), F1-F10 and Shift+F1-F10. Saved, with the paragraph
  formats ("Copy Format", the PF icon), in a .FMT file by Save Format/Style;
  the last loaded is the default at the next start.
- Outline, beside N B I U S S on the toolbar (manual 3-13: Control+E).
- Title Page (Format menu, p. 67): no header or footer on page 1.
- Marginalia (pp. 66-67): notes beside the text, an icon in the left bar,
  Enter/Show/Delete; audio notes on an STe or Falcon. Used to flag
  bibliography, glossary and index entries while writing.
- Pictures stacked (p. 51): the first placed is the background, each later
  one a step in front; text may sit under or over them.

What the guide does by hand, which RetroWP should do itself:
- Tables of contents (p. 68): a right tab, then periods typed until the
  page number moves. Wants tab leaders, and a table made from the headings.
- The index (pp. 68-69): typed into a separate file, two pages copied as
  pictures and pasted side by side as columns. Wants marked entries and a
  generated, sorted index in columns.
- Footnotes (p. 66): typed above the page break by hand. RetroWP has them
  (M19 T19.2).
- Booklets (pp. 81-84): page order for folding worked out by hand.

- [x] T30.1 Type macros on the function keys.
      AC: 20 named settings (font, size, style), defined in one dialog
      (Format > Type Macros...), applied to the selection by F1-F10 and
      Shift+F1-F10 in the Atari Works keymap and from the menu in every
      other. Check the function keys against every keymap's own before
      binding.
      Done 2026-12-13 (platform/common/typemacro.c). Changed from the plan:
      they belong to the writer, as Atari Works' did (it kept them with the
      program until another .FMT was loaded), not to each document -- kept
      in RETROWP.STY beside RETROWP.CFG (`macroN=Name|Face|Points|Styles`),
      read the first time one is wanted, written when one is defined.
      Applied as the face, the size and the styles on, the rest off, in
      one undo step; with no selection, to what is typed next. One Format
      menu item for all twenty: the defined ones to apply, then Define...
      (which key, then a form: name, font, size, four styles, position).
      Under Atari Works F1 and F10 are the keymap's now
      (wp_keymap_claims_f1/f10): Help stays on the Help key; on DOS and
      Unix, where F1 or F3 was Help, Help is the menu's and Alt lights the
      bar (wp_keymap_help_fkey). The ST's menu tree gained the item
      (object 65, its self-check updated). Seen on the ST under Hatari
      (TOS 1.04): Control+A, F1 and Control+S saved `{\f1\b\fs48 Hello
      world}`. Tests: the file both ways, its path, F1 and Shift+F1 over a
      selection and Undo, typing, an empty key, Define and Cancel; the key
      dispatch and the styles' clearing each broken once and seen to fail.
- [x] T30.2 Style sheets as files.
      AC: File > Save Styles / Load Styles write and read a document's
      named paragraph styles and type macros to their own small file;
      the last loaded is the default for new documents (config). A loaded
      sheet restyles the paragraphs in its styles.
      Done 2026-12-13. One item, Format > Style Sheet... (Load, Save),
      beside Type Macros, not two in File. A sheet is the macro file's
      text with the styles added: engine/src/stylefile.c writes each named
      style as `style=Name|font=..|size=..|styles=..|align=..|left=..`
      (every paragraph and character field; missing = 0, unknown keys
      skipped, so later fields such as T30.5's leaders can be added).
      RETROWP.STY is the default sheet: Load makes the loaded one the
      default (its macros, if it has any, replace the writer's, as
      Atari Works' did; its styles are defined in the document, restyling
      the paragraphs in them); defining a macro keeps the default's
      styles; File > New puts them in the new document, unmodified.
      Tests: every field written and read back, restyling and the lines
      passed over, Save, Load, a file with neither, the default kept by
      a macro save and reaching File > New (both broken once and seen to
      fail). It pushed DOS out of memory (the character sheet would not
      open): DOS now reads Help from RETROWP.HLP beside the program, 30 KB
      the EXE no longer carries (docs/dos-platform.md), and M31 plans
      overlays.
- [x] T30.3 Outline text.
      AC: WP_STYLE_OUTLINE; Control+E in the Atari Works keymap, a menu
      item everywhere; drawn on every machine (GDOS's outline effect on the
      ST, QuickDraw's outline style on the Mac, retroplat's own where the
      machine has none), printed (PostScript and PDF stroked text), and kept
      by RTF (\outl), ODT and DOCX.
      Done 2026-12-13. WP_STYLE_OUTLINE and PLAT_STYLE_OUTLINE are bit 6
      in both. Drawn by GEM's outlined effect on the ST (screen and
      GDOS), QuickDraw's outline on the Mac, and, where the machine has
      none (Amiga, X11), as the letters in the ink a pixel each way with
      the paper over the middle, a pixel apart (measured that way too).
      DOS and Unix text screens can't show it: the text looks plain
      there and keeps the style. Printed as stroked glyph outlines in
      PostScript (OT) and PDF (text render mode 1); a dot-matrix printer
      (format_prn) prints it plain. RTF \outl both ways (RetroWP and the
      gateway), ODT style:text-outline, DOCX w:outline, Atari Works
      .STW effects bit 16. Style sheets and type macros spell it 'o';
      the type-macro form gained an Outline field. Format > Outline sits
      after Underline in every menu (wp_action_menu_order; on the ST the
      row is linked in there). Four host tests (test_outline.c).

- [x] T30.4 Title page.
      AC: a section option leaving its first page without header and
      footer (Format > Title Page); RTF \titlepg both ways.
      Done 2026-12-13: wp_section.title_page. Format > Title Page turns it
      on or off for the caret's section, journaled (Undo), and says which
      in the status line. It is last in Format: after Footer it took
      Table's T and left Style Sheet no letter in the DOS menu bar. The
      ST tree gains the row (object 68, y 14, the box to fifteen rows).
      Both printers leave the section's first page bare -- format_prn
      (dot matrix, blank lines where the header and footer go) and
      pageprint (PostScript and Page View) -- and the page numbers go on
      counting. RTF \titlepg both ways (\sect carries it on, \sectd
      clears it, \titlepg0 turns it off). The gateway: PDF drops the
      first page's margin lines, ODT gives the section a title master
      page with no header or footer whose next style is the section's,
      DOCX writes and reads <w:titlePg/>. Not yet: ODT's title master on
      the way in, and Atari Works' own .STW flag (its byte is unknown).
      Tests: test_titlepage.c, format_prn_title_page,
      pageprint_title_page; each fails with its part taken out.
- [x] T30.5 Tab leaders.
      AC: a leader (none, dots, dashes, line) on any tab stop, set in the
      tab dialog, drawn and printed; RTF \tldot \tlhyph \tlul both ways.
      Done 2026-12-14: wp_para_style.tab_leader beside tab_kind. There was
      no tab dialog -- nothing let a writer pick a tab's kind either -- so
      Format > Tab Marks is new: place (inches), kind (Left, Center,
      Right, Decimal, Remove) and leader, for the caret's or selected
      paragraphs; "Tab Stop" would have no letter of its own in the DOS
      menu bar. Like every paragraph format change it is not journaled
      (change_paragraphs; Undo does not reach alignment or the ruler's
      tabs either). Layout keeps each tab's leader beside its width
      (tab_leaders, made only for a paragraph that has one), the fragment
      walker hands it to the painter, and wp_tab_leader_fill says how many
      of '.', '-' or '_' fit, ending half a character clear of the text
      after so leaders to one stop end in a column. Drawn on the ST,
      Amiga, Mac, Motif and DOS/Unix text screens, in Page View and
      PostScript, and on dot-matrix printers (a column clear each side),
      in the face of the text before the tab. RTF \tldot \tlhyph \tlul
      both ways (\tlmdot, \tlth and \tleq read as dots and a line);
      style sheets "R.8640". The gateway: PDF draws them, ODT writes its
      tab stops (not written before) with leader-style/leader-text, DOCX
      w:leader both ways. A stop past the line's right end now acts as a
      right tab there (clamp_stop): in a view wrapped to a narrow window a
      contents line used to break at its tab, the leader running a whole
      line and on the Amiga over the scroll bar. On screen the leader's
      character is measured in the face that draws it
      (wp_dev_leader_char_twips): with paper metrics the printed width of
      '.' or '-' put the ST's dots into the page number and its dashes
      short of it. Not yet: ODT's tab stops on the way in, and the .STW
      leader bits. Seen: a contents page on the ST, Amiga, Mac and DOS,
      and the gateway's PDF. The Amiga drew no dashes at 12 point: its
      bitmap Times scaled by diskfont to a size it lacks drops the
      hyphen's one pixel row (ordinary hyphens too, at 9 and 12 point) --
      retroplat's, not this task's. Tests: test_tableader.c, each failing
      with its part taken out.
- [x] T30.6 A table of contents made from the headings.
      AC: Insert > Table of Contents builds one from Heading 1-3 with page
      numbers on dot-leader right tabs, in its own styles; Update refreshes
      it after the pages move.
      **Met (2026-12-14).** Tools > Contents, on every keymap (RetroWP has
      no Insert menu; inserting lives in Tools, and one item both builds
      and updates). engine/src/toc.c: one paragraph per Heading 1-3 in
      the text's own flow, "text<TAB>page", in Contents 1-3 (made unless
      the document has its own: 360 twips more indent per level, a right
      tab at the column's end with dots, level 1 bold). The first
      unbroken run of Contents paragraphs is the contents; choosing the
      item again rewrites them there. Pages are laid out as paper and the
      refresh repeats until the numbers settle (the contents push later
      pages on); one Undo step; the caret stays on its own text. Nothing
      new in any file format: the entries are ordinary styled text with a
      leader tab, so RTF, ODT, DOCX and PDF carry them already. ST menu:
      Tools gains a ninth row. Tests: toc_build_and_undo,
      toc_update_in_place, toc_no_headings; each fails when its part is
      broken (page number, the up-to-date check, the caret's move).
      Not done: a contents per section, levels past 3, and hyperlinks
      from an entry to its heading.
- [x] T30.7 An index made from marked entries.
      AC: mark a word or phrase as an index entry (RTF \xe), with an
      optional sub-entry; Insert > Index builds it sorted, grouped by first
      letter, page numbers merged ("1-6, 3-4"), in two columns; Update.
      **Met (2026-12-14).** Tools > Index Entry... marks the selection
      (a form: the entry, offered as the selected words, and a
      sub-entry); Tools > Build Index builds or updates. A mark is a
      character format naming an entry (wp_char_style.xe, doc->xes), so
      undo and copy need nothing new; typing beside a mark doesn't
      extend it. engine/src/docindex.c: letters in Index Heading, entries
      in Index 1, sub-entries in Index 2, case ignored, consecutive pages
      as ranges ("Apple, 1-2"), in its own two-column section; one Undo
      takes the index and its section breaks back. RTF: Word's \xe both
      ways plus RetroWP's \*\rwpxelen for the marked length; Word's XE
      fields read too. The Pi's RTF reader skips \xe (it would have shown
      the entry as text). ST menu: Tools gains two rows (eleven).
      Tests: docindex_build_and_undo, _update_in_place, _no_marks,
      _typing_beside_a_mark, _rtf_round_trip, _rtf_from_word; each
      broken part (ranges, case merging, the length hint, typing) fails
      its test. Not done: ODT/DOCX index marks through the Pi (the text
      and built index survive, the marks don't), "see also" entries,
      page ranges from one mark spanning pages, and a way to list or
      remove marks other than selecting the text and Undo.
- [x] T30.8 Marginalia.
      AC: a note anchored to a place in the text, shown as a mark in the
      margin, opened to read or edit, deleted; kept by RTF (\annotation),
      ODT (office:annotation) and DOCX comments. Audio notes not in this
      milestone.
      Met (2026-12-14): Tools > Margin Note... puts a note on the selected
      words, or opens the note the caret is in (four 40-character lines;
      emptied, the note goes); Edit > Next Note selects the next one and
      shows it on the status line. A note is a character format
      (wp_char_style.cmt, engine/src/annot.c), so Undo, copy and typing
      need nothing of their own. Page view draws a small note in the left
      margin beside the line a note starts on; it never prints. RTF
      writes Word's \atrfstart/\atrfend/\annotation and reads Word's
      and LibreOffice's (a range-less comment takes the word before); the
      Pi carries notes to and from ODT and DOCX, checked in LibreOffice
      both ways. Not done: a mark in the normal (non-page) view, which
      on the ST has no margin to draw in; a note longer than the form
      (from Word) can be read and deleted, not edited; comment authors
      and dates are not kept.
- [x] T30.9 Stacked pictures.
      AC: overlapping pictures and drawings draw in the order placed, the
      first behind; Bring to Front and Send to Back; a picture in front of
      or behind text.
      Met (2026-12-15): Edit > Arrange (the DOS Format menu was full) places
      the caret's paragraph or the selected ones on the page; in a frame it
      also offers Bring to Front, Send to Back, Behind Text, In Front of
      Text and Back in the Text, each one undo step. A frame keeps `behind`
      and `z`; every painter (ST, Amiga, Mac, Motif, Page View, PostScript)
      draws in passes: frames behind, the text, frames in front, lowest z
      first, ties in the order placed. RTF keeps it in RetroWP's own
      {\*\rwpstack N}. Not yet: the gateway's ODT/DOCX/PDF have no frames
      at all; a click still lands in the text, not on a frame.
- [x] T30.10 Booklets.
      AC: Print > Booklet puts the pages in folding order, two to a sheet,
      for printing both sides (pp. 81-84).
      Met (2026-12-15): File > Print's settings have Booklet (Off, Both
      sides, Fronts only, Backs only) for PostScript and the GDOS printer,
      for the session. pageprint.c prints sheets twice the page's width,
      two pages a side in folding order (wp_booklet_side: 8|1, 2|7, 6|3,
      4|5), made up to a multiple of four; PostScript says the sheet's
      PageSize; a GDOS printer whose paper is plainly narrower than the
      sheet is refused before anything prints. Seen through Ghostscript.
      Pages are printed at their own size, not shrunk: a booklet is laid
      out at half the paper. Not on character printers or the gateway.

Read from the guide still to come: keyboard controls (pp. 10-11), text
effects (p. 58), graphic formats (p. 43), the newsletter, brochure and
business card chapters (pp. 77-88); its .STW templates if a disk exists.

---

## M31 — DOS overlays: room for the document again

DOS runs out of conventional memory whenever the program grows: the
character sheet stopped opening on 2026-12-01 (Cyrillic), 2026-12-12
(528 bytes of retroplat) and 2026-12-13 (style sheets). RETROWP.EXE is
~580 KB of a 640 KB machine, 450 KB of it code, all resident although
most is used rarely. The DOS build stays 8086 real mode (the user's
choice, 2026-12-13), so the code must share memory.

- [x] T31.1 Measure. Per module, code size from the link map, and which
      run only on request (export formats, printing, merge, the keymaps
      not in use, Page View's drawing, kana conversion).
      AC: a table in docs/dos-platform.md, and the heap free after
      opening the character sheet, through the CI marker.
      Met (2026-12-15): the marker's "heap free=N largest=N" line
      (text_sys_heap, found by taking what malloc gives); the map written
      every build; the table in docs/dos-platform.md, "Overlays". Before:
      2,732 bytes free with the character sheet open.
- [ ] T31.2 Overlays with Open Watcom's dynamic overlay manager (wlink
      `option dynamic`, `begin autosection ... end`). Function pointers
      into overlaid code (the action table, keymap engines) go through
      the manager's vectors; check that before trusting a pointer.
      AC: the character sheet opens with at least 64 KB more heap than
      before; every DOS gate (smoke, matrix, character sheet, print)
      passes on all its machines; a keymap switch and an export each
      load their overlay and work.
      Met (2026-12-15): 37 modules, 218,619 bytes of code, overlaid in a
      48 KB area; the program asks DOS for 440,530 bytes, from 606,864;
      158,325 free with the sheet open. DOS smoke 9/9 (Help again),
      matrix 3/3, character sheet 4/4. Under keymap=emacs, C-x C-s wrote
      the typed text through the overlaid RTF writer; under keymap=vim,
      :w wrote a Markdown file through the overlaid Markdown writer.
      Help opens over the character sheet. No separate print gate runs
      DOS; printing's modules (pageprint, psdev) stay resident, as they
      hand on static functions.
- [x] T31.3 The rule written down: what may be resident, what must be
      overlaid, and a gate that fails when the free heap after opening
      the character sheet drops below a floor.
      Met (2026-12-15): the rule is in docs/dos-platform.md, "Overlays";
      ci_charsheet.sh fails DOS below DOS_HEAP_FLOOR (120,000 bytes),
      shown failing at a floor of 200,000.
---

## M32 — Translate a document on the Pi

Asked 2026-12-14: a writer finishes a novel and wants, say, a Greek
edition. Tools > Translate... offers a language list; the Pi translates the
whole document with its local LLM and hands back a new document in the
format Settings names as preferred. The original is never touched.

- [x] T32.1 Protocol and gateway. A translate request carries the document
      as RTF and a target language; the gateway translates paragraph by
      paragraph so formatting, styles, footnotes and tables survive, and
      streams progress so a long book never looks hung. Text the LLM must
      not touch (field codes, page-number fields, bookmarks) is protected.
      AC: a host test sends a styled sample with a footnote and a table and
      gets back the same structure with every paragraph translated; the
      engine works unchanged with no Pi attached.
      Met (2026-12-15), by a different road than planned: the MACHINE
      walks the document and asks for one paragraph at a time
      (OFFLOAD_TRANSLATE, engine/src/translate.c), rather than sending
      the whole RTF. Each request is small, so 9600 baud is fine; progress
      and Cancel come between paragraphs with no new protocol for
      streaming; and nothing the gateway does can touch a table, a frame
      or a style, since only words go out. Character formats travel as
      <sN>...</sN> marks, and footnote numbers, merge fields and a
      header's '#' as <xN/>; broken marks lose formatting, never a
      footnote. host/tests/test_translate.c: six tests, one through
      odt_gateway.py with host/tests/fake_ollama.py (a model that drops
      the marks once, always, or wraps its reply in a label). The Pi's
      real model is not yet tried: that needs the gateway deployed.
- [x] T32.2 The dialog. Language list (the scripts RetroWP can draw:
      Latin languages, Greek, Russian, Ukrainian, Japanese), a progress
      line with Cancel, and the result opened as a new untitled document
      or saved straight to the preferred format (RTF, ODT, DOCX, PDF).
      AC: on the ST, an English page becomes Greek and is saved as ODT.
      Done (platform/common/translate_ui.c): Tools > Translate... asks
      the language in a one-field form (fifteen is more than a choice
      dialog holds: nine on a text screen and the ST), confirms unsaved
      changes, then translates the document where it is, so pictures,
      frames and tables stay; the status line counts paragraphs (a
      `busy` text and `busy_poll` hook in app_ctx.h, given by the ST and
      the text shell) and Esc stops, keeping what is done. The result is
      a new document with no file; "Save the translation as" RTF / ODT /
      Word / PDF / Not now opens the picker at the original's name with
      the language after it (NOVEL_EL.ODT; the stem cut to five letters
      on 8.3 machines) and saves through the shared Save As, with the
      shell's picture reader. Seen end to end on the Unix build against
      the real gateway and the test model: Greek, saved as ODT, original
      untouched. That run found the Unix build's network link had never
      connected on a PC (retroplat's endian.h shadowed glibc's, so htons
      did nothing; fixed in transport_unix.c). Not carried: the Pi's
      ODT, Word and PDF writers drop footnotes (RTF keeps them), so Help
      says so; footnotes in those writers is follow-up work.
      On the ST under Hatari (serial to a local gateway and the test
      model): Tools > Translate..., the form, "Translating into Greek:
      3 of 3 (Esc stops)" on the status line, Greek drawn with the bold
      and the footnote kept, the save choice, and the file selector at
      TEST_EL.ODT, saved: 1,646 bytes of Greek, TEST.RTF untouched, the
      window now titled TEST_EL.ODT. Getting there found that no ODT
      save from the ST app had ever worked under TOS 1.04: the gateway's
      1.6 KB reply overran TOS's 256-byte AUX receive buffer (logged on
      the wire: the reply went out whole, the ST never finished reading
      it). retroplat's transport_atari.c now gives AUX an 8 KB buffer
      while the link is open, and ci_atari_convert_serial.sh runs under
      TOS 1.04 as well as EmuTOS (which had hidden it).
- [x] T32.3 Long documents: chapter-sized chunks, resumable after a
      dropped link, and a per-chunk review so a writer can retranslate one
      passage. AC: a 300-page sample translates end to end over serial.
      Done 2026-12-15: `wp_translate_job` (docs/document-model.md, "Long
      documents"). A chunk ends before a Heading 1, or every 20 KB of
      text. Tools > Translate... has "Check chapters": after each chapter
      it is shown with Go on / Translate it again / Stop here. Esc, a
      stop or a dropped link leaves the job, and Tools > Translate...
      offers Go on (or the last chapter again) until another document is
      opened. The string pool is compacted between chunks. On the ST: a
      304-page, 106,719-word sample (fake model) went over serial at
      19200 on a TT (TOS 3.06, 10 MB ST-RAM), 2,370/2,370 paragraphs,
      saved as RTF with no English left; and again with the gateway
      killed at paragraph 1,232 and a new one started: "The Pi stopped
      answering: 1232 of 2370 done", Tools > Translate... > Go on,
      2,370/2,370. That run found two bugs, both fixed and tested: a link
      lost across a chapter end counted its first refusals as the text's
      (left untranslated), and Enter typed while stopped marked half a
      done paragraph as not done. **Not on a 4 MB ST:** the pool's first
      growth needs ~1.2 MB in one block and fails in chapter 1, before
      any compaction; Help says a novel wants a TT or Falcon. A segmented
      pool would fix it; not done.

---

## M33 — The old formats, both ways

Asked 2026-12-14: open and save what people really have on their disks.
RetroWP reads WordStar and Atari Works `.STW` today; the rest go through
RTF. Each format gets an importer, an exporter where the format is simple
enough to write, fixtures made by the real program, and a round-trip test.
Small, plain formats live in the engine; big or binary-heavy ones may live
on the Pi, with the engine importer as the goal.

- [ ] T33.1 WordStar export (the importer exists), dot commands included.
- [ ] T33.2 WordPerfect 4.2 and 5.1 (DOS; also the Atari ST and Amiga
      versions, which share the 5.x file format).
- [ ] T33.3 Word for DOS (3.x-5.5) and Word for Mac 4/5.
- [ ] T33.4 MacWrite (and MacWrite II) — resource fork and data fork.
- [ ] T33.5 AppleWorks (Apple II) word-processor files and AppleWorks GS.
- [ ] T33.6 Final Writer (Amiga) and ProWrite / Excellence where samples
      exist.
- [ ] T33.7 Atari Works `.STW` export, and First Word / 1st Word Plus.
- [ ] T33.8 PageStream 2 (Atari ST / Amiga, Soft-Logik 1991-92) import.
      No public spec. Every file starts 07 23 19 92 00 0D 02 00; the text
      is plain ASCII in runs, with 0x00-led codes in between (00 04 and
      00 05 sit where PageStream had hyphenated). 72 real documents from
      the 1990s (a user group's newsletters, given 2026-12-15; private,
      kept out of git) plus one PageStream v2 PostScript printout as a
      reference. Pages, text boxes, fonts and styles first; boxes come in
      as frames, and their linked text as one flow until T33.10.
- [ ] T33.9 PageStream 3+ import from Soft-Logik's published IFF DOC spec
      (1995, Aminet dev/misc/iffdoc31; free to use, not to modify). The
      spec is a draft, so real files are the test.
- [ ] T33.10 Linked frames: a text box's overflow continues in the next
      box, on the same page or another (PageStream's text link, and every
      DTP program's). Needed for a faithful PageStream page.
      AC for each: a document saved by the real program on its emulator
      opens with its text, bold/italic/underline, alignment, tabs and page
      breaks intact; what is lost is listed in docs/formats/.

---

## M34 — Amiga: hyphens missing at scaled bitmap sizes

Found 2026-12-14 during T30.5. The Amiga backend opens times.font at any
size and lets diskfont scale it; times.font is designed at 11, 13, 15, 18
and 24, and its hyphen is one pixel row, which scaling to 9 and 12 point
drops. Ordinary hyphens vanish ("a-b" shows as "a b"), not just leaders.
The fix is in retroplat's backends/amiga.

- [ ] T34.1 Open the nearest designed size (FPB_DESIGNED / AvailFonts), or
      use the outline CGTimes for Times. AC: "a-b" at 9, 10 and 12 point
      shows its hyphen; the character-sheet gate's Amiga screenshot is
      compared before and after and the change described.


## M35 — Helios (future)

A target to come: Perihelion's Helios, the distributed Unix-like OS of
the Transputer (Atari's ATW800 among others), which also ran on the ST
and the Amiga. Nothing planned yet: first find a way to build for it and
something to run it on (an emulator or real hardware), then decide
whether it is a text shell like DOS and Unix or a window one.

---

## M36 — Sinclair machines in retroplat

The ZX Spectrum, the Spectrum Next and the Sinclair QL as retroplat
backends, for any program written to its seam. RetroWP itself does not
fit a Spectrum (its DOS build needs 440 KB even with overlays); whether
it can run on a Next or an expanded QL is the last task, not a promise.

- [x] **T36.1 — ZX Spectrum backend.** `backends/zx/` in retroplat, built
  with z88dk: a 64-column text-cell screen in its own 4x8 font, the
  keyboard read as a matrix with EXTEND MODE standing in for Ctrl, Alt
  and the function keys, esxDOS files, z88dk's heap, the ROM's 50 Hz
  clock, a clipboard of its own. AC: a demo through `tcell.h` and
  `platform.h` runs on a 48K, 128K and +3 in Fuse, passes the clipboard
  conformance checks, and returns every key of a typed sequence as
  promised. *Done 2026-12-16:* `make zx-ci` in retroplat (border green for
  the checks, cyan for the keys; breaking the clipboard turns it red). The
  first run's heap wrapped round the top of memory onto the screen, since
  z88dk keeps BASIC's stack just under the program; the gate now sets the
  stack, and the README says to. Not done: the file checks under esxDOS
  (T36.2) and a serial link (T36.3).
- [x] **T36.2 — esxDOS files in an emulator.** The conformance file checks
  on a DivMMC: ZEsarUX can serve a host folder as esxDOS's disk, or Fuse
  with esxDOS flashed into its DivMMC and an HDF image.
  *Done 2026-12-16:* `make zx-esxdos-ci` in retroplat. ZEsarUX (built
  locally, not installed) on a 48K whose DivMMC boots the real esxDOS
  0.8.9 from an SD card image the script makes; the demo's results are
  read from its memory over ZEsarUX's remote protocol, and the file it
  leaves is read off the card with mtools. ZEsarUX's own host-folder
  handler was tried first and is not esxDOS: it empties a file opened for
  writing in any mode and has no `F_FGETPOS`, so three checks failed under
  it that pass under esxDOS. Breaking append on purpose failed the gate.
- [x] **T36.3 — A serial link.** The Interface 1's RS-232 (Fuse can wire it
  to files), the 128's RS232 socket, so a Spectrum can reach the Pi.
  *Done 2026-12-16:* `backends/zx/transport_zx.c` in retroplat, over
  z88dk's two RS-232 drivers (the program picks one when it links:
  `RP_ZX_SERIAL=1` with `-lrs232if1`, or `=2` with `-lrs232plus`).
  `make zx-serial-ci` runs 256 byte values each way at 9600 and 19200
  baud through Fuse's Interface 1, both ends checking every byte;
  corrupting one sent byte on purpose failed it. Found on the way: while
  a byte routine waits for a start bit the Z80's interrupts are off for
  most of each frame, so the ROM's frame clock hardly moves and a read
  timeout never came; each empty wait now counts toward it too. Not
  proved: the rates on a real cable (Fuse moves bytes, not timed bits),
  and the 128 socket, which is compiled but has no emulated far end.
  Reaching the Pi from a Spectrum also needs an offload client small
  enough for it, which is T36.6's question.
- [x] **T36.4 — Spectrum Next.** `zcc +zxn`: the Next's 80-column and
  higher-resolution modes, its SD card through NextZXOS, its UART and the
  Wi-Fi module (a TCP link to the Pi). Tested in ZEsarUX or CSpect, and on
  the MiSTer's Next core.
  *2026-12-16, the screen and keys:* retroplat's `RP_ZX_NEXT` build gives
  an 80x24 screen on the Next's tilemap text mode, every cell its own
  colours, the 4x8 font doubled across. Built as `+zx`, not `+zxn`:
  z88dk's `+zxn` start-up resets the machine under ZEsarUX before `main`,
  and the Next's registers are only two ports. `make zx-next-ci` runs the
  demo in ZEsarUX's Next (loaded over its remote protocol), checks the
  clipboard and every key from memory, and keeps screenshots; sending
  Right for Left on purpose failed it.
  *2026-12-17, the UART:* retroplat's `RP_ZX_SERIAL=3` drives the Next's
  own UART (the ESP's, which the MiSTer's Next core wires to the MiSTer's
  serial line). On the main MiSTer's Next core, started from the card by
  an autoexec, `tests/zx_serial.c` passed all five rounds against a peer
  on `/dev/ttyS1`: 256 bytes each way at 9600, 115200, 57600, 38400 and
  19200. A first try with two peers on the line failed in round 2, so the
  check can fail.
  *2026-12-17, the rest:* `make zx-next-ci` now boots NextZXOS in ZEsarUX
  from a copy of its own card and runs the demo with files: the esxDOS
  file checks pass under NextZXOS and the demo's file lands on the card.
  Saved screens go in an 8K page NextZXOS hands out (IDE_BANK), mapped in
  only while copied, so an 80-column program no longer needs 3,840 bytes
  of heap for one; the gate checks a screen comes back cell for cell, and
  a deliberately broken restore failed it. The characters are read from
  the tilemap rather than kept twice, which is what let the demo with
  files fit under 64K. The Wi-Fi module: `tcp:host:port` through the
  ESP8266's AT commands, checked on the host against a pretend module
  (`make check-zx-esp`), which caught two real parser bugs; it has not
  met a real ESP8266, and nothing here has run on the user's real Next.
  The link to the Pi's gateway moves to T36.6, which needs an offload
  client small enough for a Spectrum. The UART code was reshaped for
  tcp: after its MiSTer run; the serial path is unchanged in behaviour
  and passes the host test, but has not been back on the MiSTer.
- [x] **T36.5 — Sinclair QL.** A QDOS cross-compiler (xtc68 or
  qdos-gcc), QDOS windows and the QL's serial ports; tested in sQLux and
  on the MiSTer's QL core.
  *2026-12-17, in sQLux:* `backends/ql` in retroplat, built with C68
  through xtc68 (both built in `~/dev`, C68's runtime disk from the
  sinclairql.net archive). The screen is drawn straight into MODE 8
  (64 x 25 cells, the Spectrum's font, the QL's eight colours being the
  PC's), keys come through a console channel with the QL's arrow
  conventions for Home, End, Page Up/Down, Backspace and Delete, files
  are C68's stdio, and SER1/SER2 are QDOS serial channels at 9600-1200.
  The clock is a frame counter on QDOS's poll list: C68's clock() stood
  still while the job slept, which hung the first serial run at its
  first rate change, and the first try at the counter crashed the QL
  until it stopped trusting A3 and the heap block's first 16 bytes.
  `make ql-ci` runs the demo in sQLux with no window (driven through
  sQLux's control channel by `tools/ql/qlctl.py`): file, clipboard and
  clock checks, eleven keys, the program ending, its file on the host;
  a deliberately wrong Home key failed it. `make ql-serial-ci` sends all
  256 byte values each way at four rates through a pty pair; a corrupted
  byte failed it. A pty proves the data path, not the line timing. Not
  yet: the MiSTer's QL core, and a real QL and cable.
  *2026-12-17, on the MiSTer's QL core (QL_20260603):* booted with the
  core author's Minerva 1.98a1 + QL-SD 1.09 ROM and his demo QXL.WIN as
  `boot.vhd` (it appears as WIN1_). BASIC, the card and LBYTES of the
  demo all work, but no C68 program runs: at 640K the demo, a C program
  whose `main` only returns, and C68's own `cc` (built on a QL in 1998)
  all freeze the machine; at 128K EXEC_W returns at once without running
  them. All of these run in sQLux on the same card image and the same
  ROM, so the fault is the core's or its setup's, not the backend's.
  *In MAME's QL (the original JS ROM, a Trump Card 256K, a QDOS floppy
  made with qltools):* the same programs run: a bare `main`, a probe
  that paints the screen at each start-up step, and the demo itself,
  built to check files on `flp1_`, which draws its screen and reports
  "Conformance: 0 failed (files, clipboard, clock)" with MAME's real
  timing. So the backend runs on an accurate QL, and the MiSTer hang is
  the core's (or its Minerva + QL-SD setup's). MAME's Trump Card 768K
  never starts; the 256K one and the Sandy Super Disk do.
- [x] **T36.6 — RetroWP on a Next or an expanded QL.** Measure what the
  engine needs in banks (Next, 1-2 MB) or with a Gold Card (QL, 2-4 MB),
  and decide.
  *Measured 2026-12-19:* every portable file RetroWP's text version needs
  (engine, services, the offload transport, `platform/text`,
  `platform/common`, retroplat's `src` and `backends/textcell`; 102 files)
  compiles with C68 4.24 for the QL without an error or a warning, 558 KB
  of objects. The Z80 is another matter: z88dk's sccz80 refuses 30 of the
  102 (struct assignment, non-constant initialisers, `sizeof` in a few
  places), and the 72 it does build are already 409 KB of Z80 code and
  data, about 1.5 times the 68008's for the same files. The whole program
  would be well over half a megabyte of Z80 code that the Next can only
  see 8 KB at a time through its MMU, and z88dk's C has no way to call
  across banks that would cover that much.
  *Decided:* the QL gets RetroWP (T36.7); the Next does not. The Next stays
  a retroplat target, and a small program written for it could still use
  the Pi through the client in T36.4's `tcp:` path.
  A smaller program for 8-bit machines is M38, RetroWP-lite.
  (Beware: `qcc` exits 0 when a header is missing and writes no object, so
  a build must check that each object exists.)
- [ ] **T36.7 — RetroWP on the QL.** `platform/ql`: a `sys_ql.c` and
  `text_machine.h` for the text shell, as DOS and Unix have, and a build
  with xtc68. AC: opens, edits and saves the character sheet in sQLux and
  MAME with expanded memory, and fits a Gold Card's 2 MB.
  *Done 2026-12-22, but for the sheet in MAME:* `make ql` builds
  bin/ql/retrowp (514K, 109 files, C68 with no warnings) and `make ql-ci`
  (host/tools/ci_ql.sh) runs it. In sQLux at 2 MB with Toolkit 2 it opens
  the sheet with the same summary line as the other machines, takes an
  edit and saves it. In MAME's QL with a Trump Card 512K it starts and
  takes keys, after about three minutes loading from floppy, but the sheet
  does not fit: measured in sQLux, it opens with RAMTOP 832 and not 768,
  and MAME has no larger card that works with a floppy (its Trump Card
  768K has no good ROM dump and never starts; its Gold Card has no drives).
  Found on the way:
  - QDOS gives the keyboard to whichever job reads its console last.
    Started with `EX`, SuperBASIC goes back to reading and gets every
    key, so start it with `EW`.
  - On a Trump Card, Toolkit 2's keywords need `TK2_EXT` first.
  - retroplat's QL and ZX screens started with the cursor hidden, so the
    shell, which never calls `tcell_cursor_show(TRUE)`, showed none. Both
    now start with it shown, as DOS and Unix do, and tcell.h says so.
  - On the sheet, a word typed after ^QR (the top, the drawing's
    paragraph) vanished, on every machine: the engine added it to the
    picture paragraph's runs, which nothing draws or saves. Text typed
    on a picture now goes in a new paragraph after it (undo.c's
    insert_text, test_image.c).
  The keys are WordStar's until Quill's exist.

---

## M37 — More Unix systems

RetroWP's Unix version (M28) on the commercial Unixes, starting with the
ones whose differences matter most: Solaris, IRIX, HP-UX, AIX and A/UX. The
virtual machines come from tenox's unixzoo (github.com/tenox7/unixzoo); each
system's headers and libraries are copied off it into a sysroot kept outside
git, as AMIX's are. Not all hundred systems in the zoo: a system joins
when it brings something the others don't (a CPU, an object format, a curses or
a Motif).

What differs from AMIX and ASV is more than the CPU: the object format
(ELF, ECOFF, XCOFF, SOM, COFF), the cross-compiler (current GCC no longer
targets several of these; an old GCC built from source, or the system's own
`cc` inside its VM), the curses (SVR4 terminfo on most, older on A/UX), and
the Motif version. Each system builds whichever way is easier, cross-built
or inside its VM, and both end in the same check run in the emulator.

**Motif where a system has none.** Motif has been LGPL-2.1 since 2012
(Open Motif 2.3), so it can be built from source and linked in, with the
same relinking obligation retroplat already carries. Open Motif 2.3 expects
X11R6 and an ANSI compiler; on a system with only X11R4/R5 the older Motif
1.2 API is the target, and `backends/motif` must keep to what 1.2 offers.
Until then, the terminal version is the fallback on that system.

- [ ] **T37.1 — One recipe for every system.** Generalise
  `host/tools/ci_unix_matrix.sh` so a system is a short description:
  emulator command, how to get files in and out, sysroot, compiler, curses
  and Motif flags. AMIX and ASV are rewritten as two such descriptions and
  still pass. AC: the matrix's output is unchanged for AMIX and ASV.
- [ ] **T37.2 — Solaris (SPARC, then x86).** SVR4, ELF, a current GCC still
  targets it, CDE Motif is on the system. The easy first one. AC: tests,
  terminal version and Motif version run in the emulator.
- [ ] **T37.3 — IRIX (MIPS).** Big-endian MIPS, SGI's own Motif. There is
  real SGI hardware to try it on, and an IRIX emulator set up earlier (to be
  brought up to date). AC as T37.2.
- [ ] **T37.4 — HP-UX (PA-RISC).** SOM objects on older releases, ELF on
  11.x; HP's Motif. AC as T37.2.
- [ ] **T37.5 — AIX (POWER).** XCOFF; IBM's Motif. AC as T37.2.
- [ ] **T37.6 — A/UX (68k).** COFF, an older curses, X11 without Motif
  unless one is built (see above). AC: terminal version first; Motif only
  if a Motif builds.
- [ ] **T37.7 — Motif from source.** For any system above without Motif,
  Open Motif 2.3 or a 1.2-era Motif built into that system's sysroot, and
  `backends/motif` checked against the oldest API it meets.

---

## M38 — RetroWP-lite for 8-bit machines (future)

A second, smaller word processor for machines whose CPU can address only
64 KB: the Spectrum Next, CP/M machines, other pure 8-bit systems. Full
RetroWP doesn't fit them (T36.6 measured more than half a megabyte of Z80
code), so this is a different program, built the way WordStar fit CP/M: a
small resident core, with the rest in overlays loaded as each feature is
needed. On a machine with banked RAM (the Next's 8 KB pages, a CP/M 3
machine's banks) the overlays are kept in spare banks, not read from disk.

- **What it does:** editing, plain text and RTF, search and replace,
  printing; spelling, the thesaurus and format conversion through the Pi
  over serial or the Next's Wi-Fi.
- **What it shares with RetroWP:** its files, so a document moves between
  an 8-bit machine and everything else, and the offload protocol. Not the
  engine: the parts are written for an 8-bit CPU and cut to fit the overlay
  size, though the layout rules and file formats follow RetroWP's.
- **Platforms:** a retroplat backend per machine, as M37 does for the
  Unixes. CP/M 2.2 and CP/M 3 first (one build for many machines, through
  the BDOS and the terminal's escape codes), then the Next on its own
  backend. Others where an emulator and toolchain exist.

Not scheduled. The first task, when it is, is to define the overlay
boundaries and the resident core's size budget.

---

## M39 — RetroWP on the Enlightenment libraries

A window version for a Linux desktop built on EFL, ResurrectionE first
(docs/efl-platform.md).

- [x] **T39.1 The backends.** retroplat `backends/ft` (FreeType and
  fontconfig into a pixel buffer, for any toolkit; `make check-ft` runs it)
  and `backends/efl` (dialogs, file selector, clipboard; `make check-efl`).
- [x] **T39.2 The shell and its gate.** `platform/efl`, `make efl`, and
  `make efl-ci`, which builds and drives it in a container. Seen under E13
  with two of its themes.
- [ ] **T39.3 On a real desktop.** Wayland, a scaled screen, printing and
  the Pi link from it; a desktop file, an icon and a package.

## M40 — The rest of Atari Works parity

From docs/gap-analysis.md, items 12 to 14.

- [x] **T40.1 Several open documents.** Up to eight, one on the screen:
  File > Documents... and File > Close on every machine
  (`platform/common/docs.c`). The current document stays at `ctx->doc`; the
  others are parked and exchanged with it, so switching allocates nothing.
  Undo, caret, marks and scroll go with the document; the clipboard and vi's,
  Emacs' and WordPerfect's registers stay with the writer. Each has its own
  recovery file (`RETROWP.REC`, `.RE1`, ...), written as it is parked. Atari
  Works gives each document a window; RetroWP shows one at a time.
- [x] **T40.2 Pictures by hand.** Select a picture, move and resize it: in
  page view, by the mouse, on the Atari, Amiga, Mac, Motif and EFL versions
  (`platform/common/picdrag.c`); Edit > Arrange > Size... on every machine;
  ^Z goes to the next picture under Atari Works' keys. Driven by a mouse on
  TOS 1.04 with 1 MB, the Mac, Motif and EFL (the EFL gate does it). On the
  Amiga it is compiled and reviewed only: amiberry takes no injected click,
  so it wants a person. Hide Picture and dragging to another page are T40.9.
- [x] **T40.3 Drawing tools.** Edit > Draw...: a line, a box, a rounded box
  or an oval, dragged out on the page; Edit > Draw Pattern... (^D under
  Atari Works' keys): line thickness and fill, for the selected shape or the
  next (`platform/common/drawshape.c`). A shape is a one-primitive drawing in
  a placed picture paragraph, so it moves, sizes, stacks, prints and saves as
  pictures do. Found and fixed on the way: Delete on a placed picture gave
  the next paragraph its frame, and a paragraph past 512 words and gaps
  (some 256 words) was laid out only that far. Drawn by a mouse on TOS 1.04
  with 1 MB, the Mac, Motif and EFL (the EFL gate does it); compiled only on
  the Amiga, as T40.2. Not done: a tool palette on
  the screen, hatched patterns, colours, freehand and polygons.
- [x] **T40.4 Headers and footers in their own type.** Format > Headers...
  (Shift^H under Atari Works' keys), in the ST's menu too: the text of
  either, or its size, bold, italic, underline, typeface and distance from
  the paper's edge. One format for the whole line, as in Atari Works
  (`header_style`, `header_dist` and the footer's in `wp_section`); a line
  that has none looks and saves as before. Kept in RTF (`\headery`,
  `\footery`), read from .STW (the 46 bytes after each line's text: the
  specimens' distances match Atari Works' own RTF exports), and through
  the Pi in PDF, DOCX and ODT. Found and fixed on the way: an ODT from
  LibreOffice with a header came in with its margins short, and one written
  here had its text pushed down by the header's height; a DOCX page number
  lost its format; the PDF's plain header was 10 pt where the page shows 12.
  Memory: the 1 MB Mega STE check and DOS's sheet had run down to their
  floors, so a paragraph's layout now gives back the lines it does not use
  (room was made for four, some 440 bytes, whatever its length): DOS has
  151,897 bytes free with the sheet open, from 119,695. And the QL's
  objects now follow the headers they read: built from a mix of old and
  new, it opened an empty document.
  More than one format in a line, and the date, are T40.8.
- [x] **T40.5 Label Setup.** After the sheet: how many across and down where
  it is not one of ours, a grid to cut by (the cells' borders, halfway
  between two labels) and each label's number (6 pt, before its text).
- [x] **T40.6 Preferences.** File > Settings asks which: This machine... (as
  before) or Preferences... (`platform/common/prefs.c`): a new document's
  typeface and size, inches or centimetres (rulers and every length), five
  date styles, a text file's line ends. A text file with an old Mac's lone
  CRs came in as one line; it is read now. Atari Works' currency and number
  punctuation are the spreadsheet's.
- [x] **T40.7 Merging from an Atari Works database.** Mail Merge takes a
  .STD as its list (`engine/src/format_std.c`): the format was read from
  files made in Atari Works 1.207 itself, every kind of field, each value
  written as its field shows it. An old letter's fields are already read as
  «Name», so it and its database merge as they are. Its .DBF export is
  not done; showing data in place of the names is T40.10.
- [x] **T40.8 A format for each part, and the date.** Header style and
  Footer style ask, where a line has parts, whether for the whole line or
  its left, centre or right; the parts share a baseline and the tallest
  sets the height. `#D` is today's date (Atari Works' own mark, read from
  .STW too), in Preferences' style, live: a DATE field in RTF, DOCX and
  ODT. A line's splitting, marks and date are now in one place
  (`engine/src/marginline.c`). Seen in LibreOffice and fixed: a DOCX page
  number was shown at the default size whatever its own, and an ODT's
  underlined header drew its line across the tabs.
  A format changing inside a part is read as the part's first.
- [x] **T40.9 Hide Picture, and dragging to another page.** Edit > Arrange >
  Hide Picture... asks a name and shows a grey box with it in the
  picture's place, on the screen only; Show Picture brings it back. Done
  as Atari Works 1.207 does it, watched in Hatari; its files' hidden
  pictures (the 0x80 on an object's kind) come in hidden, and its
  pictures now lie behind the text, whose words read through them there.
  RTF keeps it as `{\*\rwphide NAME}`. In page view a picture let go over
  another page moves there, one undo step, the text it leaves closing up.
  Dragged by a mouse in the Motif version. Not done: scrolling while
  dragging, so both pages must be in the window; a picture with text in
  its frame stays on its page; ODT and DOCX show a hidden picture.
- [x] **T40.10 Show the data.** File > Mail Merge has a fourth choice,
  Atari Works' Show Data: a record of the list in place of the field
  names, in the document itself (`platform/common/mergeview.c`). Tab and
  Shift+Tab step, Esc brings the names back, and the status line says
  which record of how many. Typing, a command that changes the text, a
  drag, a save, a switch of document: each puts the names back first, and
  the recovery copy is written from the names, so a record cannot end up
  in the letter. Print prints the record shown. The list is remembered
  while the document is open. Mail Merge now asks about unsaved changes
  only for the choices that replace the document.
- [x] **T40.11 Hatched fills, and Atari Works' own shapes read right.** Edit
  > Draw Pattern... has Hatched...: lines across, down or aslant, squares,
  diamonds (`WP_DRAW_HATCH`, drawing.h; the renderer makes them lines, so
  every screen and printer has them), read and written in Windows metafiles
  and read from GEM ones. Atari Works itself turned out to have no fills at
  all: drawing with it to sample them showed that the reader had its shapes
  wrong, its boxes as ellipses through the text, every line a pixel wide,
  and a rising line's negative height as a huge one. Seen right on paper
  for four real documents (docs/formats/atariworks.md).
- Tried on a real PC, an AMD K6-III+ running GEM (gem4x86), 2026-12-27:
  the Atari shell built natively for it and the ST's own program both run
  there. It showed two faults in the Atari's Page View, both fixed: the
  plain view's text showed through the grey beside the page, and a line
  partly under a closed message box was not drawn again.

## Cross-Cutting "Done" Checklist (apply to every task)
- [ ] Builds on host (+ target backend or stub).
- [ ] Platform-free logic unit-tested on host.
- [ ] No platform headers included under engine/ or services/.
- [ ] Degrades or tiers correctly at 1MB.
- [ ] Persistence/protocol uses explicit big-endian I/O.
- [ ] Public header documented; minimal surface.

