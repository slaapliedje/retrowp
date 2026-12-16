# SPDX-License-Identifier: GPL-2.0-or-later
"""Shared wire-protocol plumbing for this project's Python gateways
(offload/gateway/odt_gateway.py, offload/gateway/image_gateway.py).

Factored out during M15 (image support) once a SECOND Python gateway
process needed the exact same frame/CRC/HELLO/CAPS/serve-loop
boilerplate odt_gateway.py already had -- the same "share it once
instead of risking drift between two copies" reasoning
offload/gateway/gw_common.c already applies on the C side
(mock_gateway.c/ollama_gateway.c). Re-implements the wire protocol
independently of offload/transport/wire.c (which is C) rather than
linking against it -- there is no Python binding for that module, and
docs/formats/offload-protocol.md's own byte layout is the shared
source of truth both language sides derive from separately. Like
wire.c's reader, read_frame resyncs on the magic: noise before a frame,
and a frame with a bad version or CRC, are skipped rather than ending
the session -- needed since the gateway serves real serial lines (a
MiSTer core's port, a real ST), which deliver stray bytes.
"""

import argparse
import fcntl
import os
import select
import socket
import stat
import struct
import sys
import termios
import threading
import time

WIRE_MAGIC0 = 0x57
WIRE_MAGIC1 = 0x50
WIRE_VERSION = 1
WIRE_HEADER_SIZE = 12
WIRE_CRC_SIZE = 2

MSG_HELLO, MSG_CAPS, MSG_REQUEST, MSG_RESPONSE, MSG_ERROR, MSG_RESPONSE_PART, MSG_REQUEST_PART = range(7)

# CAPS protocol_version 2: this gateway reassembles MSG_REQUEST_PART
# frames (wire.h, WIRE_CAPS_REQUEST_PARTS); the frames themselves are
# still WIRE_VERSION 1.
CAPS_PROTOCOL_VERSION = 2

# A response bigger than one frame goes as MSG_RESPONSE_PART frames of
# this much, then a MSG_RESPONSE with the rest and the status (wire.h).
# Only past RESPONSE_SINGLE_MAX -- what a client's one-frame buffer
# holds -- so a client that predates parts never sees one.
RESPONSE_PART_MAX = 32768
RESPONSE_SINGLE_MAX = 65000
# Smaller, for tests only, so a reply of a few KB comes in parts.
if os.environ.get('RETROWP_GATEWAY_PART_TEST'):
    RESPONSE_SINGLE_MAX, RESPONSE_PART_MAX = 2000, 1000

(OP_SPELL_CHECK, OP_GRAMMAR_CHECK, OP_THESAURUS,
 OP_CONVERT_IMPORT, OP_CONVERT_EXPORT, OP_CHAT, OP_IMAGE,
 OP_DICTATE, OP_PRINT, OP_PRINT_OPTIONS, OP_DRAWING, OP_SET_SPEED,
 OP_STORE, OP_LIST, OP_FETCH, OP_KANA, OP_TRANSLATE) = range(17)

# OP_SET_SPEED: how long the gateway waits, at the new speed, for the
# client's HELLO before going back to the old one. The client gives up
# sooner (offload_client.c), so by the time it says HELLO again at the
# old speed this side is listening there.
SPEED_CONFIRM_S = 3.0
# Skipped bytes that, at a raised speed, mean a client is starting over at
# the line's own: its 14-byte HELLO arrives as a dozen or more bytes of
# noise, where a glitch on a working line is one or two.
SPEED_NOISE_BYTES = 8

STATUS_OK, STATUS_TIMEOUT, STATUS_UNSUPPORTED, STATUS_ERR = range(4)

WIRE_MAX_PAYLOAD = 65536  # wire.h: a frame's payload, at most

# The most a request reassembled from MSG_REQUEST_PART frames may come to.
# The largest real one is a document's RTF or ODT from a machine with a
# few MB; past this it is answered STATUS_ERR, not held in memory.
# RETROWP_GATEWAY_REQUEST_MAX lowers it, for tests.
REQUEST_MAX_TOTAL = int(os.environ.get('RETROWP_GATEWAY_REQUEST_MAX', 16 * 1024 * 1024))

CAPS_PAYLOAD_SIZE = 42  # 2 (version) + 4 (ops_supported) + 4 (max_payload) + 32 (name)


def crc16_ccitt_false(data):
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if (crc & 0x8000) else (crc << 1) & 0xFFFF
    return crc


def encode_frame(msg_type, op, status, seq, payload):
    header_tail = bytes([WIRE_VERSION, msg_type, op, status]) + struct.pack('>H', seq) + struct.pack('>I', len(payload))
    crc = crc16_ccitt_false(header_tail + payload)
    return bytes([WIRE_MAGIC0, WIRE_MAGIC1]) + header_tail + payload + struct.pack('>H', crc)


def encode_caps(ops_supported, name):
    name_bytes = name.encode('utf-8')[:32].ljust(32, b'\x00')
    return struct.pack('>HII', CAPS_PROTOCOL_VERSION, ops_supported, 65536) + name_bytes


class GatewayError(Exception):
    pass


class GatewayTimeout(GatewayError):
    pass


class LineNoise(Exception):
    """read_frame skipped noise_limit bytes without a good frame. Not a
    GatewayError: the caller that asked for it handles it."""
    pass


def read_exact(read_fd, n, deadline):
    buf = b''
    while len(buf) < n:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise GatewayTimeout()
        r, _, _ = select.select([read_fd], [], [], remaining)
        if not r:
            raise GatewayTimeout()
        chunk = os.read(read_fd, n - len(buf))
        if not chunk:
            raise GatewayError('peer closed')
        buf += chunk
    return buf


def read_frame(read_fd, timeout_s, noise_limit=None):
    """The next good frame within timeout_s. Anything before the magic, and
    any frame whose version or CRC is wrong, is line noise to skip, the
    way wire.c's reader resyncs: a real serial line delivers a stray byte
    as a port opens (an Atari ST core's first byte was 0xFF, a second
    before its HELLO), and a gateway that gave up on it lost the HELLO
    behind it. Only the deadline ends the hunt -- unless noise_limit is
    given: then that many skipped bytes raise LineNoise, which is how a
    gateway at a raised speed hears a client starting over at the line's
    own (see _serve)."""
    deadline = time.monotonic() + timeout_s
    junk = 0
    while True:
        if noise_limit is not None and junk >= noise_limit:
            raise LineNoise()
        if read_exact(read_fd, 1, deadline)[0] != WIRE_MAGIC0:
            junk += 1
            continue
        second = read_exact(read_fd, 1, deadline)[0]
        while second == WIRE_MAGIC0:            # "WWP": the frame starts later
            junk += 1
            second = read_exact(read_fd, 1, deadline)[0]
        if second != WIRE_MAGIC1:
            junk += 2
            continue
        rest = read_exact(read_fd, WIRE_HEADER_SIZE - 2, deadline)
        header = bytes([WIRE_MAGIC0, WIRE_MAGIC1]) + rest
        version, msg_type, op, status = header[2], header[3], header[4], header[5]
        seq = struct.unpack('>H', header[6:8])[0]
        length = struct.unpack('>I', header[8:12])[0]
        if version != WIRE_VERSION or length > WIRE_MAX_PAYLOAD:
            junk += WIRE_HEADER_SIZE
            continue
        payload = read_exact(read_fd, length, deadline) if length else b''
        crc_bytes = read_exact(read_fd, WIRE_CRC_SIZE, deadline)
        if struct.unpack('>H', crc_bytes)[0] != crc16_ccitt_false(header[2:] + payload):
            junk += WIRE_HEADER_SIZE + length + WIRE_CRC_SIZE
            continue
        return {'type': msg_type, 'op': op, 'status': status, 'seq': seq}, payload


def open_fifo_rdwr(path, baud=None, flow='none'):
    """O_RDWR, not O_RDONLY/O_WRONLY -- avoids the classic named-FIFO
    open-blocks-until-peer-connects deadlock (same trick
    gw_common.c's gw_open_fifo_rdwr and platform/host/transport_host.c's
    pipe: backend already rely on).

    When `path` is a real serial device rather than a FIFO, the port is
    ALSO configured here (raw, 8N1, CLOCAL, no flow control) at `baud`.
    Without that this returned an fd carrying whatever line settings the
    device happened to be left with -- so a gateway served correctly
    over a FIFO but depended on an external `stty` having been run first
    to work over an actual cable. Configuring it here makes serial mode
    self-contained, which is what the Atari-over-real-RS232 path needs.

    `flow` is 'none' or 'rtscts' and MUST match what the other end was
    told to do. The Atari's endpoint carries the same choice as its
    optional 4th field ("serial:aux:19200:hard"), and the two are not
    independent: with the ST asking for FLOW_HARD while this side leaves
    CRTSCTS clear, this side never asserts RTS, so the ST's Bcostat()
    never reports the line ready and every write it attempts times out.
    A dead link, from a mismatch neither end can detect on its own.

    There is deliberately no XON/XOFF option to match, for the reason
    platform/atari/transport_atari.c's parse_flow spells out: it is
    in-band signalling and these frames are binary."""
    if not os.path.exists(path):
        os.mkfifo(path, 0o600)
        return os.open(path, os.O_RDWR)

    if not stat.S_ISCHR(os.stat(path).st_mode):
        return os.open(path, os.O_RDWR)

    # A tty: O_NONBLOCK during open so it cannot stall on carrier, then
    # cleared once the line is configured with CLOCAL.
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    if baud is not None:
        speed = getattr(termios, 'B%d' % baud, None)
        if speed is None:
            raise GatewayError('unsupported baud: %s' % baud)
        iflag, oflag, cflag, lflag, ispeed, ospeed, cc = termios.tcgetattr(fd)
        cc = list(cc)
        # VMIN=1: block until at least one byte. NOT VMIN=0, which lets
        # read() return zero bytes on a quiet line -- and read_exact()
        # below treats a zero-byte read as 'peer closed', so the gateway
        # would tear itself down on an idle wire. select() already
        # supplies every deadline here, so a blocking read is safe and
        # can never spuriously report EOF.
        #
        # This is the same bug as `stty min 0 time 10` making `cat` exit
        # at EOF, which cost hours on the serial link earlier today. Same
        # root cause, different language: VMIN=0 makes "no data" and "end
        # of stream" indistinguishable to a caller reading a stream.
        cc[termios.VMIN] = 1
        cc[termios.VTIME] = 0

        # CLOCAL stays set even with RTS/CTS: it governs DCD/carrier, not
        # handshaking, and a 3-wire-plus-handshake cable still has no
        # carrier to wait on. CRTSCTS is the separate, orthogonal bit.
        cflag = termios.CS8 | termios.CREAD | termios.CLOCAL
        if flow == 'rtscts':
            cflag |= termios.CRTSCTS
        elif flow != 'none':
            raise GatewayError('unsupported serial flow control: %s' % flow)

        termios.tcsetattr(fd, termios.TCSANOW, [
            0,                                              # iflag: no IXON/ICRNL
            0,                                              # oflag: no ONLCR
            cflag,                                          # 8N1, ignore DCD, +CRTSCTS
            0,                                              # lflag: no ICANON/ECHO
            speed, speed, cc,
        ])
        termios.tcflush(fd, termios.TCIOFLUSH)
    flags = fcntl.fcntl(fd, fcntl.F_GETFL)
    fcntl.fcntl(fd, fcntl.F_SETFL, flags & ~os.O_NONBLOCK)
    return fd


def _tty_speed(fd):
    """The tty's speed in baud, or None."""
    try:
        sp = termios.tcgetattr(fd)[5]
    except termios.error:
        return None
    for name in dir(termios):
        if name.startswith('B') and name[1:].isdigit() and getattr(termios, name) == sp:
            return int(name[1:])
    return None


def _tty_set_speed(fd, baud):
    """Switch the tty to `baud` once what is written has gone out."""
    sp = getattr(termios, 'B%d' % baud)
    attrs = termios.tcgetattr(fd)
    attrs[4] = attrs[5] = sp
    termios.tcdrain(fd)
    termios.tcsetattr(fd, termios.TCSADRAIN, attrs)


def _set_speed(fd, payload, seq, max_baud, caps_payload):
    """OP_SET_SPEED (docs/formats/offload-protocol.md): the client's
    rates, fastest first, four bytes each; the first this side can do
    and that is faster than now is the answer -- sent at the OLD speed --
    and then both switch. A HELLO at the new speed within SPEED_CONFIRM_S
    keeps it; anything else, and this side goes back to the old one,
    where the client will look for it."""
    now = _tty_speed(fd)
    want = [struct.unpack('>I', payload[i:i + 4])[0] for i in range(0, len(payload) - 3, 4)]
    pick = None
    for r in want:
        if now is not None and r > now and r <= max_baud and hasattr(termios, 'B%d' % r):
            pick = r
            break
    if pick is None:
        os.write(fd, encode_frame(MSG_RESPONSE, OP_SET_SPEED, STATUS_UNSUPPORTED, seq, b''))
        return
    os.write(fd, encode_frame(MSG_RESPONSE, OP_SET_SPEED, STATUS_OK, seq, struct.pack('>I', pick)))
    _tty_set_speed(fd, pick)
    confirmed = False
    try:
        hdr, _ = read_frame(fd, SPEED_CONFIRM_S)
        confirmed = hdr['type'] == MSG_HELLO and not os.environ.get('RETROWP_GATEWAY_SPEED_FAIL')
    except GatewayError:
        pass
    if confirmed:
        os.write(fd, encode_frame(MSG_CAPS, 0, 0, 0, caps_payload))
        print('serial: now at %d baud' % pick, file=sys.stderr, flush=True)
    else:
        _tty_set_speed(fd, now)
        print('serial: %d baud not confirmed; back at %d' % (pick, now), file=sys.stderr, flush=True)


def serve(read_fd, write_fd, hello_timeout_ms, ops_supported, gateway_name, handle_request,
          lenient=False, max_baud=115200, base_baud=None):
    """The HELLO/CAPS handshake plus the request/response loop, shared
    verbatim by every Python gateway: read HELLO, answer CAPS, then
    repeatedly read a REQUEST and dispatch it to handle_request(op,
    payload) -> (status, response_payload). Returns a process exit
    code (0 = clean shutdown, e.g. the peer closed the connection; 1 =
    handshake failure)."""
    # A peer that vanishes mid-reply is a write error (Python makes
    # SIGPIPE a BrokenPipeError) -- the end of this session, not of the
    # gateway: the serial loop must go on to the next HELLO.
    try:
        return _serve(read_fd, write_fd, hello_timeout_ms, ops_supported, gateway_name,
                      handle_request, lenient, max_baud, base_baud)
    except OSError:
        return 0


def _serve(read_fd, write_fd, hello_timeout_ms, ops_supported, gateway_name, handle_request,
           lenient, max_baud, base_baud):
    # A real tty, one fd both ways, can change speed: say so.
    tty = read_fd == write_fd and os.isatty(read_fd) and _tty_speed(read_fd) is not None
    if tty:
        ops_supported |= 1 << OP_SET_SPEED
    caps_payload = encode_caps(ops_supported, gateway_name)

    def next_frame(timeout_s):
        """read_frame, except that at a speed an earlier OP_SET_SPEED
        raised, a run of noise sends the line back to base_baud: that is
        a client starting over (the program run again, another machine on
        the cable) with a HELLO at the line's own speed, which it sends
        once more when this one goes unanswered. The session's speed
        otherwise outlives the session -- a writer idle past the timeout
        below comes back at the raised speed, and is still heard."""
        deadline = time.monotonic() + timeout_s
        while True:
            now = _tty_speed(read_fd) if tty and base_baud else None
            raised = now is not None and now != base_baud
            left = deadline - time.monotonic()
            if left <= 0:
                raise GatewayTimeout()
            try:
                return read_frame(read_fd, left, SPEED_NOISE_BYTES if raised else None)
            except LineNoise:
                _tty_set_speed(read_fd, base_baud)
                termios.tcflush(read_fd, termios.TCIFLUSH)
                print('serial: noise at %d baud; back at %d' % (now, base_baud),
                      file=sys.stderr, flush=True)

    try:
        hdr, payload = next_frame(hello_timeout_ms / 1000.0)
    except GatewayError:
        return 1
    # lenient: a request where a HELLO was expected is served, not refused.
    # On a serial line the session's end is only this side's idle timeout,
    # which the client never hears about -- a writer who takes two minutes
    # over a Print dialog sends a request into what the gateway now thinks
    # is a new session, and refusing it left a MiSTer ST waiting out its
    # own two-minute timeout. The client did its handshake; the gateway
    # merely forgot it. TCP, which has a real connection, stays strict.
    first = None
    if hdr['type'] == MSG_HELLO:
        os.write(write_fd, encode_frame(MSG_CAPS, 0, 0, 0, caps_payload))
    elif lenient and hdr['type'] in (MSG_REQUEST, MSG_REQUEST_PART):
        first = (hdr, payload)
    else:
        return 1

    parts = []          # a request's MSG_REQUEST_PART payloads, so far
    parts_seq = None    # ... and the seq they belong to
    parts_len = 0
    refused_seq = None  # a request that outgrew REQUEST_MAX_TOTAL
    while True:
        if first is not None:
            hdr, payload = first
            first = None
        else:
            try:
                hdr, payload = next_frame(120.0)
            except GatewayError:
                break
        # A HELLO mid-session is the peer starting over -- a machine reset,
        # the program quit and run again -- and on a serial line there is
        # no connection boundary to say so. Answered as a new handshake, not
        # as a request for op 0 (which is how a Mac Plus's second launch was
        # once told "unsupported" and gave up), and any half-sent request
        # from the old session is dropped.
        if hdr['type'] == MSG_HELLO:
            parts, parts_seq, parts_len, refused_seq = [], None, 0, None
            os.write(write_fd, encode_frame(MSG_CAPS, 0, 0, 0, caps_payload))
            continue
        if hdr['type'] not in (MSG_REQUEST, MSG_REQUEST_PART):
            continue
        # Parts under another seq are the rest of a request the client
        # gave up on (its deadline passed, or it was reset): never glued
        # onto this one.
        if parts and hdr['seq'] != parts_seq:
            parts, parts_seq, parts_len = [], None, 0
        if hdr['seq'] == refused_seq:
            if hdr['type'] == MSG_REQUEST_PART:
                continue
            refused_seq = None
            os.write(write_fd, encode_frame(MSG_RESPONSE, hdr['op'], STATUS_ERR, hdr['seq'], b''))
            continue
        if parts_len + len(payload) > REQUEST_MAX_TOTAL:
            parts, parts_seq, parts_len = [], None, 0
            if hdr['type'] == MSG_REQUEST_PART:
                refused_seq = hdr['seq']
                continue
            os.write(write_fd, encode_frame(MSG_RESPONSE, hdr['op'], STATUS_ERR, hdr['seq'], b''))
            continue
        if hdr['type'] == MSG_REQUEST_PART:
            parts.append(payload)
            parts_seq = hdr['seq']
            parts_len += len(payload)
            continue
        if parts:
            payload = b''.join(parts) + payload
            parts, parts_seq, parts_len = [], None, 0
        if hdr['op'] == OP_SET_SPEED:
            if tty:
                _set_speed(read_fd, payload, hdr['seq'], max_baud, caps_payload)
            else:
                os.write(write_fd, encode_frame(MSG_RESPONSE, OP_SET_SPEED, STATUS_UNSUPPORTED,
                                                hdr['seq'], b''))
            continue
        # A handler that raises answers STATUS_ERR: one bad document must
        # not take the gateway, and every later request, down with it.
        try:
            status, resp_payload = handle_request(hdr['op'], payload)
        except Exception:
            status, resp_payload = STATUS_ERR, b''
        if len(resp_payload) > RESPONSE_SINGLE_MAX:
            while len(resp_payload) > RESPONSE_PART_MAX:
                os.write(write_fd, encode_frame(MSG_RESPONSE_PART, hdr['op'], status, hdr['seq'],
                                                resp_payload[:RESPONSE_PART_MAX]))
                resp_payload = resp_payload[RESPONSE_PART_MAX:]
        os.write(write_fd, encode_frame(MSG_RESPONSE, hdr['op'], status, hdr['seq'], resp_payload))

    return 0


def parse_gateway_args(description=None, extra_args=None):
    """Parses the standard --serial-rx/--serial-tx/--hello-timeout-ms
    flags every gateway shares, plus any gateway-specific flags a
    caller needs BEFORE it can decide what to pass to run_gateway_with_
    args (e.g. image_gateway.py's --force-pillow-unavailable test hook,
    which determines its own ops_supported bitmask -- mirroring
    mock_gateway.c's own fault-injection-flag convention). extra_args
    is an iterable of (name_tuple, kwargs_dict) pairs, each applied as
    `parser.add_argument(*name_tuple, **kwargs_dict)`."""
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument('--serial-rx')
    parser.add_argument('--serial-tx')
    parser.add_argument('--serial-baud', type=int, default=None,
                        help='line speed when --serial-rx/--serial-tx name a '
                              'real tty rather than a FIFO (ignored for FIFOs)')
    parser.add_argument('--serial-max-baud', type=int, default=115200,
                        help='the fastest speed OFFLOAD_SET_SPEED may move a tty to '
                             '(default 115200); the client asks only for what it can do')
    parser.add_argument('--serial-once', action='store_true',
                        help='serve a single handshake then exit. The default '
                             'over serial is to serve forever -- see '
                             'run_gateway_with_args for why one-shot is wrong '
                             'on a line with no connection boundary.')
    parser.add_argument('--serial-flow', choices=('none', 'rtscts'), default='none',
                        help='hardware flow control on a real tty. Must match the '
                             'other end: the Atari endpoint\'s 4th field '
                             '("serial:aux:19200:hard") selects the same thing, and '
                             'a mismatch silently wedges the link. No XON/XOFF '
                             'option exists -- this protocol is binary.')
    parser.add_argument('--tcp-listen', metavar='HOST:PORT',
                        help='also (or only) serve clients over the network: listen '
                             'at HOST:PORT (HOST empty or 0.0.0.0 for every address; '
                             'PORT 0 lets the system choose and prints it) and serve '
                             'one session after another, each connection its own. '
                             'For a machine with no serial port (a Vampire). The '
                             'protocol has no login or encryption: anyone who can '
                             'reach the port can use the gateway, so keep it to a '
                             'trusted LAN.')
    parser.add_argument('--hello-timeout-ms', type=int, default=5000)
    parser.add_argument('--lenient-handshake', action='store_true',
                        help='serve a request that arrives where a HELLO was expected '
                             '(always on over a serial line, where a session ends '
                             'without the client knowing)')
    if extra_args:
        for name_tuple, kwargs in extra_args:
            parser.add_argument(*name_tuple, **kwargs)
    return parser.parse_args()


def run_gateway_with_args(args, handle_request, ops_supported, gateway_name):
    """The transport-setup half of run_gateway(), taking already-parsed
    args (see parse_gateway_args) -- split out so a gateway that needs
    its OWN flags to decide ops_supported can parse once and pass the
    result through, rather than run_gateway parsing internally with no
    way to hand results back before ops_supported is fixed. Opens
    either the named-FIFO pair (T6.3's Hatari serial bridge) or a TCP
    listen socket (printing the OS-assigned port as one line on stdout
    first, the same convention host/tests/gateway_harness.c and
    mock_gateway.c already share), then hands off to serve()."""
    # --tcp-listen: sessions may now overlap (the serial line, and each
    # network client in a thread of its own), so the requests themselves
    # are taken one at a time -- the document store and the model behind
    # handle_request were only ever driven by one session.
    tcp_listen = getattr(args, 'tcp_listen', None)
    handler = handle_request
    if tcp_listen:
        lock = threading.Lock()

        def handler(op, payload):
            with lock:
                return handle_request(op, payload)

    if args.serial_rx and args.serial_tx:
        baud = getattr(args, 'serial_baud', None)
        flow = getattr(args, 'serial_flow', 'none')
        rx_fd = open_fifo_rdwr(args.serial_rx, baud, flow)
        # A single bidirectional tty is ONE fd used both ways -- opening
        # the same device twice would give two independent line
        # disciplines fighting over one UART. FIFO mode keeps two, since
        # there the rx and tx paths are genuinely separate files.
        if args.serial_tx == args.serial_rx and stat.S_ISCHR(os.stat(args.serial_rx).st_mode):
            tx_fd = rx_fd
        else:
            tx_fd = open_fifo_rdwr(args.serial_tx, baud, flow)
        print('serial', flush=True)

        # SERVE FOREVER, unless explicitly told otherwise.
        #
        # serve() returns as soon as one handshake fails or one peer goes
        # quiet, which is right for TCP -- accept() gives a real
        # connection boundary there. A serial line has no such boundary.
        # The peer can reboot, retry, or probe at the wrong baud, and
        # none of that means "stop serving".
        #
        # Concretely, this was found while planning a real-hardware bring
        # up: SERHW.PRG sweeps four baud/flow combinations in one run, so
        # the first mismatched attempt makes read_frame see garbage,
        # raises, and USED TO EXIT THE GATEWAY -- leaving the remaining
        # three attempts talking to a process that was no longer there
        # and reporting a dead link. A one-shot gateway turns "three of
        # these four configurations were never actually tested" into
        # "nothing works", which is the worst kind of wrong answer.
        # The speed every session starts at, and the one noise at a raised
        # speed sends the line back to (_serve's next_frame).
        base_baud = _tty_speed(rx_fd) if rx_fd == tx_fd and os.isatty(rx_fd) else None
        if getattr(args, 'serial_once', False) and not tcp_listen:
            return serve(rx_fd, tx_fd, args.hello_timeout_ms, ops_supported, gateway_name,
                         handler, lenient=True, max_baud=args.serial_max_baud,
                         base_baud=base_baud)

        def serial_forever():
            cycle = 0
            while True:
                cycle += 1
                print('serial: waiting for HELLO (cycle %d)' % cycle,
                      file=sys.stderr, flush=True)
                rc = serve(rx_fd, tx_fd, args.hello_timeout_ms, ops_supported,
                           gateway_name, handler, lenient=True, max_baud=args.serial_max_baud,
                           base_baud=base_baud)
                print('serial: session ended rc=%d' % rc, file=sys.stderr, flush=True)

        if not tcp_listen:
            serial_forever()
        serial_thread = threading.Thread(target=serial_forever, name='serial', daemon=True)
        serial_thread.start()
        try:
            return _tcp_forever(tcp_listen, args, ops_supported, gateway_name, handler)
        except OSError as exc:
            # The network is the extra here: an address gone or a port
            # taken must not take the serial line down with it.
            print('tcp: cannot listen at %s (%s); serial only' % (tcp_listen, exc),
                  file=sys.stderr, flush=True)
            serial_thread.join()
            return 1

    if tcp_listen:
        return _tcp_forever(tcp_listen, args, ops_supported, gateway_name, handler)

    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(('127.0.0.1', 0))
    srv.listen(1)
    print(srv.getsockname()[1], flush=True)
    conn, _ = srv.accept()
    srv.close()
    fd = conn.fileno()
    return serve(fd, fd, args.hello_timeout_ms, ops_supported, gateway_name, handle_request,
                 lenient=getattr(args, 'lenient_handshake', False))


def _tcp_forever(spec, args, ops_supported, gateway_name, handler):
    """--tcp-listen HOST:PORT: accept clients for ever, each session in a
    thread of its own, so one client gone quiet (the session's own idle
    timeout ends it) never keeps another waiting. Prints "tcp HOST PORT"
    on stdout once listening -- PORT the one the system chose, for 0."""
    host, _, port = spec.rpartition(':')
    host = host or '0.0.0.0'
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, int(port)))
    srv.listen(8)
    print('tcp %s %d' % (host, srv.getsockname()[1]), flush=True)
    lenient = getattr(args, 'lenient_handshake', False)

    def session(conn, peer):
        print('tcp: session from %s:%d' % peer, file=sys.stderr, flush=True)
        rc = 1
        try:
            fd = conn.fileno()
            rc = serve(fd, fd, args.hello_timeout_ms, ops_supported, gateway_name,
                       handler, lenient=lenient)
        except Exception as exc:   # one client's failure is not the gateway's
            print('tcp: session from %s:%d failed: %r' % (peer[0], peer[1], exc),
                  file=sys.stderr, flush=True)
        finally:
            conn.close()
        print('tcp: session from %s:%d ended rc=%d' % (peer[0], peer[1], rc),
              file=sys.stderr, flush=True)

    while True:
        try:
            conn, peer = srv.accept()
        except InterruptedError:
            continue
        threading.Thread(target=session, args=(conn, peer[:2]), daemon=True).start()


def run_gateway(handle_request, ops_supported, gateway_name, description=None):
    """Full CLI entry point for the common case (no gateway-specific
    flags needed before ops_supported is decided, e.g. odt_gateway.py):
    parse_gateway_args() then run_gateway_with_args(). Returns a
    process exit code -- callers do `sys.exit(run_gateway(...))` from
    their own `if __name__ == '__main__':` block."""
    args = parse_gateway_args(description)
    return run_gateway_with_args(args, handle_request, ops_supported, gateway_name)
