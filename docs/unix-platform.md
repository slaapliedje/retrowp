# AMIX and Atari System V (M28)

RetroWP on Amiga UNIX (AMIX 2.1, SVR4.0 for the A3000 and A4000) and
Atari System V (ASV, SVR4.0 for the TT030), as ONE program: a static AMIX
executable, which ASV runs through the amx module of its service pack
(github.com/slaapliedje/atari-sysv-sp1). A text version first (curses),
then X11 (R4).

## Building

`make unix-tests` builds the host test suite for it, `bin/unix/wptests`.
It needs three things outside this repository, each with a Makefile
variable:

| | | |
|---|---|---|
| `MANX` | `~/dev/manx` | `toolchain/sysv4-cc` and `sysv4-ld`: m68k-atari-mint-gcc given SVR4's headers and ABI, and the SVR4 linker; their header comments say how and why (4-byte alignment, pointer returns in d0 and a0, no leading underscore). `os/sysv4/sysv_rt.c` is linked in. |
| `ASV_CROSS` | `~/dev/amix/ashnazag/toolchain/amix` | the `m68k-cbm-sysv4` binutils |
| `AMIX_SYSROOT` | `~/opt/amix-sysroot/sysroot` | headers and libraries copied off an AMIX system. **Never in this repository.** |

RetroWP's own code (engine, retroplat's portable half, platform/common,
the transport, the services) compiles there under the project's strict
flags: `-std=c89 -pedantic -Wall -Wextra -Werror`, at `-O1` (that GCC
miscompiled NetHack at `-O2`). The tests are the PC's own, built loosely,
with `host/unix/compat.h` forced in for what they take from later Unixes
(socklen_t, setenv, snprintf; host/unix/harness_unix.c).

## The backend so far: retroplat `backends/unix`

- `timer_unix.c`: `times()` in clock ticks, which SVR4.0 has and no one
  sets back; SVR4.0 has no `clock_gettime`.
- `transport_unix.c`: `tcp:` by `gethostbyname` (or a dotted address), a
  non-blocking connect that also takes EAGAIN (System V's streams);
  `serial:` raw 8N1 by hand (no `cfmakeraw`), 9600 to 38400. Ports are not
  listed yet: a port is chosen by typing its device.
- Everything else is still the host backend's (file, memory, and the
  stand-in drawing and windows), which is what the tests want. The curses
  layer is T28.2.

## Running the tests

**Atari System V**, in Hatari: a copy of `~/dev/asv/vimtest/asv.img` (the
amx module and a `dev` login) under `hatari-asv` with slirp, telnet and
ftp forwarded (`hsh.py`, `hput.py`). The files the tests read go with the
program in a tar: the three Japanese data files, `host/tests/fixtures`,
`clipart`, `docs/help`, `docs/retrowp.cfg`, `services/spell/data`. 2026-12-03:
**790/790 passed, 95 skipped** -- 81 want a gateway (Python, or the PC's
mock), 7 a clock the test can push, 5 the host backend's stand-in serial
ports, one a FIFO and one 127.0.0.1, which that image's loopback lacks
(it carries 192.168.30.2).

**AMIX**, 2026-12-04: **791/791 passed, 94 skipped** (127.0.0.1 is there,
so the hangup test runs), in Amiberry (`~/dev/amix/harness`'s A4000D config, the 53C770
build): a copy of `amix-xsurf.hdf` with `unix.log9` put into its AmigaBoot
partition, on its own display, IPC socket (`XDG_RUNTIME_DIR`) and ports --
never the harness's own `emu6.sh`, which `pkill`s every Amiberry. Its
network does not come up in the emulator (`ifconfig aen0` refuses), so files
go over the serial console (`amixput.py`, about 1 KB/s) as one `compress`
(.Z) file: AMIX has `zcat` and no gzip. Two traps: groups of codes are
counted from where each code width began, not from the file's start (gzip
-d is the check), and AMIX's `tar` will not read a pipe, so `zcat` to a
file first.

## What the first runs found

- The undo fuzz failed on ASV and passed on Linux: SVR4's `rand` drew a
  sequence glibc's never had, and it found a real engine bug (docs/
  editing.md, "Undo of an insert"). Fixed for every machine.
- After a reset AMIX reports POLLERR alone, yet `read` still hands over the
  bytes that came before it; the transport reads on a hang-up or an error
  instead of giving up.
