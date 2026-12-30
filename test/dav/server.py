#!/usr/bin/env python3
"""A small WebDAV server for the host test (21.12.2026), written from RFC 4918, 9112, 7616 and 7617 with nothing of the client in it. Read only: a
method that would change something is noted in <root>/.geschrieben.

  server.py <root> [--style apache|iis|cloud|old] [--auth none|basic|digest|digest-old|both|ntlm] [--greet ssh|tls|https|web|web404|silent] [--idle S]

  apache   prefix D:, paths, Content-Length, a redirect to folders without the last slash
  iis      no prefix, whole addresses with http://, chunks, CDATA, one address in capitals
  cloud    behind a proxy: it answers with other paths than it was asked for; leaves the folder itself out; a 404 propstat first
  old      HTTP/1.0, closes after every answer, knows no ranges
User "spieler" with the password "geheim 42ü". Prints "port N". Names with a meaning (they need not exist):
  file  gesperrt.bin  423     kaputt.bin  500 for GET     abbruch.bin  everything ends after 1 MiB     stumm.bin  silence after 1 MiB
        kurz.bin      a body shorter than the listing promised     ohne.bin   the listing gives no size
  dir   verboten      403     riesig      more entries than the client takes (100,002)
        boese         names with slashes, "..", another folder, a zero     halb  the answer ends in the middle
        teils, weg    one of two entries is refused (403); is gone (404)
        doctype       entities of its own     fort  a redirect to another server     heim  a redirect to https
"""
import argparse
import base64
import email.utils
import hashlib
import os
import re
import socket
import threading
import time
from urllib.parse import quote, unquote
from xml.sax.saxutils import escape

ap = argparse.ArgumentParser()
ap.add_argument("root")
ap.add_argument("--style", default="apache")
ap.add_argument("--auth", default="none")
ap.add_argument("--greet", default="")
ap.add_argument("--idle", type=float, default=60)
A = ap.parse_args()
MIB = 1 << 20
USER, PW = "spieler", "geheim 42ü"
ODD = ("gesperrt.bin", "kaputt.bin", "abbruch.bin", "stumm.bin", "kurz.bin", "ohne.bin")
NAMED = ("verboten", "riesig", "boese", "teils", "weg", "halb", "doctype", "fort", "heim")
used = {}                                # nonce -> the numbers it was used with
lock = threading.Lock()


def md5(s):
    return hashlib.md5(s.encode("utf-8")).hexdigest()


class Client:
    def __init__(self, sock):
        self.s, self.n = sock, 0
        self.f = sock.makefile("rb")

    def answer(self, status, body=b"", head=(), chunks=False, length=None):
        old = A.style == "old"
        h = ["HTTP/1.%d %s" % (0 if old else 1, status), "Server: test"] + list(head)
        if chunks:
            h.append("Transfer-Encoding: chunked")
        elif not old or length is not None:
            h.append("content-length: %d" % (len(body) if length is None else length))
        self.s.sendall(("\r\n".join(h) + "\r\n\r\n").encode("utf-8"))
        if chunks:
            for i in range(0, len(body), 1000):
                b = body[i:i + 1000]
                self.s.sendall(b"%x;x=1\r\n" % len(b) + b + b"\r\n")
            self.s.sendall(b"0\r\nX-Trailer: 1\r\n\r\n")
        else:
            self.s.sendall(body)
        if old:
            raise ConnectionError

    # ---- login
    def challenge(self, stale=False):
        nonce = md5(str(time.time()) + os.urandom(8).hex())
        with lock:
            used[nonce] = set()
        d = 'Digest realm="Kel\\"ler", nonce="%s", opaque="o,p=q"' % nonce + (", stale=true" if stale else "")
        d += "" if A.auth == "digest-old" else ', algorithm=MD5-sess, qop="auth-int,auth"' if A.auth == "both" else ', algorithm=MD5, qop="auth"'
        return {"basic": ['WWW-Authenticate: Basic realm="x, Digest y"'], "digest": ["WWW-Authenticate: " + d], "digest-old": ["www-authenticate: " + d],
                "both": ['WWW-Authenticate: Basic realm="x", ' + d], "ntlm": ["WWW-Authenticate: Negotiate", "WWW-Authenticate: NTLM"]}[A.auth]

    def login(self, verb, target, auth):
        """None: come in; else the challenge"""
        if A.auth == "none":
            return None
        kind, _, rest = (auth or "").partition(" ")
        if kind == "Basic" and A.auth == "basic":
            return None if base64.b64decode(rest).decode("utf-8") == USER + ":" + PW else self.challenge()
        assert kind != "Basic", "the password was sent although Digest was offered"
        if kind != "Digest":
            return self.challenge()
        d = {k.lower(): (q or t) for k, q, t in re.findall(r'(\w+)=(?:"((?:[^"\\]|\\.)*)"|([^\s,]+))', rest)}
        d = {k: re.sub(r"\\(.)", r"\1", v) for k, v in d.items()}
        assert d["uri"] == target and d["opaque"] == "o,p=q" and d["realm"] == 'Kel"ler', d
        with lock:
            seen = used.get(d["nonce"])
            if seen is None:
                return self.challenge()
            if "nc" in d:
                assert d["nc"] not in seen, "a number twice"
                seen.add(d["nc"])
            if len(seen) > 25 or (A.auth == "digest-old" and self.n > 25):
                self.n = 0
                stale = True
            else:
                stale = False
        ha1 = md5("%s:%s:%s" % (USER, d["realm"], PW))
        if A.auth == "both":
            ha1 = md5("%s:%s:%s" % (ha1, d["nonce"], d["cnonce"]))
        ha2 = md5("%s:%s" % (verb, target))
        want = md5(":".join([ha1, d["nonce"], ha2] if A.auth == "digest-old" else [ha1, d["nonce"], d["nc"], d["cnonce"], "auth", ha2]))
        if d["username"] != USER or d["response"] != want:
            return self.challenge()
        return self.challenge(True) if stale else None

    # ---- PROPFIND
    def entry(self, path, isdir, size, mtime, raw=None):
        href = raw if raw is not None else quote(path + ("/" if isdir and path != "/" else ""), safe="/~!'()*&")
        when = email.utils.formatdate(mtime, usegmt=True)
        if A.style == "iis":
            host = "http://127.0.0.1:%d" % self.s.getsockname()[1]
            return ('<response><href><![CDATA[%s%s]]></href><propstat><status>HTTP/1.1 200 OK</status><prop><getlastmodified>%s</getlastmodified><resourcetype>%s'
                    '</resourcetype><getcontentlength>%s</getcontentlength></prop></propstat></response>') % (host, href, when, "<collection/>" if isdir else "", size or 0)
        miss = '<D:propstat><D:prop><D:getcontentlength>77</D:getcontentlength><x:y a=">"/></D:prop><D:status>HTTP/1.1 404 Not Found</D:status></D:propstat>'
        return ('\n<D:response xmlns:lp1="DAV:">\n<D:href>\n%s</D:href>\n%s<D:propstat>\n<D:prop>\n<lp1:resourcetype>%s</lp1:resourcetype>%s<lp1:getlastmodified>%s'
                '</lp1:getlastmodified>\n</D:prop>\n<D:status>HTTP/1.1 200 OK</D:status>\n</D:propstat>\n</D:response>') % (
                    escape(href), miss if A.style == "cloud" else "", "<D:collection />" if isdir else "",
                    "" if isdir or size is None else "<lp1:getcontentlength>%d</lp1:getcontentlength>" % size, when)

    def listing(self, p, depth):
        base, out = os.path.basename(p), []
        now = 1700000000
        pre = "/hinter/dem/proxy" if A.style == "cloud" else ""
        real = os.path.join(A.root, p.lstrip("/"))
        if base in ODD:
            return [self.entry(p, False, None if base == "ohne.bin" else 3 * MIB, now)]
        if base not in NAMED and not os.path.exists(real):
            return None
        isdir = base in NAMED or os.path.isdir(real)
        st = os.stat(A.root if base in NAMED else real)
        if not (A.style == "cloud" and depth == "1" and isdir and p.count("/") > 1 and os.path.isdir(real) and len(os.listdir(real)) > 1):
            out.append(self.entry((pre + p).rstrip("/") or "/", isdir, st.st_size, st.st_mtime))
        if depth == "0" or not isdir:
            return out
        if base == "riesig":
            return out + [self.entry("%s/n%06d" % (p, i), False, 1, now) for i in range(100002)]
        if base == "boese":
            for raw in ("%s/..", "%s/.", "%s/a%%2Fb", "%s/../../etc/passwd", "%s/null%%00.txt", "%s/zeile%%0Aneu", "%s//gut.txt", "%s/tief/passwd", "/passwd", "", "passwd",
                        "%s/" + "x" * 9000):
                out.append(self.entry("", False, 5, now, raw=raw % (pre + p) if "%s" in raw else raw))
            return out
        if base in ("teils", "weg"):      # one file, and one more that the server refuses / that is gone since
            out.append(self.entry(p + "/da.txt", False, 5, now))
            out.append("<D:response><D:href>%s/nicht.txt</D:href><D:status>HTTP/1.1 %s</D:status></D:response>" % (pre + p, "403 Forbidden" if base == "teils" else "404 Not Found"))
            return out
        if base in NAMED:
            return out
        for n in sorted(os.listdir(real)):
            if not n.startswith("."):
                s = os.stat(os.path.join(real, n))
                d = os.path.isdir(os.path.join(real, n))
                out.append(self.entry("%s%s/%s" % (pre, p.rstrip("/"), n), d, s.st_size, s.st_mtime))
        return out

    def propfind(self, p, depth, body):
        base = os.path.basename(p)
        assert depth in ("0", "1") and b"propfind" in body and b"getcontentlength" in body
        if base == "verboten":
            return self.answer("403 Forbidden", b"no")
        if base == "fort":
            return self.answer("302 Found", b"", ["Location: http://127.0.0.1:1/x/"])
        if base == "heim":
            return self.answer("301 Moved Permanently", b"", ["Location: https://127.0.0.1/heim/"])
        out = self.listing(p, depth)
        if out is None:
            return self.answer("404 Not Found", b"<html>no</html>")
        text = '<?xml version="1.0" encoding="utf-8"?>\n<!-- a > b -->\n'
        if base == "doctype":
            text += '<!DOCTYPE x [<!ENTITY a "boom">]>'
            out.append(self.entry("", False, 5, 0, raw=p + "/x&a;y"))
        ms = "multistatus" if A.style == "iis" else "D:multistatus"
        text += "<%s xmlns%s=\"DAV:\">%s</%s>\n" % (ms, "" if A.style == "iis" else ":D", "".join(out), ms)
        b = text.encode("utf-8")
        if base == "halb":
            b = b[:-20]
        return self.answer("207 Multi-Status", b, ['Content-Type: application/xml; charset="utf-8"'], chunks=A.style == "iis")

    # ---- GET
    def get(self, p, rng):
        name, real = os.path.basename(p), os.path.join(A.root, p.lstrip("/"))
        if name == "gesperrt.bin":
            return self.answer("423 Locked")
        if name == "kaputt.bin":
            return self.answer("500 Internal Server Error", b"x" * 100)
        if name == "kurz.bin":
            return self.answer("200 OK", b"x" * MIB)
        if name == "ohne.bin":
            return self.answer("200 OK", b"y" * 1234)
        if name in ("abbruch.bin", "stumm.bin"):
            self.s.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % (3 * MIB) + b"x" * MIB)
            if name == "stumm.bin":
                time.sleep(20)
            raise ConnectionError
        if not os.path.isfile(real):
            return self.answer("404 Not Found")
        data = open(real, "rb").read()
        m = re.fullmatch(r"bytes=(\d+)-", rng or "")
        if m and A.style != "old":
            a = int(m[1])
            if a >= len(data):
                return self.answer("416 Range Not Satisfiable")
            return self.answer("206 Partial Content", data[a:], ["Content-Range: bytes %d-%d/%d" % (a, len(data) - 1, len(data))])
        return self.answer("200 OK", data, chunks=A.style == "iis", length=len(data) if A.style == "old" else None)

    def run(self):
        try:
            if A.greet == "ssh":
                return self.s.sendall(b"SSH-2.0-OpenSSH_9.6\r\n")
            self.s.settimeout(A.idle)
            while raw := self.f.readline():
                verb, target, _ = raw.decode("ascii").split(" ")
                head = {}
                while (h := self.f.readline()) not in (b"\r\n", b""):
                    k, _, v = h.decode("ascii").partition(":")
                    head[k.lower()] = v.strip()
                body = self.f.read(int(head.get("content-length", 0)))
                self.n += 1
                if A.greet == "silent":
                    return time.sleep(20)
                if A.greet == "tls":
                    return self.s.sendall(b"\x15\x03\x01\x00\x02\x02\x46")
                if A.greet == "https":
                    self.answer("400 Bad Request", b"<h1>The plain HTTP request was sent to HTTPS port</h1>")
                    continue
                if A.greet == "web404":
                    self.answer("404 Not Found", b"no such page")
                    continue
                if A.greet == "web":
                    self.answer("405 Method Not Allowed", b"no")
                    continue
                assert head["host"] == "127.0.0.1:%d" % self.s.getsockname()[1]
                ch = self.login(verb, target, head.get("authorization"))
                if ch:
                    self.answer("401 Unauthorized", b"<html>login</html>", ch)
                    continue
                p = unquote(target)
                assert "//" not in p and "/../" not in p, p
                isdir = p.endswith("/")
                p = p.rstrip("/") or "/"
                if verb == "PROPFIND":
                    if A.style == "apache" and not isdir and os.path.isdir(os.path.join(A.root, p.lstrip("/"))):
                        self.answer("301 Moved Permanently", b"<html>moved</html>", ["Location: http://%s%s/" % (head["host"], target)])
                    else:
                        self.propfind(p, head.get("depth"), body)
                elif verb == "GET":
                    self.get(p, head.get("range"))
                else:
                    open(A.root + "/.geschrieben", "w").close()
                    self.answer("405 Method Not Allowed")
        except (ConnectionError, BrokenPipeError, TimeoutError):
            pass
        finally:
            try:
                self.s.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            self.s.close()


srv = socket.socket()
srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
srv.bind(("127.0.0.1", 0))
srv.listen(32)
print("port", srv.getsockname()[1], flush=True)
while True:
    sock, _ = srv.accept()
    threading.Thread(target=Client(sock).run, daemon=True).start()
