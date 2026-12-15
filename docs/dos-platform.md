# DOS Platform Backend (M14)

> **Since M28 (T28.2) the shell is shared.** What this document calls
> `platform/dos/app_shell.c` is `platform/text/app_shell.c`, which Unix
> runs too; what stayed DOS's own -- the video mode, Ctrl+Break, the
> critical-error handler, LPT1, the `C:\` paths -- is
> `platform/dos/sys_dos.c` and `text_machine.h`. The screen, keys and
> mouse it reached with INT 10h/16h/33h are retroplat's text-cell seam
> (`backends/textcell/tcell.h`, implemented for DOS in
> `backends/dos/tcell_dos.c`), and `metrics_dos.c` and `dialog_dos.c`
> became `backends/textcell/metrics_tcell.c` and `dialog_tcell.c`. The
> behaviour described below is unchanged. docs/unix-platform.md has the
> Unix side.

`platform/dos` is RetroWP's fourth real `platform.h` backend, targeting
plain 16-bit real-mode DOS text mode (no VGA graphics mode assumed) --
architecturally the most different target yet: a fixed 80x25
character-cell screen, no window manager, no proportional fonts, and no
OS-level clipboard. This document covers the toolchain, the DOSBox CI
mechanism, and the honest gotchas hit standing both up -- written
incrementally per phase, matching `docs/mac-platform.md`'s/
`docs/amiga-platform.md`'s own convention.

## Toolchain

[Open Watcom v2](https://github.com/open-watcom/open-watcom-v2) is the
real, actively-maintained fork of the classic Watcom C compiler,
cross-compiling directly from Linux to genuine 16-bit real-mode DOS
`.EXE`/`.COM` files (`-bt=dos`) -- the same "modern cross-compiler, real
vintage target" shape `m68k-amigaos-gcc`/Retro68's `m68k-apple-macos-gcc`
already established, not a resurrection of the actual historical Watcom/
Turbo C binaries CLAUDE.md names only as *style* precedent. Installed via
the AUR `openwatcom-v2` package (a binary distribution, actively
maintained) into a user-local prefix, `$HOME/opt/watcom` -- extracted
directly from the built package rather than `pacman -U`'d system-wide,
since that needs no root/sudo step and matches `AMIGA_TOOLROOT`'s own
user-local-prefix convention more closely than a system package would.

Unlike gcc-family cross-compilers, Watcom's compile (`wcc`) and link
(`wcl`) are separate tools with their own flag dialect: `-bt=dos` (target
OS), `-za -zastd=c89` (strict ISO C89), `-we -wx` (warnings as errors, at
max level), `-0` (8086 baseline, matching this project's widest-
compatibility ethos). `wcl` additionally needs the `WATCOM` environment
variable set and `wlink` on `PATH` to locate its own runtime libraries at
link time -- confirmed directly (a clean-environment link fails with
"cannot open clibs.lib" otherwise), not assumed.

**Memory model is `-mm` (medium: far/multi-segment code, near/single-
segment data), not `-ms` (small)** -- found directly, not assumed: linking
the full engine (every format importer/exporter, all five keybinding
schemes) under `-ms` overflowed the small model's one 64KB code segment
by ~16KB at the very first real link attempt. Medium model's per-function
far calls solve that; the document model's own data isn't yet large
enough to need far data pointers too (`-ml`, large model -- a real
escalation this project would rather avoid unless something concrete
forces it).

## DOSBox CI mechanism

`dosbox`, `dosbox-x`, and `dosbox-staging` are all real, current, and
already installed. Automation turned out to be **simpler** than Hatari's/
amiberry's/BasiliskII's own bespoke CI work, because DOSBox's own CLI
already provides everything needed as documented, built-in flags:

- `--exit`: terminates the DOSBox process cleanly once its `-c` commands
  finish -- no fixed sleep-then-kill, no Native-Features-style exit trap.
- Directory mounting (the `MOUNT C "<path>"` command, or the bare `PATH`
  argument): a **live passthrough** to a real host directory, not a
  copied disk image -- a DOS program's own file write lands on the real
  host filesystem in real time, with no bespoke shared-folder-emulation
  setup needed at all.
- `--noprimaryconf --nolocalconf`: bypasses the user's own personal
  DOSBox config (`~/.config/dosbox/dosbox-staging.conf`, `~/.dosbox`,
  `~/dosbox.d` -- a real, personal setup found on this machine, off-
  limits for CI the same way the Mac/Amiga milestones' own personal
  emulator setups were) entirely, a hard guarantee rather than just a
  careful-paths convention.

`host/tools/dos_ci_lib.sh`'s `run_dos_smoke_once` boots `bin/dos/
SMOKE.EXE` under DOSBox (Xvfb-backed, matching every prior backend's
headless-display precedent) with a fresh scratch directory mounted as
`C:`, and reads pass/fail from a plain log-file convention (mirroring
`amiga_smoke.c`'s own `report()`-to-a-file pattern) rather than an
emulator exit-code trap -- `host/tools/ci_dos.sh` is the resulting real,
passing CI entrypoint.

## Architecture fit

`platform/host/metrics_host.c`'s fake-monospace stub, not any of the
three real GUI backends' own proportional-font metrics, is the closest
existing structural precedent for `metrics_dos.c`: plain BIOS text mode
has exactly one fixed ROM character cell, no real size/style variation.
`plat_dialog_choice`'s own doc comment in `engine/include/platform.h`
already named "a numbered text prompt on DOS" as the anticipated shape
for this target, predating this milestone.

## Phase 1: video mode, direct video-memory rendering, keyboard event loop

`platform/dos/app_shell.c` sets 80x25 text mode (`INT 10h` AH=00h),
writes directly to `B800:0000` video memory (the standard, expected DOS
text-mode technique -- BIOS teletype output is character-by-character
slow, never how a real vintage word processor would draw a full screen),
and reads keys via `INT 16h` -- all through Watcom's `<i86.h>`
(`int86`/`union REGS`/`MK_FP`), not inline assembly. No engine/platform.h
linkage yet at this phase; deliberately as raw and minimal as Phase 0's
own smoke test.

### Verified

A new headless-DOSBox keystroke-injection technique was found this
phase (`xdotool key --window <id>` + `import -window <id>` for
screenshots -- no window manager needed under bare Xvfb; `xdotool
windowactivate` fails there but is harmless to ignore since the window is
already the only one, and key delivery works regardless). Confirmed on
real captured screens: printable-character echo, Enter (new line),
Backspace (erase), and Escape (clean exit -- screen clears, control
returns to the DOS prompt).

## Phase 2: fixed-cell metrics, direct video-memory drawing, file/clipboard/timer

`metrics_dos.c` uses a real, historically-grounded monospace convention
-- 10 characters per inch, 6 lines per inch (144/240 twips per cell), not
an arbitrary ratio -- and deliberately ignores a font's requested
`size_twips` for measurement/rendering (plain BIOS text mode has exactly
one fixed ROM cell; a documented gap, not silent). `draw_dos.c` writes
straight to `B800:0000`, with a real nearest-color match across the 16
standard CGA/EGA/VGA colors (genuinely more than the monochrome ST/Mac
backends can do), and BOLD maps to the intensity attribute bit (the
standard DOS-text-mode convention) -- italic/underline have no real
visual representation in this mode and are an honest, documented gap.

`file_dos.c`/`clipboard_dos.c`/`timer_dos.c` turned out to be a **hard
prerequisite for Phase 2 itself**, not deferred work: every backend
links its whole `ENGINE_OBJ` as one indivisible unit, so simply calling
`wp_paragraph_relayout` pulls in the entire engine, including
`offload_client.c`'s references to `plat_transport_*` -- meaning transport
(`transport_dos.c`) also had to exist, at least as a stub, before
anything could link at all. `file_dos.c` is a near-verbatim port of
`platform/atari/file_atari.c` (both just wrap the cross-compiler's own
standard libc `fopen`/`fread`/`fwrite`/`fseek`/`ftell`/`remove`).
`clipboard_dos.c` mirrors `platform/host/clipboard_host.c`'s own in-
process-buffer shape exactly -- DOS is single-tasking with no OS-level
clipboard service to integrate with, but `platform.h`'s clipboard
interface never mandates cross-app sharing, only persistent storage
during a session, so this is a fully conformant implementation, not a
shortfall. `timer_dos.c` mirrors `platform/atari/timer_atari.c`'s own
libc `clock()` use exactly.

### Three real bugs found and fixed

1. **Small memory model overflow** (see Toolchain above) -- switched
   `-ms` to `-mm`.
2. **A silent stack overflow**, found directly, not by inspection:
   `wp_paragraph_relayout`'s own 512-entry `token_t` stack array
   (`engine/src/linebreak.c`) overflowed Open Watcom's default DOS
   stack, crashing the guest partway through the very first relayout
   call with no error message at all (DOSBox itself exited cleanly,
   `--exit`'s own contract, giving no hint anything had gone wrong).
   Root-caused by adding incremental progress markers to a debug log
   file and bisecting exactly which call never returned. Fixed with a
   real, larger linked stack (`wcl -k32768`), not by shrinking the
   engine's own token buffer -- this is exactly the kind of host-only
   assumption (a modern `ulimit -s` most systems set generously) this
   project's cross-compile discipline exists to catch.
   The token buffer has since moved to the heap (for the Amiga's 4 KB
   stack), and the stack is 16 KB from 2026-12-01: see "The stack is
   16 KB" below.
3. **`plat_window_create` clearing the screen it was called on top of**:
   found during Phase 2's own visual verification (a title bar drawn at
   startup disappeared once `render_fixture_paragraph`'s own
   `plat_window_create` call ran). Root cause: BIOS `INT 10h`'s video-
   mode-set service always blanks the display as a side effect, even
   when re-requesting the mode already active -- `plat_window_create`
   was redundantly re-invoking it. Fixed by never setting video mode in
   `plat_window_create` at all; that responsibility belongs solely to
   `app_shell.c`'s own one-time startup sequence.

### Verified

`wp_dos_layout_selfcheck` (mirroring the other three backends' own
selfchecks) asserts **exact** hand-computed line widths, not just
bounds -- possible here, unlike on real GDOS/diskfont/QuickDraw fonts,
precisely because DOS's cell is exactly fixed. `wp_dos_file_clipboard_
selfcheck` (mirroring `wp_atari_file_clipboard_selfcheck`'s exact shape)
proves a real file and clipboard round trip. Both pass on real DOSBox via
`ci_dos.sh`. `render_fixture_paragraph` was additionally verified via a
real captured screenshot: a fixture paragraph, laid out by the real
engine, wraps and renders correctly at a real column width through the
actual `plat_draw_text` seam -- not just `wp_dos_layout_selfcheck`'s own
pass/fail claim.

## Phase 4: serial transport (INT 14h)

`transport_dos.c` implements the offload transport seam over BIOS `INT
14h`'s classic serial services (`AH=00h` init, `01h` send, `02h`
receive, `03h` get status), mirroring `transport_atari.c`'s role and
`"serial:<device>:<baud>"` endpoint convention exactly (`<device>` here
is the BIOS COM port number, 0-3 for COM1-4 -- real PC hardware can have
several, unlike the ST's single fixed AUX port). Zero changes to
`offload/transport`, `offload_client.c`, or `offload.h` -- the same
drop-in-Nth-implementation property every prior backend already proved.

### A real, confirmed DOSBox limitation, not a bug in this code

DOSBox's default `serial1=dummy` device (confirmed via `config
-writeconf`, not assumed) is meant to behave as a real, if disconnected,
UART -- and its `AH=03h` status poll does: it correctly reports
"transmit holding register empty, ready to send" (`0x60`) immediately
after init. But `AH=01h` (send) unconditionally returns `AH=0x80`
(timeout) regardless of that ready status, for every byte, every time.

Reproduced and isolated with a minimal, from-scratch raw `INT 14h`
program with no dependency on this backend's own code at all (just
`init` -> loop of `send` calls), ruling out any subtlety in
`transport_dos.c`'s own polling logic. Two further hypotheses were
tested and both ruled out directly: CPU-speed-dependent BIOS retry-loop
miscalibration (a real, known class of DOSBox/BIOS timing issue) --
tested at `cpu_cycles=330` (era-appropriate speed), same failure; and a
missing modem-control handshake (DTR/RTS/OUT2 never raised, since base
`INT 14h` has no dedicated call for it) -- tested via a direct Modem
Control Register write (`outp(0x3FC, 0x0B)` for COM1), same failure
regardless. `serial1=nullmodem` was also tried as an alternative backend,
but its own TCP-server-socket startup blocks waiting for a peer to
connect, adding real complexity without yet proving the underlying send
path works either.

This is a real limitation of DOSBox's own BIOS-level serial emulation for
its `dummy` device specifically -- not a bug in `transport_dos.c`'s use
of `int86`, not a fixable timing or handshake issue on this side. The
same category of finding as Mac's own BasiliskII serial-read-hang gap
(`docs/mac-platform.md`'s Phase 4): a genuine emulator limitation,
honestly documented rather than silently worked around or hidden behind
a weakened implementation.

Because of this, `wp_dos_transport_selfcheck` (mirroring
`wp_amiga_transport_selfcheck`'s shape) still calls `plat_transport_
write` for real (proving it returns a well-defined status without
hanging or crashing) but does not assert `WP_OK` from it. What it does
assert as hard requirements, all fully verifiable in this environment:
open succeeds; a subsequent read correctly times out (nothing is
attached to echo a response) within the deadline logic's own generous
bounds; and -- with no live gateway attached -- `offload_init` fails
within its documented budget (`CONNECT_TIMEOUT_MS` + `HANDSHAKE_TIMEOUT_
MS`, `engine/src/offload_client.c`) and `offload_available`/
`offload_shutdown` behave correctly.

### Verified

`wp_dos_transport_selfcheck()` passes reliably via `ci_dos.sh`
(`transport: PASS`). `make dos-engine-check`, `make test` (376/376), and
the Atari/Amiga/Mac engine-checks all stay green throughout.

## Phase 5: `platform/common` retrofit -- keys, actions, status, help

`app_shell.c`'s Phase 1 raw keyboard-echo loop is replaced with the real
thing: BIOS `INT 16h` scan+ASCII+shift-state translated to a portable
`wp_key_event` (`dos_translate_key`) and fed through `platform/common/
keymap.c`'s dispatch -- the same vi-mode/WordStar/Emacs/WordPerfect/MS
Word schemes every other backend already uses, zero scheme-side
changes. Real PC scan codes (set 1) turned out nearly identical to the
ST's own IKBD table `atari_translate_key` already uses -- not a
coincidence: the ST's scan codes were themselves modeled on the PC's.
`dialog_dos.c` implements `plat_dialog_message`/`plat_dialog_choice` as
a modal, one-line prompt on the bottom screen row -- the "numbered text
prompt on DOS" shape `engine/include/platform.h`'s own doc comment
already anticipated, predating this milestone. File Open/Save use their
own free-text filename prompt (`prompt_for_filename`), since
`plat_dialog_choice` explicitly has no free-text variant, matching how
every other backend's own file picker is entirely backend-supplied
too. The document body paint loop was built on the real `wp_line_next_
fragment`/`wp_justify_space_extra_twips` fragment walk from day one
(T13.2's own shared primitive), not the older whole-line-buffer
approach the other three backends each had to later fix -- column
advances are a plain byte count rather than a `plat_measure_text` call,
correct specifically because DOS's font is genuinely, always monospace.

### A real bug found and fixed: text you typed never appeared

The single most significant bug found this phase. Typing a character
correctly reached the document model (`wp_edit_insert_text`, a real
byte-level edit via vi-mode's own Insert handling) but never appeared
on screen. Root cause, confirmed by direct code search across
`engine/src/vimode.c`, `engine/src/edit.c`, and `platform/common/
keymap.c`: **nothing in the shared engine or keymap dispatch path ever
calls `wp_paragraph_relayout` after an edit** -- only a whole-document
replace (Cut/Paste, File Open) does, via `replace_document`'s own
`relayout_document` call. `platform/atari/app_shell.c`'s own
`paint_document` has the identical shape: it walks `para->layout`
directly with no relayout call of its own anywhere in the per-keystroke
path either. This was found here because Phase 5 was the first time
this project screenshot-verified live, interactive typing end-to-end
rather than just a preloaded fixture -- it is plausibly a **latent gap
on Atari/Amiga/Mac too**, not something specific to DOS, simply never
caught there because their own interactive verification never happened
to type new characters into an already-loaded document and check the
result on a real screen. Recorded here as a real, honest finding for
whoever next touches those backends' own editing loops, not silently
assumed to be DOS-only.

Fixed for DOS by relayouting the whole document once before every
paint (`redraw_screen`, right before `paint_document_body`) -- not the
cheapest fix (`wp_document_paginate`'s own `layout_dirty` check would
redo only the actually-edited paragraph), but correct, and the sample
document is short enough that the cost isn't observable.

### Another real bug found and fixed: invisible status-line text

`wp_statusline_paint` calls `plat_draw_text` with black (0,0,0) text
over its own just-painted light-gray background fill. `plat_draw_text`
was unconditionally forcing a **black background** on every cell it
touched (`attr = fg & 0x0F`, background nibble always 0) -- fine for
document-body text (always drawn on an already-black cell), but it
silently overwrote the status bar's own light-gray fill with solid
black-on-black, making the mode text completely invisible. There is no
equivalent failure mode on a real bitmap display (Atari/Amiga/Mac just
draw glyph strokes over whatever pixels were already there), but a DOS
text-mode cell has no such thing as drawing "just the foreground" --
the whole cell's attribute byte is replaced on every write. Fixed by
reading back each cell's *existing* attribute byte first
(`dos_get_cell_attr`) and preserving its background nibble, only ever
replacing the foreground.

### Verified

Interactively confirmed on real captured DOSBox screenshots, not just
`wp_dos_*_selfcheck`'s own pass/fail: real vi-mode Insert-mode typing
appears correctly and the status line correctly switches `NORMAL` <->
`INSERT`; the help pager shows real compiled-in content, real link
navigation (`j`/`k`/Enter/Backspace), and a working hint bar; Ctrl+Q
cleanly quits back to the DOS prompt. Three new selfchecks pass via
`ci_dos.sh`: `wp_dos_key_translate_selfcheck` (scan-code table against
real PC scan-code-set-1 values, mirroring `wp_amiga_key_translate_
selfcheck`), `wp_dos_config_selfcheck` (real file round trip, all five
`keymap=` values, mirroring `wp_atari_config_selfcheck`), and
`wp_dos_help_selfcheck` (real compiled-in help content + real wrapping,
mirroring `wp_atari_help_selfcheck`). `make test` (376/376) and the
Atari/Amiga/Mac engine-checks all stay green throughout.

## Phase 6: CI matrix + docs + milestone closeout

`host/tools/ci_dos_matrix.sh` mirrors `ci_atari_matrix.sh`'s/
`ci_amiga_matrix.sh`'s/`ci_mac_matrix.sh`'s own shape: build `SMOKE.EXE`
once, then boot it under every DOSBox `--machine` profile in a curated
list, printing a per-profile PASS/FAIL line.

### A real, confirmed exclusion: Hercules

The M14 plan's own original scope named "hercules/cga/ega/svga" as the
matrix. Hercules was tried first and produces a **solid black screen**
on real `RETROWP.EXE` (not just SMOKE.EXE's own selfchecks) -- confirmed
directly via a headless-DOSBox screenshot, not assumed. DOSBox's own log
explains why: `--machine hercules` reports "Hercules 640x350 monochrome
text mode 07h", not the 80x25 16-colour mode 03h this backend's
`set_text_mode()` requests via `INT 10h AH=00h AL=03h`. Real Hercules
adapters never supported color text mode 03h at all -- only mode 7 (MDA-
compatible monochrome text, matching real historical Hercules hardware)
and their own bundled graphics mode -- and mode 7's own video memory
lives at segment **B000**, not the B800 segment `draw_dos.c` hardcodes.
This is a genuine, structural CGA/EGA/VGA-vs-MDA/Hercules incompatibility,
not a bug in this code: the Architecture-fit section above already named
MDA/Hercules mono-at-B000 as a real, documented, not-required-for-v1
alternate before this phase ever ran, so this confirms a known, already-
scoped-out gap rather than surprising one. Same category of finding as
Amiga's own Kickstart 3.0 exclusion (`docs/amiga-platform.md`) and
Atari's TOS 1.00 exclusion (`docs/atari-platform.md`): a real structural
incompatibility, honestly excluded with a documented reason, not silently
dropped from the list.

`cga`/`ega`/`svga_s3` are the three real DOSBox machine profiles that
share mode 03h's color/B800 model this backend actually implements --
confirmed via real screenshots of `RETROWP.EXE` under all three (correct
title bar, word-wrapped sample document text, and status line, not just
`ci_dos_matrix.sh`'s own selfcheck pass/fail) before the matrix script
was written.

### Verified

`sh host/tools/ci_dos_matrix.sh`: `DOS MACHINE MATRIX: 3 passed, 0
failed` (cga, ega, svga_s3). Full regression sweep, all green: `make
test` (376/376); `ci_atari_matrix.sh` (6/6 TOS images); `ci_amiga_matrix.sh`
(3/3 Kickstart ROMs); `ci_mac_matrix.sh` (2/2 Mac ROMs). `git diff --stat
-- engine/ services/` shows exactly one file, `engine/include/layout.h`
-- pre-existing, unrelated T13.2 (M13a) work already on disk before this
milestone began (the shared `wp_line_next_fragment`/
`wp_justify_space_extra_twips` primitives DOS's own Phase 5 paint loop
reuses, not introduced by it); confirmed via `git log` that this hunk
predates M14 entirely. No `engine/`/`services/` file was touched by any
DOS phase.

## Status

**Proven, Phases 0-6, M14 complete**: the Open Watcom + DOSBox +
headless-Xvfb pipeline builds and runs real 16-bit DOS code; the whole
portable engine links and runs correctly against a genuinely fixed-cell,
monospace-only, no-clipboard-service target; file, clipboard, timer, and
(with the one documented DOSBox-side limitation above) serial transport
all work; the shared keymap/action/status/help retrofit is real,
interactively verified, and found two real bugs along the way (one of
them plausibly shared with the other three backends); the machine-type
matrix passes across every color-text DOSBox profile this backend
targets, with Hercules's real, structural incompatibility confirmed and
honestly excluded rather than silently skipped. `engine/`/`services/`
remain untouched by this milestone, the same portability proof M9/M12
each gave for Amiga/Mac.

## Real-app CI gate, and the empty-page defect it found (T169, T171)

`ci_dos_matrix.sh` booted `SMOKE.EXE` and nothing else. That binary
links the same engine but never enters text mode, never paints a screen
and never reads a key, so an app completely broken for a user passed
3/3. `run_dos_app_once` (`host/tools/dos_ci_lib.sh`) now boots the real
`RETROWP.EXE` against every machine profile, asserting the same three
signals the Atari gate documents in full (startup marker, event count
advancing under injected keystrokes, painted-fragment count nonzero).

Two DOS-specific notes:

- The gate cannot use `--exit` the way `run_dos_smoke_once` does: the
  real app never returns, so DOSBox is backgrounded and killed once the
  signals are read.
- The mounted `C:` is a live host-directory passthrough, so both markers
  are read straight off the host with no shared-folder setup -- the same
  property that made `DOS_CI.OUT` work for the smoke gate.

### What it found immediately: the document body is never painted

On its first real run the gate went red on **all three** machine
profiles (`cga`, `ega`, `svga_s3`) with:

    startup sentinel: present
    still responsive: yes
    painted text fragments: 0
    rendered document: NO -- app came up but painted an EMPTY page

The app draws its title bar and its `NORMAL` status line and responds to
every keystroke, but the document body is blank. `docs/screenshots/
dos.png`, this project's own committed reference shot, shows the sample
paragraph rendering correctly -- so this is a regression from a state
that once worked, not a limitation.

Confirmed **on pristine HEAD** (`git checkout HEAD -- platform/dos/
app_shell.c`, rebuilt, booted), with no CI trigger file present so the
gate's own hook is inert, and with no keystrokes injected. It is not an
artifact of the new gate and not a screenshot-timing artifact.

Temporary paint-loop counters reported through the marker file gave:

    para=1  line=0  draw=0  fontfail=0  paratotal=1  width=11520

The whole document has exactly **one** paragraph (every other backend's
sample has several), that paragraph has a layout object with **zero**
lines, and the paint loop itself is healthy -- it is reached, opens
fonts without failure, and simply has nothing to walk. The column width
is correct at 80 x 144 twips. So the fault is upstream of painting, in
document construction or relayout. Tracked as its own task; note that
`relayout_document` is called as `relayout_document(g_content_width_
twips)`, passing the same global it then assigns, so its `width_changed`
test is always false and it relies entirely on `layout == NULL` or
`layout_dirty` -- a paragraph with a non-NULL but empty layout and a
clear dirty flag would be skipped forever, which matches `line=0`.

The smoke half of every profile still passes. That is exactly the point:
`SMOKE.EXE` cannot see any of this.

## Memory model escalated to `-ml` (large) — and why (T171)

The DOS build's memory model has moved once per real, measured failure,
never for headroom:

| model | why it was abandoned |
|---|---|
| `-ms` small | the full engine overflowed the single 64KB **code** segment by ~16KB at the very first real link |
| `-mm` medium | far code fixed that, and it held until the **data** side ran out too — see below |
| `-ml` large | far, multi-segment data; the heap draws on conventional memory |

### What forced the move to large

Medium model keeps all static data, the heap and the stack inside one
64KB `DGROUP`. Once `RETROWP.EXE` also carried the generated help
document, measurement on a real DOSBox boot showed only **8192 bytes**
of heap obtainable — while `engine/src/linebreak.c`'s token buffer asks
for **512 x ~28 = ~14KB** in a single block.

That buffer used to live on the stack. It moved to the heap when the
Amiga's 4096-byte stack forced it there (T151). So a fix for one
backend became a regression on another: every `wp_paragraph_relayout`
call returned `WP_NOMEM`, every paragraph laid out to **zero lines**,
and the app painted a blank page while looking perfectly healthy in
every other respect -- window chrome drawn, keystrokes handled, no
crash, no error.

Measured before and after the switch, through the CI marker file:

```
-mm : biggestfree=8192   relayout rc=2 (WP_NOMEM)  lines=0  painted=0
-ml : biggestfree=32768  relayout rc=0 (WP_OK)     lines=4  painted=42
```

The fix is a build-flag change and nothing else -- `platform/dos/
app_shell.c` is byte-identical across it. That is only possible because
the engine makes no pointer-size assumptions, which is a standing
`CLAUDE.md` rule rather than luck; large model makes every data pointer
far, and nothing in the portable code noticed.

### The lesson worth keeping

**A per-backend resource fix can be a cross-backend regression, and the
two constraints here are in direct opposition:** the Amiga cannot afford
14KB on the *stack*, and DOS medium model could not afford 14KB on the
*heap*. Nothing in the host test suite could see either one -- both are
properties of a real target's memory layout, not of the logic.

What caught it was T169's app gate booting the real `RETROWP.EXE` and
asserting a nonzero painted-fragment count. `SMOKE.EXE` passed
throughout, on all three machine profiles, because it never lays out a
document for display. A gate that only proves the binary starts would
have shipped this.

## Printing from the MiSTer ao486 (2026-11-07)

RetroWP on the MiSTer ao486 core, booted from MS-DOS 7 with RETROWP.EXE on
a floppy image, printed through the gateway with both Ctrl+P and Shift+F7.
What it took, in the order it was found:

- **Ctrl+P never reached RetroWP.** The event loop polled with Watcom's
  kbhit(), which is DOS INT 21h AH=0Bh, and on that call MS-DOS takes its
  own control keys out of the buffer: Ctrl+P toggled DOS's printer echo,
  and the echo into an empty LPT1 froze the program. DOSBox's DOS
  implements none of this, so no gate could see it. The loop asks the
  BIOS now (INT 16h AH=01h), BREAK is off while RetroWP runs (restored at
  exit, so a Ctrl+C -- Copy -- cannot stop the program mid-document), and
  Shift+F7, WordPerfect's Print, is Print too.
- **"Abort, Retry, Fail?" (M20 T20.5).** With no handler of its own a
  program gets DOS's critical-error prompt across its screen, and Abort
  ends it with the document unsaved. RetroWP's INT 24h handler (Watcom's
  `_harderr`) answers Fail -- Ignore before DOS 3.1, which has no Fail --
  so the open or save simply fails, and once the action has unwound the
  main loop says what happened ("Drive A: is not ready."). INT 23h is an
  IRET, so Ctrl+C or Ctrl+Break during console I/O cannot end the
  program either. DOS restores both vectors from the PSP at exit.
  DOSBox's DOS never raises INT 24h, so no gate exercises the handler;
  it was tried by hand on a MiSTer ao486 core under MS-DOS 7.1.
- **A printer port with no printer.** RetroWP asks INT 17h first (see
  `dos_printer_ready`) and says the printer is not ready.
- **The serial line.** The transport used to be BIOS INT 14h, whose send
  waits for the modem's DSR and CTS before transmitting -- the IBM BIOS's
  definition -- and stops at 9600 baud. It drives the 16550 directly now
  (retroplat's transport_dos.c), as DOS communication programs do.
- **The core's UART mode.** ao486 sends its MPU-401 out on the MiSTer's
  UART instead of COM1 when its UART mode is MIDI or above (ao486.sv:
  `UART_TXD = ~hps_mpu ? uart1_tx : mpu_tx`), so COM1 is simply not
  connected; the mode has to be None for the test (the user's was MIDI,
  restored afterwards). The relay was `host/tools/mister/pace_relay.py
  9600 0`.
- MGL mounts do not take on that core release; the drives were set in
  config/ao486sys.cfg (1024-byte slots: floppy A, B, IDE 0-0, 0-1). A data
  floppy must not carry the 55AA boot signature, or the BIOS boots it
  ahead of the hard disk and stops.

The Phase 4 section above describes the INT 14h transport as it was.

## Opening a file from the command line; code page 437 (M16)

`RETROWP SHEET.RTF` opens SHEET.RTF at start-up in place of the sample
(`main` hands `argv[1]` to `app_shell_set_start_file`), the way a DOS
program is given its file; the Amiga takes the same from its Shell.

The backend's `plat_utf8_to_native` and `plat_native_to_utf8` used to
pass plain ASCII and turn everything else into `?`, so an accented
letter showed as `?` on screen. They now map code page 437's whole upper
half both ways -- the PC's accented letters, box-drawing characters and
symbols -- which is also what draws paragraph borders here: `│ ─ ┌ ┐ └ ┘`,
their doubles, and full blocks for thick (docs/layout.md). Shading is a
blue background, since a grey one would hide the screen's light grey
text. Alt+R opens Format > Borders, since its button does not fit the
button bar's eighty columns.

## One block is at most 64 KB, and now says so (T16.5)

Open Watcom's `size_t` is 16 bits in every 16-bit model, the large one
included: the heap is big, but one block is at most 64 KB. retroplat's
`mem_alloc` cast its `u32` size to `size_t`, so a bigger request was cut
to its low 16 bits and came back as a small block that the caller then
overran -- opening a 119 KB RTF "worked", showed its heading and
corrupted memory behind it. `mem_alloc`/`mem_realloc` now refuse
anything over 65520 bytes (NULL, as a full heap would), and the same
file is refused with "Not enough memory to open that file". A file is
read whole to be opened, so DOS opens files of up to about 64 KB, as in
practice it always could.

## Growing a block needs both blocks at once (2026-12-01)

The help self-check failed on all three machines once the help text passed
25 KB (the Multilingual Support page). The help document's string pool grew
by `realloc`, 24,907 bytes to 37,360, and the far heap refused it, though 93
KB were free with a 64 KB block among them: a realloc that cannot grow in
place needs the old block and the new one at the same time, and between the
pool and the help nodes' line arrays no hole was big enough. The pool is now
reserved once at the source's length (`wp_strpool_reserve`), which the text
can never pass, and the realloc never happens. Anything built to a size known
in advance should be reserved the same way on DOS; doubling growth is what
fragments a 16-bit heap.

For the same reason DOS keeps no picture sink: a file's pictures are
dropped on opening (a picture's bytes are held while it is read), and
Insert Image sends bitmaps to the gateway rather than reading them here.
Drawings and SVG it takes like every other machine. Saving reads
gateway pictures back from their cache files (imgcache.h), so they now
survive a save.

## Greek on the screen: code page 737 (M24 T24.4)

Code page 437 has fourteen Greek letters, drawn for mathematics, and not
the alphabet. A Greek DOS machine showed Greek with its own code page,
737, in the adapter's font; RetroWP does the same, and only while there
is Greek to show. Every full repaint (`redraw_screen`) is a frame: the
backend notes each character 437 lacks and 737 has, and at the frame's
end loads 737 into the font when it was needed, or 437 again when it was
not, and the screen is painted once more in it (retroplat's
`backends/dos/draw_dos.c`, "The screen's code page"). Opening Help over
a Greek document goes back to 437 and leaving it comes back to 737.

737 keeps 437's box drawing and symbols where they were, so the menu bar,
borders and frames are untouched; while it is loaded, 437's accented
Latin letters draw as their plain letters (café shows as cafe). The font
is built from the ROM's own 437 font -- a Greek capital the shape of a
Latin one is that letter, the Greek letters 437 has are themselves --
and retroplat's own drawings for the rest, then loaded with INT 10h
AX=1100h, which leaves the mode and the screen alone. VGA (8x16 cells)
and EGA (8x14) can load a font; CGA, MDA and Hercules have theirs in ROM,
and show `?` for the Greek letters 437 lacks. `plat_utf8_to_native` and
`plat_native_to_utf8` stay 437: they are what files and the printer get.

Cyrillic is code page 866 the same way (M26 T26.2): retroplat's
`tools/dos_cyrillic_glyphs.txt`, a second `PAGES` entry. Only one page is
loaded at a time, so a frame counts what each page would show and loads
the one with the most; with Greek and Cyrillic both on the screen the
smaller part draws as plain letters or `?`. EGA's 8x14 cells are made from
the 8x16 drawings by dropping a row in the lowercase and descender zones;
the row dropped is one the rows either side still cover, never a crossbar
(є's was lost until 2026-12-01). DOSBox stretches EGA's 350 lines to its
window, which makes rows vanish on the screenshot that are there on the
screen: judge EGA lettering from a 640x350 capture
(`-set "render aspect=false" -set "sdl output=surface"`).

The document painter used to move one cell for every byte of a word,
which was right while every character was one byte; an accented Latin
letter is two bytes of UTF-8, and every word after one stood a cell too
far right ("cafe  uber"). It now moves a cell a character.

## The stack is 16 KB (2026-12-01)

The character sheet stopped opening on DOS ("Out of memory: part of the
document can't be shown") when Cyrillic made the program 10.8 KB bigger:
the line breaker's 15,360-byte token buffer was refused with DOS's
largest free block at 6.9 KB. RETROWP.EXE is about 550 KB of a 640 KB
machine, and every byte of program or data is a byte the document cannot
have.

The stack had been 32 KB (`wcl -k32768`) since the token buffer lived on
it. It moved to the heap long ago, so the stack was measured: painted
with a pattern at start-up and the high-water mark read back. Opening and
laying out a two-column Cyrillic document, paging Help, the choice box
and typing used 2,600 bytes; opening the character sheet 1,606. The
Amiga runs the same engine in a 4 KB stack. So the link is now
`-k16384` for RETROWP.EXE and SMOKE.EXE alike (the matrix should test
the stack that ships): six times the most measured, and 16 KB back for
the heap, which opens the character sheet again.

It happened again on 2026-12-12, for 528 bytes: retroplat's X11 work
(7d26a60) grew RETROWP.EXE and the sheet would not open. Taking more
stack back would only have moved the edge, so the buffer itself shrank:
`engine/src/linebreak.c` now asks for one token per byte of the
paragraph, up to the 512 it always allowed, since a token is at least
one byte. A table cell's few words cost a few hundred bytes, not 15 KB,
and the largest block DOS must find for an ordinary paragraph is the
paragraph's own size. That is the shape of the rule on DOS: ask for
what the data needs, never for the ceiling.

It happened a third time on 2026-12-13, when the style sheets (M30
T30.2) added about 6 KB. This time the room came from the manual: the
30 KB of Help text the program carried is now `RETROWP.HLP`, shipped
beside `RETROWP.EXE` and read only while Help is open
(`TEXT_SYS_HELP_FILE` in `platform/dos/text_machine.h`; Unix still
builds it in). Without the file, Help says so. The gates copy it, as
`tools/package_release.sh` ships it. That buys time, not a cure: M31
plans overlays, so the code the document rarely needs stops sitting in
memory.

A fourth time on 2026-12-14, for margin notes (M30 T30.8, 11.5 KB): the
sheet opened but the heap was too full even to `fopen` the gate's flag
file. DOS draws no pages, so the build now leaves `pagecanvas.c` out
(`DOS_COMMON_OBJ` in the Makefile; `WP_NO_PAGE_CANVAS` skips app_ctx.c's
one call), 11 KB of code and data it never ran. RETROWP.EXE went to
601,874 bytes, below where it was before notes. Still broken, and since
T30.7 at least: with the character sheet open, Help said "Not enough
memory to open Help" (its 33 KB of text must fit in one free block), and
the smoke's Help self-check failed on every machine for the same reason.
Overlays (below) cured both the next day.

Not measured: printing, saving, spell checking and the file dialogs.
They run on the Amiga's 4 KB too, but if a DOS path ever needs more, the
symptom is a crash with no message, as in 2 above.

## Overlays (M31, 2026-12-15)

The four memory incidents above had one cause: every byte of code was
resident, and code was 450 KB of a 640 KB machine. With the character
sheet open, DOS had 2,732 bytes free (the largest block 2,159), so Help,
which needs one 33 KB block for its text, could not open, and the smoke's
Help self-check failed on every machine.

**Measured** (T31.1). The DOS program writes a third line into its CI
marker, `heap free=N largest=N` (`text_sys_heap`, platform/dos/sys_dos.c,
under `TEXT_SYS_HEAP_REPORT`). It is found the way a document would find
it: the largest block `malloc` gives, taken, and again, until nothing is
left, then all given back. (`_fheapwalk` answers `_HEAPBADBEGIN` on its
first step under this build, so the heap is not walked.) The link map is
now written on every build, beside the program (`bin/dos/RETROWP.map`).

Code per module, from that map. Resident, the 25 largest (bytes):

| module | code | module | code | module | code |
|---|---|---|---|---|---|
| actions | 46,990 | app_shell | 18,080 | undo | 12,492 |
| rulerbar | 11,157 | pageprint | 10,370 | linebreak | 9,101 |
| typemacro | 8,056 | keymap | 7,477 | drawing | 7,290 |
| edit | 7,129 | psdev | 6,779 | glyphrun | 6,586 |
| docmodel | 5,889 | paginate | 5,801 | table | 5,554 |
| motion | 5,244 | draw_dos | 4,960 | pistore | 4,822 |
| viewport | 3,934 | menubar | 3,636 | devout | 3,635 |
| vline | 3,319 | notes | 2,943 | offload_client | 2,930 |
| pageview | 2,655 | | | | |

Overlaid, all 37: format_rtf_import 26,552; format_prn 20,443; vimode
12,986; bitmapfile 10,979; format_rtf_export 10,218; drawfile 8,730;
msword 8,083; format_md 7,599; format_stw 7,326; emacs 7,269; wordstar
7,247; format_wmf 7,114; merge 6,978; docindex 6,747; settings 6,315;
config 5,698; stylefile 5,059; wordperfect 5,008; dialog_tcell 4,370;
tools 4,333; toc 3,812; help_view 3,529; chatlog 3,367; annot 3,183;
editcase 3,161; recovery 2,616; spell 2,595; help_doc 2,461; search
2,308; jis 2,143; grammar 1,933; format_txt 1,890; kanadict 1,775; romaji
1,496; format_ws_import 1,452; kanaconv 1,434; labels 410. In all 218,619
bytes overlaid, 252,507 resident (71 modules), and the C library's
14,125.

**Overlaid** (T31.2) with Open Watcom's dynamic overlay manager. Every
DOS object is compiled `-of` (the manager's frames); the program is
linked by `wlink` from a directive file the Makefile writes
(`dos_overlay_link`; `build/dos/retrowp.lnk`), the modules named in
`DOS_OVERLAID` under one `autosection`, each its own overlay, loaded on
first call into a 48 KB area (`DOS_OVERLAY_AREA`) and kept there while
there is room. Only code is overlaid: an overlaid module's data, near and
far, stays resident (the map puts it after the area), so a keymap's state
survives its code being dropped. SMOKE.EXE is linked the same way, so the
matrix tests what ships.

The rule (wlink guide 4.3.3): a module may be overlaid only if it never
hands on the address of one of its STATIC functions. The manager moves
modules; a call through a global function's address goes by the linker's
vector and finds it, a static one's would not. Thirteen modules take such
addresses (actions, app_shell, pageprint, psdev, imgcache, drawpaint,
offload_client and others) and stay resident. format_prn's and
format_rtf_export's one each was made global
(`format_prn_put_cb`, `format_rtf_put_wmf_hex`) so they could go.

Result: the program asks DOS for 440,530 bytes, from 606,864 (the EXE on
disk is larger, 638,592, as the overlays travel in it). With the
character sheet open 158,325 bytes are free, the largest block 65,504
(the most one block can be); with a one-line file, 205,001. Help opens
over the character sheet.

**What may be resident** (T31.3): code on the path of every keystroke
and every repaint (the document model, editing, undo, layout, the line
breaker, drawing, the menus, the shell), the machine's own backend
(interrupt handlers above all), and any module that hands on a static
function's address. **What should be overlaid**: everything a document
reaches only on request -- a file format, a keymap, a dialog, a tool,
Help. A new module goes in `DOS_OVERLAID` unless it is one of the first
kind. The character-sheet gate holds the line: DOS fails when fewer than
`DOS_HEAP_FLOOR` bytes (120,000) are free with the sheet open.

**Printing across the overlays.** Printing crosses the boundary:
`format_prn` is overlaid and calls back into `pageprint` and `psdev`,
which stay resident. `make dos-print-ci` (`host/tools/ci_dos_print.sh`)
covers it. It runs DOSBox-X, whose parallel port can write to a file,
which plain DOSBox's cannot. It opens the character sheet, prints it
with Shift+F7 in each language and checks what reached LPT1:
- **Plain text:** the title and code-page 437 box lines, with no escape
  codes.
- **Epson:** starts with ESC @, and the title is emphasised.
- **HP PCL:** starts with ESC E, and the title is bold.
- **PostScript:** a DSC header, and Ghostscript renders exactly one page,
  drawings included.

The gate then runs once more with LPT1 disabled. INT 17h says the
printer isn't ready, so nothing is sent and DOS's "Abort, Retry, Fail?"
never appears; the screen is kept in `build/dosprint/noprn.png`. Every
check was shown to fail when fed another language's output. It takes
about four minutes. By hand, WordStar's ^KP printed the same bytes as
Shift+F7.

## Japanese: the second font (M27 T27.5, 2026-12-03)

retroplat `backends/dos/draw_dos.c` has the whole story. An EGA or VGA shows
512 characters, the second 256 where bit 3 of a cell's attribute is set;
RetroWP loads the halves of the 128 wide characters a frame has most of
there, from `WPCJK.FNT`. Bit 3 is also the bright bit, so nothing is bright
while it is on: **any new code that writes an attribute to video memory must
go through `dos_attr`**, or a bright cell shows half a Kanji.
