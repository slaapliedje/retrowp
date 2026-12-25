# CLAUDE.md — RetrWrks / RetroWP

## What This Project Is
RetrWrks is the suite (Atari Works / AppleWorks lineage; eight letters, fits
8.3). Its programs have their own names: RetroWP (the word processor, all of
this repo today), RetroSS (spreadsheet) and RetroDB (database) to come, and
RetrWrks itself is to be the launcher that asks which kind of new file you
want. `engine/include/appname.h` holds the shown names and lists the
"RetroWP" strings that are file-format tags, not names.

RetroWP: an open-source, portable word processor for vintage platforms, built
around a platform-independent core engine written in strict, portable C.
The name fits 8.3 filename limits on every vintage target (`RETROWP.PRG`,
`RETROWP.EXE`). Primary target:
Atari ST (1MB, plain TOS). Additional targets: Amiga (MUI), Mac Classic (Toolbox),
DOS (text-mode). A companion "offload" service (Raspberry Pi + local LLM) provides
heavy features (grammar, large-dictionary spell, thesaurus, ODT/PDF conversion)
over a serial/TCP link so low-RAM machines stay lean.

## Prime Directives (Non-Negotiable)
1. The ENGINE contains zero platform calls. No GEM, no MUI, no Toolbox, no DOS.
   It talks to the outside world ONLY through interfaces defined in `platform.h`.
2. The internal document model is the SINGLE SOURCE OF TRUTH. Every format
   (plaintext, RTF, Markdown, ODT, PDF) is an importer/exporter around it.
3. Never dump raw structs to disk or the wire. All persistence and all protocol
   messages use explicit, defined byte order (big-endian on disk/wire).
4. Font metrics are reached ONLY through the metrics abstraction. Layout code
   must never call a platform font API directly.
5. The 1MB Atari ST plain-TOS build is the baseline. A feature that cannot degrade
   gracefully at 1MB must be tiered (RAM-gated) or offloaded, never assumed.
6. Everything in the engine must compile and unit-test on a modern host (PC/Mac)
   with a stub platform backend. Off-target testing is a first-class workflow.

## The platform layer lives in another repo now
`platform.h`, `types.h`, `endian.h`, `utf8.h`, `endian.c`, `utf8.c` and every per-machine
backend are **retroplat** (`../retroplat`), a standalone library RetroWP consumes. Only the
app shells — `platform/<target>/app_shell*.c` and `main.c` — are still here, plus
`platform/common/` and `platform/text/` (the text-mode shell DOS and Unix share, M28).

Point the build elsewhere with `make RETROPLAT=/path/to/retroplat`. Header filenames are
unchanged by the move, so every `#include "platform.h"` still resolves.

**A backend fix belongs in retroplat, not here.** If you find yourself wanting to edit a
`metrics_*.c` or `draw_*.c`, it is in the other repo.

**docs/platform-extraction.md** is the record of how and why, including the coupling
analysis (what in `platform/` was genuinely app-independent and what was the word
processor) and the verification protocol the move was held to.

## Testing Baseline (know this before you refactor)
`make test` on a clean tree gives a full sweep (**966/966** on 2026-12-24) where Pillow is
available to the offload gateway, and three short where it is not. Those three are all in
`host/tests/test_image_convert.c` — pre-existing and environment-dependent. Take your own
baseline before changing anything rather than trusting either number, or you will hunt a
regression you did not cause.

`make seam-check-all` is the other standing gate, and the one a refactor is most likely to
break without noticing. It delegates to retroplat's own `make check-all`, which compiles
each backend *without an application around it*, against nothing but the seam's four
headers — so a backend reaching back into this engine fails to compile. No build that
includes an application can catch that, because there the application's headers are already
on the path. Absent cross-toolchains skip, not fail.

`host/tools/ci_charsheet.sh` (M16 T16.6) is the worked example's gate: it opens the
character sheet fixture on the Atari, Amiga, DOS and Mac, checks the summary line each writes
into its CI marker, keeps screenshots in `build/charsheet/`, and prints it on the Atari.
`make dos-print-ci` (`host/tools/ci_dos_print.sh`) prints the same sheet from DOS in all
four printer languages under DOSBox-X, with LPT1 captured to a file, and checks the bytes.

All five emulator gates run green as of 2026-10-28 (Atari 8 TOS images, Amiga 3
Kickstarts, DOS 3 machines, Mac 2 ROMs, gem4xe). Two of them were red for weeks for
reasons outside this repo, and both are worth knowing because they can come back:
- **Mac:** BasiliskII maps the Mac's modem port to `/dev/ttyS0` unless the prefs say
  otherwise, and this user is in `uucp`, so the port opened for real and the smoke's
  transport self-check (which assumes it cannot) blocked forever in BasiliskII's serial
  read thread -- no window, no crash, no marker. `host/tools/mac_ci_lib.sh` now pins
  `seriala`/`serialb` to a path that cannot open. The Retro68 `ld`/Boost mismatch that an
  older version of this paragraph recorded is gone since the toolchain rebuild of
  2026-09-01.
- **gem4xe:** its shell renamed the desktop program `DESKTOP.PRG` (e9213f3, 2026-09-20)
  and opens it by a bare name in the directory its boot batch changes into, so the gate's
  disk now mirrors gem4xe's own product layout (`GEM>GEM.COM`, `CD >GEM|GEM`); and the
  packed `.G4A` header no longer carries the near link address, which `tools/ci_gem4xe.py`
  now takes from the ELF. If gem4xe's kit moves again, this gate is the first to notice.
A red gate is still worth one run on the previous commit before it is read as a regression.
**Every gate was run on 2026-12-23** (docs/gap-analysis.md, "Gate run"): all pass, after
four fixes that run found -- the ST menu count (red since T32.2), gem4xe's twelfth code
bank, Xvfb 26's refusal of ASV's big-endian X client (`+byteswappedclients`), and a
Unix-gate poll that took one failed `ps` for a stopped suite. `make picture-ci` opens a
picture on the Atari, Amiga, DOS and Mac. The gem4xe gate passes but its document check
is blind: the work-area band now catches the toolbar and ruler, and the page is empty.

## Architecture Layers
- `engine/`   Portable C. Document model, editing, layout, formats, offload client.
- `platform/common/` Shared UI scaffolding (action registry, app context, status
              line, help viewer) used by every backend. MAY call `platform.h`
              functions; MUST NEVER `#include` a native header (`gem.h`,
              `exec/types.h`, `MacTypes.h`, `dos.h`, ...). Enforced by
              construction, not just convention: this directory is compiled by
              every target's own toolchain (host `cc`, the Atari m68k
              cross-compiler, and eventually Amiga/Mac/DOS cross-compilers) --
              a stray native `#include` breaks the host build immediately,
              since no such header exists there.
- `platform/text/` The text-mode shell, one for DOS and Unix (M28 T28.2): it
              reaches the screen and keys only through retroplat's text-cell
              seam (`backends/textcell/tcell.h`) and the machine through
              `text_sys.h`, which `platform/dos`, `platform/unix` and
              `platform/ql` each give (`sys_<machine>.c`,
              `text_machine.h`, `main.c`).
- `platform/motif/` The Unix window version, `xretrowp` (M28 T28.4).
- `platform/efl/` The Enlightenment (EFL) version, `eretrowp` (M39,
              docs/efl-platform.md; `make efl-ci` is its gate, in a container).
- `platform/<target>/` The application shell for one target: `app_shell*.c` and
              `main.c`, using that target's native headers freely. Owns the UI.
              The BACKEND it calls through `platform.h` is not here — it is
              `../retroplat/backends/<target>/`.
- `services/` Standalone algorithmic modules (spell, thesaurus, grammar-lite).
              Pure C, data-driven, no UI, no platform calls. Shared everywhere.
- `offload/`  The Pi-side gateway (modern C/Python). Mirrors the serial protocol.
- `host/`     Test harness + stub backend for building/testing on a modern PC.

## Language & Style
- C89/C90-compatible core (widest vintage compiler support: m68k GCC, SAS/C,
  Aztec C, Turbo C). No C99-isms in shared code unless guarded.
- No dynamic dependencies in the engine beyond a small allocator wrapper.
- Fixed-size integer types via a local `types.h` (don't assume int width).
- Every module has a header with a documented, minimal public surface.

## Byte-Order & Portability Rules
- Big-endian is canonical for files and protocol. Provide read/write helpers.
- x86 (DOS) build must byte-swap on I/O; engine logic stays endian-neutral.
- No pointer-size assumptions; no packing assumptions across struct writes.

## Memory Rules
- All engine allocation goes through `mem_alloc/mem_free` (platform-provided).
- Prefer streaming over full-buffer where a format allows (PDF write, RTF).
- Large data (thesaurus, big dictionaries) is queried from disk or offloaded,
  not loaded whole, in the 1MB tier.

## Offload Rules
- The engine must be fully functional WITHOUT an offload device attached.
- Offload features are enhancements, requested through one client interface.
- The protocol is versioned, framed, and CRC-checked. Timeouts never hang the UI.

## Definition of Done (per feature)
- Builds on host + at least the ST backend (or stub if backend not ready).
- Unit-tested on host where logic is platform-free.
- Degrades or tiers correctly at 1MB.
- Public header documented; no platform leakage into engine/.

