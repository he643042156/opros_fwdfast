#!/usr/bin/env python3
"""S-11r3 minimal transports: official RouterOS CLI (SSH pty) and dbgsh.

The CLI transport is a port-aware adaptation of the proven
cli_test_726/tools/ros_pty.py marker protocol (SSHPASS from environment;
password never in argv/logs).  The dbgsh transport is the same
echo D_BEGIN/D_END framing used by p7lib (read-only /sys access plus the
in-guest busybox traffic generator).
"""
import fcntl
import os
import pty
import re
import select
import socket
import struct
import sys
import termios
import time

ANSI_RE = re.compile(
    rb"\x1b\[[0-9;?]*[A-Za-z]"
    rb"|\x1b\][^\x07]*(?:\x07|\x1b\\)"
    rb"|\x1b[()][A-Za-z0-9]"
    rb"|\x1b[=>Z]"
    rb"|\x9b[0-9;?]*[A-Za-z]"
)
PROMPT_RE = re.compile(rb"\[[^\]\r\n]+\][^\r\n]*>\s*$")


def clean(data):
    return ANSI_RE.sub(b"", data)


class RosError(RuntimeError):
    pass


class CliSession:
    """Interactive official-CLI session over sshpass/ssh pty."""

    def __init__(self, host, port=22, user="admin", width=240, height=200):
        self.host = host
        self.port = port
        self.user = user
        self.width = width
        self.height = height
        self.pid = None
        self.fd = None
        self.buf = b""
        self._n = 0
        self._pager_at = -1

    def _recv(self, timeout=0.3):
        if self.fd is None:
            return b""
        try:
            r, _, _ = select.select([self.fd], [], [], timeout)
        except (OSError, ValueError):
            return b""
        if not r:
            return b""
        try:
            d = os.read(self.fd, 65536)
        except OSError:
            return b""
        if d:
            self.buf += d
        return d

    def _send(self, data):
        if isinstance(data, str):
            data = data.encode()
        os.write(self.fd, data)

    def _pump_until(self, pred, timeout=20.0):
        end = time.time() + timeout
        while time.time() < end:
            if pred():
                return True
            d = self._recv(0.2)
            if d:
                c = clean(self.buf)
                tail = c[-400:].rstrip()
                pager = ((tail.endswith(b"]") and
                          (b"[Q quit|D dump|" in tail or b"MORE" in tail))
                         or tail.endswith(b"--MORE--"))
                if pager and self._pager_at != len(c):
                    self._pager_at = len(c)
                    self._send(b" ")
                elif b"Do you want to see all sensitive information?" in c[-500:]:
                    self._send(b"n\r")
                    self._pager_at = len(c)
                elif (b"[y/N]" in c[-300:] or b"[Y/n]" in c[-300:] or
                      b"(y/N)" in c[-300:]):
                    self._send(b"n\r")
                    self._pager_at = len(c)
            elif pred():
                return True
        return False

    def connect(self, timeout=40.0):
        env = dict(os.environ)
        if not env.get("SSHPASS"):
            env["SSHPASS"] = env.get("ROS_PASSWORD", "")
        if not env.get("SSHPASS"):
            raise RosError("no SSHPASS/ROS_PASSWORD in environment")
        args = [
            "sshpass", "-e", "ssh", "-tt", "-p", str(self.port),
            "-o", "StrictHostKeyChecking=no",
            "-o", "UserKnownHostsFile=/dev/null",
            "-o", "ConnectTimeout=8",
            "-o", "ServerAliveInterval=15",
            "-o", "LogLevel=ERROR",
            "-o", "PubkeyAuthentication=no",
            "-o", "PreferredAuthentications=password,keyboard-interactive",
            "%s@%s" % (self.user, self.host),
        ]
        pid, fd = pty.fork()
        if pid == 0:
            try:
                os.execvpe(args[0], args, env)
            except Exception:
                os._exit(127)
        self.pid, self.fd = pid, fd
        try:
            fcntl.ioctl(fd, termios.TIOCSWINSZ,
                        struct.pack("HHHH", self.height, self.width, 0, 0))
        except Exception:
            pass
        if not self._pump_until(lambda: PROMPT_RE.search(clean(self.buf))):
            tail = clean(self.buf[-500:]).decode("utf-8", "replace")
            self.close()
            raise RosError("no CLI prompt after login: %r" % tail)
        return self

    def run(self, cmd, timeout=40.0):
        if self.fd is None:
            raise RosError("not connected")
        self.buf = b""
        self._pager_at = -1
        self._n += 1
        mark = "###MK%06d###" % self._n
        if "without-paging" not in cmd:
            m = re.search(r"(^|\s)print(\s+detail)?", cmd)
            if m:
                cmd = cmd[:m.end()] + " without-paging" + cmd[m.end():]
        self._send(cmd + "\r")
        time.sleep(0.12)
        self._send(':put "%s"\r' % mark)
        mbytes = mark.encode()
        marker_re = re.compile(rb"(?m)^\r?" + re.escape(mbytes) + rb"\r?$")

        def pred():
            c = clean(self.buf)
            m = marker_re.search(c)
            return m is not None and PROMPT_RE.search(c, m.end()) is not None

        ok = self._pump_until(pred, timeout=timeout)
        if not ok:
            try:
                self._send(':put "%s"\r' % mark)
            except OSError:
                pass
            ok = self._pump_until(pred, timeout=6.0)
        if not ok:
            raise RosError("timeout after %r; tail=%r" %
                           (cmd, clean(self.buf[-500:])))
        text = clean(self.buf).decode("utf-8", "replace")
        text = text.replace("\r\n", "\n").replace("\r", "\n")
        lines = text.split("\n")
        for i, ln in enumerate(lines):
            if ln.strip() == mark:
                lines = lines[:i]
                break
        cmd_s = cmd.strip()
        cmd_flat = re.sub(r"\s+", "", cmd_s)
        while lines:
            stripped = lines[0].strip()
            if not stripped:
                lines.pop(0)
                continue
            if re.fullmatch(r"\[[^\]\r\n]+\][^\r\n]*>\s*", stripped):
                lines.pop(0)
                continue
            frag = re.sub(r"^\[[^\]]*\]\s*>\s*", "", stripped).lstrip("<>").strip()
            frag_flat = re.sub(r"\s+", "", frag)
            if cmd_s and (stripped == cmd_s or
                          (stripped.startswith("[") and cmd_s in stripped) or
                          (frag_flat and (frag_flat in cmd_flat or
                                          cmd_flat.startswith(frag_flat.rstrip(">"))))):
                lines.pop(0)
                continue
            break
        while lines and (not lines[-1].strip() or
                         re.fullmatch(r"\[[^\]\r\n]+\][^\r\n]*>\s*",
                                      lines[-1].strip()) or
                         ':put "' in lines[-1]):
            lines.pop()
        return "\n".join(lines).strip("\n")

    def close(self):
        if self.fd is not None:
            try:
                os.close(self.fd)
            except OSError:
                pass
            self.fd = None
        if self.pid:
            try:
                os.waitpid(self.pid, os.WNOHANG)
            except OSError:
                pass
            self.pid = None


def dbgsh(host, port, cmd, timeout=25, read_timeout=0.5):
    """Read-only compat shell (TCP 2222): echo D_BEGIN/D_END framing."""
    try:
        s = socket.create_connection((host, port), timeout=4)
    except OSError as e:
        return "", "connect: %s" % e
    s.settimeout(read_timeout)
    try:
        s.recv(4096)
    except OSError:
        pass
    try:
        s.sendall(("echo D_BEGIN\n" + cmd + "\necho D_END\n").encode())
    except OSError as e:
        s.close()
        return "", "send: %s" % e
    out = b""
    end = time.time() + timeout
    while time.time() < end:
        try:
            d = s.recv(65536)
            if not d:
                break
            out += d
            if b"D_END" in out:
                break
        except socket.timeout:
            continue
        except OSError:
            break
    s.close()
    lines = []
    for ln in clean(out).decode("utf-8", "replace").split("\n"):
        if re.match(r"^\s*(~ #\s*)?(echo )?D_(BEGIN|END)\s*$", ln):
            continue
        if re.match(r"^\s*~ #\s*$", ln):
            continue
        if "can't access tty; job control turned off" in ln:
            continue
        lines.append(ln)
    return "\n".join(lines).strip("\n"), None
