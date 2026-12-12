#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""unix_ci.py -- talk to Atari System V and AMIX in their emulators, for
host/tools/ci_unix_matrix.sh (M28 T28.3).

A target is where a root shell is found:
    telnet:HOST:PORT   a telnet login (ASV in Hatari, AMIX in Amiberry, behind slirp)
    serial:PORT        Amiberry's serial console on TCP 127.0.0.1:PORT (AMIX)
    local              sh in a pty on this machine, to try the app check

    unix_ci.py wait TARGET SECONDS        until a root shell answers
    unix_ci.py run  TARGET SECONDS 'cmd'  run cmd; print its output; its status
    unix_ci.py put  PORT LOCAL REMOTE     ftp LOCAL to ASV as dev (active mode)
    unix_ci.py get  PORT REMOTE LOCAL     and back
    unix_ci.py app  TARGET DIR FILE [PROG]  RetroWP's own check, below

Passwords never live here: ASV's root and dev passwords are read from the
files UNIX_CI_ROOT_PASS and UNIX_CI_DEV_PASS name, when a login asks.

The app check runs PROG (DIR/retrowp unless named) on FILE with RETROWP_HOME=DIR and the CI
trigger there (platform/text/app_shell.c), as a VT100, waits for its title
bar, presses Right Right Left, quits with F7 (WordPerfect's Exit) and reads
the marker back: "<events> <painted>" and the document's summary line
(platform/common/cisummary.h). It prints

    app: events=N painted=N title=yes|no exited=yes|no
    doc paras=...

and exits 0 only when it came up, took the three keys, painted, and left.
"""
import os, re, select, socket, sys, time

IAC, DONT, DO, WONT, WILL, SB, SE = 255, 254, 253, 252, 251, 250, 240
PROMPT = b'# '


class Session:
    """A root shell on the far side of a socket or a local pty."""

    def __init__(self, target):
        self.telnet = target.startswith('telnet:')
        self.pid = None
        if target == 'local':
            import pty
            self.pid, self.fd = pty.fork()
            if self.pid == 0:
                os.environ['PS1'] = '# '
                os.execv('/bin/sh', ['sh'])
            self.sock = None
        else:
            if self.telnet:
                _, host, port = target.split(':')
            else:
                host, port = '127.0.0.1', target.split(':')[1]
            self.sock = socket.create_connection((host, int(port)), timeout=15)
        self.buf = b''

    def send(self, data):
        if isinstance(data, str):
            data = data.encode('latin1')
        if self.sock is None:
            os.write(self.fd, data)
        else:
            self.sock.sendall(data)

    def _strip_telnet(self, d):
        out = bytearray()
        i = 0
        while i < len(d):
            c = d[i]
            if c == IAC and i + 1 < len(d):
                cmd = d[i + 1]
                if cmd in (DO, DONT, WILL, WONT) and i + 2 < len(d):
                    self.send(bytes([IAC, WONT if cmd in (DO, DONT) else DONT, d[i + 2]]))
                    i += 3
                    continue
                if cmd == SB:
                    j = d.find(bytes([IAC, SE]), i)
                    i = (j + 2) if j >= 0 else len(d)
                    continue
                i += 2
                continue
            out.append(c)
            i += 1
        return bytes(out)

    def read(self, timeout):
        """What arrives in the next `timeout` seconds, or less if it stops."""
        src = self.fd if self.sock is None else self.sock
        r, _, _ = select.select([src], [], [], timeout)
        if not r:
            return b''
        try:
            d = os.read(self.fd, 65536) if self.sock is None else self.sock.recv(65536)
        except OSError:
            return b''
        if not d:
            raise EOFError
        # AMIX's telnetd ends a line CR NUL (RFC 854's bare CR): the NULs go.
        return self._strip_telnet(d).replace(b'\0', b'') if self.telnet else d

    def expect(self, pats, timeout):
        """Reads until one of pats is in what has arrived; returns it all."""
        end = time.time() + timeout
        got = b''
        while time.time() < end:
            got += self.read(min(1.0, max(0.05, end - time.time())))
            if any(p in got for p in pats):
                break
        return got

    def close(self):
        if self.sock is not None:
            try:
                self.sock.close()
            except OSError:
                pass
        elif self.pid:
            try:
                os.kill(self.pid, 9)
            except OSError:
                pass


def passwd(var):
    path = os.environ.get(var, '')
    if not path or not os.path.exists(path):
        sys.exit('unix_ci: a login asked for a password and %s names no file' % var)
    return open(path).read().strip()


def login(target, timeout=60):
    """A Session at a root prompt, with the terminal a VT100. Amiberry's
    serial port serves one client, and one that connects while the last
    is still going gets a dead socket: connect again until it answers."""
    if not target.startswith('serial:'):
        return login_once(target, timeout)
    end = time.time() + max(timeout, 90)
    while True:
        try:
            return login_once(target, 25)
        except (OSError, EOFError, TimeoutError):
            if time.time() > end:
                raise TimeoutError('no login prompt')
            time.sleep(3)


def login_once(target, timeout):
    s = Session(target)
    if target == 'local':
        s.expect([PROMPT], 5)
        s.send('TERM=vt100; export TERM\n')
        s.expect([PROMPT], 5)
        return s
    eol = '\r\n' if s.telnet else '\r'
    s.eol = eol
    if s.telnet:
        got = s.expect([b'ogin:'], timeout)
    else:
        # A console printed its prompt before we came: ask again. A shell
        # still logged in there answers with its own prompt instead.
        end = time.time() + timeout
        got = b''
        seen = b''
        while time.time() < end and b'ogin:' not in got and PROMPT not in got:
            s.send(eol)
            got = s.expect([b'ogin:', PROMPT], 10)
            seen = (seen + got)[-300:]
        if PROMPT in got and b'ogin:' not in got:
            s.send('TERM=vt100; export TERM' + eol)
            s.expect([PROMPT], 20)
            return s
    if b'ogin:' not in got:
        s.close()
        # What the line said instead, for whoever reads the failure.
        raise TimeoutError('no login prompt; the line said %r'
                           % (seen if not s.telnet else got)[-300:])
    s.send('root' + eol)
    got = s.expect([PROMPT, b'assword:', b'erminal type', b'TERM ='], 30)
    if b'assword:' in got:
        s.send(passwd('UNIX_CI_ROOT_PASS') + eol)
        got = s.expect([PROMPT, b'erminal type', b'TERM =', b'ncorrect'], 30)
        if b'ncorrect' in got:
            s.close()
            sys.exit('unix_ci: the root login was refused')
    if b'erminal type' in got or b'TERM =' in got:
        s.send('vt100' + eol)
        s.expect([PROMPT], 20)
    s.send('TERM=vt100; export TERM' + eol)
    s.expect([PROMPT], 20)
    return s


def run(s, cmd, timeout):
    """(output, status) of cmd; status None if it did not finish in time."""
    eol = getattr(s, 'eol', '\n')
    mark = 'RWP%dX' % (int(time.time() * 1000) % 100000000)
    # The echoed line holds RWP''...X, the output RWP...X: only the output matches.
    s.send("%s; echo %s''%s$?%s" % (cmd, mark[:3], mark[3:], eol))
    pat = re.compile((re.escape(mark) + r'(\d+)').encode())
    end = time.time() + timeout
    got = b''
    while time.time() < end:
        got += s.read(1.0)
        m = pat.search(got)
        if m:
            got += s.expect([PROMPT], 3)
            txt = got[:m.start()].decode('latin1').replace('\r', '')
            txt = re.sub(r'\x1b\[[0-9;?]*[A-Za-z]', '', txt)   # a shell's own escapes
            lines = txt.split('\n')
            if lines and mark[3:] in lines[0]:
                lines = lines[1:]          # the command, echoed back
            return '\n'.join(lines), int(m.group(1))
    return got.decode('latin1').replace('\r', ''), None


def cmd_wait(target, seconds):
    end = time.time() + seconds
    while time.time() < end:
        try:
            s = login(target, timeout=min(60, max(5, end - time.time())))
            out, st = run(s, 'echo up', 30)
            s.send('exit' + getattr(s, 'eol', '\n'))
            s.close()
            if st == 0 and 'up' in out:
                return 0
        except (OSError, EOFError, TimeoutError):
            pass
        time.sleep(5)
    print('unix_ci: no root shell at %s after %d s' % (target, seconds))
    return 1


def cmd_run(target, seconds, command):
    s = login(target)
    out, st = run(s, command, seconds)
    sys.stdout.write(out)
    s.send('exit' + getattr(s, 'eol', '\n'))
    s.close()
    return 99 if st is None else st


def ftp_open(port):
    from ftplib import FTP
    f = FTP()
    f.connect('127.0.0.1', port, timeout=120)
    f.login('dev', passwd('UNIX_CI_DEV_PASS'))
    return f


def ftp_active(f):
    """A listener the guest connects back to (slirp's host address)."""
    lsn = socket.socket()
    lsn.bind(('0.0.0.0', 0))
    lsn.listen(1)
    p = lsn.getsockname()[1]
    host = os.environ.get('UNIX_CI_SLIRP_HOST', '192.168.30.1').replace('.', ',')
    f.voidcmd('TYPE I')
    f.voidcmd('PORT %s,%d,%d' % (host, p >> 8, p & 255))
    return lsn


def cmd_get(port, remote, local):
    f = ftp_open(port)
    lsn = ftp_active(f)
    f.sendcmd('RETR ' + remote)
    c, _ = lsn.accept()
    with open(local, 'wb') as dst:
        while True:
            b = c.recv(65536)
            if not b:
                break
            dst.write(b)
    c.close()
    f.sock.settimeout(None)
    f.voidresp()
    f.quit()
    return 0


def cmd_put(port, local, remote):
    f = ftp_open(port)
    lsn = socket.socket()
    # a small send buffer: sendall keeps pace with the guest (~20 KB/s)
    # instead of returning with megabytes still queued here
    lsn.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 32768)
    lsn.bind(('0.0.0.0', 0))
    lsn.listen(1)
    p = lsn.getsockname()[1]
    f.voidcmd('TYPE I')
    # Active mode: the guest connects back to slirp's host address.
    host = os.environ.get('UNIX_CI_SLIRP_HOST', '192.168.30.1').replace('.', ',')
    f.voidcmd('PORT %s,%d,%d' % (host, p >> 8, p & 255))
    f.sendcmd('STOR ' + remote)
    c, _ = lsn.accept()
    with open(local, 'rb') as src:
        while True:
            b = src.read(8192)
            if not b:
                break
            c.sendall(b)
    c.close()
    f.sock.settimeout(None)
    f.voidresp()
    f.quit()
    return 0


RIGHT, LEFT, F7 = '\x1b[C', '\x1b[D', '\x1b[18~'


def cmd_app(target, d, doc, prog='./retrowp'):
    s = login(target)
    eol = getattr(s, 'eol', '\n')
    run(s, 'rm -f %s/retrowp.alv; echo ci > %s/retrowp.ci' % (d, d), 30)
    s.send('cd %s; RETROWP_HOME=%s LINES=24 COLUMNS=80 %s %s; echo RWP\'\'DONE%s'
           % (d, d, prog, doc, eol))
    title = b'F3=Help' in s.expect([b'F3=Help'], float(os.environ.get('UNIX_CI_APP_START', '180')))
    time.sleep(float(os.environ.get('UNIX_CI_APP_SETTLE', '5')))
    for k in (RIGHT, RIGHT, LEFT):
        s.send(k)
        time.sleep(1.5)
    time.sleep(3)
    s.send(F7)
    exited = b'RWPDONE' in s.expect([b'RWPDONE'], 60)
    if not exited:                         # leave the shell usable for the read below
        s.send(F7)
        exited = b'RWPDONE' in s.expect([b'RWPDONE'], 30)
    s.expect([PROMPT], 5)
    out, _ = run(s, 'cat %s/retrowp.alv; rm -f %s/retrowp.ci' % (d, d), 30)
    s.send('exit' + eol)
    s.close()
    lines = [l.strip() for l in out.split('\n') if l.strip()]
    events = painted = -1
    summary = ''
    for l in lines:
        m = re.match(r'^(\d+) (\d+)$', l)
        if m and events < 0:
            events, painted = int(m.group(1)), int(m.group(2))
        if l.startswith('doc paras='):
            summary = l
    print('app: events=%d painted=%d title=%s exited=%s'
          % (events, painted, 'yes' if title else 'no', 'yes' if exited else 'no'))
    print(summary)
    return 0 if (title and exited and events >= 3 and painted > 0) else 1


def main(a):
    if len(a) >= 3 and a[0] == 'wait':
        return cmd_wait(a[1], int(a[2]))
    if len(a) >= 4 and a[0] == 'run':
        return cmd_run(a[1], int(a[2]), a[3])
    if len(a) >= 4 and a[0] == 'put':
        return cmd_put(int(a[1]), a[2], a[3])
    if len(a) >= 4 and a[0] == 'get':
        return cmd_get(int(a[1]), a[2], a[3])
    if len(a) >= 4 and a[0] == 'app':
        return cmd_app(*a[1:5])
    sys.exit(__doc__)


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
