"""Small FTP server for the XFTP tests (passive mode only, one session at a time).

    python fakeftp.py ROOT [port]          serves ROOT (user "msx", password "Secret1"; anonymous too)

Its quirks are on purpose: a multi-line greeting and login reply, a PASV reply with a private address
that is not this PC (XFTP must use the control connection's address), NLST lines with the directory in
front ("pub/GAME.ROM") when name_prefix is on, and the size in the 150 reply when announce is on.
SIZE is answered when size_cmd is on (else 500), MLST when mlst is on. hold_data: after a transfer the data connection stays open (the
226 is sent anyway), as XFTP sees it when the network adapter never reports the close.
Every command is logged.
"""
import os
import socket
import sys
import threading


class FakeFtp:
    def __init__(self, root, port=2121, user="msx", password="Secret1", log=print,
                 name_prefix=False, announce=True, pasv_ip="10,9,8,7", size_cmd=True, hold_data=False, mlst=False):
        self.root, self.port, self.user, self.password, self.log = root, port, user, password, log
        self.name_prefix, self.announce, self.pasv_ip = name_prefix, announce, pasv_ip
        self.size_cmd, self.hold_data, self.mlst = size_cmd, hold_data, mlst
        self.commands = []
        self.sent = {}                  # file name -> bytes sent
        self._stop = threading.Event()

    def start(self):
        self.srv = socket.socket()
        self.srv.bind(("0.0.0.0", self.port))
        self.srv.listen(2)
        self.srv.settimeout(0.5)
        threading.Thread(target=self._accept, daemon=True).start()
        self.log("fake FTP server on port %d, root %s" % (self.port, self.root))
        return self

    def stop(self):
        self._stop.set()
        try:
            self.srv.close()
        except OSError:
            pass

    def _accept(self):
        while not self._stop.is_set():
            try:
                c, a = self.srv.accept()
            except socket.timeout:
                continue
            except OSError:
                return
            self.log("ftp: session from %s" % a[0])
            try:
                self._session(c)
            except Exception as e:      # the MSX may drop the connection at any time
                self.log("ftp: session ended: %r" % e)
            finally:
                c.close()

    def _session(self, c):
        c.settimeout(120)
        f = c.makefile("rb")

        def say(s):
            c.sendall((s + "\r\n").encode("latin1"))

        say("220-Welcome to the fake FTP server.")
        say("220-This greeting has more than one line.")
        say("220 Ready.")
        user, logged, cwd, pasv = None, False, "/", None
        while True:
            raw = f.readline()
            if not raw:
                return
            line = raw.decode("latin1").rstrip("\r\n")
            verb, _, arg = line.partition(" ")
            verb = verb.upper()
            self.commands.append(line if verb != "PASS" else "PASS ****")
            self.log("ftp: > %s" % self.commands[-1])
            if verb == "USER":
                user = arg
                say("331 Password, please.")
            elif verb == "PASS":
                if user == "anonymous" or (user == self.user and arg == self.password):
                    logged = True
                    say("230-Logged in.")
                    say("230 Have fun.")
                else:
                    say("530 Login incorrect.")
            elif verb == "QUIT":
                say("221 Bye.")
                return
            elif not logged:
                say("530 Please log in.")
            elif verb == "SYST":
                say("215 UNIX Type: L8")
            elif verb == "TYPE":
                say("200 Type set to %s." % arg)
            elif verb == "PWD":
                say('257 "%s"' % cwd)
            elif verb == "CWD":
                new = os.path.normpath(os.path.join(cwd, arg)).replace("\\", "/")
                if os.path.isdir(os.path.join(self.root, new.lstrip("/"))):
                    cwd = new
                    say("250 OK.")
                else:
                    say("550 %s: no such directory." % arg)
            elif verb == "SIZE" and not self.size_cmd:
                say("500 Can't recognize this command.")      # as FtpServer by Taoyou
            elif verb == "MLST" and self.mlst:              # the reply layout of FtpServer by Taoyou
                path = os.path.join(self.root, os.path.normpath(os.path.join(cwd, arg)).lstrip("\\/"))
                if os.path.exists(path):
                    say("250-Listing item")
                    say(" Size=%d;Type=%s;Perm=adfrw;Modify=20260923135430.677; %s"
                        % (os.path.getsize(path) if os.path.isfile(path) else 0,
                           "file" if os.path.isfile(path) else "dir", arg))
                    say("250 End")
                else:
                    say("550 File access denied: Path '%s' does not exist" % arg)
            elif verb == "SIZE":
                path = os.path.join(self.root, os.path.normpath(os.path.join(cwd, arg)).lstrip("\\/"))
                if os.path.isfile(path):
                    say("213 %d" % os.path.getsize(path))
                else:
                    say("550 %s: no such file." % arg)
            elif verb == "PASV":
                if pasv:
                    pasv.close()
                pasv = socket.socket()
                pasv.bind(("0.0.0.0", 0))
                pasv.listen(1)
                pasv.settimeout(30)
                p = pasv.getsockname()[1]
                say("227 Entering Passive Mode (%s,%d,%d)." % (self.pasv_ip, p >> 8, p & 255))
            elif verb in ("NLST", "RETR"):
                if not pasv:
                    say("425 Use PASV first.")
                    continue
                d = os.path.join(self.root, cwd.lstrip("/"))
                if verb == "NLST":
                    names = sorted(os.listdir(d))
                    pre = cwd.strip("/") + "/" if self.name_prefix and cwd != "/" else ""
                    body = "".join(pre + n + "\r\n" for n in names).encode("latin1")
                    say("150 Here comes the listing.")
                    name = None
                else:
                    path = os.path.join(self.root, os.path.normpath(os.path.join(cwd, arg)).lstrip("\\/"))
                    if not os.path.isfile(path):
                        say("550 %s: no such file." % arg)
                        pasv.close()
                        pasv = None
                        continue
                    body = open(path, "rb").read()
                    name = os.path.basename(path)
                    say("150 Opening BINARY connection for %s%s." % (name, " (%d bytes)" % len(body) if self.announce else ""))
                try:
                    dc, _ = pasv.accept()
                except socket.timeout:
                    say("425 No data connection.")
                    pasv.close()
                    pasv = None
                    continue
                pasv.close()
                pasv = None
                try:
                    dc.sendall(body)
                    if self.hold_data:          # 226 now, the data connection stays open
                        if name:
                            self.sent[name] = len(body)
                        say("226 Transfer complete (data connection left open).")
                        name = None
                    else:
                        dc.shutdown(socket.SHUT_WR)
                    dc.settimeout(30)
                    try:
                        while dc.recv(512):         # until the MSX closes its side too
                            pass
                    except OSError:
                        pass
                    if name:
                        self.sent[name] = len(body)
                    if not self.hold_data:
                        say("226 Transfer complete.")
                except OSError as e:
                    say("426 Connection closed; transfer aborted.")
                    self.log("ftp: data: %r" % e)
                finally:
                    dc.close()
            elif verb == "NOOP":
                say("200 OK.")
            else:
                say("502 %s not implemented." % verb)


if __name__ == "__main__":
    srv = FakeFtp(sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 2121).start()
    try:
        threading.Event().wait()
    except KeyboardInterrupt:
        srv.stop()
