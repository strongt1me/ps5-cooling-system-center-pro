#!/usr/bin/env python3
"""A small SMB 2 server for the host test (21.12.2026), written from the protocol's description (MS-SMB2, MS-NLMP, MS-SRVS) and with nothing
of libsmb2 in it: what the client library gets wrong is not hidden by a server that gets it wrong the same way. Read only.

  server.py <root> [--port N] [--dialect 0202|0210|0300|0302] [--sign] [--no-guest] [--no-anonymous] [--max-read N]

Every folder of <root> is a share. User "spieler" with the password "geheim 42ü", also as WERK\\spieler; "zu" is a locked account. Prints
"port N". Names with a meaning (they need not exist):
  file  gesperrt.bin   sharing violation            abbruch.bin  the connection ends at offset 1 MiB
        stumm.bin      its reads get no answer      kaputt.bin   a read fails with a disk error
  dir   verboten       access denied                riesig       more entries than the client takes (100,002)
        boese          names with slashes, "..", an empty one
"""
import hashlib
import hmac
import os
import socket
import stat
import struct
import sys
import threading

OK, MORE = 0, 0xC0000016
LOGON_FAILURE, LOCKED_OUT, DENIED = 0xC000006D, 0xC0000234, 0xC0000022
NOT_FOUND, PATH_NOT_FOUND, BAD_NAME = 0xC0000034, 0xC000003A, 0xC00000CC
IS_DIR, NOT_DIR, NO_MORE, EOF = 0xC00000BA, 0xC0000103, 0x80000006, 0xC0000011
SHARING, DISK, UNSUPPORTED, CLOSED = 0xC0000043, 0xC000009C, 0xC00000BB, 0xC0000128
USERS = {"spieler": "geheim 42ü", "zu": "egal"}


def md4(data):
    """MD4, which Python's hashlib often lacks today; NTLM needs it."""
    f = lambda x, y, z: (x & y) | (~x & z)
    g = lambda x, y, z: (x & y) | (x & z) | (y & z)
    h = lambda x, y, z: x ^ y ^ z
    rot = lambda v, n: ((v << n) | ((v & 0xFFFFFFFF) >> (32 - n))) & 0xFFFFFFFF
    msg = data + b"\x80" + b"\0" * ((55 - len(data)) % 64) + struct.pack("<Q", len(data) * 8)
    st = [0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476]
    rounds = [(f, 0, list(range(16)), (3, 7, 11, 19)), (g, 0x5A827999, [i + 4 * j for i in range(4) for j in range(4)], (3, 5, 9, 13)),
              (h, 0x6ED9EBA1, [0, 8, 4, 12, 2, 10, 6, 14, 1, 9, 5, 13, 3, 11, 7, 15], (3, 9, 11, 15))]
    for o in range(0, len(msg), 64):
        x = struct.unpack("<16I", msg[o:o + 64])
        a, b, c, d = st
        for fn, k, order, shift in rounds:
            for i, n in enumerate(order):
                a, b, c, d = d, rot((a + fn(b, c, d) + x[n] + k) & 0xFFFFFFFF, shift[i % 4]), b, c
        st = [(p + q) & 0xFFFFFFFF for p, q in zip(st, (a, b, c, d))]
    return struct.pack("<4I", *st)


assert md4(b"abc").hex() == "a448017aaf21d8525fc10ae87aa6729d"


def u16(s):
    return s.encode("utf-16-le", "surrogatepass")


def filetime(t):
    return int((t + 11644473600) * 10000000)


class Conn:
    def __init__(self, sock, opt):
        self.s, self.o = sock, opt
        self.key = None
        self.user = None
        self.trees = {}
        self.files = {}
        self.next = 1
        self.challenge = os.urandom(8)

    def recv(self, n):
        b = b""
        while len(b) < n:
            r = self.s.recv(n - len(b))
            if not r:
                raise EOFError
            b += r
        return b

    def run(self):
        try:
            while True:
                n = struct.unpack(">I", self.recv(4))[0]
                msg = self.recv(n)
                if msg[:4] == b"\xffSMB":                      # the first greeting of a client that also knows SMB 1
                    self.negotiate(0, 0, 0)
                    continue
                self.last = None
                while msg:
                    nxt = struct.unpack_from("<I", msg, 20)[0]
                    one, msg = (msg[:nxt], msg[nxt:]) if nxt else (msg, b"")
                    self.command(one)
        except (EOFError, OSError):
            pass
        finally:
            self.s.close()

    def reply(self, h, status, body, session=None, tree=None, signed=None):
        cmd, mid, sid, tid = h
        flags = 1
        sign = self.key is not None and self.o["sign"] and signed is not False
        if sign:
            flags |= 8
        head = struct.pack("<4sHHIHHIIQIIQ16s", b"\xfeSMB", 64, 1, status, cmd, 64, flags, 0, mid, 0xFEFF, tid if tree is None else tree,
                           sid if session is None else session, b"\0" * 16)
        if sign:
            head = head[:48] + hmac.new(self.key, head + body, hashlib.sha256).digest()[:16]
        self.s.sendall(struct.pack(">I", len(head) + len(body)) + head + body)

    def error(self, h, status):
        self.reply(h, status, struct.pack("<HBBIB", 9, 0, 0, 0, 0))

    def command(self, m):
        magic, _, _, _, cmd, _, flags, _, mid, _, tid, sid = struct.unpack_from("<4sHHIHHIIQIIQ", m)
        if magic != b"\xfeSMB":
            raise EOFError
        h = (cmd, mid, sid, tid)
        b = m[64:]
        if cmd > 1:
            if self.user is None:
                return self.error(h, DENIED)
            if self.o["sign"]:
                if not flags & 8 or hmac.new(self.key, m[:48] + b"\0" * 16 + b, hashlib.sha256).digest()[:16] != m[48:64]:
                    print("bad signature, command", cmd, file=sys.stderr, flush=True)
                    return self.error(h, DENIED)
        if cmd == 0:
            return self.negotiate(cmd, mid, sid)
        if cmd == 1:
            return self.session(h, b)
        if cmd == 2:
            self.reply(h, OK, struct.pack("<HH", 4, 0))
            self.user = None
        elif cmd == 3:
            off, ln = struct.unpack_from("<HH", b, 4)
            name = m[off:off + ln].decode("utf-16-le").rsplit("\\", 1)[1]
            root = os.path.join(self.o["root"], name)
            if name != "IPC$" and not os.path.isdir(root):
                return self.error(h, BAD_NAME)
            t = self.next
            self.next += 1
            self.trees[t] = None if name == "IPC$" else root
            self.reply(h, OK, struct.pack("<HBBIII", 16, 2 if name == "IPC$" else 1, 0, 0, 0, 0x1200A9), tree=t)
        elif cmd == 4:
            self.trees.pop(tid, None)
            self.reply(h, OK, struct.pack("<HH", 4, 0))
        elif cmd == 13:
            self.reply(h, OK, struct.pack("<HH", 4, 0))
        elif tid not in self.trees:
            self.error(h, 0xC00000C9)
        elif cmd == 5:
            self.create(h, m, b)
        else:
            fid = {6: 8, 8: 16, 11: 8, 14: 8, 16: 24}.get(cmd)
            if fid is None:
                return self.error(h, UNSUPPORTED)
            k = b[fid:fid + 16]
            if k == b"\xff" * 16:
                if self.last is None:
                    return self.error(h, self.last_error)       # the open before it in the chain failed
                k = self.last
            f = self.files.get(k)
            if f is None:
                return self.error(h, CLOSED)
            if cmd == 6:
                del self.files[k]
                self.reply(h, OK, struct.pack("<HHIQQQQQQI", 60, 0, 0, 0, 0, 0, 0, 0, 0, 0))
            elif cmd == 8:
                self.read(h, b, f)
            elif cmd == 11:
                self.ioctl(h, m, b, k, f)
            elif cmd == 14:
                self.listing(h, b, f)
            else:
                self.info(h, b, f)

    def negotiate(self, cmd, mid, sid):
        d = self.o["dialect"]
        if cmd == 0 and mid == 0 and self.o.get("smb1only"):
            raise EOFError
        body = struct.pack("<HHHH16sIIIIQQHHI", 65, 3 if self.o["sign"] else 1, d, 0, b"T" * 16, 4 if d > 0x202 else 0, 1 << 20, self.o["maxread"], 1 << 20,
                           filetime(1700000000), 0, 128, 0, 0)
        self.reply((0, mid, 0, 0), OK, body)

    def session(self, h, b):
        off, ln = struct.unpack_from("<HH", b, 12)
        tok = b[off - 64:off - 64 + ln]
        at = tok.find(b"NTLMSSP\0")
        if at < 0:
            return self.error(h, LOGON_FAILURE)
        t = tok[at:]
        if struct.unpack_from("<I", t, 8)[0] == 1:
            name = u16("TESTSRV")
            info = struct.pack("<HH", 2, len(name)) + name + struct.pack("<HH", 1, len(name)) + name + struct.pack("<HHQ", 7, 8, filetime(1700000000)) + b"\0" * 4
            ch = struct.pack("<8sIHHII8s8sHHI8s", b"NTLMSSP\0", 2, len(name), len(name), 56, 0x628A8205 & ~0x40000000, self.challenge, b"\0" * 8, len(info), len(info),
                             56 + len(name), b"\x0a\0\0\0\0\0\0\x0f") + name + info
            return self.reply(h, MORE, struct.pack("<HHHH", 9, 0, 72, len(ch)) + ch, session=0x1122334455, signed=False)
        field = lambda o: (lambda ln_, _m, of: t[of:of + ln_])(*struct.unpack_from("<HHI", t, o))
        nt, dom, user = field(20), field(28).decode("utf-16-le"), field(36).decode("utf-16-le")
        guest = 0
        if not user and not nt:
            if self.o["noanon"]:
                return self.error(h, 0xC000000D if self.o["oddanon"] else DENIED)
            guest = 2
        elif user.lower() == "seltsam":
            return self.error(h, 0xC00000BB)
        elif user.lower() == "zu":
            return self.error(h, LOCKED_OUT)
        elif user.lower() in USERS and dom in ("", "WERK"):
            k = hmac.new(md4(u16(USERS[user.lower()])), u16(user.upper() + dom), hashlib.md5).digest()
            if hmac.new(k, self.challenge + nt[16:], hashlib.md5).digest() != nt[:16]:
                return self.error(h, LOGON_FAILURE)
            self.key = hmac.new(k, nt[:16], hashlib.md5).digest()
        elif user.lower() == "guest" and not self.o["noguest"]:
            guest = 1
        else:
            return self.error(h, LOGON_FAILURE)
        self.user = user or "-"
        self.reply(h, OK, struct.pack("<HHHH", 9, guest, 72, 0))

    def create(self, h, m, b):
        disp, opts, off, ln = struct.unpack_from("<IIHH", b, 36)
        access = struct.unpack_from("<I", b, 24)[0]
        name = m[off:off + ln].decode("utf-16-le", "surrogatepass")
        root = self.trees[h[3]]
        self.last = None

        def bad(e):
            self.last_error = e
            self.error(h, e)
        f = {"name": name, "pos": 0, "out": b"", "real": None}
        if root is not None and (disp != 1 or access & 0x000D0156 or access & 0x40000000):
            print("the client asked to write: %s %#x %d" % (name, access, disp), file=sys.stderr, flush=True)
            open(os.path.join(self.o["root"], ".geschrieben"), "w").close()
            return bad(DENIED)
        size, attr, mt = 0, 0x20, 0
        base = name.rsplit("\\", 1)[-1]
        if root is None:
            if name.lower().lstrip("\\") != "srvsvc":
                return bad(NOT_FOUND)
        elif base == "gesperrt.bin":
            return bad(SHARING)
        elif base == "verboten" and opts & 1:
            return bad(DENIED)
        elif base in ("riesig", "boese", "verboten"):
            attr = 0x10
        elif base in ("abbruch.bin", "stumm.bin", "kaputt.bin"):
            size = 3 << 20
        else:
            p = os.path.join(root, *[x for x in name.split("\\") if x])
            try:
                st = os.lstat(p)
            except OSError:
                return bad(NOT_FOUND if os.path.isdir(os.path.dirname(p)) else PATH_NOT_FOUND)
            f["real"], size, mt = p, st.st_size, st.st_mtime
            attr = self.attr(st)
        if opts & 1 and not attr & 0x10:
            return bad(NOT_DIR)
        if opts & 0x40 and attr & 0x10:
            return bad(IS_DIR)
        fid = struct.pack("<QQ", self.next, self.next)
        self.next += 1
        f.update(size=size, attr=attr, mtime=mt)
        self.files[fid] = f
        self.last = fid
        self.reply(h, OK, struct.pack("<HBBI", 89, 0, 0, 1) + struct.pack("<4Q", *[filetime(mt)] * 4) + struct.pack("<QQII", size, size, attr, 0) + fid + struct.pack("<II", 0, 0))

    @staticmethod
    def attr(st):
        return 0x400 if stat.S_ISLNK(st.st_mode) else 0x10 if stat.S_ISDIR(st.st_mode) else 0x20

    def read(self, h, b, f):
        ln, off = struct.unpack_from("<IQ", b, 4)
        base = f["name"].rsplit("\\", 1)[-1]
        if ln > self.o["maxread"]:
            return self.error(h, 0xC000000D)
        if base == "stumm.bin":
            return None
        if base == "kaputt.bin":
            return self.error(h, DISK)
        if base == "abbruch.bin":
            if off >= 1 << 20:
                raise EOFError
            data = b"\xAB" * min(ln, f["size"] - off)
        else:
            with open(f["real"], "rb") as x:
                x.seek(off)
                data = x.read(ln)
        if not data:
            return self.error(h, EOF)
        self.reply(h, OK, struct.pack("<HBBIII", 17, 80, 0, len(data), 0, 0) + data)

    def entries(self, f):
        base = f["name"].rsplit("\\", 1)[-1]
        for n in (".", ".."):
            yield n, 0, 0x10, 0
        if base == "riesig":
            for i in range(100001):
                yield "e%06d" % i, 1, 0x20, 0
        elif base == "boese":
            for n in ("../../etc/passwd", "a/b", "/", "gut.txt", "\udc00kaputt", "x" * 200):
                yield n, 5, 0x20, 0
        else:
            for n in sorted(os.listdir(f["real"])):
                st = os.lstat(os.path.join(f["real"], n))
                yield n, st.st_size, self.attr(st), st.st_mtime

    def listing(self, h, b, f):
        cls, flags = b[2], b[3]
        room = min(struct.unpack_from("<I", b, 28)[0], 1 << 20)
        if cls != 38 or not f["attr"] & 0x10:
            return self.error(h, UNSUPPORTED)
        if flags & 1 or "it" not in f:
            f["it"], f["held"] = self.entries(f), None
        out, last = bytearray(), None
        while True:
            e = f["held"] or next(f["it"], None)
            f["held"] = None
            if e is None:
                break
            n = u16(e[0])
            size = 0 if e[2] & 0x10 else e[1]
            one = struct.pack("<II4QQQIIIIQ", 0, 0, *[filetime(e[3])] * 4, size, size, e[2], len(n), 0, 0, len(out) + 7) + n
            pad = -len(out) % 8
            if len(out) + pad + len(one) > room:
                f["held"] = e
                break
            out += b"\0" * pad
            if last is not None:
                struct.pack_into("<I", out, last, len(out) - last)
            last = len(out)
            out += one
        if not out:
            return self.error(h, NO_MORE)
        self.reply(h, OK, struct.pack("<HHI", 9, 72, len(out)) + bytes(out))

    def info(self, h, b, f):
        if b[2] != 1 or b[3] != 18:
            return self.error(h, UNSUPPORTED)
        n = u16("\\" + f["name"])
        d = 1 if f["attr"] & 0x10 else 0
        size = 0 if d else f["size"]
        out = (struct.pack("<4QII", *[filetime(f["mtime"])] * 4, f["attr"], 0) + struct.pack("<QQIBBH", size, size, 1, 0, d, 0) + struct.pack("<QIIQII", 77, 0, 0x120089, 0, 0, 0) +
               struct.pack("<I", len(n)) + n)
        self.reply(h, OK, struct.pack("<HHI", 9, 72, len(out)) + out)

    def ioctl(self, h, m, b, fid, f):
        code = struct.unpack_from("<I", b, 4)[0]
        off, ln = struct.unpack_from("<II", b, 24)
        if code != 0x0011C017 or self.trees[h[3]] is not None:
            return self.error(h, UNSUPPORTED)
        req = m[off:off + ln]
        call = struct.unpack_from("<I", req, 12)[0]
        if req[2] == 11:                                        # bind: the first context (NDR32) is taken, the others are not
            n = req[24]
            ndr32 = bytes.fromhex("045d888aeb1cc9119fe808002b10486002000000")
            sec = b"\\PIPE\\srvsvc\0"
            body = struct.pack("<HHIH", 4280, 4280, 0x53F0, len(sec)) + sec
            body += b"\0" * (-(16 + len(body)) % 4) + struct.pack("<BBH", n, 0, 0)
            for i in range(n):
                body += struct.pack("<HH", 0, 0) + ndr32 if i == 0 else struct.pack("<HH", 2, 2) + b"\0" * 20
            out = struct.pack("<BBBB4sHHI", 5, 0, 12, 3, b"\x10\0\0\0", 16 + len(body), 0, call) + body
        else:
            def text(s):
                w = u16(s + "\0")
                return struct.pack("<III", len(s) + 1, 0, len(s) + 1) + w + b"\0" * (-len(w) % 4)
            sh = [(n, 0) for n in sorted(os.listdir(self.o["root"])) if not n.startswith(".")] + [("C$", 0x80000000), ("IPC$", 0x80000003), ("Drucker", 1), ("Versteckt$", 0)]
            stub = struct.pack("<IIIII", 1, 1, 0x20000, len(sh), 0x20004) + struct.pack("<I", len(sh))
            for i, (n, ty) in enumerate(sh):
                stub += struct.pack("<III", 0x30000 + i * 8, ty, 0x30004 + i * 8)
            for n, ty in sh:
                stub += text(n) + text("Bemerkung")
            stub += struct.pack("<III", len(sh), 0, 0)
            out = struct.pack("<BBBB4sHHIIHBB", 5, 0, 2, 3, b"\x10\0\0\0", 24 + len(stub), 0, call, len(stub), 0, 0, 0) + stub
        self.reply(h, OK, struct.pack("<HHI", 49, 0, code) + fid + struct.pack("<IIIIII", 112, 0, 112, len(out), 0, 0) + out)


def main():
    a = sys.argv[1:]
    val = lambda k, d: a[a.index(k) + 1] if k in a else d
    opt = {"root": a[0], "dialect": int(val("--dialect", "0210"), 16), "sign": "--sign" in a, "noguest": "--no-guest" in a, "noanon": "--no-anonymous" in a, "oddanon": "--odd-anonymous" in a,
           "maxread": int(val("--max-read", str(1 << 20))), "smb1only": "--smb1" in a}
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", int(val("--port", "0"))))
    srv.listen(32)
    print("port", srv.getsockname()[1], flush=True)
    while True:
        s, _ = srv.accept()
        s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        threading.Thread(target=Conn(s, opt).run, daemon=True).start()


if __name__ == "__main__":
    main()
