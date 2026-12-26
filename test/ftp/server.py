#!/usr/bin/env python3
"""A small FTP server for the host test (21.12.2026), written from RFC 959, 2428, 2640 and 3659 with nothing of the client in it. Read only: a
command that would change something is noted in <root>/.geschrieben.

  server.py <root> [--style new|unix|dos|console] [--no-anonymous] [--no-rest] [--greet ssh|full|tls|silent] [--tls-only] [--no-data]

  new      MLSD, MLST, EPSV, UTF-8                     unix     none of these; LIST as "ls -l"; PASV names another address
  dos      LIST as Windows writes it                   console  MLSD of the current folder only, no MLST, no EPSV
User "spieler" with the password "geheim 42ü"; "zu" is a locked account. Prints "port N". Names with a meaning (they need not exist):
  file  gesperrt.bin  450 busy     kaputt.bin  451 after 1 MiB     abbruch.bin  everything ends after 1 MiB     stumm.bin  silence after 1 MiB
        kurz.bin      226 after 1 MiB, but MLST promised more
        null.bin      MLST says 0 bytes, 1 MiB comes    mehr.bin  MLST says 10 bytes, 1 MiB comes    genau.bin  MLST says 0, SIZE says the 1 MiB that comes
  SIZE is known to the styles new and dos; of the files above only genau.bin has one.   wort.bin  MLST and SIZE answer 501 for this name
  dir   verboten      550 denied   riesig      more entries than the client takes (100,002)       boese  names with slashes, "..", an empty one
        entering these works, listing them does not (26.12.2026): zu550  "550 Failed to open directory."   zu226  nothing comes, and "226 Transfer done (but
        failed to open directory)." as vsftpd says it   stumm550  550 without a reason      leer450  "450 No files found": empty    tuecke  notiz.txt and zu226
"""
import argparse
import os
import socket
import stat
import threading
import time

ap = argparse.ArgumentParser()
ap.add_argument("root")
ap.add_argument("--style", default="new")
ap.add_argument("--no-anonymous", action="store_true")
ap.add_argument("--no-rest", action="store_true")
ap.add_argument("--greet", default="")
ap.add_argument("--tls-only", action="store_true")
ap.add_argument("--no-data", action="store_true")
A = ap.parse_args()
MIB = 1 << 20
PARAM = "wort.bin"                      # a real file, but MLST and SIZE of its name are a "501 syntax error in parameters"
ODD = ("gesperrt.bin", "kaputt.bin", "abbruch.bin", "stumm.bin", "kurz.bin", "null.bin", "mehr.bin", "genau.bin")
LISTED = {"null.bin": 0, "mehr.bin": 10, "genau.bin": 0}         # what MLST says of them; the others: 3 MiB
ENTER = ("zu550", "zu226", "stumm550", "leer450", "tuecke")       # folders that can be entered
MONTH = "Jan Feb Mar Apr May Jun Jul Aug Sep Oct Nov Dec".split()


class Client:
    def __init__(self, sock):
        self.s, self.cwd, self.user, self.ok, self.pasv, self.rest = sock, "/", None, False, None, 0
        self.f = sock.makefile("rb")

    def say(self, line):
        self.s.sendall(line.encode("utf-8") + b"\r\n")

    def path(self, arg):
        p = arg if arg.startswith("/") else self.cwd.rstrip("/") + "/" + arg
        parts = []
        for x in p.split("/"):
            if x == "..":
                parts = parts[:-1]
            elif x and x != ".":
                parts.append(x)
        return "/" + "/".join(parts)

    def real(self, p):
        return os.path.join(A.root, p.lstrip("/").replace("tuecke/notiz.txt", "notiz.txt"))

    def data(self):
        if not self.pasv:
            return None
        self.pasv.settimeout(5)
        try:
            c, _ = self.pasv.accept()
        except OSError:
            c = None
        self.pasv.close()
        self.pasv = None
        return c

    def listen(self):
        if self.pasv:
            self.pasv.close()
        self.pasv = socket.socket(self.s.family)
        self.pasv.bind((self.s.getsockname()[0], 0))
        self.pasv.listen(1)
        port = self.pasv.getsockname()[1]
        if A.no_data:
            self.pasv.close()
            self.pasv = None
        return port

    @staticmethod
    def fact(st, odd=None):
        kind = "dir" if stat.S_ISDIR(st.st_mode) else "OS.unix=slink:" if stat.S_ISLNK(st.st_mode) else "file"
        size = "" if kind == "dir" else "size=%d;" % (st.st_size if odd is None else odd)
        return "Type=%s;%sModify=%s;Perm=r;" % (kind, size, time.strftime("%Y%m%d%H%M%S", time.gmtime(st.st_mtime)))

    def line(self, name, st):
        t = time.localtime(st.st_mtime)
        if A.style in ("new", "console"):
            return "%s %s" % (self.fact(st), name)
        if A.style == "dos":
            h = t.tm_hour % 12 or 12
            return "%02d-%02d-%02d  %02d:%02d%s %20s %s" % (t.tm_mon, t.tm_mday, t.tm_year % 100, h, t.tm_min, "PM" if t.tm_hour > 11 else "AM",
                                                         "<DIR>         " if stat.S_ISDIR(st.st_mode) else st.st_size, name)
        when = "%02d:%02d" % (t.tm_hour, t.tm_min) if 0 <= time.time() - st.st_mtime < 15552000 else " %d" % t.tm_year
        link = " -> notiz.txt" if stat.S_ISLNK(st.st_mode) else ""
        return "%s 1 ftp ftp %12d %s %2d %5s %s%s" % (stat.filemode(st.st_mode), st.st_size, MONTH[t.tm_mon - 1], t.tm_mday, when, name, link)

    def listing(self, p):
        base = os.path.basename(p)
        st = os.stat(A.root)
        if base == "riesig":
            return [self.line("n%06d" % i, st) for i in range(100002)]
        if base == "boese":
            f = os.stat(A.root + "/Spiele/notiz.txt")
            return [self.line(n, f) for n in ("..", "a/b", "../../etc/passwd", "", ".", "gut.txt")] + ["", "Unsinn", "type=file", "\t"]
        if base == "tuecke":
            return [self.line("notiz.txt", os.stat(A.root + "/Spiele/notiz.txt")), self.line("zu226", st)]
        out = [] if A.style == "dos" else [self.line(".", st), self.line("..", st)] if A.style == "unix" else \
              ["Type=cdir;Modify=20260101000000; /", "Type=pdir;Modify=20260101000000; .."]
        if A.style == "unix":
            out.insert(0, "total 12")
        return out + [self.line(n, os.lstat(os.path.join(self.real(p), n))) for n in sorted(os.listdir(self.real(p)))]

    def send(self, parts, end="226 Transfer complete"):
        c = self.data()
        if not c:
            self.say("425 Can't open data connection")
            return
        self.say("150 Opening data connection")
        try:
            for b in parts:
                c.sendall(b)
        except OSError:
            end = "426 Connection closed; transfer aborted"
        c.close()
        self.say(end)

    def retr(self, p):
        name = os.path.basename(p)
        rest, self.rest = self.rest, 0
        if name == "gesperrt.bin":
            return self.say("450 File busy")
        if name in ODD:
            if name == "stumm.bin" or name == "abbruch.bin":
                c = self.data()
                self.say("150 Opening data connection")
                c.sendall(b"x" * MIB)
                if name == "stumm.bin":
                    time.sleep(20)
                c.close()
                raise ConnectionError
            return self.send([b"x" * MIB], "451 Local error" if name == "kaputt.bin" else "226 Transfer complete")
        real = self.real(p)
        if not os.path.isfile(real):
            return self.say("550 %s: No such file or directory" % p)

        def parts():
            with open(real, "rb") as f:
                f.seek(rest)
                while b := f.read(65536):
                    yield b
        return self.send(parts())

    def login(self, cmd, arg):
        if A.tls_only and cmd in ("USER", "PASS"):
            return self.say("534 Policy requires SSL.")
        if cmd == "USER":
            self.user = arg
            return self.say("331 Password required for %s" % arg)
        if cmd == "PASS" and self.user:
            if self.user == "zu":
                return self.say("532 Need account for storing files")
            self.ok = (self.user == "spieler" and arg == "geheim 42ü") or (self.user == "anonymous" and not A.no_anonymous)
            return self.say("230-Welcome\r\n 230 is not the end\r\n230 Logged in" if self.ok else "530 Login incorrect.")
        return self.say("530 Please login with USER and PASS.")

    def command(self, cmd, arg):
        new = A.style == "new"
        if cmd == "QUIT":
            self.say("221 Bye")
            return False
        if cmd in ("USER", "PASS") or not self.ok:
            self.login(cmd, arg)
        elif cmd == "OPTS":
            self.say("200 UTF8 set to on" if new else "501 Option not understood")
        elif cmd in ("TYPE", "NOOP"):
            self.say("200 OK")
        elif cmd == "EPSV" and A.style in ("new", "dos"):
            self.say("229 Entering Extended Passive Mode (|||%d|)" % self.listen())
        elif cmd == "PASV":
            port = self.listen()
            self.say("227 Entering Passive Mode (10,99,99,99,%d,%d)." % (port >> 8, port & 255))
        elif cmd == "REST" and not A.no_rest:
            self.rest = int(arg)
            self.say("350 Restarting at %s" % arg)
        elif cmd == "CWD":
            p = self.path(arg)
            if os.path.basename(p) == "verboten":
                self.say("550 Permission denied")
            elif os.path.basename(p) in ("riesig", "boese") + ENTER or os.path.isdir(self.real(p)):
                self.cwd = p
                self.say("250 OK")
            else:
                self.say("550 Failed to change directory.")
        elif cmd in ("MLST", "SIZE") and new and os.path.basename(self.path(arg)) == PARAM:
            self.say("501 Syntax error in parameters or arguments.")
        elif cmd == "MLST" and new:
            p = self.path(arg)
            n = os.path.basename(p)
            if n in ODD:
                self.say("250-Listing\r\n %s %s\r\n250 End" % (self.fact(os.stat(A.root + "/Spiele/notiz.txt"), LISTED.get(n, 3 * MIB)), p))
            elif n in ("riesig", "boese", "verboten") + ENTER:
                self.say("250-Listing\r\n %s %s\r\n250 End" % (self.fact(os.stat(A.root)), p))
            elif os.path.lexists(self.real(p)):
                self.say("250-Listing\r\n %s %s\r\n250 End" % (self.fact(os.lstat(self.real(p))), p))
            else:
                self.say("550 No such file or directory")
        elif cmd in ("MLSD", "LIST") and os.path.basename(self.cwd) in ENTER[:4] and (cmd == "LIST" or A.style in ("new", "console")):
            what = os.path.basename(self.cwd)
            if what == "zu226":
                self.send([], "226 Transfer done (but failed to open directory).")
            else:
                self.say({"zu550": "550 Failed to open directory.", "stumm550": "550 Error", "leer450": "450 No files found"}[what])
        elif cmd == "MLSD" and A.style in ("new", "console"):
            self.send([("\r\n".join(self.listing(self.cwd)) + "\r\n").encode("utf-8")])
        elif cmd == "LIST" and A.style != "console":
            assert not arg
            self.send([("\r\n".join(self.listing(self.cwd)) + "\r\n").encode("utf-8")])
        elif cmd == "SIZE" and A.style in ("new", "dos"):
            p = self.path(arg)
            if os.path.basename(p) == "genau.bin":
                self.say("213 %d" % MIB)
            elif os.path.basename(p) not in ODD and os.path.isfile(self.real(p)):
                self.say("213 %d" % os.path.getsize(self.real(p)))
            else:
                self.say("550 Could not get file size.")
        elif cmd == "RETR":
            self.retr(self.path(arg))
        elif cmd in ("STOR", "STOU", "APPE", "DELE", "RMD", "MKD", "RNFR", "RNTO", "SITE", "MFMT"):
            open(A.root + "/.geschrieben", "w").close()
            self.say("550 Read only")
        else:
            self.say("500 Unknown command.")
        return True

    def run(self):
        try:
            if A.greet == "ssh":
                return self.say("SSH-2.0-OpenSSH_9.6")
            if A.greet == "full":
                return self.say("421 Too many connections")
            if A.greet == "silent":
                return time.sleep(20)
            self.say("220-Hello\r\n220-  220 is not the end\r\n220 Test server")
            while raw := self.f.readline():
                cmd, _, arg = raw.decode("utf-8").rstrip("\r\n").partition(" ")
                if not self.command(cmd.upper(), arg):
                    break
        except (ConnectionError, BrokenPipeError):
            pass
        finally:
            if self.pasv:
                self.pasv.close()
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
