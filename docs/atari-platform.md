# Atari ST Platform Backend (M4)

`platform/atari` is the first real (non-stub) `platform.h` backend, and per
CLAUDE.md's architecture layers it also owns the actual UI: the AES/GEM
application shell, not just the platform.h function bodies. This document
covers the toolchain, the design decisions specific to hand-coded GEM
programming, and the CI recipe for testing under Hatari -- plus the honest
gaps in each.

## Toolchain

- Compiler: `m68k-atari-mint-gcc` (MiNT cross toolchain), targeting plain
  TOS (not FreeMiNT-specific features). The default build (no `-mcpu`/`-m68020-60`
  flags) already targets a real 68000 -- correct for a 1MB ST baseline.
- **No `-mshort`.** `-mshort` (16-bit `int`) is a separate, ABI-incompatible
  multilib (`libgem16.a` is a symlink to it) requiring every linked object
  and library to agree. This project's `types.h` already uses fixed-width
  types (`u32`/`i32` == `long`, unaffected by `-mshort` either way), so
  there is nothing to gain and an easy way to corrupt the ABI by linking
  a `-mshort` object against the default `libgem.a`. Build with default
  `int` throughout.
- `-lgem` is both the AES and VDI binding library; no separate `-lvdi`.
- No resource editor or `.rsc` files exist anywhere in this toolchain (no
  ResourceMaster/Human68k-style tool). For UI this small (a one-title menu
  bar today; File/Edit menus as T4.3 adds Open/Save/Cut/Copy/Paste), a
  hand-built `OBJECT[]` array is the practical choice. `rsrc_load()` would
  be the better tool if this ever needs real multi-field dialogs.
- **An optimised build (`-O2` or `-Os`) is required for
  `host/tools/atari_smoke.c` to work at all**, not just for code size. See
  "Native Features gotcha" below. The Atari build is `-Os` (the Makefile's
  `ATARI_OPT`) since 2026-11-29: 142 KB smaller than `-O2` for 5-10% of
  speed.

## Hand-built menu OBJECT tree

`ob_next`/`ob_head`/`ob_tail` in `OBJECT` are **array indices**, not
pointers. The convention (verified against a real running AES under Hatari,
and cross-checked against EmuTOS's own desktop menu tree source):

- `ob_head`/`ob_tail` on a parent bound its child sibling chain (first/last
  child index).
- `ob_next` on a non-last sibling is the next sibling's index.
- `ob_next` on the **last** sibling in a chain wraps back to its own
  **parent's** index -- there is no `-1` terminator inside a chain.
- Only the true root (no parent) uses `ob_next = -1`.

`menu_bar()` does **not** compute `ob_x`/`ob_y`/`ob_width`/`ob_height` from
string content -- those must be set by hand, in character-cell units
relative to the parent (screen-relative only for the root). This is the
single easiest thing to get silently wrong writing a GEM menu tree from
memory; `wp_menu_tree_selfcheck()` (`platform/atari/app_shell.c`) checks the
linkage explicitly rather than trusting it, and the CI smoke test asserts
`menu_bar()` returns success on the real, live tree.

`OBSPEC` string fields use `.free_string` (a plain `char *`) for hand-built,
non-resource objects. C89 has no designated initializers, so the union in
the static `OBJECT[]` literal is left `{0}` and `.free_string` is patched at
runtime (`wp_menu_tree_init()`) before `menu_bar()` is called.

### The Style menu (gap analysis step 4)

The eighth title, Style, sits between Format and Help, as Atari Works has
it. Its title was inserted at index 9, so the titles stay contiguous, and
every object from Help's title on moved up one (the same renumbering View
needed). Its box and its three new items (Plain Text, Superscript,
Subscript) are appended. Bold, Italic, Underline, Outline, Size +/- and
Type Macros moved from Format's box into Style's by link, keeping their
`WP_MENU_OBJ_FORMAT_*` names. The tree was relinked by a script, and then
checked in Hatari by opening Format, Style and Help in turn: each opened
its own box and closed cleanly.

Eight padded titles need 52 columns. Trimmed, they need 44, which is still
too wide for ST Low's 40. So in ST Low Desk also loses its leading space
and Format becomes "Fmt" (`wp_menu_titles_fit`), giving exactly 40.


### Line Spacing and Delete Style (gap analysis step 4, parity)

Format > Line Spacing... (object 83) and Format > Delete Style... (84) are
appended to the array and linked last in Format's chain, which now has
eleven items; OF_LASTOB moved from Subscript to Delete Style. Both were
opened in Hatari (ST Medium, EmuTOS): Format lists all eleven, Style and
Help still open their own boxes, and Line Spacing's Double respaced the
caret's paragraph.

Edit > Insert Date (85) and Insert Time (86), Atari Works' Shift+^D and
Shift+^T, follow Go to Page in Edit's chain; OF_LASTOB is now on Insert
Time. They read the clock through retroplat's `plat_clock_now`, which on
the ST is GEMDOS Tgetdate/Tgettime. The smoke's seam conformance checks
that the date it answers is a real one.

### Save streams the file (gap analysis step 4)

Save used to build the whole file in one block before writing it, so a
document cost its size twice at the moment of saving. On a 1MB Mega STE
(TOS 2.06) the smoke's memory-budget check, a 24 KB document with 28 KB
left, failed on exactly that block. Save now writes RTF, text and
Markdown into the file 512 bytes at a time as it exports
(`engine/include/exportsink.h`), and the check saves the same way. Only
the copy to the Pi is still built whole, since one request carries it.
Where that doesn't fit, the save stands and the status line says so.

## Native Features (NF_STDERR / NF_EXIT) gotcha

The CI smoke test (`host/tools/atari_smoke.c`) uses Hatari/ARAnyM's Native
Features illegal-opcode trap (`.word 0x7300` / `0x7301`) to print to the
host's stderr and make the Hatari *process* exit with a pass/fail status
code, so `host/tools/ci_atari.sh` can assert on `$?` the same way
`ci.sh` does for the host suite.

**This silently breaks at `-O0`.** The trap functions must be marked
`__attribute__((noipa))` (so GCC can't inline/clone them away) *and* the
value passed to the trap must appear in the asm's input operand list (so
GCC can't prove it's unused and drop the argument push). Even with both of
those, a build without optimization was observed to make `nf_get_id()`
silently return 0 ("feature not found") -- not crash, not hang, just
silently skip every NF call, which looks identical to "everything after
this line didn't run" if you're not looking closely. Root-caused during
T4.1 development by bisecting a series of shrinking reproductions down to
"same code, `-O0` vs `-O2`, only `-O2` reaches the NF trap." The Makefile's
`ATARI_STRICT_CFLAGS`/`ATARI_RELAXED_CFLAGS` both always include an
optimisation level (`ATARI_OPT`, `-Os` today; `-O2` traps too) for this
reason -- do not build the smoke test at `-O0`.

This trap executes a genuinely illegal 68000 opcode. It is test-only code
that must never ship in `RETROWP.PRG` (it doesn't -- only `host/tools/atari_smoke.c`
uses it) and would crash on real hardware or under plain TOS without an
emulator's NatFeat interceptor.

## CI recipe (`host/tools/ci_atari.sh`)

```
Xvfb :97 -screen 0 1280x800x24 &
HOME=<scratch dir> DISPLAY=:97 SDL_VIDEODRIVER=x11 SDL_AUDIODRIVER=dummy \
  hatari --natfeats on --tos /usr/share/hatari/etos512k.img --machine st \
  --memsize 1 --monitor rgb --tos-res med --zoom 2 --statusbar no \
  --borders no --confirm-quit no --sound off --conout 2 \
  --harddrive <scratch>/c_drive --auto SMOKE.PRG
```

Gotchas that cost real time to isolate, worth not re-deriving:

- **`SDL_VIDEODRIVER=dummy` hangs Hatari indefinitely** (stuck after VDI
  init, no error) in this environment. A real X display is required even
  though nothing needs to be *seen* -- Xvfb is sufficient.
- **The harness boots at Medium (640x200, 80 columns), not Low** (changed
  post-M8, see "Boot resolution: Medium, not Low" below) -- `--zoom 2`
  with `--tos-res med` gives a 1280x400 physical image that fits inside
  the 1280x800 Xvfb screen with room to spare (the original `--zoom 4`
  with `--tos-res low` filled the full 1280x800 exactly; that exact match
  never appeared to be load-bearing for the `SDL_VIDEODRIVER=dummy` hang
  above, and switching resolution while keeping Xvfb's own screen size
  fixed confirms it -- the hang is about the video *driver*, not the
  window size).
- **`--auto <name>` needs the in-emulator path exactly as `man hatari`
  says** ("full path it will have under emulation, e.g. `C:\DIR\PROGRAM.PRG`").
  A bare filename combined with `--harddrive` silently creates the virtual
  autostart INF entry (visible in `--log-level debug` output) but the
  desktop never acts on it in this EmuTOS/Hatari combination -- the
  program never runs and Hatari sits at a live, idle desktop forever. The
  positional-argument shortcut (`hatari [flags] /path/to/PROGRAM.PRG`,
  which derives `-d` and `--auto C:\PROGRAM.PRG` automatically) reliably
  works; `--auto SMOKE.PRG` (bare name, no drive/path) *also* reliably
  works once the rest of the recipe above is right. This was not fully
  root-caused (EmuTOS-desktop-vs-real-TOS-desktop INF compatibility is the
  leading theory) -- treat the exact flag combination above as verified,
  not the general mechanism.
- **AUTO-folder placement (`C:\AUTO\*.PRG`) is the wrong mechanism for a
  GEM/AES program** and will hang: programs in `AUTO` run before the
  desktop/AES process exists, so any AES call (`appl_init()` included)
  blocks forever waiting for a peer that isn't there yet. This is only
  correct for pre-desktop utilities, not for anything using `<gem.h>`.
- `etos512k.img` (EmuTOS, GPL) is used deliberately over the genuine
  Atari TOS ROM dumps also present on this machine, to keep CI
  redistribution-clean. It remains the single-image fast default gate;
  the real ROMs are used by the separate multi-TOS matrix below (never
  shipped or redistributed by this project -- purely local test fixtures
  a developer or CI box happens to have installed).

## Boot resolution: Medium, not Low (post-M8)

All harness scripts (`atari_ci_lib.sh`, `ci_atari_serial.sh`,
`ci_atari_convert_serial.sh`) now boot Hatari at `--tos-res med --zoom 2`
(640x200, 80 columns) instead of the original `--tos-res low --zoom 4`
(320x200, 40 columns). Two independent reasons converged on this:

1. It matches the app's own supported floor -- `needs_80_column_warning()`
   (see "Format controls" below) already tells the user Low is cramped,
   so testing exclusively at Low was validating a resolution the app
   itself warns against.
2. It was tested as a hypothesis for the "only the first title renders"
   bug (see that section above) -- Low's 40-column width seemed like a
   plausible culprit given how tight real ST Low is for menu bars. It
   wasn't (see that section for the direct test and result); the switch
   was kept anyway for reason 1.

**`DESKTOP.INF`/`NEWDESK.INF`/`EMUDESK.INF` fixtures**
(`host/tools/atari_inf_fixtures/`): real desktop-configuration files,
each saved by genuinely booting the corresponding OS to a live desktop at
Medium resolution and using its own "Save Desktop" command -- not hand-
authored. Hand-authoring was considered and rejected: the Atari
Compendium (the canonical reference, `~/Documents/Atari/Atari Compendium
- Scott Sanders.pdf` on this machine) explicitly declines to document the
byte format ("This file was not designed to be edited by the user or
programmer, but, rather from the desktop itself"), and secondary web
sources disagreed with each other on field layout. Three separate files
were needed, not one, because three different desktop implementations
were involved, each with its own filename and on-disk format:

- **`EMUDESK.INF`** -- EmuTOS's own desktop uses this filename, not
  `NEWDESK.INF`. Its `#E` line is a 5-field format
  (`#E 1A E1 FF 01 00` at Medium) unrelated to either real-TOS format
  below.
- **`DESKTOP.INF`** -- real TOS < 2.00 (saved from `tos104us.img`). `#E`
  line is 2 fields; the second, `02`, is the resolution byte.
- **`NEWDESK.INF`** -- real TOS >= 2.00 (saved from `tos206us.img`,
  `--machine megaste`). `#E` line is 4 fields; the second field's low
  nibble carries the same resolution encoding (`12`, i.e. `0x12 & 0x0F =
  0x02`) alongside other bits the old format didn't have room for. This
  is consistent with a secondhand report found during research of a real
  STE desktop.inf hack changing `#E D8 12` to `#E D8 13` to force a
  resolution change -- same low-nibble encoding, different high nibble.

These are **not** wired into the `--auto`-based CI scripts -- `--tos-res
med` alone already controls boot resolution for that path (Hatari sets
it at the hardware level before any desktop or INF file is ever
consulted), and it's confirmed sufficient on its own (all three files
were verified, in clean scratch directories, to coexist safely with
`--auto RETROWP.PRG` with no behavior change either way). They exist for
interactive/manual desktop-boot testing (no `--auto`, a real live
desktop) and as reference fixtures for real hardware or other emulators,
where there's no `--tos-res` flag to reach for.

**Gotcha found while generating these, worth not re-deriving**: reusing
one scratch directory (and therefore one `HOME`, and therefore one
persisted `hatari.cfg`) across multiple differently-configured Hatari
invocations produced a spurious `"This application cannot find the
folder or file you just tried to access"` error on a later `--auto`
launch. Root-caused to leftover Hatari config state from an earlier
invocation in the same directory, not the INF file or `--auto` mechanism
-- confirmed by reproducing it with *no* INF file present at all under
the same dirty directory, then reproducing a clean boot with the *same*
INF file in a fresh directory. `atari_ci_lib.sh`'s own `mktemp -d` per
call already avoids this; it only bit during this ad hoc, by-hand
investigation.

## Multi-TOS CI matrix (`host/tools/ci_atari_matrix.sh`)

`ci_atari.sh` alone only ever proved this project's Atari code works
against one specific EmuTOS build -- real ST/STE/MegaSTE TOS versions,
and even other EmuTOS releases, were never exercised. `ci_atari_matrix.sh`
closes that gap: it builds `SMOKE.PRG` once, then boots it under Hatari
against every image in a curated list, printing a per-image PASS/FAIL and
failing overall if any image fails. The shared boot/Xvfb/pass-fail logic
lives in `host/tools/atari_ci_lib.sh` (`run_atari_smoke_once`), sourced by
both `ci_atari.sh` and the matrix script, so there is exactly one place
that knows how to boot `SMOKE.PRG` under Hatari.

**Curated image list** (label:path:machine in the script):
- `emutos-512k`/`emutos-256us`/`emutos-512us` -- EmuTOS 0.9.12 and 1.4
  builds, all `--machine st`.
- `tos-1.04` -- the original ST/Mega ST ROM, `--machine st`.
- `tos-1.62-ste` -- STE-only (Hatari itself refuses `--machine st` for
  this ROM with an `ERROR:` line naming the right family -- that's how
  the correct value was determined, not guessed), `--machine ste`.
- `tos-2.06-megaste` -- the MegaSTE ROM, `--machine megaste`.

**Deliberately excluded, not just deprioritized:**
- **TOS 1.00** (`tos100us.img`) does not support GEMDOS hard-drive
  emulation at all, which this whole harness's approach (`--harddrive` +
  auto-launching `SMOKE.PRG` from `C:`) depends on -- there is no working
  recipe for booting it here.
- **TT** (`tos306us.img`) and **Falcon** (`tos404.img`, `TOSv4.92.img`)
  ROMs are installed on this machine but are for hardware CLAUDE.md
  doesn't list as a project target (ST/Amiga/Mac/DOS only).

**Two real, empirically-found gotchas fixed while building this:**
- **A blind `sleep 1` after starting Xvfb was flaky** (~1 run in 3 hit
  Hatari's "Could not initialize the SDL library: x11 not available"
  because Xvfb hadn't finished creating its display socket yet).
  `run_atari_smoke_once` now polls for Xvfb's own X lock file
  (`/tmp/.X<N>-lock`) instead, bounded so a genuinely dead Xvfb still
  fails fast. Separately, a *fixed* display number (`:97`) raced between
  two invocations running close together (this script's own sequential
  loop, or just re-running `ci_atari.sh` by hand right after a prior run)
  since the trap's `kill` doesn't wait for the old Xvfb to actually
  release the display -- the display number is now derived from both the
  shell's PID and a per-call offset (a loop index), so no two calls
  inside one script run, or across separate invocations, collide.
- **25s (tuned against EmuTOS's near-instant boot) is nowhere near
  enough for a real TOS ROM.** TOS 1.04 doesn't reach `SMOKE.PRG`'s first
  `NF_STDERR` line until ~40-50s in; the MegaSTE ROM's own memory-test/POST
  sequence (visibly printed: "Memory Test: ST RAM -------- 1024 KB") took
  it past 90s before completing every check. Two fixes, not one: the
  Hatari `timeout` budget is now 150s (real margin, not just "bigger"),
  and `--fast-boot yes` (Hatari's own flag -- "Patch TOS and memvalid
  system variables for faster boot") is now passed unconditionally, which
  measurably speeds up every real-TOS boot in the matrix by skipping the
  memory-test/POST sequence outright.

Also see "Fixed: only the first title actually renders" above for a
concrete example of a real regression this matrix caught that
`ci_atari.sh` alone never could -- the whole reason this was worth
building.

### Known gap: no real mouse-driven end-to-end test

Scripted mouse *steering* (moving the emulated pointer to an arbitrary
target coordinate via `xdotool mousemove`) is unreliable in this headless
Xvfb setup -- absolute moves were observed to only ever affect the X
coordinate, with Y consistently stuck at 0, both via this project's own
testing and independently via a prior spike investigation. Root cause not
found (SDL relative-mouse-mode interaction is the leading theory) and not
pursued further given the cost already sunk relative to the value of a
click-driven test over the recipe above, which already exercises the real
AES calls end-to-end.

Given that, `atari_smoke.c` proves two things separately instead of one
mouse-driven click sequence proving both together:
1. The real AES calls succeed for real: `appl_init`, `v_opnvwk`,
   `menu_bar(MENU_INSTALL)`, `wind_create_grect`, `wind_open_grect` are all
   called live and their return codes checked.
2. The message-dispatch logic (`wp_dispatch_message()` in
   `platform/atari/app_shell_internal.h`) is correct, proven by calling it
   directly with synthesized `WM_REDRAW`/`MN_SELECTED`/`WM_CLOSED` message
   arrays and checking its quit/no-quit return value.

What this does *not* prove: that a real mouse click on the real rendered
"Quit" menu item, routed through a real `evnt_multi()` call, delivers the
`MN_SELECTED` message with the item index this code expects. That
end-to-end path is visually consistent with correct (see `RETROWP.PRG`'s own
window rendering with working mover/closer/sizer widgets and the AES menu
bar showing the running app's name), but is not exercised by an automated
test. If mouse scripting becomes reliable in a future environment, closing
this gap is the natural next hardening step, not a redesign.

## VDI text metrics + glyph draw (T4.2)

`platform/atari/metrics_atari.c` implements `plat_font_open/close`,
`plat_font_metrics_get`, and `plat_measure_text` over VDI; `draw_atari.c`
implements `plat_draw_text`, `plat_fill_rect`, `plat_gc_flush`, and the
UTF-8/native charset conversion pair.

**Real per-axis device DPI (revisits T4.2, post-M8).** T4.2 originally shipped
a fixed `ATARI_ASSUMED_DPI = 96` on the premise that there was "no legitimate
way to query a real physical screen DPI without a GDOS install." That premise
was wrong, and was corrected once a real SpeedoGDOS 5.7 install (from the
user's own original floppies) was available to investigate against: real
per-axis DPI comes from `v_opnvwk()`'s own `work_out[3]`/`work_out[4]`
(pixel width/height in microns) -- a **standard VDI open-workstation output,
not a GDOS-specific one**. Verified empirically on a real Hatari + EmuTOS
boot with *no* GDOS driver attached at all: `work_out[3]=338`,
`work_out[4]=372` microns at 320x200 low-res, giving `DPI_X=75`,
`DPI_Y=68` -- physically sensible and consistent with the ST low-res
screen's known non-square pixel aspect (pixels taller than wide). `vq_gdos()`
returned `0` and `vq_vgdos()` returned `GDOS_NONE` (`-2`) in that same run,
confirming the query needs no GDOS at all.

Because X and Y pixels are *not* square on a real ST, `metrics_atari.c` now
queries and converts each axis separately: `atari_twips_to_px_x/_y` and
`atari_px_to_twips_x/_y` (previously a single unsuffixed pair). Callers were
audited and split by what they actually measure -- ascent/descent/line-height
use the `_y` pair, measured text width and window column width use the `_x`
pair. `ATARI_ASSUMED_DPI` still exists, but only as a per-axis defensive
fallback if a driver ever reports a 0 or unusable pixel size (shouldn't
happen on real hardware, but must never divide by zero) -- it is no longer
the primary source of truth. T4.2's AC (wrap correctness as an
internal-consistency property between `plat_measure_text` and the paint
code's pixel positions) still holds, since both still go through the same
per-axis ratio; the ratio itself is now real instead of assumed. Verified
via `host/tools/ci_atari.sh` (which runs with no GDOS attached, the common
case): `wp_atari_layout_selfcheck()` still passes with the real DPI values
computed above.

**Real ascent/descent via `vqt_fontinfo()` (revisits T4.2, post-M8).**
`plat_font_metrics_get` previously approximated ascent/descent from
`vst_point()`'s own `charh`/`cellh` outputs. It now uses
`vqt_fontinfo()`'s `distances[]` breakdown instead: `distances[1]` is
descent-to-baseline and `distances[3]` is ascent-to-baseline, both **positive
magnitudes** (not signed coordinates) -- verified empirically (not assumed
from the VDI reference alone, since a wrong sign or index would silently
mis-position every line): on the same no-GDOS EmuTOS boot, `distances[3]`
(13) matched `vst_point`'s own `charh` (13) exactly, while `distances[1]`
(2) gave a tighter, more accurate descent than the old `cellh - charh`
approximation (3) would have. `vst_point()` is still called first (required
to select the point size before querying font info); its width/height
outputs are just no longer used for ascent/descent.

**GDOS detection and scalable-font loading (post-M8).** `vq_gdos()` is now
queried once, in `ensure_metrics_vdi()`. If a GDOS is resident,
`vst_load_fonts(handle, 0)` is called so `vst_point()` can hit exact
requested point sizes via the scalable outline renderer instead of snapping
to the nearest built-in bitmap size. If no GDOS is present, or the load call
fails, this is a no-op and behavior is unchanged from before this investigation.
This is deliberately narrow in scope: the document model has no font-family
concept (`plat_font_open` has always ignored its `utf8_font_name` argument --
see `docs/document-model.md`), so this does *not* add typeface selection,
only better size accuracy when a scalable renderer happens to be present.

**Known gap: GDOS-active path is not covered by automated CI.** A real
SpeedoGDOS 5.7 install (from the user's own original floppies, following the
real `INSTALL.PRG` installer under Hatari with real mouse-driven interaction
-- see the mouse-injection technique this investigation also produced,
recorded separately) reproducibly panics during its own AUTO-folder boot
under this Hatari v2.6.1 + EmuTOS 0.9.12 combination (`Panic: Illegal
Instruction`, `pc=00000030`, right after SpeedoGDOS's own cache-loading
banner and immediately after a `have to clip 1 chars from '#ECACHE2#'!`
warning from Hatari's GEMDOS HDD emulation -- `EXTEND.SYS`'s
`CACHEFILE=#ECACHE2#` setting is 9 characters between its delimiters,
exceeding an 8.3 short name, which is the leading suspect). This reproduced
identically against both a fresh copy of the installed `C:` drive and the
original, untouched one, with and without a pre-created `C:\SPDTMP`
directory -- ruling out a simple missing-directory or copy-artifact cause.
The crash happens entirely inside GDOS's own boot sequence, before any
application code (including `RETROWP.PRG`/`SMOKE.PRG`) ever gets control, so it
is a real environment/emulation-compatibility limitation, not something this
project's own code can work around. `host/tools/ci_atari.sh` therefore still
boots with no GDOS attached (the common case for a real 1MB ST anyway); the
GDOS-detection code path (`vq_gdos()` returning nonzero, `vst_load_fonts()`
succeeding) is verified by API contract and by the config files a real
install actually produces, not by an automated end-to-end boot. If a future
Hatari/EmuTOS version resolves this, revisit adding a GDOS-active CI leg.

**Metrics VDI handle is separate from any window's VDI handle.**
`plat_font_open` can be called before a window exists (or independent of
one), so `metrics_atari.c` lazily opens its own virtual VDI workstation on
first use, distinct from the one `app_shell.c` opens for its window. VDI
text attributes (point size, effects) are workstation-global state, not
per-call, so every metrics query re-applies them first -- this matters
because `linebreak.c`'s font cache can hand `plat_measure_text` several
different `plat_font` instances that all share this one handle.

**Color is a black/white threshold, not a real palette search.** VDI text
color is a *palette index* on the ST (16-color low-res palette), not RGB.
`rgb_to_vdi_color()` in `draw_atari.c` maps by luminance threshold to
`G_BLACK`/`G_WHITE` only -- correct for the only case this milestone
exercises (black text on a white page) and explicitly not a nearest-color
search over the full palette. Revisit when color text is a real feature.

**Charset conversion** (was ASCII-only until 2026-11-11).
`plat_utf8_to_native`/`plat_native_to_utf8` map the Atari set's upper half
both ways (retroplat's `g_atari_hi`: the accented Latin letters, Greek,
the maths symbols, the ligatures; the Latin-1 half checked against
EmuTOS's own latin1-to-atarist table, read as a specification). The
Hebrew block 0xC2-0xDC and a few symbols are left unmapped. A character
the set lacks -- curly quotes, dashes, the ellipsis -- takes
`utf8_ascii_fallback`'s nearest plain one; only one with none becomes
`'?'`, counted in `unmapped_count`. Seen on screen: "Café, naïve,
Straße, Ångström, 25 °C ± 2, µm, π, £, ¿, «», œuvre".

**Greek** (M24 T24.2, 2026-11-27). The set's own Greek block is no use
for running text: at 8x16 it sits two rows above the Latin baseline (it
was drawn for mathematics), its 8x8 letters do not line up either, and it
has 12 of the 69 letters modern Greek needs. So a document's text draws
Greek from retroplat's glyph tables (`src/script_glyphs.c`, glyphrun.h;
once `backends/atari/greek_glyphs.h`), generated by
`tools/make_script_glyphs.py` from `tools/greek_glyphs.txt` -- 34 letters
drawn for it in the system font's style at 8x16 and 8x8, plus the tonos
and dialytika. A capital the shape of a Latin one (Α Β Ε Ζ Η Ι Κ Μ Ν Ο Ρ
Τ Υ Χ) and ο are the font's own Latin letters, in whatever face is in use.
`atari_text_run` (draw_atari.c) walks the text: what the font has goes to
`v_gtext` in one call, a glyph by `plat_draw_mono` scaled by whole pixels
to the font's cell (8x16 from a 12-pixel cell, 8x8 below), an accent over
its letter, a capital's tonos in front of it. Bold draws twice a pixel
apart, underline is a bar under the glyph, italic leans a pixel every two
rows as the VDI's skew does. `plat_measure_text` makes the same walk, so
layout and drawing agree; every run is measured upright, which also
cured a gap that `vqt_extent`'s slant left after an italic run drawn in
pieces. Dialogs, menus and the clipboard still go through
`plat_utf8_to_native`, which gains the Latin-shaped capitals but not the
rest. Seen on TOS 1.04 in ST High and Medium (host/tests/fixtures/
sample_greek.docx through the gateway), at 10, 20 and 36 point, bold,
italic and underlined.

**Japanese** (M27 T27.1, 2026-12-02). Kana, Kanji and the CJK
punctuation are two cells wide and drawn from `WPCJK.FNT` (retroplat
`include/wideglyph.h`), JIS X 0208 at 16x16 from the public-domain
Shinonome font: 216 KB, too much to keep, so a glyph is read when drawn
and kept in a cache of 512 (about 19 KB; 256 or 128 when memory is
short), allocated the first time Japanese is drawn. `atari_text_run`
gathers a run of them into one bitmap and one `plat_draw_mono`: a raster
copy each made a screen of Japanese slow to repaint. Which characters
are wide is Unicode's East Asian Width, compiled in (`utf8_east_asian_wide`),
so a document lays out the same with or without the file; without it each
is an empty box. In ST High the glyphs are the font's 16 rows; in Medium,
whose pixels are twice as tall as wide, their rows are taken in pairs, 16
columns by 8, which keeps them square: kana read well there, dense Kanji
less so, and High is the mode for Japanese. Seen on TOS 1.04 in both
(JAPAN.TXT: kana, Kanji, 。「」, fullwidth Latin and digits beside Latin,
Greek and Cyrillic). The file is found as the dictionary is, below.

**Greek on GDOS's printer** (M24 T24.3, 2026-11-27). File > Print on
GDOS draws through the same `atari_text_run`, so the same glyphs go to
paper, with two differences. They are sized to the printer's face, not
by whole pixels: the 8x16's twelve rows of capital the height of the
face's capitals, as wide as the printer's pixel shape makes the ST's
square 8x16 (FX80 is 120 x 144 dpi). The capitals' height is the ascent
line `vqt_fontinfo` gives, GEM's top of the capitals -- except where a
face reports its half, ascent and top lines at one height, as SpeedoGDOS
5 does (23 of a 30-pixel cell at 12 point on FX80, near the em): three
quarters of that. Drawn to the cell instead, Greek came out a third
taller than Swiss's own letters. And the glyph is a raster copy only
where the GDOS prints one: `atari_gc.mono_by_runs`, set when there is no
NVDI cookie (as for pictures, which now go the same way), draws it as
runs of filled bars, which SpeedoGDOS's FX80 prints -- the build before
printed the Latin-shaped letters and left every other Greek letter out.
Seen on TOS 1.04 + SpeedoGDOS 5 + FX80 under Hatari: plain, bold, italic,
underlined, 20 and 36 point, the printout decoded from the Epson stream.
Not seen: NVDI's printing (its fonts' `vqt_fontinfo` lines are taken at
their word). The screen is unchanged, pixel for pixel, in ST High and
Medium.

On paper the glyphs are drawn thin (`rp_gk_geom.thin`, a source pixel
wide, as on the Mac and Amiga disk fonts): the ST-cut strokes are a sixth
of a capital's height, a printer face's nearer a tenth, and beside 180-dpi
Swiss they printed at twice its weight (2026-11-28).

**A 24-pin printer through GDOS** (2026-11-28, for a Citizen GSX-140 on
the MiSTer's TT030 under TOS 5). What works is Atari GDOS 1.1 with
FontGDOS's (1992) NB15.SYS and the 180-dpi `AT??SP.FNT` bitmap fonts:
NB15 sends `ESC * 39` bands and `ESC J 24`, an LQ's own units. What does
not, all under Hatari: FontGDOS's NB15 under SpeedoGDOS 5 (a bus error
in the driver on the first page), and the older GDOS disks' NB15 and
FX80 under GDOS 1.1 (a crash in `v_updwk`, reproduced by a probe that is
not RetroWP). TOS 1.04, 3.06 and TOS 5 print the same bytes. NB15 sends
each byte with `Bconout(0, c)` and never reads the result, so a byte TOS
refuses after its printer timeout is lost and the page goes on garbled:
the port must never stay busy that long.

**WM_REDRAW paints its rectangle only** (2026-11-28). The handler used to
repaint the whole window for every message, so a print or a load, whose
boxes each send one as they close, drew the whole text two or three times
(tos-47, TOS 5). `redraw_window_area` clips each rectangle of the list to
the message's.

**The first document.** The program opens on an empty page, made as File >
New makes one: the writer's own typeface and size, and the default style
sheet. (Until 2026-12-28 it was a paragraph about the engine.) The page is
laid out against the window's work-area width, repainted on every
`WM_REDRAW`, and laid out again on `WM_SIZED`. The gates bring their own
text: `run_atari_app_once` types a word, and `ci_afros_redraw.sh` opens a
file.

**Scrolling.** The window scrolls through the shared viewport
(`platform/common/viewport.h`, one `wp_viewport` in `wp_app_ctx`): the
painter starts at the viewport's top display line and skips the lines
above it, and `redraw_window` asks the viewport to follow the caret before
it paints, so a keystroke that takes the caret off the bottom scrolls the
view by the least amount that shows it again. Shift+Up/Down is Page
Up/Down (the ST has no such keys), moving view and caret a page at a time
through `wp_keymap_feed_key`, the same for every scheme. The window is
created with `VSLIDE | UPARROW | DNARROW`; `WM_ARROWED` and `WM_VSLID`
scroll by hand, which holds the view where the writer put it -- caret
off-screen or not -- until the next keystroke or menu pick snaps it back.
`atari_update_slider` sets `WF_VSLSIZE`/`WF_VSLIDE` after every repaint,
only when they changed. Checked under Hatari (EmuTOS, 1MB ST) by pushing
the caret 30 paragraphs down, paging with a held Shift, and clicking the
slider with the keyboard mouse emulation; the gem4xe AES handles the same
messages (its `gem.h` spells the size mode `WF_VSLSIZ`, which the shell
maps).

**Files.** Open, Save and Save As are the shared flow in
`platform/common/actions.c` (`wp_action_file_open`, `wp_action_save_path`,
`wp_action_save_file`): the format follows the content and the name --
WordStar by sniff, `.RTF` by extension, plain text otherwise -- and the
document remembers its path in `wp_app_ctx.doc_path`, so a plain Save
(`:w`, Ctrl+S, File > Save) rewrites the file it came from without the
selector, while Save As and `:w name` ask or take the name and keep it.
New forgets the name. The window title shows it (`atari_show_document_name`,
`WF_NAME`). What stays in this shell is the selector itself
(`atari_pick_path` around `fsel_input`), the image sink and source that
give RTF its pictures, and the `.ODT`/`.PDF` round trips through the
gateway, which run before the shared exporter sees the name. The other
three shells carry only their picker (ASL, Standard File, the DOS status-
row prompt) and gained RTF by the same move; their RTF is text-only until
they grow an image sink. Checked under Hatari by saving, editing, saving
again (the file grew by the one typed byte, no selector) and under DOSBox
and amiberry the same way plus an RTF save and `:e` of it.

**The mouse.** A left click in the work area puts the caret at the
nearest character boundary, a Shift+click selects from the caret (or the
selection's anchor) to the click, under every scheme (`wp_keymap_click`).
The window asks for `MU_BUTTON` and `atari_click` turns the point into a
position with `wp_viewport_hit_test` (viewport.h): the line under y by
the same heights the painter advances by, then the boundary nearest x
by `wp_line_pos_at_x_twips` (engine/src/justify.c), the exact inverse of
the measurement that places the caret -- so click, caret and highlight
agree to the pixel. Clicks on the slider and frame never reach the app;
the AES turns those into `WM_ARROWED` and friends. The other shells do
the same through their own event paths (MUI `IDCMP_MOUSEBUTTONS`, the
Mac's `inContent`, the DOS INT 33h driver polled next to `kbhit`).
Checked under Hatari with the keyboard mouse emulation (a Shift+click
landed between "platform.h" and "VDI" and selected to the document's
end) and under DOSBox (a click put a typed character where the block
cursor was; a Shift+click selected to the second click). Under amiberry
no click of any kind reached the Amiga -- not even one on the window's
close gadget -- so the Amiga's handler is reviewed, not run; a human
with a real mouse is the test there.

**Tools on every target.** Thesaurus, Chat and Grammar Check (report
only) and Spell Check are portable now (`platform/common/tools.c`); the
Mac and DOS, whose Tools entries used to do nothing, and the Amiga,
whose Spell Check was a no-op, call them with their own message dialog
and dictionary path. This shell keeps its own four, since its Grammar
Check applies fixes interactively and the rest predate the shared
versions; the behaviour is the same.

**Colour.** Every painter now draws a run in its character style's
colour (`color_r/g/b`, read and written by RTF since M15 but never
drawn); DOS keeps its light grey for black text, since black on black is
nothing.

### Fixed: menu title text was rendering as real glyph noise (post-M8)

The earlier note here ("likely a EmuTOS-desktop or Hatari screenshot-capture
interaction, not a tree-construction bug") was wrong, and was corrected by
actually reading EmuTOS's own AES source (`aes/gemmnlib.c`, `aes/gemobjop.c`)
rather than continuing to trust a screenshot-artifact theory. The real cause:
`mn_bar()`'s install path calls `ob_draw(tree, THEBAR, MAX_DEPTH)`
unconditionally, which walks and draws the *entire* subtree under every
title -- including closed dropdown boxes -- immediately at install time,
with clipping turned off. `just_draw()` (`aes/gemobjop.c`) only skips an
object (and its children) if its `ob_flags` has `OF_HIDETREE` (0x0080,
"object and its children are hidden") set. `wp_menu_tree`'s dropdown boxes
never set it, so every title's Open/Save/Quit-style items got drawn
immediately, overlapping the title text -- the "glyph noise."

Verified two ways, not just theorized: (1) bisection -- a minimal hand-built
probe tree with a bare title (no dropdown) rendered perfectly; the same
title with a populated `G_BOX` child reproduced the exact corruption; an
*empty* box (no items) did not, isolating the trigger to a box with real
children specifically. (2) fix confirmed visually -- adding `OF_HIDETREE`
to `WP_MENU_OBJ_FILE_BOX`/`EDIT_BOX`/`TOOLS_BOX`'s `ob_flags` (`app_shell.c`)
and re-booting under real Hatari shows "File" rendering cleanly, no noise.
`wp_menu_tree_selfcheck()` now asserts `OF_HIDETREE` is set on all three
boxes so this can't silently regress.

One real, source-grounded lead was investigated and discarded along the
way: `menu_fixup()` (called unconditionally by `mn_bar()`) hardcodes
`tree[0].ob_tail` as a "desk accessory" box it rewrites -- a real
mechanism, but empirically confirmed (via before/after field dumps over
NF_STDERR on a real boot) to leave `wp_menu_tree` untouched for our tree
shape, so it is not the cause here and was not worked around.

### Fixed: only the first title actually renders (found post-M8, two fix attempts reverted, fixed M8.5 via the Atari Compendium MCP)

Fixing the glyph-noise corruption above surfaced a second, previously
masked bug: only *one* title (whichever sits at `wp_menu_tree` array index
1) is drawn at all -- Desk/Edit/Tools never appear, verified visually on a
real boot. Root cause, again from reading `ob_draw`/`everyobj`
(`aes/gemobjop.c`) directly: `mn_bar()` hardcodes array index 1 as
`THEBAR`, and `ob_draw(tree, THEBAR, MAX_DEPTH)` draws exactly one object
subtree (index 1 and its descendants) -- it never walks to that object's
*siblings*. In every version of this tree so far, index 1 has been a
title (a leaf, structurally), so only it ever paints; Desk/Edit/Tools, as
siblings rather than children of whatever sits at index 1, are simply
never reached by this call.

**First fix attempt (this session, initial pass)**: a real 3-level
restructuring -- `SCREEN` (the true root) -> `BAR` (a `G_IBOX` container
at index 1, matching `mn_bar()`'s hardcoded assumption) -> titles as
`BAR`'s children -- so `ob_draw(tree, 1, MAX_DEPTH)` naturally recurses
into all of them. This also required satisfying `menu_fixup()` (called
unconditionally at every `menu_bar(MENU_INSTALL)`): it computes
`themenus = tree[THESCREEN].ob_tail` then `dabox = tree[themenus].ob_head`
and unconditionally overwrites `tree[dabox].ob_head/ob_tail`, adding a
real child at the raw array index `dabox + 1` (index arithmetic, not
chain traversal) to hold the desk-accessory list -- so `dabox` must
resolve to a real, in-bounds object (a reserved "Desk" dropdown box plus
3 contiguous placeholder slots), never `NIL`. This attempt passed
`host/tools/ci_atari.sh` cleanly, including a new cycle-detection
self-check (`child_chain_ok()` in `wp_menu_tree_selfcheck()`, still in
the codebase today -- a genuinely useful, tree-shape-independent
safety net kept after the revert below) added specifically to catch a
bad renumbering before ever booting real Hatari.

**What single-image CI couldn't catch, the new multi-TOS matrix did.**
Building `host/tools/ci_atari_matrix.sh` in the same session (see its
own section below) to test against real TOS ROMs, not just the one
EmuTOS build this project's CI had ever used, immediately surfaced a real
regression: the 3-level tree caused a genuine 68000 bus-error crash under
a newer EmuTOS build (1.4, `etos256us.img`/`etos512us.img`) and a hang
under real TOS 1.04, both right around `menu_bar(MENU_INSTALL)`. Confirmed
via a real A/B test -- a `git worktree` build of the pre-restructuring
binary passed cleanly against the exact same two images that crashed/hung
the restructured one. **Reverted for that reason**: a fix that corrupts
real-hardware-adjacent GEM implementations is strictly worse than the
cosmetic bug it was fixing, and this project's own standing rule
(established the first time this exact restructuring was attempted, one
investigation earlier) is not to ship something CI can't stay green on
across the target matrix.

**Second fix attempt, same session**: with the DA-box mechanism now
understood precisely, a hypothesis that the crash was `menu_fixup()`-DA-box
related (specifically, which title happened to sit at `tree[ROOT].ob_tail`)
was tested by moving the newly-added Format title out of the tail position
-- keeping Tools as `ob_tail` exactly as in every previously-shipped
version of this tree -- while staying on the simple, historically-safe
2-level (flat root) shape rather than reattempting 3-level. This is **not**
a fix for "only one title renders" (that gap is still open, see below) --
it's the revert, done carefully enough to also land the new Format title
(see "Format controls wired into the UI") without reintroducing risk.
Verified clean across the full 6-image TOS matrix afterward.

**State at the end of that session**: the codebase had the *working,
matrix-green* 2-level tree; only the first title (File) was visible on
screen, the same gap as before that session, with two documented,
reverted fix attempts and their root causes on record.

**Third fix attempt (M8.5, this session) -- fixed.** The two attempts
above were both built by reverse-engineering EmuTOS's own AES source
(`aes/gemmnlib.c`, `aes/gemobjop.c`) under time pressure mid-investigation
-- workable, but a guess at the *real* public contract, not the contract
itself. This session built and registered a standalone MCP server
(`~/tools/atari-compendium-mcp/`, see its own README) exposing Scott
Sanders' *Atari Compendium* -- the canonical AES/VDI/GEM reference -- as a
queryable tool, then used it directly: `search_compendium("menu_bar")` and
`get_compendium_page_range(343, 345)` turned up "The Menu Bar" (Chapter 6,
pp. 6.25-6.26), which documents the menu-bar `OBJECT` shape explicitly,
by name, as **4 levels**, not the 3-level shape either prior attempt
tried:

```
ROOT (G_IBOX, screen-sized)
 |-- BAR (G_BOX) -- ROOT's ob_head
 |    `-- ACTIVE -- BAR's ONE child
 |         `-- every G_TITLE, as ACTIVE's children (not BAR's)
 `-- DROPDOWNS (G_IBOX) -- ROOT's ob_tail
      `-- one G_BOX per title, positioned underneath it -- NOT nested
          under the title itself
```

The first prior attempt's `SCREEN -> BAR -> titles` shape put titles
directly under `BAR` (matching `mn_bar()`'s hardcoded `ob_draw(tree, 1,
MAX_DEPTH)` call at index 1) but never separated dropdowns into their own
subtree, and never built a real 8-child Desk box -- both gaps this
attempt closes. `objc_draw()`'s own public documentation (p.425 -- "renders
an AES object tree on screen" from an object down N depth levels) confirms
`ob_draw(tree, 1, MAX_DEPTH)` only ever walks *descendants* of index 1,
never siblings, which is the actual mechanism behind both the "only one
title renders" bug (titles were siblings of index 1 in every shape tried
before this) and the earlier "glyph noise" bug (dropdowns were
descendants of their titles, so install-time `ob_draw` painted them too).
Under the new shape, `BAR/ACTIVE/titles` fully constitute index 1's
subtree (so `ob_draw` reaches every title), and `DROPDOWNS` is a sibling
of `BAR` under `ROOT` that `ob_draw(tree, 1, ...)` never reaches at all
(so dropdowns are structurally never install-time-painted, independent of
`OF_HIDETREE` -- kept anyway, defensively).

**Independently confirmed against a real EmuTOS source checkout**
(`~/dev/emutos`, already present on this machine from earlier work), not
just the Compendium's prose: `aes/gemmnlib.c` `#define`s `THESCREEN 0`,
`THEBAR 1`, `THEACTIVE 2`; `aes/gemctrl.c` defines `THEDESK 3`. These are
the *real* AES's own hardcoded constants, and they match this tree's
`WP_MENU_OBJ_ROOT`/`BAR`/`ACTIVE`/`DESK_TITLE` indices exactly -- not a
coincidence of this project's own numbering, independent verification
that the derived shape is right. `menu_fixup()`'s DA-box mechanism (the
`dabox+N` raw-index rebuild first documented from the earlier attempt) is
now understood exactly, not approximately: `cnt = D.g_accreg ? (2 +
D.g_accreg) : 1`, and `include/sysconf.h` defines `NUM_ACCS` as **6** --
so `cnt` tops out at **8**, requiring `dabox+1..dabox+8` (this tree's
`DESK_ABOUT`..`DESK_DUMMY6`) to be valid, contiguous objects. (The earlier
attempt's note about "3 contiguous placeholder slots" was an
under-precise read of the same source under time pressure; the real
number, confirmed by the `NUM_ACCS` constant itself, is 6.) Also
confirmed by reading `menu_fixup()` directly: it repoints each dummy
slot's `ob_spec` at EmuTOS's own internal accessory-title string
(`tree[ob].ob_spec = (LONG)D.g_acctitle[...]`) rather than writing through
whatever pointer is already there -- so, for EmuTOS specifically, the
dummy slots' own buffer contents are never touched. `menu_sub()` (same
file) independently confirms the DROPDOWNS-ordering requirement: given a
title's object index, it walks `DROPDOWNS`'s child chain via `ob_next`
exactly `(ititle - THEACTIVE - 1)` times to find that title's own dropdown
box, so `DROPDOWNS`'s children must be in the same left-to-right order as
`ACTIVE`'s titles -- which is what this tree builds.

**A real, separate timing artifact was found and fixed along the way**,
unrelated to the tree's correctness: `host/tools/atari_smoke.c`'s very
first synthetic `MN_SELECTED` dispatch (called directly, immediately
after `wind_open_grect()`, bypassing the real event loop entirely -- see
`app_shell_internal.h`'s own top-of-file comment on why this smoke test
does that at all) was flaky specifically against this bigger tree --
`menu_tnormal()` on a title object now sitting deeper in a real 5-title
subtree, versus the old tree's single always-painted title. Reproduced
and fixed by inserting a real `evnt_timer(100)` settle call (the AES's own
documented "release control until real time has passed" primitive, p.387)
between window setup and the first synthetic dispatch -- any extra
real-time-consuming work before that first call was sufficient to make it
reliable; the dispatch call alone, immediately after `wind_open_grect()`,
was not. Verified reliable across 3 consecutive `ci_atari.sh` runs. Root
cause not fully nailed down (a real `evnt_multi()`-driven event loop, as
every actual run of `RETROWP.PRG` uses, would never hit this -- it's an
artifact of this one synthetic test harness), documented rather than
silently spun past, matching this file's own established discipline for
gaps of this kind.

**A second, independent, previously-undiscovered bug was found by finally
taking a real Hatari screenshot of the fixed tree** -- something CI
(single-image or matrix, both message-dispatch- and structure-only, never
pixel-checking) cannot catch by construction. The first screenshot after
the structural fix above showed all the RIGHT amount of *something*
painting at the start of row 0, but as illegible overlapping glyph noise,
not five clean, separately-spaced titles. Root cause, this time found by
reading `graf_handle()`'s own Compendium reference (p.402) rather than
EmuTOS source: `graf_handle(&wcell, &hcell, &wbox, &hbox)` returns the
system default font's real character-cell width/height *in pixels* --
and this project's existing code (`app_shell.c`, present since T4.1, long
before this session) already called it, but discarded all four out-params
into a throwaway `dummy` variable. A hand-built `OBJECT[]` tree (never
passed through `rsrc_load()`/`rsrc_obfix()`, the one real mechanism that
converts a resource's authored character-cell coordinates into pixels for
a loaded tree) needs the SAME conversion done explicitly -- confirmed by
reading `menu_fixup()` and `just_draw()` (`aes/gemmnlib.c`,
`aes/gemoblib.c`) directly: nothing in EmuTOS's own menu-drawing path
scales `ob_x`/`ob_width` for a hand-built tree, so raw values of 0, 6, 12,
18, 25 (this tree's authored title x-positions, intended as character
counts) were being used as literal, unscaled PIXEL coordinates -- cramming
five titles' worth of text into the leftmost ~25 pixels. This bug existed
in every version of this tree back to T4.1; it was invisible before now
because only one title (whatever sat at array index 1) ever painted at
all, so relative spacing between titles was never visually exercised.

Fixed by having `wp_menu_tree_init()` (`app_shell.c`) take `(wcell,
hcell)` as new parameters and, as a final pass after string-patching,
multiply every object's `ob_x`/`ob_width` by `wcell` and `ob_y`/
`ob_height` by `hcell` in place -- both real call sites
(`app_shell_run()`, `host/tools/atari_smoke.c`) now capture
`graf_handle()`'s real out-params instead of discarding them. Verified
visually: a fresh Hatari screenshot after this fix shows "Desk File Edit
Tools Format" cleanly, each title distinctly spaced, no overlap.

Verified clean across `host/tools/ci_atari.sh` (multiple consecutive runs,
after both fixes above) and the full `host/tools/ci_atari_matrix.sh` --
*the* bar this project set for itself after the first two attempts, given
single-image CI already missed a real crash and a real hang once before.
Screenshots are not part of any automated gate (this project's own
"no real mouse-driven end-to-end test" gap applies to screenshot capture
too -- it was scripted ad hoc for this investigation, not added as a
reusable CI script), so this specific class of bug (correct structure,
wrong units) has no automated regression guard going forward -- a real,
honestly-flagged gap, not a silent one.

**Screen resolution ruled out as a factor (this session).** A natural
hypothesis: ST Low (320x200, a 40-column screen) is notoriously tight --
it's the exact reason some real ST programs refuse to run in it at all
(see `needs_80_column_warning()`'s own comment, "Format controls" section
below) -- so maybe the title-drawing loop was silently clipping at the
screen edge rather than hitting the `mn_bar()`/`ob_draw()` issue above.
Tested directly: booted a real `RETROWP.PRG` under Hatari at Medium (640x200,
80 columns -- twice the horizontal room of Low) against EmuTOS, in a
clean scratch directory. Result: still only "File" renders, with visibly
empty menu bar space extending to the right edge of the screen. Screen
width is not a factor; the bug is exactly the structural single-subtree
`ob_draw()` issue described above, independent of resolution. (This
finding is also what motivated switching the harness's default
resolution to Medium -- see "Boot resolution: Medium, not Low" below --
even though it didn't fix this particular bug.)

### Known gap: ghosted/double-struck text in ST High (mono) resolution

Reported 2026-07-24 ("looks like a crash in ST-High" -- it is not a
crash; the app boots, loads the sample document, and stays fully
responsive). Real, reproducible, visually confirmed: every character
of document-body/help-body text renders with a visible horizontal
ghost/double-image, at both 10pt (help body) and 12pt (document body,
this project's real default) -- legible but unpleasant, not a hang or
an alert. GEM's own menu bar text (`Desk File Edit Tools Format`)
renders perfectly crisp throughout, on the same screen, at the same
time -- this is not a whole-screen rendering failure.

**Two real, genuine bugs were found and fixed along the way, kept
regardless of whether they turned out to be the root cause**:
`plat_draw_text` (`draw_atari.c`) used to silently discard its own
`plat_font` parameter (`WP_UNUSED(f)`), relying on the false assumption
that whatever font `plat_measure_text`/`plat_font_metrics_get` selected
on the layout pass's own `g_metrics_vdi` handle would carry over to the
window's separate drawing handle -- VDI text attributes are per-
workstation-handle, they never do. `metrics_atari_internal.h` now
exposes the real `atari_font` struct plus two shared functions,
`atari_select_font(vdi, font)` (point size + effects) and
`atari_ensure_gdos_fonts(vdi)` (GDOS scalable-font registration, mirrors
`ensure_metrics_vdi`'s own identical call for the metrics handle) --
both now called on the window's own drawing handle too, not just the
metrics one, so any future GDOS-equipped environment measures and draws
with the guaranteed-identical selection.

**These two fixes did NOT resolve the ST-High ghosting**, and direct
on-target diagnostic instrumentation (a temporary per-call debug log,
removed afterward -- `grep -rn "TEMPORARY" platform/atari/` stays
clean) proved why: `plat_draw_text` is called exactly once per word
fragment, at monotonically increasing, sane X positions, through the
identical VDI handle number (`g_metrics_vdi` and the window's own
drawing handle report the SAME handle in this environment) -- so this
is not a double-call, wrong-position, or cross-handle-mismatch bug in
this project's own code at all. The decisive finding: **`vst_point`
selects the byte-for-byte identical font (`charw=7 charh=13 cellw=8
cellh=16`) for the same 12pt request in BOTH ST Medium (crisp) and ST
High (ghosted)** -- same glyph bitmap, same handle, same call pattern,
only the resolution differs. Confirmed on **real TOS 1.04**, not just
EmuTOS -- ruling out both an emulation-only artifact and a font-
selection bug, and pointing instead at how GEM/VDI's `v_gtext` blits
this specific glyph bitmap into ST High's genuinely different
1-bitplane (mono) framebuffer versus Medium's 2-bitplane one. A forced
8pt test (a much smaller glyph, `charh=4`) showed no visible ghosting,
suggesting the effect is tied to glyph/cell size on this specific
video mode rather than being universal -- consistent with, though not
conclusive proof of, a real GEM/TOS 1-bitplane text-blit characteristic
at larger cell sizes, not a portable-engine or `platform/atari` layout
bug.

**Status: documented, not fixed.** No safe, well-tested fix was found
in this pass -- the candidate workaround (clamp/reduce the requested
point size specifically on mono/1-bitplane devices) trades text-size
fidelity for legibility and needs real empirical work to find a safe
threshold before it's worth shipping, rather than guessing. `make test`
(391/391) and `ci_atari_matrix.sh` (6/6) stay green throughout --
this is a real, honestly-flagged visual gap on one specific resolution,
the same category of exclusion as Hercules-under-DOS or the missing
kerning-table gap elsewhere in this doc, not a silent one.

## File I/O, clipboard, timer, and basic editing (T4.3)

`file_atari.c` implements `plat_file_*` directly over mintlib's `fopen`/
`fread`/`fwrite`/`fseek`/`ftell`/`remove` -- no raw GEMDOS trap calls needed
(confirmed during the T4.1 toolchain research). `timer_atari.c` implements
`plat_ticks_ms`/`plat_sleep_ms` via `clock()` (the ST's 200Hz system tick),
integer math only, no floats. `clipboard_atari.c` implements the classic
GEM `SCRAP.TXT` convention: `scrp_write()` registers a fixed clipboard
directory (`C:\`) with AES so other GEM apps could interoperate, and reads
fall back to that same fixed directory if `scrp_read()` returns something
unexpected -- reasonable since this app is both producer and consumer of
the clipboard in this environment.

The menu bar grew a second title (File: Open/Save/Quit, Edit: Cut/Copy/
Paste) using the same hand-built `OBJECT[]` approach and index/linkage
convention as T4.1; `wp_menu_tree_selfcheck()` was extended to cover both
titles' full chains.

**File Open/Save use the real GEM file selector** (`fsel_input`), not a
hardcoded path -- `run_file_selector()` in `app_shell.c` handles the classic
gotcha that `fsel_input` rewrites the directory portion of its `path`
buffer in place but leaves the wildcard pattern attached, so the directory
has to be recovered by truncating at the last backslash before appending
the chosen filename.

**Cut/Copy/Paste operate on the whole document, not a selection.** There is
no selection model in the engine yet (`docs/editing.md` already notes this
for multi-run deletes), and building one is out of scope for wiring the
clipboard seam. Copy exports the whole document as plaintext to the
clipboard; Cut does that and then clears the document; Paste replaces the
document with the clipboard's content. This is a deliberate scope
narrowing, not an oversight -- the alternative (a real selection UI) is a
substantially bigger task that belongs with real interactive editing
polish, not this milestone.

*Since superseded.* Cut, Copy and Paste are portable actions now
(`platform/common/actions.c`) and work on the selection -- the active
scheme's own one, through `wp_keymap_selection` (vi Visual and Visual
Line, WordStar's block markers, Emacs's mark, WordPerfect's Block, Word's
Shift+motion) -- which every backend now paints inverted
(`platform/common/selspan.h` says which part of each display line is
selected; this backend XORs it with `v_bar` in `MD_XOR`). With nothing
selected, Cut and Copy say so and do nothing. Cut reads the clipboard back
first and refuses if it did not keep everything: this backend's clipboard
converts through a 1 KB buffer and keeps only what fits. Paste inserts at
the caret, replacing a selection if there is one, and both are ordinary
undoable edits. The old pair could lose a document, and then marked the
result saved, so quitting afterwards didn't warn.

**Keyboard editing is scoped to a single paragraph.** `wp_dispatch_key()`
handles Backspace (delete before cursor) and printable ASCII (insert at
cursor) by threading a tracked `wp_pos` cursor through `wp_edit_insert_text`/
`wp_edit_delete_range` -- the same M2 editing engine, unmodified. Enter is
explicitly a no-op: `WP_OP_SPLIT_PARA` is still unimplemented
(`docs/editing.md`), so this app cannot create a new paragraph by typing,
and doesn't pretend to. Backspace across a run boundary is always a valid
single-run delete by construction (the deleted codepoint is entirely
within whichever run `wp_pos_prev()` lands in), so no cross-run looping is
needed despite `wp_document_delete_range_raw`'s single-run-only contract.

**No visible cursor is rendered.** The cursor position is tracked and
edited correctly, but `paint_document()` doesn't draw a caret at it --
computing its on-screen pixel position requires re-measuring text up to
the cursor within its line, which is real extra geometry work deferred as
a documented gap rather than scope-crept into this task. Editing is
verified functionally (typed/deleted content actually changes what's
painted), not visually via a rendered caret.

**Verified two ways**, extending the same two-track approach as T4.1/T4.2:
1. **Automated**: `wp_atari_file_clipboard_selfcheck()` round-trips a
   fixture string through `plat_file_write`/`plat_file_read` at a real
   scratch path and separately through `plat_clipboard_set_text`/
   `get_text`, asserting byte-identical round-trips both ways -- run via
   `host/tools/ci_atari.sh`, and confirmed to catch a regression
   (deliberately dropped the last byte on clipboard read during
   development and watched it fail, then restored it).
2. **Visual/exploratory**: `RETROWP.PRG` running under Hatari with `xdotool key`
   injection to type into the live window produced visible document
   mutation (the sample paragraph's tail was edited on screen), confirming
   the keyboard pipeline (`evnt_multi` &rarr; `wp_dispatch_key` &rarr; engine
   edit calls &rarr; relayout &rarr; repaint) works end to end for real. This
   is reported as suggestive, not rigorous: unlike the mouse-click
   finding in the T4.1 gap above, exact keystroke-to-character fidelity of
   `xdotool key`/`type` injection into this Hatari/SDL/X11 stack was not
   independently verified (the characters that ended up in the document
   did not visibly match the literal string sent), so treat this as "the
   pipeline is wired and live," not as a certified input-fidelity test.
   The automated round-trip check above is the rigorous proof for T4.3's
   AC; this is corroborating evidence on top of it.

   **M8.5 Phase 9 update**: attempting the same kind of live keystroke
   verification for the vi-mode retrofit (several `xdotool` technique
   variants -- see `docs/vimode.md`'s "Atari Retrofit" section for the
   full account) did not reproduce even this earlier "wired and live"
   corroboration -- no injected keystroke produced a visible character
   this time, across every variant tried. Combined with the earlier,
   already-hedged "not independently verified" fidelity caveat, this
   raises real doubt about whether the original T4.3 finding reflected a
   reliably-working injection path or a one-off success; either way,
   `xdotool`-driven live verification of this app under headless Hatari
   should now be treated as unreliable, not merely imprecise, until a
   real fix (proper window manager, or Hatari's own remote-control
   socket) is investigated. M8.5 Phase 9 instead relies on
   `wp_atari_key_translate_selfcheck` (real Hatari, non-interactive,
   hand-verified against the Atari Compendium) for its keyboard-
   dispatch confidence -- see `docs/vimode.md`.

## Memory budget pass at 1MB (T4.4)

`wp_atari_memory_budget_selfcheck()` (`app_shell.c`) builds a ~7.5KB, 60-
paragraph document, paginates it at real US Letter dimensions (1in margins)
through `wp_document_paginate()` -- the first time this app exercises
pagination at all; T4.2/T4.3 only ever called `wp_paragraph_relayout()`
directly for the single-window on-screen flow -- performs a batch of
inserts and deletes, saves it, and frees everything.

**GEMDOS `Malloc(-1L)` (largest free block) is real headroom evidence, but
turned out NOT to be a leak signal.** The plan was to compare it before and
after freeing everything as a leak proxy. Empirically, across three
checkpoints (before load, after load+edit, after freeing everything), it
reported the *exact same value* every time (confirmed both with correct
code and with a deliberately introduced leak -- see below) -- mintlib's
`malloc()` claims a heap pool from GEMDOS once at process startup and
manages it internally from then on, so GEMDOS-level free-block queries
don't move for allocation traffic this small. It remains genuinely useful
for a different claim: ~662KB stayed free throughout, out of a real 1MB
Hatari config, which is strong evidence the app is nowhere near exhausting
its budget.

**The real leak signal is `mem_atari_live_count()`** (`mem_atari.h`/`.c`,
new in T4.4) -- an `alloc_count`/`free_count` pair mirroring
`platform/host/mem_host.c`'s pattern exactly, which the host test suite has
relied on since M1. This is the first time that exact style of leak
assertion (`live_count() == 0` after a full lifecycle) has been proven on
the real Atari target rather than just the host stub. Confirmed to
actually catch a leak, not just rubber-stamp: temporarily skipped
`wp_document_free()` in `wp_atari_memory_budget_selfcheck()`, watched the
check fail (while `Malloc(-1L)` stayed exactly as constant as ever,
confirming it would NOT have caught this on its own), then restored it.

**Verified via `host/tools/ci_atari.sh`** (the same automated smoke-test
harness as T4.1-T4.3): `page_count > 1` (genuinely multi-page), comfortable
`Malloc(-1L)` headroom after loading, and `mem_atari_live_count() == 0`
after everything is freed. The three `Malloc(-1L)` readings are logged to
the CI output (not just the pass/fail verdict) so a human reviewing a run
can see the real numbers.

**Known gap, consistent with the rest of M4**: this proves the *document
model and platform.h plumbing* stay within budget at multi-page scale, not
the on-screen editing UI at that scale. (At the time there was no
scrolling, so a real user could not page through a document this long;
the viewport described above closed that, but this budget pass has not
been repeated with the scrolled UI.)

This closes out M4: all four tasks (T4.1 AES shell, T4.2 VDI metrics/draw,
T4.3 file/clipboard/timer, T4.4 memory budget) are done, each compiled with
the real cross-compiler, linked into genuine plain-TOS `.prg` binaries, and
verified under Hatari with a mix of automated (Native-Features-driven,
regression-tested) and visual/exploratory checks. See `docs/milestones.md`
for the full per-task scope notes and honest gaps list.

## Real RS-232 offload transport (M6 T6.3)

`platform/atari/transport_atari.c` implements `plat_transport_open/read/
write/close` over the ST's AUX BIOS device (`DEV_AUX` = 1 -- confirmed
against `mint/ostruct.h`, not guessed) using the classic `Bconin`/
`Bconout`/`Bconstat`/`Bcostat`/`Rsconf` calls. Endpoint format is
`"serial:<device>:<baud>"` (platform.h's own doc comment already
established this convention); `<device>` is currently unvalidated beyond
non-empty, since the ST has exactly one serial port. `Rsconf` configures
8N1 at the requested baud, async /16 clock, receiver enabled, no flow
control; the transmit-side `tsr`/`scr` fields are left unchanged
(`RS_INQUIRE`, the same "-1 means leave unchanged" idiom `mint/ostruct.h`
uses consistently elsewhere) since no transmit-side bit list is
documented anywhere on this system.

**No MiNTnet variant.** FreeMiNT's BSD-socket GEMDOS extensions
(`Fsocket` et al, function numbers `0x160+`) are a FreeMiNT-kernel-only
extension -- confirmed by disassembling the actual shipped `libc.a`
(`___socket` traps GEMDOS function `0x160`) and checking that plain
TOS/EmuTOS's function range doesn't include it. Pursuing this would mean
booting real FreeMiNT under Hatari, a materially heavier setup than the
EmuTOS boot this project's CI already uses everywhere else, for a
target (plain TOS) that can't use it anyway -- `plat_transport_open`
returns `WP_UNSUPPORTED` for any endpoint prefix other than `"serial:"`,
honestly, not silently.

### Verified two ways

1. **Automated, end to end, over real emulated RS-232**:
   `host/tools/ci_atari_serial.sh` bridges Hatari's `--rs232-in`/
   `--rs232-out` to `offload/gateway/mock_gateway.c`'s new `--serial-rx`/
   `--serial-tx` mode via two named FIFOs (both opened `O_RDWR`, not
   `O_RDONLY`/`O_WRONLY`, specifically so neither side's open blocks
   waiting for a peer -- the same trick `platform/host/transport_host.c`'s
   `pipe:` endpoint already relies on). `host/tools/atari_serial_smoke.c`
   calls the real `offload_init()`/`offload_query()`/`offload_submit()`/
   `offload_shutdown()` client API -- the same code path
   `engine/src/offload_client.c` and `offload/transport/wire.c` already
   have full TCP-backed test coverage for -- through
   `transport_atari.c`'s real `Bconin`/`Bconout`. It proves: the HELLO/
   CAPS handshake completes and negotiates the gateway's real
   `protocol_version` and `gateway_name` (T6.3's literal AC), AND a full
   `OFFLOAD_THESAURUS` request/response round trip completes correctly --
   going further than the AC strictly requires, reusing the exact
   fixture-backed logic the TCP tests already exercise.
2. **A real bug, found and fixed via the same bisection discipline used
   elsewhere in this project** (the RTF binary-search bug, the `-O2` NF
   trap gotcha): the first attempt at the serial CI script hung, then
   crashed Hatari itself with SIGPIPE. Isolating the cause required
   ruling out three components independently before finding it:
   - Raw `Bconin`/`Bconout`/`Rsconf` mechanics, tested with a minimal
     PING/PONG program bridged through a hand-written Python FIFO
     script -- worked.
   - `plat_ticks_ms()`/`clock()` actually advancing over real time under
     Hatari (a plausible culprit, since `transport_atari.c`'s read/write
     timeout loops depend on it) -- tested directly, confirmed working
     (`CLOCKS_PER_SEC` is genuinely 200, matching the ST's real system
     tick, and `clock()` advances correctly against real wall-clock
     time).
   - `mock_gateway.c`'s new serial mode, tested independently against a
     hand-written Python client speaking the wire protocol directly over
     the FIFOs (no Hatari involved) -- worked, and cross-checked the
     protocol bytes by hand (magic `"WP"`, version 1, CRC) after an
     initial copy-paste bug in the *test script itself* (wrong magic
     bytes) was caught and fixed.

   With all three cleared, adding temporary `fprintf` tracing to
   `mock_gateway.c`'s read loop pinned it down: `poll()` on the gateway's
   read FIFO returned 0 (a clean timeout) after its **hardcoded 5-second**
   wait for the client's first HELLO frame. A full Atari boot + program
   load under Hatari's cycle-exact CPU emulation genuinely takes longer
   than 5 real seconds before the ST program ever reaches its first
   `Bconout` call -- so the gateway gave up, correctly closed both FIFOs,
   and exited (5000ms was calibrated for the existing TCP tests, where
   the client connects near-instantly, and was never revisited for a
   real-hardware-timed scenario). The genuinely nasty part: Hatari's
   *own* subsequent write of the ST program's HELLO bytes to the now-
   reader-less `--rs232-out` FIFO then raised SIGPIPE, killing the whole
   emulator -- not a failed test, a crashed test *harness*, which is why
   it took real bisection rather than reading a stack trace to find.
   Fixed with a new `--hello-timeout-ms` flag on `mock_gateway.c`
   (default 5000, unchanged for the TCP tests; `ci_atari_serial.sh` passes
   25000 for the serial case), documented in the gateway's own file
   comment so this specific failure mode doesn't need rediscovering.

### Known gaps

- **Not wired into `platform/atari`'s UI.** `app_shell.c` doesn't call
  `offload_init`/`offload_submit` anywhere yet -- there's no "Check
  Spelling" or "Thesaurus" menu action wired to the offload link. T6.3's
  own AC is about the transport working, not about a UI feature using
  it; wiring an actual menu action is natural follow-up work (would also
  need T4.3-style keyboard/menu plumbing extended, not just the
  transport).
- **Baud rate is fixed per `plat_transport_open` call, not
  auto-negotiated.** The endpoint string must specify a baud rate the
  gateway side is also configured for (in practice, `9600` throughout
  this project's own testing) -- there's no protocol-level baud
  negotiation, matching how real serial links have always worked (both
  ends configure to a known-shared rate out of band).

## RTF + Spell Check wired into the UI (post-M6)

M5 landed `format_rtf` and `services/spell` as tested, cross-compiling
modules with no UI entry point (`docs/milestones.md`'s M5 artifact note
called this out explicitly). This closes that gap: `platform/atari/
app_shell.c`'s File Open/Save and a new Tools menu now drive both.

**RTF is picked by filename extension, not a format-choice control.**
`fsel_input()` (the classic GEM file selector) has no such control, so
`str_ends_with_ci(fullpath, ".RTF")` in `do_file_open`/`do_file_save`
decides which pair of import/export calls to use -- the same way a user
picks the format in most classic word processors of this era (type or
select a different extension). `replace_document()` was factored out of
the old `set_document_from_text()` so both the plaintext and RTF Open
paths share the same "swap in a freshly built document, reset cursor and
undo journal" logic. Open's file-selector wildcard changed from `*.TXT`
to `*.*` so `.RTF` files are visible at all.

**Spell Check is a new third menu title** (File, Edit, Tools), appended
after Edit in the hand-built `OBJECT[]` tree rather than inserted between
existing titles, so none of T4.1/T4.3's existing menu object indices had
to change -- only `wp_menu_tree_selfcheck()` grew three more linkage
assertions. `do_spell_check()`:
- Lazily opens a dictionary, `WPSPELL.DIC` beside the program (or `C:\WPSPELL.DIC`
  from an older install; M20 T20.3), via
  `spell_dict_open()` -- there is no shipped dictionary asset (that would
  be a real multi-week undertaking of its own, same reasoning
  `docs/services/spell.md` gives for not being Hunspell-compatible); a
  user who wants real spell-check on `RETROWP.PRG` supplies their own sorted
  word-list file at that path. A missing file is reported through the
  same `form_alert()` path as everything else here, not a crash --
  consistent with this project's "absent gracefully" pattern for optional
  capabilities (CLAUDE.md's Offload Rules say this for the Pi link;
  the same spirit applies to an optional on-disk dictionary).
- Scans the WHOLE document for the first unknown word (same "no
  selection model" scope as Cut/Copy/Paste), tokenizing ASCII-alpha runs
  **within each run only** -- a word split across a style boundary (e.g.
  "wo" bold immediately followed by "rld" plain) is checked as two
  fragments, not reassembled into "world" first. A real, documented gap,
  not an oversight.
- Reports through `form_alert()`: dictionary missing, no misspellings
  found, or the first unknown word plus up to three `spell_suggest()`
  candidates. There is no interactive correction UI (no click-to-fix,
  no next/previous, no in-place highlighting) -- this is a "check and
  report" action, not a red-squiggle spell checker; building the former
  is a substantially bigger feature deliberately left for later, the
  same way T4.3 scoped Cut/Copy/Paste to whole-document operations rather
  than inventing a selection model to unblock them.

**`do_spell_check()` is deliberately never called from any CI path.**
`form_alert()` blocks synchronously waiting for a button click; nothing
in this project's headless Hatari CI can click it, and calling it from an
automated selfcheck would simply hang until `ci_atari.sh`'s outer
`timeout` killed Hatari -- a self-inflicted repeat of the exact SIGPIPE-
adjacent "something hangs and only the timeout notices" failure mode
T6.3 spent real effort tracking down (see above). So the new selfcheck,
`wp_atari_rtf_spell_selfcheck()`, exercises only the non-blocking
building blocks `do_spell_check()` calls, not the menu action itself:
- `str_ends_with_ci()`'s extension matching (including the boundary case
  where the whole string equals the suffix).
- A full RTF round trip through *real* `plat_file_write`/`plat_file_read`
  on this target: `format_rtf_export()` a fixture document, write the
  bytes to a scratch file, read them back, `format_rtf_import()`, export
  as plaintext, and diff against the original. T5.1/T5.2 proved
  `format_rtf_*` cross-compiles clean for m68k-atari-mint; this is the
  first time it has actually *run* on this target rather than just built
  for it.
- Real dictionary lookups (`spell_dict_open`/`spell_check_word`/
  `spell_suggest`) against a scratch dictionary file this test writes
  itself (no shipped asset needed) -- proving `services/spell.c`'s
  binary search over `plat_file_seek`/`read` works on real Atari file
  I/O, not just the host stub.

Run via `host/tools/ci_atari.sh` (added to `atari_smoke.c`'s check list)
and confirmed passing on real Hatari alongside the rest of the smoke
suite; `host/tools/ci_atari_serial.sh` also still passes unchanged,
confirming linking `services/spell` into every Atari binary (`RETROWP.PRG`,
`SMOKE.PRG`, `SERIALTST.PRG` all now pull in `ATARI_SERVICES_OBJ`, per
the `Makefile`) didn't disturb the serial offload path.

## Thesaurus wired into the UI (post-M6, post-Ollama-gateway)

T6.3's own "Known gaps" note (above) called this out explicitly:
"`app_shell.c` doesn't call `offload_init`/`offload_submit` anywhere
yet -- there's no 'Check Spelling' or 'Thesaurus' menu action wired to
the offload link." This closes that gap for Thesaurus (Spell Check
stays on-device, via `services/spell` -- see the section above; there is
still no offload-backed spell action, and that remains a deliberate
choice, not an oversight: `offload/gateway/ollama_gateway.c` itself
doesn't implement `OFFLOAD_SPELL_CHECK`, see
docs/formats/offload-protocol.md).

**A new third title item, Tools > Thesaurus,** alongside Spell Check
(`WP_MENU_OBJ_TOOLS_THESAURUS`, appended after `WP_MENU_OBJ_TOOLS_SPELLCHECK`
in the hand-built `OBJECT[]` tree so no existing index moved -- same
"append, don't insert" discipline as every other menu growth in this
file). `wp_menu_tree_selfcheck()` grew the matching linkage assertions.

**Looks up the word immediately BEFORE the cursor**, not a word under a
mouse-driven selection -- there is still no selection model at all
(`docs/editing.md`), and after typing a word the cursor naturally sits
right after it (this app has no other way to move the cursor -- no
arrow-key navigation either), so "the word I just typed" is what this
app can actually express. `extract_word_before_cursor()` walks backward
over any trailing non-alpha bytes first, then over the alpha run behind
them, so it finds the nearest preceding word even from a couple of
spaces past it (deliberate -- the same forgiving spirit as many editors'
Ctrl+Backspace -- pinned down by `wp_atari_thesaurus_selfcheck()`'s
offset=6 case, not just the immediately-adjacent case). Scoped to the
CURRENT RUN only, the same boundary `do_backspace()` already has.

**Connects lazily, once, to a fixed endpoint** (`serial:aux:9600`) on
first use -- `ensure_offload()` mirrors `get_spell_dict()`'s "try once,
remember the result" pattern. An absent/unattached device fails within
`offload_client.c`'s own bounded 2s+2s connect+handshake timeout, a
one-time cost, not a stall on every click; a real device once found stays
connected for the rest of the session. `offload_shutdown()` is called
unconditionally at app exit (safe even if `ensure_offload()` was never
reached -- it's a no-op against a NULL transport).

**Timeout is deliberately generous** (`WP_ATARI_THESAURUS_TIMEOUT_MS` =
90s): a real gateway's cold model load can take tens of real seconds
(measured directly while building `ollama_gateway.c` -- see
docs/formats/offload-protocol.md), and this is a user-initiated action
with visible feedback (the AES stays responsive to nothing else while
blocked, admittedly, but a slow real answer beats a fast wrong timeout).

**Reports through `form_alert()`**, same as Spell Check: no offload
device, the connected gateway doesn't support Thesaurus (a real,
expected case -- e.g. `mock_gateway.c`'s SPELL_CHECK-only builds, or any
future gateway that only implements other ops), or the synonym list
itself (decoded from the same length-prefixed word-list wire shape
`docs/formats/offload-protocol.md` documents, reusing `be_read16`).

**Verified two ways, deliberately not three:**
1. `wp_atari_thesaurus_selfcheck()` (run via `ci_atari.sh`) proves
   `extract_word_before_cursor()` -- the new pure-logic piece -- against
   fixture cursor positions: a word right at the cursor, no word at the
   very start of a run, the "skip trailing whitespace" case above, and a
   run with no alpha content anywhere before the cursor. No offload calls
   here at all.
2. The offload_client.c <-> real-gateway round trip over real emulated
   RS-232 is NOT re-proven here -- it's already covered end to end by
   T6.3's `atari_serial_smoke.c`/`ci_atari_serial.sh`, calling the exact
   same `offload_init`/`offload_submit`/`offload_shutdown` API this menu
   action uses. Re-running that from a second selfcheck would only add a
   guaranteed-to-fail ~2s connect/handshake timeout to `ci_atari.sh`
   (which has no gateway attached) for zero new coverage -- a deliberate
   scope call, not a missing test.

**Known gap, honestly not closed here:** `do_thesaurus()` itself (the
`form_alert()`-driving wrapper) has never actually been run and
observed, by this project or by hand -- consistent with
`do_spell_check()`'s identical, already-accepted gap above. It is not
just untested by CI: unlike Quit/WM_REDRAW's synthesized-message
dispatch tests, there is no safe way to exercise this one even manually
through this project's existing tooling, because `form_alert()` is a
real blocking AES call waiting for a real click or keypress -- routing a
synthesized `MN_SELECTED` message into `wp_dispatch_message()` the way
the Quit test does would block inside that same call with nothing to
unblock it, hanging Hatari exactly like the T6.3 SIGPIPE incident this
document already describes at length. Verified instead, transitively:
`extract_word_before_cursor()` (selfcheck above) and the
`offload_init`/`offload_submit`/`offload_shutdown` sequence
(`atari_serial_smoke.c`, T6.3) are each proven correct on their own; this
function is a thin, mechanical composition of the two plus string
formatting, not independently re-verified end to end. A future task
could close this with real `xdotool` mouse-click injection into a form
alert if that proves reliable enough (T4.1's existing gap note is
skeptical it will be, in this headless environment) -- not attempted
here.

## ODT + PDF wired into the UI (M7 T7.4)

*Since 2026-10-28 the route described here lives in the shared file flow
(`platform/common/actions.c`): this shell only sets `g_ctx.ensure_offload`
and the `.ODT`/`.PDF` name does the rest, on every target. The bandwidth
reasoning, the timeouts and the size cap below are unchanged and now
apply everywhere.*

Closes M7's own T7.4 note ("Engine-side wiring: 'Open ODT' ships bytes,
receives model") the same way Thesaurus closed T6.3's: File Open/Save
now recognize `.ODT` (open and save, via `offload/gateway/odt_gateway.py`
-- `docs/formats/odt.md`) and `.PDF` (save only -- PDF has no importer,
by design, `docs/formats/pdf.md`), extending the SAME extension-sniffing
dispatch `do_file_open`/`do_file_save` already used for `.RTF` vs
plaintext. No new menu items, no format-choice dialog -- typing a
different extension into the file selector's filename field is still
how this app picks a format, the same classic-GEM convention the RTF
wiring already established.

**`do_odt_open()`** reads the whole `.odt` file (capped at
`WP_ATARI_ODT_MAX_FILE_SIZE`, 60000 bytes -- comfortably under
`WIRE_MAX_PAYLOAD`'s 64K with room for the format-id byte and frame
overhead; real-world ODT files from other tools commonly run 10-50KB
even for short documents, thanks to `styles.xml`/`meta.xml`/thumbnail
bloat this project's OWN minimal ODT writer doesn't produce), ships it
through `OFFLOAD_CONVERT_IMPORT`, and feeds the RTF that comes back
straight into the ALREADY-TESTED `format_rtf_import()` -- no new
parsing logic on the engine side at all, exactly as
`docs/formats/offload-protocol.md`'s "RTF is the interchange format"
design decision promised it would be.

**`do_odt_pdf_save()`** is the mirror: `format_rtf_export()` the current
document (the same bytes the local `.RTF` Save path already writes),
ship those through `OFFLOAD_CONVERT_EXPORT` with `format_id` = ODT or
PDF, write whatever comes back straight to disk. This app never parses
the `.odt`/`.pdf` bytes it writes -- they're opaque, gateway-produced
output, same as they are for `do_odt_open`'s input in reverse.

**A real engine-side change was needed to make this actually work, not
just compile.** `engine/src/offload_client.c`'s `OFFLOAD_MAX_RESPONSE_PAYLOAD`
was 4096 bytes -- plenty for THESAURUS/SPELL_CHECK's word-list replies,
but a real gateway-produced ODT or PDF for even a modest document
routinely exceeds that (an early, larger `host/tests/test_convert.c`
fixture hit this exact ceiling during T7.3 development -- `offload_submit`
returned `WP_RANGE`, not a gateway bug). Raised to 32768: still bounded,
still freed immediately after copying into `resp->result` (which is
sized to the ACTUAL response length, not this constant), still a small
fraction of the 1MB Atari ST budget as a temporary allocation.

**Real RS-232 is slow for whole-file transfer, and this app's timeouts
say so honestly.** THESAURUS/SPELL_CHECK payloads are a few bytes;
ODT/PDF payloads are whole files. At 9600 baud with 8N1 framing (10 bits
per byte, `transport_atari.c`'s `RS_8BITS | RS_1STOP`), real throughput
is about 960 bytes/sec -- a modest multi-KB document can genuinely take
tens of real seconds to transfer each direction. `WP_ATARI_CONVERT_TIMEOUT_MS`
is set to two minutes accordingly, deliberately far more generous than
Thesaurus's already-generous 90 seconds (which is sized for a slow
COLD-MODEL-LOAD, not a slow TRANSFER -- a different bottleneck, both
real, both worth naming precisely rather than picking one big number for
every offload feature).

**Verified two ways**, the same split as every other offload-backed
feature in this app:
1. `host/tools/atari_convert_smoke.c` / `host/tools/ci_atari_convert_serial.sh`
   -- genuinely NEW coverage, not a repeat of T6.3's
   `atari_serial_smoke.c` (which only ever proved THESAURUS, a tiny
   single-word payload, over serial). Bridges Hatari's real emulated
   RS-232 to a real `offload/gateway/odt_gateway.py` instance (which
   already supports `--serial-rx`/`--serial-tx`, unchanged from T7.2) via
   the same two-FIFO mechanism `ci_atari_serial.sh` uses, and drives the
   real `offload_init`/`offload_submit`/`offload_shutdown` API end to
   end: builds a fixture document, `format_rtf_export()`s it,
   `CONVERT_EXPORT`s to ODT over real serial (checked for a real ZIP
   magic), `CONVERT_IMPORT`s those SAME ODT bytes back over the same
   connection (proving the request/response loop handles more than one
   request, and closing the round trip with no external tool needed),
   `format_rtf_import()`s the result and asserts every attribute
   (alignment, bold, exact text) survived, then separately
   `CONVERT_EXPORT`s to PDF over real serial (checked for the real
   `%PDF` magic). A real test-authoring bug was caught here too: a
   hardcoded expected string length off by one (30 vs the fixture's
   actual 29 characters) -- the same class of mistake this project's
   history keeps finding in hand-counted test literals, caught the same
   way, by actually running the test rather than trusting the arithmetic.
2. `do_odt_open()`/`do_odt_pdf_save()` themselves are never exercised by
   any CI path, for the identical reason `do_thesaurus()`/
   `do_spell_check()` aren't: they end in `form_alert()`, a real blocking
   AES call this headless environment cannot safely drive to completion.
   Verified instead, transitively, exactly like Thesaurus: the
   `offload_client.c` round trip is proven end to end (above, AND by the
   whole-file real-transfer case specifically, which Thesaurus's
   single-word case never exercised), and `format_rtf_import`/
   `format_rtf_export` are proven independently (M5). These two functions
   are a thin, mechanical composition of already-proven pieces plus file
   I/O and string formatting, not independently re-verified end to end
   as a running menu action.

**That "transitively" hid a real failure until 2026-12-15.** Driving the
running app's File > Save As .ODT under Hatari (TOS 1.04, serial to a
local gateway, both directions logged on the wire) found that it had
never worked there: the gateway sent its 1.6 KB reply whole, and the ST
never finished reading it. TOS keeps a 256-byte AUX receive buffer --
a quarter of a second at 9600 baud -- and the reply overran it. The
test program above passed only because it ran under EmuTOS. retroplat's
`transport_atari.c` now swaps an 8 KB buffer into AUX's IOREC (with
interrupts masked, in `Supexec`) while a BIOS-path link is open and puts
TOS's own back on close; a MiNT device node buffers in the kernel and
is left alone. `ci_atari_convert_serial.sh` now runs under TOS 1.04 /
4 MB as well as EmuTOS / 1 MB, and before the fix the TOS 1.04 run
failed at the first export. The app's own save was then seen working
end to end (Tools > Translate..., saved as TEST_EL.ODT, M32 T32.2).

## Grammar Check wired into the UI (M8 T8.1, offline fallback M8 T8.2)

Closes the "engine/UI wiring" half of T8.1's own AC ("Paragraph in,
structured issues out; ST renders them") -- the protocol and both
gateways (fixture-backed and real-Ollama-backed) were already done and
verified (`docs/formats/offload-protocol.md`, `docs/milestones.md`);
this is the part that makes it a real menu action on this target.

**A new third Tools item, Tools > Grammar Check**, appended after
Thesaurus (`WP_MENU_OBJ_TOOLS_GRAMMARCHECK`) in the hand-built
`OBJECT[]` tree -- same "append, don't insert" discipline as every
earlier menu growth in this file, so no existing index moved. The Tools
box grew from 2 rows to 3 and widened from 14 to 16 character cells
("  Grammar Check" is longer than "  Spell Check"/"  Thesaurus").
`wp_menu_tree_selfcheck()` grew the matching linkage assertions, and
`ci_atari.sh`'s existing "menu tree ob_next/head/tail linkage" check
exercises them on every run.

**A materially different UI shape from every offload action before
it.** Thesaurus and Spell Check each report ONE thing via a single
`form_alert()`. Grammar Check gets back a LIST of positioned issues --
GEM has no control that shows an arbitrary-length list, and this
project has no resource-editor toolchain to build one with (see the
`OBJECT[]` comment at the top of this document), so `do_grammar_check()`
instead cycles through issues one at a time, each its own
`[ Apply | Skip | Stop ]` `form_alert()`. This is the first menu action
in this app that can MUTATE the document from inside a loop of blocking
dialogs, which is where most of the real design work in this task went:

- **The paragraph sent is the CURRENT one** (`g_cursor.section`/
  `g_cursor.paragraph`), concatenated across every run via a new
  `extract_current_paragraph_text()` -- no engine primitive already does
  this (only whole-document plaintext export exists,
  `engine/src/format_txt.c`), so this mirrors that function's inner loop
  narrowed to one paragraph.
- **Wire offsets are never trusted against the LIVE document.** Every
  issue's `start_offset`/`span_len` is paragraph-relative and refers to
  the ORIGINAL paragraph text as sent -- stable for as long as the
  dialog loop runs, since a fix is applied to `g_doc`, never to the
  local snapshot buffer used for display. A new
  `map_paragraph_offset_to_run()` maps a (possibly delta-adjusted, see
  below) paragraph-relative range onto a single run's index and
  run-local offsets, re-walking `g_doc` fresh on every call rather than
  holding a pointer across an earlier edit (`wp_paragraph_run_add` can
  reallocate `para->runs` -- `docmodel.h` says so explicitly, and
  `edit.c`'s own `run_insert_at` relies on the same fact). It returns
  `WP_FALSE` -- decline to auto-apply -- if the range crosses a run
  boundary, since `wp_edit_delete_range`'s contract is single-run-only
  (`docs/editing.md`) and forcing a bad range through risks corrupting
  text this action never meant to touch.
- **Applying more than one fix in the same paragraph needs bookkeeping
  two different ways.** Issues are processed in ascending
  `start_offset` order (a plain insertion sort over up to
  `WP_ATARI_GRAMMAR_MAX_ISSUES` = 16 entries -- the gateway doesn't
  promise emission order), tracking a running `i32 delta` (the net byte-
  length change from every EARLIER applied fix in this same pass) so a
  later issue's ORIGINAL offset can be translated to its CURRENT
  position in the live, already-partially-edited paragraph. Separately,
  an LLM occasionally flags overlapping spans (two issues both touching
  the same word); this is checked against already-applied ranges in
  ORIGINAL-paragraph coordinates (stable, never shifted, so the overlap
  test is a simple interval comparison) BEFORE attempting the
  delta-adjusted apply -- applying a second fix into text a first fix
  already replaced would silently corrupt the document, and this is the
  one failure mode `map_paragraph_offset_to_run`'s own boundary check
  cannot be relied on to always catch (a paragraph that is entirely one
  run will happily accept an offset/length pair that no longer
  corresponds to real, intended text).
- **`g_cursor` is reset to this paragraph's start (run 0, offset 0),
  never left as-is, after any fix is applied.** Its old run/offset may
  now index into a `para->runs` array that `wp_edit_delete_range`/
  `wp_edit_insert_text` resized or reordered elsewhere in the SAME
  paragraph -- a stale index there is a real out-of-bounds risk on the
  very next keystroke, not a cosmetic issue. Run 0 / offset 0 is
  guaranteed to exist afterward because Grammar Check only ever performs
  a delete immediately followed by a non-empty insert (Apply is only
  offered when the gateway sent a non-empty suggestion), and
  `insert_span_at_pos`'s own `para->run_count == 0` case
  (`engine/src/edit.c`) creates a fresh run rather than requiring one to
  already exist.
- **Every quote/message/suggestion shown in a dialog is truncated for
  DISPLAY ONLY**, via a new `append_str_n()` (a thin wrapper over the
  existing `append_str()`), to keep one long field from crowding the
  rest of a `form_alert()` off the ST's tiny screen -- the wire values
  actually written to the document, and the byte-exact substring search
  the GATEWAY already performed against them
  (`docs/formats/offload-protocol.md`), are never touched by this.
- **Timeout and connection handling are identical to Thesaurus**
  (`WP_ATARI_GRAMMAR_TIMEOUT_MS` = 90s, `ensure_offload()`'s lazy-once
  connect) -- same cold-model-load rationale, no new design needed
  there.

**Verified two ways, deliberately not three, same split Thesaurus
established:**
1. `wp_atari_grammar_check_selfcheck()` (run via `ci_atari.sh`) proves
   the three new pure-logic pieces against a hand-built fixture: a
   2-run paragraph ("plain " + "bold", built directly via the
   structural mutation API rather than through `format_txt_import`,
   which never produces more than one run) proves
   `extract_current_paragraph_text()` concatenates across the style
   boundary correctly, and proves `map_paragraph_offset_to_run()` both
   accepts a range fully inside one run AND declines a range straddling
   the boundary. A hand-built canned response buffer proves
   `decode_grammar_issue_at()`'s wire-walking is correct, mirroring
   `host/tests/test_offload.c`'s `grammar_issue_at()` on the host side
   but exercised here as this app's own independent decode loop, on
   real m68k hardware emulation.
2. The `offload_client.c` <-> real-gateway round trip is NOT re-proven
   here -- `OFFLOAD_GRAMMAR_CHECK` is submitted through the exact same
   generic `offload_submit()` path every other op uses (no per-op wire
   framing), and that path is already proven correct over real emulated
   RS-232, for arbitrary payload sizes, by T6.3's `atari_serial_smoke.c`
   and T7.4's `atari_convert_smoke.c`. Re-proving it a third time for
   this one specific op would add nothing new.

**Known gap, honestly not closed here, same shape as every offload
action before it:** `do_grammar_check()` itself has never been run and
observed end to end -- it ends in a loop of blocking `form_alert()`
calls, which this headless environment cannot safely drive to
completion (see the SIGPIPE incident this document describes at length
under T6.3). Verified instead, transitively: the three pieces above are
each independently proven, and `wp_edit_delete_range`/
`wp_edit_insert_text` are proven independently by the engine's own host
test suite (`host/tests/test_edit.c`) and by this app's own
`do_backspace()`/`do_insert_char()` already running correctly under
`ci_atari.sh`. `do_grammar_check()` is a mechanical composition of all
of these plus dialog/button-index handling that has no CI-safe way to
be exercised -- not a smaller gap than Thesaurus's identical one, and
not silently different in kind.

### Offline fallback: `services/grammar` (M8 T8.2)

CLAUDE.md's Offload Rules are explicit that the engine must stay fully
functional with no offload device attached. Before T8.2, "no device
attached" for Grammar Check meant `do_grammar_check()` failed outright
with a "No offload device available" alert right after the paragraph-
extraction step -- functional in the sense that it didn't crash, but
not a working feature. `services/grammar/grammar_lite_check()` (its own
design doc: `docs/services/grammar.md`) is what it falls back to now: a
small, purely mechanical, rule-based checker (doubled words, multiple
spaces, space before punctuation, repeated `!`/`?`, a missing paragraph-
initial capital) that needs no network, no LLM, and no semantic
understanding of the text at all.

**The fallback is announced, not silently swapped in.** When
`ensure_offload()` fails, `do_grammar_check()` shows one
`form_alert()` ("No offload device attached. Using basic on-device
grammar checks instead.") before running `grammar_lite_check()`, so the
user knows they are getting a narrower check than the real AI-backed
path, not a silent quality downgrade.

**One struct refactor made this a clean fallback instead of a parallel
code path.** `wp_atari_grammar_issue` originally stored `message`/
`suggestion` as raw pointers into the offload response buffer
(`resp.result`) plus explicit lengths -- tied to that buffer's lifetime
and shape. It now stores both in small fixed, owned buffers (`char[80]`,
sized deliberately larger than `WP_ATARI_GRAMMAR_DISPLAY_LEN` since the
SUGGESTION field is what actually gets inserted into the document on
Apply, not just displayed), filled either by `decode_grammar_issue_at()`
(the wire path) or directly from `grammar_lite_check()`'s own output
(the local path). Every downstream piece -- the ascending-offset sort,
the overlap guard, the run-boundary mapping, the Apply/Skip/Stop dialog
loop -- operates on this one common shape and has no idea which source
an issue came from. A `used_offload` flag gates only the two things that
genuinely differ: whether `offload_response_free()` needs to run at the
end, and whether the request/response round trip or the local scan
populated `issues[]` in the first place.

**Scope boundary: this only covers "no device attached," not "the
device failed mid-request."** A gateway that connects successfully but
then times out or returns `OFFLOAD_UNSUPPORTED` still gets the original
hard-failure alert, not a fallback -- T8.2's own AC is specifically "no
device attached," and conflating a live gateway's failure with an
absent one would hide a real problem (a misconfigured or crashed
gateway) behind what looks like normal degraded-mode operation.

**Verified two ways:**
1. `services/grammar`'s own rule logic is exhaustively covered by
   `host/tests/test_grammar.c` (part of `make test`) -- one positive/
   negative pair per rule plus a combined-paragraph test, all offsets
   verified with `python3 -c "print(s.index(...))"` rather than hand-
   counted (`docs/services/grammar.md`).
2. `wp_atari_grammar_check_selfcheck()` (run via `ci_atari.sh`) now
   ALSO makes one real call into `grammar_lite_check()` and checks its
   output -- not redundant with (1): that suite proves the rule logic
   exhaustively but only as compiled by the host `cc`, while this proves
   the exact same source still behaves correctly once cross-compiled
   for m68k and actually run under real CPU emulation, the same
   "don't assume host behavior transfers" check
   `wp_atari_rtf_spell_selfcheck()` already applies to
   `spell_check_word`/`spell_suggest`.

The `do_grammar_check()` wrapper's own untested-by-CI status (above) is
unchanged by any of this -- the fallback branch inside it is exercised
by the same transitive reasoning as the offload branch always was.

## Chat wired into the UI (M8 T8.3)

**IMAGE is deliberately not part of this.** M8's own milestone text
pairs "CHAT / IMAGE ops behind capability flags," but this app has no
image type anywhere -- not in the document model, not in any format
importer/exporter, and not in `platform.h`'s draw seam (`plat_draw_text`
is the only drawing primitive that exists). Building IMAGE's wire
plumbing with nowhere to put the resulting bytes would be a checkbox
feature, not a real one -- see `docs/formats/offload-protocol.md`'s own
`OFFLOAD_IMAGE` section, including a design note for whenever this
project's targets can genuinely support it (a real IMAGE feature would
need the GATEWAY to downconvert to something each vintage target can
actually display -- ST low-res is 16 colors from a 512-color palette,
and the other planned platforms have their own, often tighter,
ceilings -- not just ship whatever a modern generator produces).

**A new fourth Tools item, Tools > Chat**, appended after Grammar Check
(`WP_MENU_OBJ_TOOLS_CHAT`) in the hand-built `OBJECT[]` tree -- same
"append, don't insert" discipline as every earlier menu growth in this
file. `wp_menu_tree_selfcheck()` grew the matching linkage assertions.

**`do_chat()` reuses two already-proven pieces instead of inventing
new ones.** The prompt is the current paragraph, via
`extract_current_paragraph_text()` (Grammar Check's own extraction
helper, T8.1) -- not a purpose-built free-text input field. This
project's toolchain note (above, "no resource editor... a hand-built
`OBJECT[]` array is the practical choice... `rsrc_load()` would be the
better tool for anything with real dialog layout, which this project
doesn't need yet") already named a real multi-field GEM text-entry
dialog as out of scope for anything built so far, and Chat doesn't
change that: reusing an already-tested extraction path costs nothing
new, where a genuine text-input dialog would be real, unproven GEM UI
machinery for a milestone whose own AC is about capability GATING, not
input ergonomics. The reply is shown read-only via `form_alert()` --
Chat never mutates the document, matching Thesaurus's "look something
up, show it, done" pattern rather than inventing an insert-into-
document flow.

**The actual point of T8.3, and the one genuinely new piece of client
behavior:** `do_chat()` is the first offload action in this app that
calls `offload_query()` and checks the CAPS handshake's
`ops_supported` bitmask BEFORE submitting a request. Every earlier
feature -- Thesaurus, Grammar Check, ODT/PDF -- submits unconditionally
and only handles `OFFLOAD_UNSUPPORTED` reactively, after a full request/
response round trip; functionally fine, but it wastes a round trip
against a gateway that could have said no immediately. A new
`offload_caps_supports(caps, op)` helper (`(caps->ops_supported &
(1uL << op)) != 0`) makes this check a one-line, easily-selfcheck-
tested call: a gateway that doesn't advertise CHAT gets an immediate,
honest "This gateway doesn't offer Chat" alert with zero network
traffic, genuinely satisfying "present only when the gateway
advertises it, absent gracefully otherwise" rather than approximating
it after the fact.

**Verified two ways, same split as every offload action before it:**
1. `wp_atari_chat_selfcheck()` (run via `ci_atari.sh`) proves
   `offload_caps_supports()` against a hand-built `offload_capabilities`
   value with a known bitmask (CHAT set, THESAURUS set, GRAMMAR_CHECK
   and IMAGE clear) -- there is little else new and non-blocking to
   test here, since prompt extraction reuses Grammar Check's already-
   selfchecked `extract_current_paragraph_text()` and the response has
   no structure to decode at all (the reply is shipped back verbatim).
2. `host/tools/ollama_gateway_smoke.c`, extended to exercise all three
   real ops over one connection, confirms against a LIVE Ollama server
   that `ollama_gateway.c` genuinely advertises `OFFLOAD_CHAT` (and
   genuinely does NOT advertise `OFFLOAD_IMAGE`) and that a real prompt
   ("In one short sentence, what is a good synonym for happy?") gets a
   real, sensible reply back through the exact same `offload_client.c`
   API this menu action uses. All 15 checks passed on a live run,
   including the two new capability-advertisement assertions.

**Known gap, honestly not closed here, same shape as every offload
action before it:** `do_chat()` itself has never been run and observed
end to end -- it ends in `form_alert()`, a real blocking AES call this
headless environment cannot safely drive to completion. Verified
instead, transitively: `offload_caps_supports()` (selfcheck above),
`extract_current_paragraph_text()` (Grammar Check's own selfcheck), and
the `offload_init`/`offload_query`/`offload_submit`/`offload_shutdown`
sequence (proven generic over real emulated RS-232 by T6.3/T7.4) are
each independently proven; `do_chat()` is a thin, mechanical composition
of all three plus string formatting, not independently re-verified end
to end.

## Format controls wired into the UI (post-M8): Bold/Italic/Underline, Font Size, Alignment

The classic word-processor bar -- text style, paragraph alignment, font
size -- requested directly, not part of any milestone's original scope.
Investigation found the rendering side already fully wired since T4.2:
`map_effects()`/`vst_effects()` in `metrics_atari.c` already honors
`wp_char_style.flags` (bold/italic/underline) and `size_twips` end to
end. Only the UI to *set* these attributes, and paint-time paragraph
alignment, were missing.

**"Current input style," not selection-based restyling.** This app has
no selection model and no cursor navigation at all (arrows are a
documented no-op in `wp_dispatch_key` -- the cursor only ever moves via
typing forward or backspacing) -- so "restyle the selected text" isn't a
meaningful operation here yet. Instead, `app_shell.c` tracks
`g_current_style_flags`/`g_current_size_twips` (reset to the document's
own default on every load, see `replace_document()`), toggled via
Ctrl+B/I/U and a Font Size cycle (10/12/14/18/24/36pt fixed steps, the
same kind of small fixed list 1980s word processors offered rather than
a free-entry field this app has no dialog for). `do_insert_char()` builds
a `wp_char_style` matching the current toggle state and calls the new
`wp_document_cstyle_find_or_add()` (see below) to get a handle, then
`wp_run_cstyle_set()`s it onto the run `wp_document_insert_text_raw()`
just created -- reliably identified via that function's own documented
contract that `out_pos.run` is *always* the newly-inserted run's index,
in every insertion case (empty paragraph, start, mid-run split, or
run-boundary), not just the common append-at-end case.

**Alignment is different in kind: it restyles an existing paragraph, not
future text.** `apply_alignment()` looks up the paragraph containing the
cursor and calls the new `wp_document_pstyle_find_or_add()` with its
current style plus a changed `align` field, then `wp_paragraph_pstyle_set()`
onto that paragraph directly -- well-defined even with no selection model,
same "cursor is always where you'd expect" reasoning as the character
style toggles.

**New portable engine helpers, not Atari-specific:**
`wp_document_cstyle_find_or_add()`/`wp_document_pstyle_find_or_add()`
(`engine/include/docmodel.h`, `engine/src/docmodel.c`) scan the existing
style table for a field-by-field-identical match before appending a new
one. Without this, repeatedly toggling bold on/off/on would grow
`cstyle_count` by one entry per toggle, eventually risking the table's
own documented 65535-handle ceiling over a long editing session; with
it, "toggle back to a style already in use" is a table no-op. Compares
fields explicitly rather than via `memcmp` so it doesn't depend on
callers having zeroed any struct padding. Covered on host
(`test_docmodel_cstyle_find_or_add_reuses_identical_style`,
`test_docmodel_pstyle_find_or_add_reuses_identical_style`) and re-proven
cross-compiled for real m68k by `wp_atari_format_selfcheck()` below --
generically reusable by any future platform backend (M9 Amiga, etc.),
not tied to this UI.

**Paint-time alignment, not a layout-engine change.** Alignment never
changes where a paragraph's lines *break* (`wp_paragraph_relayout()` and
`paint_document()` use the same `g_content_width_twips` column either
way) -- only where each already-broken line starts *drawing*. The whole
offset computation is a small, pure, directly-testable function,
`atari_align_offset_twips(align, content_width_twips, line_width_twips)`:
`(content_width - line_width)` split in half for CENTER, taken whole for
RIGHT, zero for LEFT (and defensively for a degenerate line wider than
its column, which relayout should never produce but this doesn't trust
blindly). **Justify is explicitly not implemented** -- it would need
real per-word draw calls with distributed extra spacing (the way T7.3's
PDF writer does it against real glyph widths), not just one offset;
documented here as a deliberate scope boundary, not silently dropped.

**New Format menu title**, hand-built the same way as every other title
in `wp_menu_tree` (`app_shell.c`) -- Bold/Italic/Underline (checkmarked
via `menu_icheck()`, reflecting `g_current_style_flags`), Font Size
+/-, and Align Left/Center/Right. Appended after Desk in storage order,
chain-linked between Desk and File (**not** as the tree's new tail --
see "Fixed: only the first title actually renders" above for why
that specific positioning mattered enough to get its own investigation)
so Tools keeps sitting at `ROOT.ob_tail` exactly as in every previously-
shipped version of this tree.

**Keyboard shortcuts piggyback on real ASCII control codes**, not a
custom keymap: the ST's own keytable already produces Ctrl+A=0x01 ..
Ctrl+Z=0x1A for Ctrl+letter (the same convention terminals use), all
comfortably below `wp_dispatch_key`'s existing `0x20` printable-insert
threshold, so there's no collision with text entry. Ctrl+B(0x02)/
I(0x09)/U(0x15) toggle style; Ctrl+](0x1D)/[(0x1B) step font size (no
numeric-entry dialog exists to type a point size directly); Ctrl+L(0x0C)/
E(0x05)/R(0x12) set alignment. One real, harmless quirk worth recording:
Ctrl+I's code (0x09) is the *same byte* the physical Tab key produces on
this keytable (both are ASCII 0x09 by definition, not something this app
introduced) -- harmless since Tab has no other meaning in this single-
paragraph-cursor editor.

**Verified two ways:**
1. `wp_atari_format_selfcheck()` (run via `ci_atari.sh` and the full TOS
   matrix) builds its own throwaway `wp_document` (never touching
   `g_doc`/`g_doc_loaded` -- those `toggle_style_flag()`/
   `change_font_size()`/`apply_alignment()` operate on this file's
   global editor state, which a smoke test that never loaded a document
   shouldn't poke at directly, the same boundary every other selfcheck
   in this file already respects) to prove `cstyle`/`pstyle` find_or_add
   dedup, `atari_align_offset_twips()` against hand-computed values
   (a 700-twip-wide line in a 1000-twip column: 0 offset for LEFT, 150
   for CENTER, 300 for RIGHT), and that all 8 Ctrl+letter shortcut codes
   are pairwise distinct and distinct from backspace/printable-insert.
2. Visual, real Hatari boot: sending Ctrl+E to the running sample
   document via `xdotool key` visibly re-centers every line with slack
   (the lines that already fill the column stay put, exactly as
   `atari_align_offset_twips()` predicts), confirming the paint-time
   offset lands correctly on real VDI output, not just in isolated
   arithmetic. Bold/Italic/Underline's own visual rendering was not
   independently re-confirmed by screenshot this session (typed-
   character injection via `xdotool type`/`key` proved unreliable in
   this headless setup beyond the already-documented alt-arrow/click
   technique -- see "Known gap: no real mouse-driven end-to-end test")
   but the underlying `vst_effects()` wiring is pre-existing, T4.2-era
   code this session didn't modify, and the toggle/find_or_add/
   `wp_run_cstyle_set()` path that feeds it is proven by (1) above.

**Known gaps, honestly scoped:** Justify alignment (see above). Font
*family*/type switching was investigated and explicitly deferred --
`wp_char_style.font_name` is a bare `wp_str` offset with no paired
length (the same locked-struct gap T3.1 already documented for line
breaking), so real font switching needs that struct to grow a real
`wp_span`-shaped field plus GDOS font enumeration (`vqt_name()`) on the
Atari side -- a materially bigger, separate task than the three controls
shipped here.

## Action registry (`platform/common/actions.h`, M8.5)

Before M8.5, menu dispatch (`wp_dispatch_message`'s `MN_SELECTED`
switch) and keyboard shortcuts (`wp_dispatch_key`'s ASCII switch) were
two independently-maintained switch statements hand-duplicating the
same action set -- adding a new command meant remembering to update
both. `platform/common/actions.c` replaces this with one canonical
table, `g_wp_actions[]`, of `{id, group, label, key_hint, shortcut_ascii,
handler, is_enabled}` entries, built once and shared by every backend
(see `CLAUDE.md`'s `platform/common/` layer rule).

**Portable (real `.handler` in `actions.c`)**: the three Format style
toggles (Bold/Italic/Underline -- `ctx->style_flags` XOR, unchanged in
spirit from the pre-M8.5 `toggle_style_flag()`), Format Size/Alignment
(real `plat_dialog_choice` pickers -- see the "Format Size/Alignment
dialogs" section below), Edit Copy (read-only, only touches
`plat_clipboard_set_text`), and File Quit (`ctx->quit_requested = WP_TRUE`,
letting each backend's own event loop perform its own native teardown).

**Phase 9 update**: on Atari, Format Size/Alignment's registry handlers
(the dialog pickers) ended up wired to the Ctrl+]/Ctrl+L **keyboard**
shortcuts only, not the menu. The five pre-existing Format menu items
(Size +/-, Align Left/Center/Right) still call the original local
`change_font_size`/`apply_alignment` functions directly, unchanged --
see "Format retrofit" below for why (the OBJECT-array risk, not a
missed follow-up).

**Backend-supplied** (table entry has `handler == NULL`; the backend
looks the action up by id via `wp_action_find()` at its own call site
and dispatches to its own existing implementation): File Open/Save
(needs a native file picker -- `fsel_input()` on Atari today), Edit
Cut/Paste (at the time; both are portable, selection-scoped actions in
`actions.c` now), and all four Tools actions (Spell Check, Thesaurus,
Grammar Check, Chat). The Tools actions are a **deliberate scope
decision, not an oversight**: each is currently a multi-hundred-line
Atari-specific function (dialog loops, offload-gateway round-trips,
`form_alert()` result reporting) that was not re-architected as part of
this pass -- re-architecting four large, working, already-tested
features into the portable registry was judged disproportionate to
M8.5's actual goal (vi-mode + a *reusable pattern* for a future Amiga/
Mac/DOS port to build menus from), versus the real risk of introducing
regressions in features this project already spent M5-M8 getting right.
Moving their result reporting from `form_alert()` onto the now-available
`plat_dialog_message` remains a real, worthwhile follow-up -- explicitly
deferred, not forgotten.

Every shortcut byte in the table is proven pairwise-distinct by
`test_actions_every_shortcut_is_unique` (`host/tests/test_actions.c`) --
the same class of bug `wp_atari_format_selfcheck()` already guarded
against for the pre-M8.5 hardcoded set, now enforced generically for
the whole table instead of by hand per addition.

## Format Size/Alignment dialogs (`platform/atari/dialog_atari.c`, M8.5)

`plat_dialog_choice` (declared in `platform.h`, Phase-6-added) replaces
the old "Size +/-" menu-cycling and three separate alignment menu items
with one real GEM dialog per action. This is the first real
`form_do()`-based dialog anywhere in this codebase -- `form_alert()`
(simple message boxes) and `fsel_input()` (the file selector) were the
only GEM dialog mechanisms used before M8.5; a multi-item picker needed
genuinely new machinery, not a thin wrapper around either.

**No resource-file compiler exists in this project's toolchain** (the
same reason the menu bar's own `OBJECT` tree is hand-built rather than
loaded from a `.rsc` -- see "Hand-built menu OBJECT tree" above), so
this dialog's tree is built at runtime in `build_dialog_tree()`, sized
to the caller's actual option count (root box, title, N
`OF_RBUTTON`-flagged radio buttons, OK, Cancel -- capped at
`WP_DIALOG_MAX_OPTIONS = 9`, comfortably above the two real callers'
needs of 7 and 3). It reuses the array-index `ob_next`/`ob_head`/
`ob_tail` conventions the menu tree already established, but is a
genuinely separate tree (GEM has no concept of nesting an interactive
form inside a menu bar's own tree).

**Real character-cell sizing, not a hardcoded guess**: `graf_handle()`
returns the current resolution's actual character width/height in
pixels -- `app_shell_run()` already calls this for the 80-column startup
check but discards the width/height into a dummy; `build_dialog_tree`
is the first real use of those two output values. Document text layout
still goes through `plat_measure_text`'s real DPI-correct metrics (per
CLAUDE.md rule 4) -- a picker dialog's own box sizing only needs to be
"roughly right," so the system font's cell size alone is sufficient
without opening a real font handle.

**Verification, same two-tier split as everything else non-trivial in
this codebase**: `build_dialog_tree` is factored out from the
interactive `form_dial`/`objc_draw`/`form_do` sequence specifically so
`wp_atari_dialog_selfcheck()` (`app_shell_internal.h`) can exercise the
real index arithmetic -- `first_option`/`ok_obj`/`cancel_obj` values,
`ob_next`/`ob_head`/`ob_tail` linkage via a bounded-step walk (mirroring
`child_chain_ok()`'s own rationale), exactly-one-option starting
`OS_SELECTED` -- without ever calling the blocking, interactive
`form_do()`, the same boundary every other `wp_atari_*_selfcheck` in
this file respects. Confirmed passing on real Hatari across the full
6-image TOS matrix (`ci_atari_matrix.sh`), including `graf_handle()`'s
real return values on real AES implementations, not just EmuTOS.
**Still not independently confirmed by a real mouse/keyboard-driven
click-through**, even after Phase 9 wired `plat_dialog_choice` to real
callers (Ctrl+]/Ctrl+L now call `act_format_size`/`act_format_align`,
see "Atari retrofit" below): the interactive verification attempt made
for Phase 9 (`xdotool` key injection into a live Hatari session) did not
reliably demonstrate ANY keystroke reaching the app end-to-end in this
environment, let alone a specific dialog interaction -- see
`docs/vimode.md`'s "Atari Retrofit" section for the full account. This
remains a real, open gap, now better understood (a test-harness
limitation, not a reason to doubt the wiring itself, which
`wp_atari_dialog_selfcheck` and the shortcut-lookup logic both cover
non-interactively) but still unresolved.

## Atari retrofit: vi-mode, action registry, status line (M8.5 Phase 9)

Wires the vi-mode state machine, the action registry, and the status
line into the real GEM event loop -- the highest-risk phase of M8.5,
given this project's own documented history (above) of two real
regressions from menu/dispatch restructuring. Full design account,
including the fourth real bug this integration found in `vimode.c`
itself (a `Ctrl+<letter>` chord being silently treated as its bare
letter) and the honest, inconclusive result of a real interactive
Hatari verification attempt, lives in `docs/vimode.md`'s "Atari
Retrofit" section -- not duplicated here.

**Scope decision worth calling out on its own**: `wp_menu_tree[]`'s
hand-built `OBJECT` array is completely unchanged by this phase. Every
prior attempt at "restructure the menu tree" in this project's history
has cost real regressions caught only by the multi-TOS matrix, for a
cosmetic payoff (fewer duplicated `menu_icheck`-style call sites). Phase
9 gets the real payoff of a single canonical action table -- one
`Ctrl+B` handler instead of two, real `plat_dialog_choice` pickers
reachable by keyboard -- without touching the array's index arithmetic
at all: `MN_SELECTED`'s switch still lists every `WP_MENU_OBJ_*` case by
hand, but the ones with a portable registry handler (Bold/Italic/
Underline/Copy/Quit) now call `wp_action_find(id)->handler(&g_ctx)`
instead of a locally-duplicated implementation. `wp_menu_tree_selfcheck()`
and `child_chain_ok()`'s cycle-detection stay exactly as proven.

**`atari_translate_key`** (real IKBD scan-code table, `scan<<8 | ascii`
per `evnt_multi`'s own documented output shape) is verified against
~/Documents/Atari's Atari Compendium (Appendix F) -- not recalled from
memory -- via `wp_atari_key_translate_selfcheck`, confirmed passing on
real Hatari across the full 6-image TOS matrix. Scan code is checked
before ASCII specifically so the physical Escape key (scan `0x01`) and
Ctrl+[ (scan `0x1A`, but the SAME ASCII `0x1B`) decode differently --
a table that only ever inspected ASCII, like the pre-M8.5
`wp_dispatch_key`, could not tell them apart.

Verification: `make test` (196/196), `make atari-engine-check`
(`-std=c89 -pedantic -Werror` cross-compile, clean), `make atari` +
`make atari-smoke` (both build clean, `-lgem` link succeeds),
`./host/tools/ci_atari.sh` (single EmuTOS image, real Hatari, all
smoke checks including the two new ones above), and
`./host/tools/ci_atari_matrix.sh` (all 6 real TOS/EmuTOS images) --
green at every stage. The vi-mode retrofit itself does not trip the
multi-TOS matrix's own historical failure mode (a bus error on newer
EmuTOS, a hang on real TOS 1.04), consistent with never having touched
the menu tree's own structure.

## Help system (M8.5 Phase 10)

Full design (portable format grammar, the pager's word-wrap engine and
its twips/pixel unit boundary, the compiled-in delivery mechanism, the
real `.HYP`/ST-Guide research spike and its result) lives in
`docs/help.md` -- not duplicated here. This section is the Atari-specific
account: F1 opens a real, separate UI mode (`g_help_active` in
`app_shell.c`) that takes over `wp_dispatch_key`/`redraw_window` until
the pager itself reports a close request. No Help menu item this pass --
same `wp_menu_tree[]`-avoidance reasoning as the retrofit above. (That
gap is closed further down; see "Help menu, and menu dispatch through
the action registry".)

**Confirmed live on real Hatari** -- the one piece of this milestone's
UI work an interactive screenshot actually confirmed end-to-end (Phase
9's own attempt was inconclusive; see above). F1 opens the viewer, body
text word-wraps correctly against real VDI-measured metrics, and the
link list (with its `> ` marker) and hint bar render as designed.

**Corrected later**: that `> ` marker was drawn on *every* link, not just
the selected one, and the only cue for which topic was actually selected
was a `0xC0` gray highlight rect -- which `rgb_to_vdi_color` thresholds
to WHITE on this backend (luminance 576 >= 384). So selection was
invisible on the ST from the day this shipped: you could move through the
topic list with `j`/`k` and nothing on screen changed. Nobody noticed
because the screenshot above looks entirely correct -- every link has its
marker, the text is legible, and there is no way to tell from one still
frame that the highlight is missing.

It surfaced only from the other end, on the Mac, where the same `0xC0`
became a 50% dither that made the *status line* unreadable (see
`docs/mac-platform.md`). Fixing that meant asking what the gray rect was
actually for. `platform/common/help_view.c` now puts selection in the
text -- `> ` on the selected link, two spaces on the others -- which
fixes both backends and needs nothing from either one's draw seam. The
highlight rect is kept where colour is real.

**Test-harness lesson, worth keeping for next time**: the live
verification above only worked once a wrong assumption was corrected.
Hatari's F11 key is "toggle fullscreen" (per `man hatari`), **not** a
screenshot trigger -- the real screenshot hotkey is `Alt_R+g` (AltGr+g).
An earlier attempt that used F11 to trigger screenshots produced
confusing, seemingly-corrupted-content screenshots (text appearing to
vanish partway down the screen) that were initially, incorrectly
suspected to be a real rendering bug in the new status-line/help-view
code; the actual cause was the window's own fullscreen state toggling
mid-test from the repeated, mistaken F11 presses. Diagnosed by isolating
variables (a single `h` keypress with long settle waits, confirmed
via `cmp`-identical screenshots, before reintroducing the real test
sequence) rather than trusting the first confusing result. `Alt_R+g`
plus generous settle delays (multiple seconds, not fractions of one)
between each keystroke and its screenshot is the working recipe --
alongside T4.1's existing "Alt+Arrow + bare click, never mousemove"
mouse-injection recipe, this is the second real, hard-won lesson about
driving this specific headless Hatari/SDL/X11/Xvfb stack.

Verification: the new `wp_atari_help_selfcheck` (parses the real
compiled-in content, confirms every link resolves, and runs the pager's
word-wrap algorithm against real Atari VDI font metrics) passes on both
single-image `ci_atari.sh` and the full 6-image `ci_atari_matrix.sh`.

## Switchable keybinding layouts (M10)

Full account: `docs/keymaps.md`. This backend's own share of that
milestone:

- **Config file**: `RETROWP.CFG` beside the program (M20 T20.3; before
  that `C:\RETROWP.CFG`, still read when there is none beside it), read once at startup via
  `wp_config_load` before `wp_app_ctx_init`, right in `app_shell_run`.
  Missing/malformed both quietly default to vi-mode -- an existing
  zero-config install keeps behaving exactly as it always has.
- **`wp_dispatch_key`/`atari_translate_key` gained a real `kstate`
  parameter** (T10.3): `evnt_multi`'s own kstate output was already
  being captured every frame and silently discarded before this --
  its bit 3 (Alt, per the Atari Compendium) is now threaded through
  and applied uniformly at `atari_translate_key`'s single exit point,
  regardless of which branch (a special key, a Ctrl-chord, or a plain
  codepoint) produced the event. `wp_atari_key_translate_selfcheck`
  gained Alt/Alt+Ctrl/Alt+special rows plus a negative case (an
  unrelated kstate bit set, Alt clear) proving every pre-existing case
  kept its exact expected value.
- **`wp_dispatch_key`'s own two-step vi-mode-then-shortcut-fallback
  logic moved into `platform/common/keymap.c`** (T10.1), replaced here
  by one `wp_keymap_feed_key` call -- see `docs/keymaps.md`'s own
  architecture section. Zero observable behavior change for vi-mode
  itself was the explicit regression-safety bar this refactor had to
  clear, proven by `test_vimode.c` needing no changes at all.
- **`wp_atari_config_selfcheck`** (T10.1, wired into `SMOKE.PRG`):
  writes a real config file at the real path for each of the five
  `keymap=` values in turn and confirms `wp_config_load` resolves
  every one correctly through real Atari file I/O, leaving the fixture
  exactly as clean as it found it.

The full 6-image `ci_atari_matrix.sh` stayed green through every phase
that touched this file directly (T10.1, T10.3), the same class of
change (dispatch/key-translation restructuring) this project's own
history has twice regressed on before -- this time without incident.

## Find & Replace (M11)

Full account: `docs/keymaps.md`. Unlike M10, this milestone needed
**zero changes to any file in this directory**: every scheme's
Find/Replace prompt renders through the same status-line mechanism
vi-mode's own `:`/`/` already used, and no new `platform.h` primitive
or modifier bit was needed. The full 6-image TOS matrix stayed green
throughout as a pure regression gate, confirmed via
`wp_atari_key_translate_selfcheck` and the existing config selfcheck
both continuing to pass unchanged.

## The menu bar never actually worked (found and fixed by real interaction)

Reported symptom: "the ST version is crashing with the menus not
actually doing anything but corrupting the screen." Nothing was
crashing. Two independent, real bugs were behind it, both found only by
driving a live Hatari session with the mouse and looking at the screen
-- the full 6-image TOS matrix was green the entire time, because every
check in it is structural (`wp_menu_tree_selfcheck` walks linkage) and
nothing in CI has ever looked at a pixel.

### Bug 1: dropdowns were structurally unable to render

Four separate defects in the hand-built `wp_menu_tree[]`, each
sufficient on its own to stop a dropdown appearing:

1. **`OF_HIDETREE` on all five dropdown boxes.** The previous comment
   kept it "defensively -- cheap, and not proven unnecessary." It was
   the primary blocker: the AES does **not** clear `OF_HIDETREE` when it
   drops a menu down, and `objc_draw` skips a hidden subtree
   unconditionally. Removing it made every menu work, with no return of
   the install-time "glyph noise" it was guarding against -- the 4-level
   tree shape already makes that structurally impossible.
2. **`ob_spec == 0` on every container.** For `G_BOX`/`G_IBOX`,
   `ob_spec` is a packed colour/border word, not a string pointer
   (Compendium p.6.18; layout `borderc:4 | textc:4 | opaque:1 |
   pattern:3 | fillc:4`, thickness in bits 23-16). Zero decodes to
   "no frame, transparent, white-on-white", so a dropdown painted no
   background and no border and its item text landed straight on top of
   the document. Now `WP_MENU_BOX_OBSPEC`/`WP_MENU_BAR_OBSPEC`.
3. **`OF_LASTOB` set on five objects.** The Compendium is explicit
   (p.6.16): it marks "the last object in the object tree. (Required!)"
   -- singular. The AES stops its linear scan at the first one, which
   sat at index 17, making the File/Edit/Tools/Format dropdown boxes
   (18..39) invisible to it. This is why **Desk was the only menu that
   worked**, which is what made the bug so easy to miss -- the AES
   rebuilds the Desk box itself at `MENU_INSTALL` (`menu_fixup`).
   `wp_menu_tree_selfcheck` previously *asserted* all five as correct;
   it now counts them and requires exactly one, on the final object.
4. **Containers not enclosing their children.** The array literal
   authors ROOT/BAR/ACTIVE at a nominal 40 cells wide (correct only on a
   320px screen -- half the display at 640px) and ROOT just 1 cell tall,
   so DROPDOWNS at y=1..9 fell outside its own parent. `wp_menu_tree_init`
   now takes the real screen size and sizes those four in pixels.

### Bug 2: the screen corruption was mouse droppings

`graf_mouse(ARROW)` at startup was the *only* mouse call in the whole
backend. There was no `wind_update(BEG_UPDATE/END_UPDATE)` and no
`graf_mouse(M_OFF/M_ON)` around any drawing, so every repaint painted
under a visible AES cursor, corrupting its save-under buffer; the next
cursor movement restored those stale bytes. The visible result was a
permanent garbage block at the screen centre -- the mouse's power-on
position. On a Medium-res screen the stale planes decode to a solid
green rectangle, which made it look like an image-drawing bug rather
than a cursor bug. Both calls are now wrapped around `redraw_window`,
the single paint entry point. Confirmed fixed on EmuTOS **and** real
TOS 1.04 by A/B-ing the pre-fix binary against the post-fix one.

### Not a bug: red/green striping under Alt+arrow

While driving the mouse via TOS keyboard-mouse-emulation
(`xdotool key alt+Up`, the technique in this document's own testing
notes), real TOS 1.04 shows heavy red/green vertical striping. It is
**not** a RetroWP defect: it reproduces identically on the unmodified
pre-fix binary, never reproduces on EmuTOS, and does not occur at all
when the same session is driven with plain (non-Alt) arrow keys. Treat
it as an artifact of that input path on TOS 1.04, not as a regression.

## Multitasking gate: FreeMiNT + XaAES under ARAnyM (AFROS)

`ci_atari_matrix.sh` covers six real TOS/EmuTOS versions, and every one
of them is single-tasking. That is a structural blind spot, not a
coverage gap that more TOS images would close. `host/tools/ci_afros.sh`
boots the same `SMOKE.PRG` under ARAnyM running AFROS (FreeMiNT + XaAES
+ fVDI) to cover three things the single-TOS matrix cannot express:

- **AES discipline.** Omitting `wind_update(BEG_UPDATE/END_UPDATE)` or
  `graf_mouse(M_OFF/M_ON)` around drawing is merely *cosmetic* under
  plain TOS -- it corrupts the AES cursor save-under, i.e. "mouse
  droppings", which is exactly how that bug was found here (see the
  menu-bar section above). Under a multitasking AES the same omission is
  a correctness bug: another process can draw into the window
  mid-paint, and unbalanced BEG/END can wedge the screen semaphore. The
  fix shipped against the single-TOS symptom; this is what actually
  exercises the reason for it.
- **Real colour depth and resolution.** AFROS ships fVDI configured for
  ARAnyM, so 8/16-bit and large screens are reachable. The Atari colour
  path is a nearest-match into a small fixed palette and has never run
  above 4 bitplanes; `plat_draw_image` still assumes ST-low ceilings.
- **Memory protection.** `MEM_PROT=YES` in the environment turns on
  MiNT's MMU-backed process isolation, which catches handing private
  memory to another process (an OBJECT tree to XaAES, buffers via
  scrap/AV). Plain TOS has no such concept at all. This is a *runtime*
  BootstrapArgs knob -- no `--enable-fullmmu` ARAnyM rebuild needed.

The smoke binary needs no changes: ARAnyM implements the same Native
Features interface Hatari does, so `NF_STDERR`/`NF_EXIT` still make the
emulator process exit with the smoke's own status, and this stays an
exit-code harness rather than a log-scraping one. Verified in both
directions -- all 23 checks pass under XaAES with and without MEM_PROT,
and deliberately breaking one selfcheck constant produces
`AFROS CI: FAILED (exit 1)`.

The smoke is launched from XaAES's own `run` list, not from `mint.cnf`.
`mint.cnf` executes during kernel init, *before* the AES exists, which
would run every selfcheck single-tasking and quietly defeat the point.

### Why AFROS rather than a hand-built MiNT install

Two things make rolling your own painful, and AFROS solves both:

- ARAnyM's HostFS is provided by MiNT's `hostfs.xfs`, but MiNT itself
  lives on the HostFS drive -- a genuine chicken-and-egg. AFROS boots
  the kernel through ARAnyM's own NF bootstrap call
  (`Bootstrap = system/mintara.prg`) and side-steps it entirely. Going
  the other way needs a bootable AHDI-partitioned disk image; a bare
  FAT16 image is not enough (TOS wants an Atari partition table, not
  MBR), and `atari-hd-image` plus explicit geometry still did not
  enumerate here.
- fVDI has to match the emulated hardware. Lifting a real-hardware
  install is not sufficient: an attempt to reuse a Vampire/SAGA setup
  failed because its only fVDI driver was `saga.sys`, which does not
  exist under ARAnyM. AFROS ships a driver built for it.

AFROS also ships a working `emutos-aranym.img`. Worth knowing
separately: the image at `~/.aranym/emutos-aranym.img` on the
development machine bus-errors at boot (`addr=00e00000`), reproducibly,
with an untouched config and no fixture involved -- an environment
problem unrelated to this project.

The gate is deliberately NOT folded into `ci_atari_matrix.sh`: it asks a
different question and boots a whole operating system rather than a
single `.PRG`. It reaches a full XaAES desktop in under 35 seconds,
though, so it is cheap enough to run per-change rather than nightly. It
skips cleanly with a pointer to the project if no AFROS install is
present (`AFROS_FIXTURE`, default `~/src/afros`).

### Selecting a resolution headlessly: `fvdi.sys` is a script

This costs an afternoon if you assume otherwise, so: AFROS's
`drive_c/fvdi.sys` is **not a flat config file**. It is a branching
script. It prints a resolution menu, waits for a keypress, and jumps to
a label:

```
setkey 0
waitkey 1
casekey 0 res800
casekey 1 res1024
casekey 2 res1280
:res800
01r aranym.sys mode 640x480x8@72 assumenf irq accelerate xxxxxxx
goto font_specification
:res1024
01r aranym.sys mode 1024x768x32@72 assumenf irq accelerate xxxxxxx
```

Several `01r aranym.sys mode ...` lines are uncommented at once because
they are *alternative branches*, not a priority list -- editing them
changes nothing about which one runs. Headless there is no keypress, so
**`setkey N` is the selection**. Stock AFROS ships `setkey 0`, which is
why every attempt to reach a deeper colour mode by other means stays
stubbornly at 640x480x8. `setkey 1` gives 1024x768x32 true colour, which
is the entire reason for running under ARAnyM at all -- the Atari draw
path had never executed above 4 bitplanes before this. Note the file has
CRLF line endings, so a `sed 's/^setkey 0$/.../'` silently matches
nothing.

RetroWP renders correctly at 1024x768x32 and appears in the XaAES
taskbar as a peer of Tera Desktop, TosWin2 and GAME. An earlier
"text is clipped mid-word instead of wrapping" observation at 640x480
was **not** a defect: the window was simply wider than the visible
screen.

### The partial-redraw gate: `ci_afros_redraw.sh`

The first bullet above -- AES drawing discipline -- is the one that
motivated this whole testbed, and booting the selfcheck smoke does not
actually exercise it: nothing ever covers RetroWP's window.
`host/tools/ci_afros_redraw.sh` closes that. It boots `RETROWP.PRG` and
`WMREDRAW.PRG` (`host/tools/atari_wmredraw_probe.c`) side by side, has
the probe repeatedly open a window across RetroWP's text band and close
it again, and asserts that every pixel it covered comes back
byte-identical.

The cover/uncover cycle is driven from **inside** the emulated machine,
not by host clicks, for a concrete reason: ARAnyM under Xvfb does not
track host pointer motion at all. Neither an absolute `XWarpPointer`
(`xdotool mousemove`) nor a relative delta reaches the emulated mouse,
with or without X input focus -- the emulated cursor simply stays where
it was. The AES's own Alt+Arrow keyboard mouse emulation *does* work
under XaAES, but in coarse and non-uniform steps (~38px horizontally,
~18px vertically per press as measured here), which makes a taskbar
button an unreliable target. Driving it from a second AES process
sidesteps the host input layer entirely and is exactly reproducible.
This differs from the Hatari recipe, where Alt+Arrow plus a bare click
is the working technique.

Two details in the harness are load-bearing rather than incidental:

- **The probe runs one unmeasured warm-up cycle before the baseline
  screenshot.** Opening any window makes it the top window, and XaAES
  redraws the previously-top window's frame in its inactive colours --
  a real, correct state change that never reverts when the new window
  closes. Measured against a baseline taken before any of that, every
  cycle "fails" on ~33k pixels of *another application's* title bar and
  scrollbars while RetroWP itself is pixel-perfect. Baselining after one
  cycle makes it a steady-state-to-steady-state comparison.
- **The probe reports its own cover rectangle** over `NF_STDERR`
  (`WMREDRAW: rect X Y W H`), which the host translates by the ARAnyM
  window's *measured* position. ARAnyM places its SDL window at an
  offset of its own choosing (320,272 on a bare Xvfb root here), so
  assuming an origin is how an earlier hand-aimed attempt at this test
  clicked empty desktop and proved nothing. The Xvfb root is also made
  taller than the emulated screen, since at 1280x1024 the bottom of a
  1024x768 Atari screen -- RetroWP's whole status line -- fell outside
  the captured image.

Every phase transition is announced over `NF_STDERR`, but those markers
are **hints, not timing**. A first version ran `tail -F` on the log in
shell and screenshotted directly on each marker; markers arrived 5-8
seconds late (that lag was `tail -F`'s one-second poll plus each capture
serialising behind the previous one, not anything in the emulator), so
the "covered" grab consistently photographed an already-uncovered screen
and the "uncovered" grab caught the *next* cycle's cover window. It
looked exact and was not.

Each marker now starts a wait for a screen *predicate*: after `covered`,
poll until the region really differs from the baseline; after `restored`,
poll until the region stops changing between consecutive grabs, then
compare that settled frame. Settling is judged frame-to-frame and never
against the baseline, so the wait cannot launder a bad repaint into a
pass. Reading the log directly instead of through `tail -F` also brought
the observed lag down to 0.1-0.5s, and that figure is printed on every
run -- a lag creeping toward the poll timeout is what would quietly turn
this gate flaky.

That mistake surfaced as a loud failure rather than a false green only
because the harness asserts the cover actually happened before it
asserts anything about the restore. Worth copying into any other
screenshot-driven gate: check that the disturbance you are testing
against actually occurred, or "nothing changed" passes for the wrong
reason.

**Result.** 3/3 cycles pass with `MEM_PROT=NO` and 3/3 with
`MEM_PROT=YES` -- 141600 of 143360 pixels genuinely covered each cycle,
zero differing pixels on restore. RetroWP services a real partial
`WM_REDRAW` from an independent process and repaints the exposed region
from its own document model without corruption, which is the specific
behaviour the `wind_update`/`graf_mouse` discipline exists for and the
last part of this testbed's rationale that was still unproven.

### What true colour actually reports, and one open question

The probe prints `WMREDRAW: screen 1024x768 colors=256` on every run.
That number is `work_out[13]`, which is exactly what
`atari_screen_max_colors()` (`metrics_atari.c`) returns -- so **a
32-bit true-colour fVDI screen reports 256**, not 2 and not the real
depth. Printing it every run also proves the gate really ran at the
intended mode rather than silently falling back to `setkey 0`'s
640x480x8.

Three of the true-colour concerns this testbed was built to check are
settled by observation:

- `needs_80_column_warning` behaves correctly at 1024 -- no alert, since
  the threshold is 640.
- The fVDI font path works: text renders correctly at 1024x768x32, so
  `atari_ensure_gdos_fonts` and font selection are not EmuTOS-bitmap-
  font-specific.
- `rgb_to_vdi_color` works at 32bpp, but only because it is a two-entry
  luminance threshold returning `G_BLACK`/`G_WHITE` and this app never
  asks for anything else. A real colour feature needs a genuine
  nearest-match search.

`plat_draw_image` is **not** settled and is worth flagging: with
`colors = 256` it derives `nplanes = 8`, skips its own `nplanes < 2`
mono refusal, and hands `vro_cpyfm` a `fd_stand = 0` (device-specific)
source MFDB with 8 planes against a 32-bit chunky destination -- while
its `vs_color` pen programming has no meaning on a device with no
hardware palette. That may be fine (fVDI may convert), may produce
garbage, or may need `fd_stand = 1`. It has not been observed either
way here, because inserting an image needs a live `OFFLOAD_IMAGE`
round trip that this gate does not perform. The single-TOS matrix
cannot see it at all: there `nplanes` is 1/2/4 and genuinely matches
the device.

## Shutdown: AP_TERM and the recovery file

A multitasking AES asks a program to leave with `AP_TERM`. XaAES, MagiC
and N.AES send it from their task managers and at shutdown; gem4xe's
desktop Quit and `shel_write(SWM_SHUTDOWN)` send it too (its phase 123).
The AES only asks a program that has registered for it with
`shel_write(SWM_NEWMSG, NM_APTERM)`. RetroWP registers right after
`appl_init`: on AES 3.99 and up, and always on gem4xe.

**When asked, RetroWP asks the writer nothing.** It used to put
up the same "Unsaved changes will be lost" alert as File > Quit. But an
alert blocks the program while the shutdown's timeout runs (XaAES's is
a few seconds), and the AES then calls the program unresponsive and
kills it, work and all. So now:

- **No unsaved changes:** leave at once.
- **Unsaved changes:** write the document, with its pictures, to
  `RETROWP.REC` beside the program, without marking it saved, and leave.
- **The copy cannot be written** (disk full, write-protected): answer `AP_TFAIL`
  (error `EWRITF`), which stops the shutdown. Only then does an alert
  say why, since by then nothing is waiting on the program.

**The next start** finds the file before anything else is opened and
says "Unsaved changes to NAME". The writer
chooses **Recover** (the default) or **Use saved**; for an untitled
document the second button is **Discard**. Recover loads the changes
under the document's old name and format, still marked unsaved, and
takes precedence over a file named on the command line. Use saved
deletes the copy and opens the file as it was last saved.

**When the file goes.** It belongs to the document it was written from
or recovered into, and is deleted when that document is saved, or when
the writer answers "Discard changes" for it. A recovery file this run
did not write and has not offered is never deleted except by the
writer's answer to the offer.

The file is a three-line header (magic, `path=`, `rtf=`), an empty
line, then RTF; `platform/common/recovery.h` describes it. One slot
beside the config file, rather than a copy beside each document, works
for an untitled document and one from a write-protected floppy.

Tested by `host/tests/test_recovery.c` (the rules, each one broken once
to see a test fail) and on the machine by `wp_atari_recovery_selfcheck`
in `SMOKE.PRG`: AP_TERM through the real dispatch and real GEMDOS
files, on every TOS image in the matrix and under XaAES.

## Help menu, and menu dispatch through the action registry

Two long-standing gaps in one change, both flagged in this file already:
M8.5's Help system shipped with "no Help menu item this pass", and the
same milestone's action registry -- which this backend *introduced* --
was never adopted by this backend's own menu path.

### The registry finally drives the menu

`MN_SELECTED` was a hand-written `switch` on raw `WP_MENU_OBJ_*`
indices, case-for-case duplicating what `wp_dispatch_key` already did
through `invoke_action()`. That is exactly the duplication the registry
existed to end, and the two copies had already drifted apart in two
visible ways:

- The menu arm redrew after some actions and not others. Save,
  Thesaurus and Chat each pop a `form_alert` the AES does not restore
  behind, so their alert residue stayed on screen until something else
  happened to trigger a repaint.
- Spell Check, Thesaurus, Grammar Check and Chat were reachable **only**
  from the menu. They were absent from `invoke_backend_action`, so no
  keymap scheme could ever expose them however it bound its keys.

Dispatch is now a table (`g_menu_actions`) rather than a switch, so
`menu_action_map_selfcheck()` can walk it and prove both directions on
target: every mapped object is a real `G_STRING` leaf of the tree and
every mapped id resolves in the registry; and every registry action
filed under a group this backend builds a title for is either mapped or
explicitly exempt. The backward direction is the one that matters for a
*shared* registry -- Amiga and Mac build their menus by folding over
`g_wp_actions[]`, so they pick up a new action automatically, and this
hand-built tree would otherwise be the one backend that silently didn't.

Three actions are deliberately exempt, each with its reason in
`action_exempt_from_menu()`. Two of them are worth restating: this
backend's Format menu is deliberately **finer**-grained than the
registry, offering explicit Size +/- and Align Left/Center/Right where
the registry has one cycling "Size..." and one cycling "Alignment...".
A 1:1 mapping would be a downgrade, so those items stay local and the
registry actions stay reachable by their own Ctrl shortcuts.

Redraw is now unconditional after any menu dispatch (except when the
help viewer just opened and painted itself, or when quitting), rather
than a per-action list of which items dirty the window. `redraw_window`
is idempotent, so "always" is both simpler and more correct -- the same
conclusion the Mac backend reached independently.

### Bug 3: menu titles must be contiguous array indices

Adding a sixth title broke dropdown erasing outright. Traversing the
menu bar left **every** box the cursor passed painted on screen at once,
each clipped by the next -- Desk, File, Edit, Tools, Format and Help all
visible simultaneously.

The cause is a rule this very file already recorded, from a direct read
of EmuTOS's `aes/gemmnlib.c`, and which was then not applied:

> `menu_sub()` … given a title's object index `ititle`, it walks
> `tree[tree[THESCREEN].ob_tail].ob_head` forward via `ob_next` exactly
> **`(ititle - THEACTIVE - 1)`** times to find that title's dropdown box

That is **array-index arithmetic on the title**, with no link involved.
Help was first *appended* at index 40 -- deliberately, to avoid
renumbering, which has broken this tree twice before. `40 - 2 - 1 = 37`
steps down a chain with six children, so the AES walked off the end and
stopped erasing dropdowns entirely. At index 8 (immediately after
Format) the arithmetic gives `8 - 2 - 1 = 5`, the sixth child of
DROPDOWNS, which is Help's box.

**Every menu title must therefore be a contiguous array index starting
at `WP_MENU_OBJ_DESK_TITLE`, in menu-bar order.** The dropdown *boxes*
were already in the right relative order, so only the title had to move;
indices 8..39 shifted up by one.

Two things about how this was found are worth keeping:

- **No selfcheck could see it.** Every chain was valid, `ob_head`/
  `ob_tail`/`ob_next` all consistent, counts right, `OF_LASTOB` in the
  right place -- the whole 6-image matrix passed green, and so did both
  AFROS gates. Nothing was structurally wrong; the AES simply addressed
  the tree by a rule the structure doesn't encode.
- **It took a real screenshot plus an A/B.** A cursor traverse under
  Hatari showed the trail; the pre-change binary run through the
  *identical* input path showed none. Input speed (250ms/press, 4s
  settle), RAM (`--memsize 4`), and the cursor's final resting position
  were each ruled out by direct experiment, and a variant with the Help
  objects present-but-unlinked was clean -- which localised it to
  linking a sixth title/box pair, not to the objects existing.

`wp_menu_tree_selfcheck` now asserts the contiguity arithmetic directly,
and walks the title and box chains in lockstep checking that each box
shares its title's `ob_x` and that both chains close on their parent at
the same step. A seventh title added in the wrong place now fails there
instead of on someone's screen.

### Growing the OBJECT tree without breaking it

The two array-position rules that *are* real were both handled and are
both asserted:

- `OF_LASTOB` marks the last object **in the array**, and there must be
  exactly one. It moved off Align Right onto the final Help item.
  `wp_menu_tree_selfcheck` counts them across the whole array *and* now
  pins that Align Right specifically no longer carries it -- a stray
  extra is the exact shape of the bug that once hid every dropdown from
  the AES.
- Contiguity is load-bearing for the AES-reserved Desk block (now
  11..18), which `menu_fixup()` patches by index arithmetic, and -- as
  Bug 3 above cost an afternoon to rediscover -- for the run of menu
  titles.

`WP_ATARI_MENU_TITLES` 5 -> 6 and `WP_ATARI_MENU_DISPATCHED_LEAVES`
19 -> 22. Those counts guard less than they used to now that dispatch is
a walkable table, but they still catch the one case the table cannot: a
leaf added to the tree that is in *neither* the table nor the local-item
list, i.e. drawn, highlightable, and silently inert.

### Three entry points, one document

The Help menu carries Contents, Editing Keys and Format Keys -- not new
content, just three doors into `docs/help/retrowp.help`, which already
had a node per topic. On a 1MB ST driving a pager with the keyboard, one
menu pick instead of F1-then-follow-a-link is a real difference.

The action -> node mapping (`wp_action_help_node` in
`platform/common/actions.c`) is **shared**, not repeated per backend, and
that is deliberate: `wp_help_doc_find_node` falls back to node 0 on a
miss, so a typo or a renamed `@node` does not crash and does not log --
every Help item just quietly opens the index page instead of the topic
it names. Nothing structural is wrong, so no on-target selfcheck can see
it. `host/tests/test_menucheck.c` pins the names against the real parsed
document instead (verified to fail when a node name is deliberately
mistyped).

Because the registry is shared, Mac, Amiga and DOS gained the same two
entries at the same time; each backend's `invoke_backend_action` grew a
single Help arm keyed off that mapping rather than a case per node. DOS
has no menu bar and none of these actions carries a shortcut byte, so
nothing dispatches them there today -- wired anyway so a keymap scheme
emitting one works rather than silently doing nothing.

### Build-system gotcha found here

`make` in this project has **no header-dependency tracking**, and it bit
this one change twice -- both times as a *confusing false failure*, not
an obvious one:

- Adding the two enum values to `actions.h` left
  `build/platform_common/menucheck.o` compiled against the old
  `WP_ACT_COUNT`; its `wp_action_find((wp_action_id)WP_ACT_COUNT)` bounds
  check compiled to `wp_action_find(17)` while the freshly-built
  `actions.o` had 19 rows, so a valid row came back where NULL was
  expected and `wp_menu_model_selfcheck()` failed a host test.
- Renumbering `WP_MENU_OBJ_*` left `atari_smoke.o` sending the OLD index
  for `WP_MENU_OBJ_FILE_QUIT` while `app_shell.o`'s dispatch table held
  the new one. The synthesized `MN_SELECTED` matched no table row, quit
  was never requested, and **all six TOS images plus the AFROS gate went
  red against a completely correct tree.**

In both cases the code was right and the object files merely disagreed
about a constant. A false red is worse than a slow build: it trains you
to distrust the one gate that has actually caught real regressions here.

**Until `-MMD -MP` lands: clean-build (`rm -rf build bin`) after any
shared-header change, and treat a failure that appears immediately after
a header edit as suspect until a clean build reproduces it.**

## The caret: this backend never drew one (T162)

`paint_document` rendered every laid-out line of every paragraph and the
vi-mode status bar, and drew **no cursor marker at all**. Not a
misplaced one -- there was no `is_cursor_para` guard, no `v_bar` for a
caret, nothing anywhere in the function. Found while fixing the Mac
caret (T157) by checking whether this backend had the same defect before
copying its approach. It had a bigger one.

The obvious cost is that you cannot see where typed text will land. The
less obvious one matters more: it made every cursor-related defect here
**structurally invisible to screenshot verification** -- which is the
technique that actually caught the menu bug (Bug 3 above) and the Mac
caret bug, both of which passed every selfcheck first. A backend that
draws no caret cannot fail a caret screenshot.

State across the four backends when this was found:

| Backend | Caret |
| --- | --- |
| DOS | correct -- but only because a fixed-cell font makes the column a pure byte count (`cursor_col_in_line`), no measuring |
| Mac | hardcoded to the left margin, and anchored an ascent too high (fixed, T157) |
| Amiga | the same two defects verbatim (T161, blocked on its startup crash) |
| Atari | **none at all** |

### What was added

Column from `wp_line_cursor_x_twips` (`engine/src/justify.c`, added by
T157 -- see `docs/layout.md`), fed the same `extra_twips` the fragment
walk above it uses, so a JUSTIFY line's stretched gaps count identically
in the caret and in the glyphs. Two details specific to this backend:

- **Height comes from the line's own `height_twips`, not `ascent_px`.**
  `ascent_px` is carried across loop iterations from whichever run last
  opened a font, so on an empty paragraph -- a blank line, or a
  brand-new document -- nothing in the fragment walk ever sets it and
  the caret would collapse to a stub. Spanning the line box is also
  simply the more honest definition. (Mac still uses `ascent + 2` and
  therefore still carries that dependency -- reachable there only by
  opening a file whose very first line is blank, since no "New document"
  action exists in the registry at all. Filed, not fixed here.)
- **Drawn through `plat_fill_rect`**, not a raw `vsf_color`/`v_bar`
  pair, so it goes through the same colour abstraction as every other
  fill; black resolves via `rgb_to_vdi_color`'s own 384 threshold.
  Nothing extra is needed for the AES: `redraw_window` already brackets
  the whole call in `wind_update`/`graf_mouse(M_OFF)`, and a caret drawn
  outside that bracket would corrupt the save-under buffer -- exactly
  the mouse-droppings failure documented in Bug 2 above.

2px wide rather than Mac's 3: ST Low is only 320px across, so a caret is
a visibly larger share of a character cell here, and 2px still reads
clearly at ST High's 640x400.

### Verified on-target

`wp_atari_layout_selfcheck` gained a caret bar, so this is gated in CI
rather than screenshot-only. It can't hand-compute real advance widths
(the same limit the JUSTIFY bar next to it has), so it asserts the
relations the paint loop depends on: the caret is 0 at a line's first
byte, exactly the line's measured width at its last, never leaves that
range, and advances strictly monotonically in between. It checks line 0
of a paragraph that **wrapped**, so "0 at the line's start" is a real
claim about the line's origin rather than something a paragraph-relative
measurement would satisfy by accident. Confirmed to fail against a
stubbed `wp_line_cursor_x_twips` -- on real hardware under Hatari, not
just on the host.

Real screenshots under Hatari (EmuTOS 512k, med-res, 2x zoom, so 16px
per character), keyboard only -- no mouse, so none of the Hatari
relative-vs-absolute pointer trouble applies:

| Keys | Cursor offset | Expected x | Measured |
| --- | --- | --- | --- |
| `gg` then `w` | 5 (`is`) | 80 | 82 |
| `w` | 8 (`RetroWP`) | 128 | 130 |
| `w` | 15 (`,`) | 240 | 242 |

`0` returns a frame pixel-identical to document-start, and the startup
frame shows the caret immediately after `of GEM.` -- this backend loads
with the cursor at document END (see T160's cross-backend
inconsistency), so even the very first frame is a non-trivial caret
position that a left-margin-pinned caret would visibly fail.

## `SERIALTST.PRG`/`CONVERTST.PRG` had not linked for a long time (T168)

`make atari-serial-smoke` and `make atari-convert-smoke` both failed at
link with ~15 undefined references (`wp_help_view_init`,
`wp_help_doc_parse`, `wp_keymap_cursor`, `wp_config_load`,
`wp_app_ctx_init`, ...). Both rules listed `ATARI_PLATFORM_OBJ`,
`ATARI_ENGINE_OBJ`, `ATARI_TRANSPORT_OBJ` and `ATARI_SERVICES_OBJ` but
**not `ATARI_COMMON_OBJ`**, which `RETROWP.PRG` and `SMOKE.PRG` both
have. `ATARI_PLATFORM_OBJ` contains `app_shell.o`, which has referenced
`platform/common` symbols ever since M8.5 introduced the help viewer,
keymap and app context -- so these two rules went stale then and stayed
broken.

The cost was not the build error, which nobody was hitting, but what it
took down with it: `ci_atari_serial.sh` and `ci_atari_convert_serial.sh`
each begin with those `make` targets under `set -e`, so **M6 T6.3's and
M7 T7.4c's on-target proof that the offload protocol survives real
RS-232 had not been runnable at all**. Both gates pass again with the
one-word fix, including the newer flow-control assertions
(`serial:<device>:<baud>[:<flow>]`, `tcp:` correctly `WP_UNSUPPORTED`).

Rule for anything added later: a `.PRG` that links `ATARI_PLATFORM_OBJ`
needs `ATARI_COMMON_OBJ` too.

## The matrix booted `SMOKE.PRG` and nothing else (T169)

`SMOKE.PRG` links the same engine but never installs a menu bar, never
opens a window and never runs the paint loop. An app completely broken
for a user passed 6/6. This is the same gap T158 found on the Amiga,
where the app gate that closed it found two real defects (T164) on its
first run.

`run_atari_app_once` (`host/tools/atari_ci_lib.sh`) now boots the real
`RETROWP.PRG` against every TOS image, asserting **three independent
signals, none of which parses a screenshot**:

1. `C:\RETROWP.ALV` appears -- menu bar installed, window open, sample
   document laid out, event loop reached.
2. its event **count advances** after real injected keystrokes -- still
   scheduling, still reading the keyboard. Deliberately not a log grep:
   Hatari does not report a guest CPU fault in any greppable form the
   way amiberry does, and a wedged event loop raises no exception for
   any log to record.
3. its **painted-fragment count is nonzero** -- the paint loop actually
   put document text on screen. Signals 1 and 2 both pass for an app
   that comes up, paints its chrome and then shows an empty page; the
   DOS backend was found doing exactly that (T171) while this gate was
   being built, which is why this third signal exists at all.

The app writes the marker only when a `C:\RETROWP.CI` trigger file
exists, so a real user's boot never touches the disk for it. The GEMDOS
`--harddrive` directory is a real host directory, so both markers are
read straight off the host with no emulator cooperation. 8.3 names are
mandatory -- a longer name is silently truncated by GEMDOS and the host
then polls forever for a file that never appears.

**Both failure modes were verified, not assumed.** Substituting
`SMOKE.PRG` for `RETROWP.PRG` fails on signal 1 (`sentinel MISSING`);
disabling the in-loop heartbeat fails on signal 2 (`sentinel present`,
count `0 -> 0`). A gate nobody has watched fail is not a gate.

### Harness trap: poll for the marker's CONTENT, never its existence

The first version of this gate polled with `find -iname RETROWP.ALV` and
reported `sentinel MISSING` on a perfectly healthy app whose window,
menu bar and marker file were all demonstrably present. `find` sees the
file the instant `fopen(..., "wb")` creates it -- **before** `fwrite`
and `fclose` have put any digits in it. The gate won that race, read an
empty file, and concluded the app never started.

Poll until the marker parses as a number. That is self-synchronising
and needs no sleep-and-hope anywhere. The same applies to the DOS and
Mac gates, which share the contract.

Two related bounds worth keeping: the poll deadline is **wall-clock**,
not an iteration count (each pass spawns `find`/`awk`, so an iteration
is not a fixed unit of time -- "1500 iterations" silently meant anywhere
from 150s to 250s depending on host load), and Hatari is **not** wrapped
in `timeout` when backgrounded, because `$!` would then be `timeout`'s
PID and the `kill -9` would reap the wrapper while orphaning a real
Hatari process per matrix entry.

## Printing from the MiSTer ST core (2026-11-07)

RetroWP on the MiSTer AtariST core printed through the gateway (File >
Print, the gateway's printer), with RETROWP.PRG on a floppy image and the
core's MFP serial port on the MiSTer's /dev/ttyS1, relayed by
`host/tools/mister/pace_relay.py 9600 0` over a USB-serial cable to the
gateway Pi. Unlike the MacPlus core, the ST core honours the baud rate
RetroWP programs (9600 here) and needs no pacing. What the runs found:

- **A stray byte as the port opens.** The MFP sent one 0xFF a second
  before the HELLO; the gateway took it for a frame and dropped the
  session. The gateway now resyncs on the magic, as wire.c does.
- **A slow Print dialog.** The gateway ends an idle session after 120 s;
  a request sent after that was refused, and RetroWP waited out its own
  two-minute timeout. Over serial the gateway now serves a request that
  arrives without a fresh HELLO.
- **A printer port with no printer.** With no gateway, Print fell back
  to PRN:, and TOS waited on every byte of an empty Centronics port --
  the program looked hung. RetroWP asks Cprnos() first now and says the
  printer is not ready.
- **Messages.** A one-option plat_dialog_choice is a form_alert now
  (retroplat), not the choice form with the message on its title line.
- The MGL floppy mount does not take on that core release; mount through
  the OSD. The card's default ST config boots a game VHD whose
  DESKTOP.INF has no floppy icon (Options > Install Disk Drive). Use
  medium resolution: in low, RetroWP warns and the layout is cramped.

## SpeedoGDOS's FX80 driver and polygons (2026-11-10)

Printing a drawing (T16.4) through SpeedoGDOS 5 and FX80.SYS under
Hatari (TOS 1.04) bus-errored at once: `Bus Error writing at address $0,
PC=$15b552`, opcode `$32C4` (`move.w d4,(a1)+` through a null `a1`). The
PC lies above RetroWP's own text, data and bss -- in what GDOS loaded
when the printer workstation opened, the driver. Bisected with
one-primitive drawings: a single four-point `v_fillarea` crashes; a
one-pixel `v_pline` prints. The November finding that `vsl_width 3`
writes to address 0 is very likely the same fault: the driver draws wide
lines through its own polygon fill. Not yet tried on a real machine or a
second SpeedoGDOS driver, so whether it is the driver, SpeedoGDOS or
Hatari stays open.

What RetroWP does about it:

- Wide lines never reach the VDI as wide lines on any machine: the
  engine strokes them as polygons (drawing.c), and retroplat's ST
  backend draws only one-pixel `v_pline`s.
- Under SpeedoGDOS (no NVDI cookie -- the same test that picks runs over
  a raster copy for pictures) the printer gc sets `polys_by_spans`, and
  `plat_fill_polygon` fills a row at a time through `v_bar` instead of
  `v_fillarea` (retroplat's `plat_polygon_by_spans`).
- The same driver prints nothing for a one-row *patterned* `v_bar` (a
  solid one prints, and tall patterned bars -- paragraph shading -- do
  too): its patterned bars seem to stop a row short. On a
  `polys_by_spans` gc a one-row shade goes two rows tall. A clip to the
  row with the bar started on its 16-row boundary changed nothing.

NVDI 5 (MagiC, PCL.SYS) fills polygons natively and prints a drawing
cleanly at 300 dpi.

The screen decoder's stripes (`spd/epson2png.py`) are its own: it plots
the FX80's 144 rows an inch on a 1/216" grid, so every third row is
empty in solid areas and text alike. They are not in the print.

## Where RetroWP keeps its files (M20 T20.3)

The baseline machine is a 1 MB ST with floppies and no hard disk, so no
C:. Everything RetroWP kept used to be at `C:\`, and on that machine the
configuration, the dictionary, the recovery file and the clipboard all
failed, and every file selector opened on a drive that is not there.

- **Home** is the drive and folder RETROWP.PRG was started in, read
  once at start-up with `Dgetdrv`/`Dgetpath` (the desktop makes a
  program's folder current before it runs it, which `CLIPART\` already
  relied on). `RETROWP.CFG`, `WPSPELL.DIC`, `RETROWP.REC` and the
  picture cache (`WPIMG###.TMP`) live there. For an install from
  before, the configuration and dictionary are still read from `C:\`
  when there is a C: (`Drvmap`) and none beside the program; anything
  written goes beside the program. `WPCJK.FNT`, the Japanese drawings
  (216 KB), is looked for the same way, or in Settings' dictionary
  folder (`datadir=`): beside a 505 KB RETROWP.PRG it no longer fits a
  720 KB floppy, so on a floppy machine it goes on a second disk.
- **The clipboard** follows the Compendium's protocol: the AES's
  directory from `scrp_read` (a trailing backslash added if a program
  left it off); if there is none, or it is not there, `\CLIPBRD\` is
  made on the boot drive (`_bootdev`) and registered with `scrp_write`;
  `SCRAP.*` there is deleted before `SCRAP.TXT` is written.
- **The file selector** opens in the document's own folder with its
  name (so Save As offers where it came from), and otherwise in home.
- The self-checks and the CI markers keep `C:\`: they run in the CI
  harness, whose drive is C:.
