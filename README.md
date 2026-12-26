# RetrWrks

An office suite for vintage computers, in the line of Atari Works and
AppleWorks. The name is eight letters, so it fits 8.3 on every machine it
runs on. Each program in it has its own name:

| program | what | state |
|---|---|---|
| **RetroWP** | word processor | runs on the Atari ST, Amiga, Mac, DOS and Unix (this README) |
| RetroSS | spreadsheet | planned |
| RetroDB | database | planned |
| RetrWrks | the launcher: a new document, spreadsheet or database? | planned |

## RetroWP

An open-source, portable word processor for vintage platforms, built around
a single, platform-independent document model written in strict, portable
C89. One engine, one document model, one backend per machine — no
per-platform forks of the logic, ever.

**Primary target:** Atari ST (1MB, plain TOS).
**Also runs on:** Amiga (MUI), Mac Classic (Toolbox/QuickDraw), DOS
(text-mode, Open Watcom), and a Unix terminal: Amiga UNIX (AMIX) and Atari
System V on the TT030, and any curses for trying it out on Linux. The Atari
8-bit (through [gem4xe](https://github.com/slaapliedje/gem4xe)) runs it too,
not yet released.

It writes in English and the Western European languages, **Greek,
Cyrillic (Russian, Ukrainian, Belarusian) and Japanese** (kana typed by
romaji and turned into Kanji), on screen, on paper and in its files.

Each machine starts with the keys of the word processor its owners knew —
Atari Works on the ST, Final Writer on the Amiga, WordStar on DOS,
WordPerfect on Unix — and any of seven schemes (those, plus vi, Emacs and
Word) is a line in the settings.

A companion "offload" service (Raspberry Pi + local LLM, or any modern
machine) handles heavy features — grammar checking, large-dictionary
spelling, thesaurus, ODT/PDF conversion, image downconversion — over a
serial/TCP link, so the low-RAM machines stay lean and every feature still
works standalone when nothing is attached.

## Screenshots

Real emulator captures of the actual `RETROWP` binary — not a mockup, not
the smoke-test harness — each showing the same document: the character
sheet in `host/tests/fixtures/CHARSHT.RTF`, in Page View fitted to the
window's width on the graphical machines (DOS and the Unix terminal show
it in their text-mode view).

| Atari ST, high resolution (Hatari, TOS 2.06) | Amiga (amiberry) |
| --- | --- |
| ![Atari ST](docs/screenshots/atari.png) | ![Amiga](docs/screenshots/amiga.png) |

| Mac Classic (BasiliskII) | DOS (DOSBox) |
| --- | --- |
| ![Mac Classic](docs/screenshots/mac.png) | ![DOS](docs/screenshots/dos.png) |

And on Unix: `xretrowp`, the Motif version, linked as the package installs
against each machine's own Motif, and `retrowp` on a terminal.

| Atari System V, its own Motif 1.1 (Hatari TT030; shown over the network under mwm) | AMIX 2.1, amigaux's Motif, on its own screen under twm (Amiberry) |
| --- | --- |
| ![Atari System V](docs/screenshots/asv_motif.png) | ![AMIX](docs/screenshots/amix_motif.png) |

| The terminal version (here built for Linux, in an xterm) |
| --- |
| ![RetroWP on a terminal](docs/screenshots/unix_term.png) |

And on Linux, `eretrowp`, built on the Enlightenment libraries and wearing
the desktop's own theme:

| ResurrectionE (Enlightenment DR13.3) |
| --- |
| ![RetroWP on ResurrectionE](docs/screenshots/linux_efl.png) |

And on paper: the same sheet printed from the ST, as PostScript.

![The character sheet printed from the Atari ST](docs/screenshots/atari_print.png)

## Why

Every vintage word processor for these machines was written from scratch,
once, for that machine. RetroWP instead has exactly one document model,
one editing engine, one layout engine, one set of format importers/
exporters — and four thin platform backends that each implement a small,
frozen `platform.h` seam (fonts, drawing, files, clipboard, timer,
transport). Porting to a new machine means writing that seam, not
re-deriving word wrap.

## Prime Directives

These rules (from `CLAUDE.md`) are non-negotiable and enforced by the
build itself, not just convention:

1. **The engine contains zero platform calls.** No GEM, no MUI, no
   Toolbox, no DOS. It talks to the outside world only through
   `platform.h`.
2. **The internal document model is the single source of truth.** Every
   format (plaintext, RTF, ODT, PDF) is an importer/exporter around it.
3. **Never dump raw structs to disk or the wire.** All persistence and
   protocol messages use explicit, defined byte order (big-endian).
4. **Font metrics are reached only through the metrics abstraction.**
   Layout code never calls a platform font API directly.
5. **The 1MB Atari ST plain-TOS build is the baseline.** A feature that
   can't degrade gracefully at 1MB is tiered (RAM-gated) or offloaded,
   never assumed.
6. **Everything in the engine builds and unit-tests on a modern host**
   with a stub platform backend. Off-target testing is first-class.

`platform/common/` (shared UI scaffolding — action registry, app context,
status line, help viewer) is compiled by *every* target's own toolchain,
including the host. A stray native `#include` in that directory breaks
the host build immediately, since no such header exists there — the rule
is structural, not just documented.

## Status

Every milestone through **M19 (paragraph styles, footnotes, columns)** is
complete: document model, editing, layout/pagination, the four original
platform backends, switchable keybinding schemes (vi, Emacs, WordStar,
WordPerfect, MS Word–style), find & replace, RTF/Markdown/ODT/PDF/TXT
import-export, offload transport with grammar/spell/thesaurus/chat/image
ops, and pictures on every backend. Along the way:

- **M16, page furniture:** paragraph borders and shading, tables, frames,
  vector drawings (GEM and Windows metafiles read on the machine), bitmaps
  read on the machine (GEM IMG/XIMG, IFF ILBM/PBM, MacPaint, PCX, BMP) and
  bundled clipart.
- **M17, Atari Works:** `.STW` documents open, with their pictures, the
  text in their drawings, and their headers and footers.
- **M18, mail merge:** fields from a data file into letters, labels, or
  straight to the printer a record at a time.
- **M19, desktop publishing in the word processor:** named paragraph
  styles, footnotes, Page View with zoom and a layout grid, newspaper
  columns, layout measured as it will print, 21 paper sizes, envelopes,
  CD/DVD labels, label sheets, and scroll bars and a UI scale everywhere.

And since M19:

- **M20, hardening:** an audit of the engine, the shells, the platform
  library and the gateway, each fix with a test shown to fail without it.
- **M21, never lose a document:** an unsaved marker, safe saves,
  autosave to a recovery file offered after a crash, settings, a DOS menu
  bar, and storing documents on the Pi.
- **M24, Greek:** Word (`.docx`) documents in and out through the
  gateway, a Greek font on the bitmap screens, code page 737 on DOS, and
  a Greek keyboard layout.
- **M25, the Pi's AI:** grammar checking and chat answered by a small
  local LLM on the Raspberry Pi itself.
- **M26, Cyrillic:** Russian, Ukrainian and Belarusian shown, typed
  (ЙЦУКЕН), printed and saved on every machine; Bulgarian and Serbian show
  and print.
- **M27, Japanese:** kana and Kanji on every screen (a 16×16 Kanji font
  read from disk, so the 1MB ST can afford it), lines broken without
  spaces, kana typed by romaji and converted to Kanji from a dictionary on
  the machine or on the Pi, a second font on DOS, Japanese on paper, and
  Shift-JIS/EUC text, RTF and `.docx` files.
- **M28, Unix on the 68k:** the host test suite passes on AMIX and Atari
  System V. RetroWP runs there on a terminal (curses), and as `xretrowp`,
  a Motif program with windows, menus and the mouse. Both machines have an
  automated gate, and a `pkgadd` package that links RetroWP as it
  installs, against the system's own libraries.
- **M29, the Amiga's other toolkits:** besides MUI, RetroWP builds for
  ReAction (OS 3.2 and later) and for plain GadTools.
- **M30, Atari Works parity and what it made you do by hand:** type
  macros, style sheets, outline text, a title page, tab leaders, a table
  of contents and an index, margin notes, pictures stacked over each other
  and booklets.
- **M31, DOS overlays:** rarely used code loads when it is needed, giving
  the 640K machine room for the document again.
- **M32, translating a document on the Pi:** a whole document, long ones
  in parts, into the language chosen, with undo.
- **M36, Sinclair machines:** retroplat runs on the ZX Spectrum, the
  Spectrum Next and the QL, and RetroWP itself runs on the QL.

See [`docs/milestones.md`](docs/milestones.md) for the full history.

Released (binaries in the [v0.40.1 release](https://github.com/slaapliedje/retrowp/releases/tag/v0.40.1),
which carries everything up to the drawing tools of M40): the Atari ST,
Amiga (MUI), Mac Classic, DOS, and one package for AMIX and Atari System
V. The other versions below are built from source.

| Backend | Status | Rendering |
| --- | --- | --- |
| Atari ST | ✅ released | Real VDI text + indexed-bitmap blit |
| Amiga (MUI) | ✅ released | Real graphics.library text + indexed-bitmap blit |
| Amiga (ReAction, GadTools) | 🚧 runs; not yet released, and no automated gate | The same drawing as MUI's, under the other toolkits |
| Mac Classic | ✅ released | Real QuickDraw text + dithered 1-bit blit |
| DOS (text-mode) | ✅ released | Real B800 text; images shown as a bracketed marker (no addressable graphics exist in text mode) |
| Unix terminal (AMIX, Atari System V; Linux for testing) | ✅ released, as a `pkgadd` package for AMIX and Atari System V | curses: colour where the terminal has it, reverse video on a VT100; the nearest plain letter where a character can't be shown |
| Unix, Motif (`xretrowp`) | ✅ released, in the same package | Xlib text and pictures in a Motif window |
| Linux, EFL (`eretrowp`) | 🚧 runs under X11; not packaged yet (`make efl`) | FreeType text and pictures in an Elementary window |
| Sinclair QL | 🚧 runs (sQLux, MAME); not yet released | The text-mode shell on QDOS's screen; needs about 800K for a large document |
| Atari 8-bit ([gem4xe](https://github.com/slaapliedje/gem4xe)) | 🚧 runs on the machine, not yet released | The ST's GEM shell, on GEM for a 65816-accelerated XL/XE — see [`docs/gem4xe-port.md`](docs/gem4xe-port.md) |
| Apple IIGS | 🚧 engine compiles (ORCA/C); backend not started | — |
| Commodore 900 | 🚧 planned; will share the Unix terminal backend | — |

### What's planned

- **What [`docs/gap-analysis.md`](docs/gap-analysis.md) found:** the
  rest of Atari Works' word processor (a spelling dialog, print copies
  and page range, Go to page), and printing and the Pi's network link on
  the machines still without them.
- **The old formats, both ways (M33):** saving WordStar and Atari Works
  files as well as opening them, and more besides, PageStream among them.
- **More Unix systems (M37):** Solaris, IRIX, HP-UX, AIX and A/UX.
- **RetroWP-lite (M38):** a smaller program for 8-bit machines and CP/M.
- **The Pi's AI end to end:** grammar check and chat from a real TT030
  over serial (T25.3), and Whisper dictation on the Hailo accelerator if
  it can be had (T25.4).
- **Never lose a document, the rest:** syncing the Pi's store to cloud
  and network storage through rclone (T21.8), and Help > Keyboard
  Shortcuts for the scheme in use (T21.9).
- **The manual, written in RetroWP:** a PDF device beside the PostScript
  one, and the manual as a RetroWP document rendered by RetroWP (M22).
- **RetrWrks, the suite:** RetroSS (spreadsheet), RetroDB (database) and
  the launcher that asks which kind of document you want (M23).
- **More scripts:** Bulgarian and Serbian keyboard layouts; more
  scripts after, built as data tables the way Greek, Cyrillic and Japanese
  were ([`docs/multilingual.md`](docs/multilingual.md)).
- **More machines:** the Apple IIGS (GS/OS 6) and the Commodore 900
  (Coherent), and a release of the Atari 8-bit build.

## Repository Layout

```
engine/     Portable C89. Document model, editing, layout, formats,
            offload client. Zero platform calls.
platform/
  common/   Shared UI scaffolding (actions, status line, help). May call
            platform.h; may never #include a native header.
  atari/    Atari ST backend (GEM/VDI, m68k-atari-mint-gcc)
  amiga/    Amiga backend (MUI, m68k-amigaos-gcc)
  mac/      Mac Classic backend (Toolbox/QuickDraw, Retro68)
  text/     The text-mode shell DOS and Unix share, on retroplat's
            text-cell seam
  dos/      DOS: what differs from Unix (paths, printer, text mode)
  unix/     Unix terminal: the same, for AMIX, Atari System V and curses
services/   Standalone algorithmic modules (spell, grammar) -- pure C,
            data-driven, no UI, no platform calls. Shared everywhere.
offload/    The gateway (Pi or any modern machine) + the wire protocol
            shared with the engine's own offload client.
host/       Test harness, stub backend, and per-platform CI tooling for
            building and testing everything on a modern PC.
docs/       Design docs, per-format notes, per-platform bring-up notes,
            and the full milestone log.
```

## Building & Testing

### Host (portable engine + tests)

```sh
make test
```

Builds the engine, `platform/host` stub backend, and the full test suite
against strict C89 flags, then runs it. No cross-compiler needed for this.

### Atari ST

Requires `m68k-atari-mint-gcc` on `PATH` (override with `ATARICC`).

```sh
make atari                 # -> bin/atari/RETROWP.PRG
make atari-smoke           # -> bin/atari/SMOKE.PRG
host/tools/ci_atari.sh     # boots it under Hatari + EmuTOS, checks PASS/FAIL
host/tools/ci_atari_matrix.sh   # same, across 6 real TOS ROM versions
```

### Amiga

Requires `m68k-amigaos-gcc` under `$AMIGA_TOOLROOT` (default `~/opt/amiga`).

```sh
make amiga-app              # -> bin/amiga/RETROWP
make amiga-smoke            # -> bin/amiga/AMISMOKE
host/tools/ci_amiga.sh
host/tools/ci_amiga_matrix.sh    # across 3 real Kickstart versions
```

### Mac Classic

Requires a [Retro68](https://github.com/autc04/Retro68) toolchain and
CMake; see `host/tools/mac/CMakeLists.txt`.

```sh
make build/generated/help_retrowp.h
cmake -S host/tools/mac -B build/mac \
  -DCMAKE_TOOLCHAIN_FILE=<retro68-build>/toolchain/m68k-apple-macos/cmake/retro68.toolchain.cmake \
  -G "Unix Makefiles"
cmake --build build/mac        # -> build/mac/RETROWP.APPL
host/tools/ci_mac.sh
```

### DOS

Requires Open Watcom under `$DOS_TOOLROOT` (default `~/opt/watcom`).

```sh
make dos                    # -> bin/dos/RETROWP.EXE
make dos-smoke               # -> bin/dos/SMOKE.EXE
host/tools/ci_dos.sh
host/tools/ci_dos_matrix.sh      # across cga/ega/svga_s3 profiles
```

### Unix terminal (AMIX, Atari System V)

`make unix` needs an SVR4 cross toolchain and AMIX's headers and
libraries copied off an AMIX system, which can't be shipped here (see
[`docs/unix-platform.md`](docs/unix-platform.md)). `make unix-host` builds
the same program with this machine's `cc` and ncursesw, to try it in any
terminal:

```sh
make unix                   # -> bin/unix/retrowp, static, for AMIX and ASV
make unix-host              # -> bin/unixhost/retrowp, for Linux
bin/unixhost/retrowp sheet.rtf
make unix-objs              # -> bin/unix/retrowp.o, linked on the machine
make unix-pkg               # -> build/unixpkg, an SVR4 package's files
host/tools/ci_unix_matrix.sh     # tests, app and package on ASV and AMIX
```

The package carries `retrowp.o` and links it as it installs, against the
system's own C library, curses and sockets, so it needs the system's C
Development Set. The matrix needs the two systems' disk images, the patched
emulators and the AMIX 2.1 tape (for AMIX's C Development Set); each piece
is a variable at the top of the script, and a machine missing one is
skipped.

### Sinclair QL

The same text-mode program, 64 columns, built with C68 (xtc68's `qcc`;
`XTC68=` names its install). It needs about 800K to open a document the
size of the character sheet, so a Gold Card or a Trump Card 768K.
Start it with `EW`, not `EX`, so SuperBASIC lets it have the keyboard:

```sh
make ql                     # -> bin/ql/retrowp and retrowp_hlp
make ql-ci                  # in sQLux (2 MB) and MAME's QL (640K)
```

In QDOS: `EW win1_retrowp;"win1_sheet_rtf"`. Its own files (settings,
the CI marker) go in the data directory, `DATA_USE`, and so does the
manual, `retrowp_hlp`, which Help reads when it opens (as DOS reads
RETROWP.HLP): copy it there with the program.

### Offload gateway

```sh
python3 offload/gateway/odt_gateway.py     # ODT/PDF/font conversion
python3 offload/gateway/image_gateway.py   # Pillow-backed image downconvert
```

`offload/gateway/mock_gateway.c` provides a deterministic, dependency-free
fixture gateway used by the host test suite and every backend's own
transport selfcheck.

### Hardware for the offload side

**Optional.** The engine is fully functional with no offload device
attached. With one, the Pi is the vintage machine's AI: speech-to-text
dictation (Whisper) works today, as do document conversion, printing and
the document store, and grammar checking, chat and thesaurus from a small
local LLM (qwen2.5 1.5B under Ollama on the Pi, answering in about two
seconds). End-to-end tests from a vintage machine are milestone M25.
The verified setup is a Raspberry Pi with an RS-232 HAT, a
full-handshake null modem cable, and a USB microphone for dictation:

| Part | Used here |
| --- | --- |
| Single-board computer | [Raspberry Pi 5](https://www.raspberrypi.com/products/raspberry-pi-5/) |
| RS-232 level shifter | [byte2bot Pi Serial Modem HAT](https://byte2bot.com/products/pi-serial-modem-hat-rs232-9-pin) (DB9, MAX3232) — check its DB9 pins are soldered, see [`docs/hardware.md`](docs/hardware.md#inspect-the-hats-solder-joints) |
| Cable | DB9 null modem, female–female, full handshake |
| Microphone | TONOR TC-777 USB (any mic `arecord -l` can see) |
| Speech model | [whisper.cpp](https://github.com/ggml-org/whisper.cpp) + `ggml-base.en.bin` |
| AI accelerator (optional) | Raspberry Pi AI HAT+ 2 (Hailo-10H, 40 TOPS), sold wherever Raspberry Pi parts are. Fitted on the test Pi and can run the LLM, but the Pi 5's own CPU ran the same small model twice as fast, so the CPU is the default (M25) |

[`docs/hardware.md`](docs/hardware.md) has the cable pinout, the Pi 5
UART and `pinctrl` gotchas, signal levels, the Atari/MiNT serial traps,
and the two on-target diagnostic tools — most of it learned the
expensive way on real machines.

## Documentation

- [`docs/document-model.md`](docs/document-model.md) — the single source
  of truth: types, side tables, the image extension.
- [`docs/layout.md`](docs/layout.md) — word wrap, pagination, paragraph
  kinds.
- [`docs/editing.md`](docs/editing.md), [`docs/vimode.md`](docs/vimode.md),
  [`docs/keymaps.md`](docs/keymaps.md) — editing model and the
  keybinding schemes.
- [`docs/multilingual.md`](docs/multilingual.md) — scripts beyond Latin:
  Greek, Cyrillic and Japanese, and what the next script needs.
- [`docs/keymaps-native.md`](docs/keymaps-native.md) — each machine's
  default keys, taken from its own word processor's manual.
- [`docs/formats/`](docs/formats) — RTF, Markdown, ODT, TXT, PDF, the offload wire
  protocol, and the vintage-native readers: WordStar (implemented) and
  Atari Works (researched, not yet built).
- [`docs/*-platform.md`](docs) — per-backend bring-up notes, real bugs
  found, and every emulator-specific gotcha.
- [`docs/hardware.md`](docs/hardware.md) — the offload box: parts, cable
  pinout, UART setup, and the serial gotchas that cost real time.
- Keyboard reference cards — `make keycards` writes one printable card
  per keybinding scheme to `build/generated/keycards/`, generated from
  `docs/keymaps.md` and the action registry so they cannot drift.
- [`docs/milestones.md`](docs/milestones.md) — the complete task-by-task
  build history, M0 through M28.

## Licence

RetroWP is **GPL-2.0-or-later**. The full text is in [`COPYING`](COPYING),
and every source file carries `SPDX-License-Identifier: GPL-2.0-or-later`.

### What else is in a binary you hand someone

A RetroWP executable is not only RetroWP, and each of these carries its
own terms into the binary:

| component | licence | what it asks of you |
|---|---|---|
| [retroplat](../retroplat) — the platform seam | LGPL-2.1-or-later | Section 6: say it is in there, and leave the recipient able to relink against a modified copy. |
| gem4xe's application kit (Atari 8-bit only) | GPLv2-or-later in the pinned 0.4 kit; LGPL-2.1-or-later upstream since 2026-09-28 | Compatible either way. `docs/gem4xe-port.md` records which kit a build used, because the answer depends on when it was built. |
| Calypsi's compiler runtime (Atari 8-bit only) | the vendor's own, plus two 3-clause BSD objects | A **System Library** in the GPL's sense — see below. It does not force a licence on the work. |

**The Apache-2.0 question, and why it does not arise.** Calypsi's C
library carries NuttX's string and memory functions under Apache-2.0,
which is incompatible with GPLv2. gem4xe replaces all eight with its own
(`src/sys/clib.c`), so a `.G4A` never links them — verified in this
project's own link map, not assumed: every one of `memcpy`, `memset`,
`memcmp`, `memchr`, `strlen`, `strcpy`, `strcat`, `strcmp` resolves to
the kit's `clib.o`, and the map contains no NuttX `lib_*` object at all.

What the binary does take from the runtime archive is eight objects of
pure compiler support — `pseudoRegisters.o`, `integer.o`, `memory.o`,
`controlFlow.o`, `spill.o`, `initialize.o`, `vswitch16.o`,
`vswitch32.o`. A compiler's runtime, shipped with the compiler, linked
into every program it produces and good for nothing else, is exactly
what GPLv3 section 1's "System Libraries" carve-out describes ("...or a
compiler used to produce the work"), and GPLv2 section 3 has the older,
looser form of the same exception. gem4xe's `docs/licence.md` works
through this in full, including the toolchain licence's own clause 2,
which grants "producing application software for vintage and retro
computing systems" and restricts distributing *Calypsi*, not its output.

### The other targets' runtimes, audited

Checked against the installed toolchains and their upstreams rather than
assumed. Two obligations and two genuine unknowns came out of it.

| target | runtime | terms | what follows |
|---|---|---|---|
| all GCC targets | `libgcc` | GPL **with the GCC Runtime Library Exception** (`/usr/share/licenses/gcc/RUNTIME.LIBRARY.EXCEPTION`) | Nothing. The exception exists for exactly this. |
| Atari ST | **MiNTLib 0.60.1** | dual: `COPYING` is GPLv2, and most files use `COPYMINT`, a FreeType/BSD-style permissive licence | Both GPL-compatible. **COPYMINT requires attribution** — "you must acknowledge somewhere in your documentation that you've used the MiNTlib code" — which `dist/NOTICE.txt` now does. |
| Atari ST | **gemlib** (`-lgem`) | **not stated**: no `COPYING` in the distribution, no licence header in its sources | A real unknown, not an oversight in this audit. Worth asking the FreeMiNT project before a release leans on it. |
| DOS | **Open Watcom** | Sybase Open Watcom Public License 1.0 | The FSF classes SOWPL as non-free and GPL-incompatible, so this relies on the System Library exception — and **here "or later" earns its keep**: GPLv3 section 1 plainly covers a compiler runtime linked into the executable, where GPLv2 section 3's older wording ("unless that component itself accompanies the executable") is far less comfortable for a statically linked one. |
| Amiga | **libnix** | **not stated** in the installed tree or upstream's README | The same honest unknown as gemlib. |
| Mac | Retro68 | **not audited** | Its runtime's terms have not been checked yet; worth doing before a Mac binary ships. |

The pattern worth carrying: a compiler's runtime is a System Library in
the GPL's sense, and that is what makes every one of these workable. It
is also why `GPL-2.0-or-later` rather than `GPL-2.0-only` matters more
than it first appears — on DOS it is doing real work.



### Packaging a release

`tools/package_release.sh [target ...]` builds the archives, and puts
`COPYING` and `dist/NOTICE.txt` in every one of them. It refuses to run
at all if either is missing, rather than producing an archive that tells
its recipient nothing — which is what v0.15.0's hand-assembled zips did.
A target whose binary is not built is skipped by name, not silently
omitted.

`dist/<target>/README.txt` is the per-platform text that ships inside
each archive. Those files used to exist only inside the published zips;
they are in the repository now, where they can be reviewed and cannot be
lost.

**A note on releases already published.** The binaries attached to
v0.15.0 (2026-07-24) shipped with no licence statement of any kind, and
they predate both this licence and retroplat's. They contain no Atari
8-bit build, so nothing already in someone's hands is affected by the
terms above. Any future release should carry `COPYING` in the archive and
satisfy retroplat's section 6.
