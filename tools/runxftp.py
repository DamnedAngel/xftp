"""Runs XFTP.COM in openMSX (Panasonic FS-A1WX + SM-X WiFi: an emulated ESP over this PC's network)
against fakeftp.py, then reads the downloaded files back from the disk image and compares them.

    python tools/runxftp.py [scenario ...]        (default: all)

Uses the disk image and the openMSX path of msxprint/tools (base10.dsk: bootable MSX-DOS 2).
Screens and the exit code go to xftp/.emu/<scenario>/.
"""
import os
import random
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
MSXPRINT_TOOLS = os.path.join(ROOT, "..", "msxprint", "tools")
sys.path.insert(0, MSXPRINT_TOOLS)
sys.path.insert(0, HERE)
import runprint                         # noqa: E402  (OPENMSX, base_image(), host_ip())
from fat16img import Fat16Image         # noqa: E402
from fakeftp import FakeFtp             # noqa: E402

COM = os.environ.get("XFTP_COM") or os.path.join(ROOT, "xftp", "Debug", "bin", "XFTP.COM")   # XFTP_COM: another build
EMU = os.path.join(ROOT, ".emu")
PORT = 2121

rnd = random.Random(1)
FILES = {                               # remote pub/ -> content
    "GAME.ROM": bytes(rnd.randrange(256) for _ in range(40000)),
    "small.rom": b"\x5a",
    "empty.rom": b"",
    "big.bin": bytes(rnd.randrange(256) for _ in range(150000)),
    "Long Name File.rom": bytes(range(256)) * 9,
    "notes.txt": b"not wanted\r\n",
    "crlf.bin": b"\r\n\x1a\x00\r\r\n\n" * 700,      # binary mode: nothing converted
}
LOCAL = {"GAME.ROM": "GAME.ROM", "small.rom": "SMALL.ROM", "empty.rom": "EMPTY.ROM", "big.bin": "BIG.BIN",
         "Long Name File.rom": "LONG_NAM.ROM", "notes.txt": "NOTES.TXT", "crlf.bin": "CRLF.BIN"}

# XFTP.CFG (next to XFTP.COM, in A:\): defaults on "*", the line of A:\ (the current folder)
CFG = "; XFTP test\r\n* | HOST=%(ip)s | PORT=2121 | USER=msx | PASS=Secret1\r\nA:\\ | DIR=pub | MASK=*.ROM\r\n"
# only defaults: XFTP asks before it goes on
CFG_DEFAULTS = "* | HOST=%(ip)s | PORT=2121 | USER=msx | PASS=Secret1 | DIR=pub | MASK=*.ROM\r\nB:\\GAMES | DIR=x\r\n"
# the folder without its drive, the trailing backslash, an old-style line (warning only)
CFG_NODRIVE = "*|HOST=%(ip)s|PORT=2121|USER=msx|PASS=Secret1\r\n\\  |  DIR=pub|MASK=*.ROM\r\nHOST=1.2.3.4\r\n"
# /W replaces the A:\ line and keeps the rest
CFG_WRITE = ("* | HOST=%(ip)s | PORT=2121 | USER=msx | PASS=Secret1\r\nA:\\ | DIR=nothere | MASK=*.TXT\r\n"
             "; a comment that stays\r\nC:\\X | DIR=keep")
CFG_WRITTEN = ("* | HOST=%(ip)s | PORT=2121 | USER=msx | PASS=Secret1\r\nA:\\ | DIR=pub | MASK=*.ROM\r\n"
               "; a comment that stays\r\nC:\\X | DIR=keep")      # the last line stays as it was

SCENARIOS = {
    # cfg (or None), command line, wanted remote files, exit code, text on the screen, server options
    "cfg": (CFG, "*.ROM,*.BIN", ["GAME.ROM", "small.rom", "empty.rom", "big.bin", "Long Name File.rom", "crlf.bin"],
            0, "6 files transferred (", {}),
    "cmdline": (None, "HOST=%(ip)s PORT=2121 USER=msx PASS=Secret1 DIR=/pub MASK=g*.rom", ["GAME.ROM"], 0,
                "1 file transferred (", {"name_prefix": True, "announce": False}),
    "cfgmask": (CFG, "/V", ["GAME.ROM", "small.rom", "empty.rom", "Long Name File.rom"], 0, "4 files transferred (", {}),
    "nodrive": (CFG_NODRIVE, "", ["GAME.ROM", "small.rom", "empty.rom", "Long Name File.rom"], 0, "4 files transferred (", {}),
    "defaults": (CFG_DEFAULTS, "", ["GAME.ROM", "small.rom", "empty.rom", "Long Name File.rom"], 0, "Go on (Y/N)? Y",
                 {"answer": "y"}),
    "defaultsno": (CFG_DEFAULTS, "", [], 8, "Go on (Y/N)? N", {"answer": "n"}),
    "write": (CFG_WRITE, "DIR=pub *.ROM /W", ["GAME.ROM", "small.rom", "empty.rom", "Long Name File.rom"], 0,
              "| DIR=pub | MASK=*.ROM", {"cfg_after": CFG_WRITTEN}),   # the screen shows \ as a yen sign
    # run from A:\SUB: XFTP.CFG is found through PROGRAM (in A:\), the folder line is A:\SUB; the files go to
    # A:\SUB (not checked: the image reader only sees the root), A:\ gets nothing
    "subdir": (CFG + "A:\\SUB\\ | DIR=pub | MASK=small.rom\r\n", "", [], 0, "1 file transferred (", {"cwd": "SUB"}),
    "badpass": (CFG, "PASS=wrong", [], 4, "login refused", {}),
    "nodir": (CFG, "DIR=nothere", [], 5, "remote directory not found", {}),
    "nomatch": (CFG, "*.XYZ", [], 0, "No files match", {}),
    "noserver": (None, "*.ROM", [], 1, "no server", {}),
    "help": (None, "/?", [], 0, "Made with Anthropic Claude", {}),
    # the adapter never reports the close of the data connection: the end comes from SIZE, or else from
    # the 226 on the control connection after 5 s without data
    "noclose": (CFG, "*.ROM,*.BIN", ["GAME.ROM", "small.rom", "empty.rom", "big.bin", "Long Name File.rom", "crlf.bin"],
                0, "6 files transferred (", {"hold_data": True}),
    "noclose2": (CFG, "*.ROM,*.BIN", ["GAME.ROM", "small.rom", "empty.rom", "big.bin", "Long Name File.rom", "crlf.bin"],
                 0, "6 files transferred (", {"hold_data": True, "size_cmd": False, "announce": False}),
    "esc": (CFG, "big.bin", [], 8, "cancelled", {}),
    "ctrlstop": (CFG, "big.bin", [], None, "BIG.BIN", {}),
    # the FTP server running on this PC (port 21, anonymous, root = Documents\msx): the files go to
    # xftp/.emu/realftp/pub, inside its root
    "real": ("*|HOST=%(ip)s\r\nA:\\|DIR=/DEV/projects/xftp/.emu/realftp/pub|MASK=*.ROM,*.BIN\r\n", "",
             ["GAME.ROM", "small.rom", "empty.rom", "big.bin", "Long Name File.rom", "crlf.bin"], 0, "6 files transferred (",
             {"real": True}),
}

# keys pressed once the download shows progress (keyboard matrix: ESC row 7 bit 2, STOP row 7 bit 4, CTRL row 6 bit 1)
KEYS = {
    "esc": "keymatrixdown 7 0x04; after time 0.2 { keymatrixup 7 0x04 }",
    "ctrlstop": "keymatrixdown 6 0x02; keymatrixdown 7 0x10; after time 0.5 { keymatrixup 7 0x10; keymatrixup 6 0x02 }",
}
KEYS_TCL = '''
proc presskeys {} {
  if {![catch {get_screen} scr] && [string first " of 150000" $scr] >= 0} { shot keys; @KEYS@; return }
  after time 0.1 presskeys
}
after time 1 presskeys
'''

# answers XFTP's question once it is on the screen
ANSWER_TCL = '''
proc answer {} {
  if {![catch {get_screen} scr] && [string first "(Y/N)?" $scr] >= 0} { type "@KEY@"; return }
  after time 0.2 answer
}
after time 1 answer
'''

TCL = '''
proc shot {tag} { set o [open "@DIR@/screen_$tag.txt" w]; puts $o [get_screen]; close $o }
proc lastline {} {
  set l ""
  if {[catch {get_screen} scr]} { return "" }
  foreach x [split $scr "\\n"] { set t [string trimright $x]; if {$t ne ""} { set l $t } }
  return $l
}
proc boot {} {
  if {![catch {get_screen} scr] && [string first "Available drives" $scr] >= 0} {
    set ::throttle on; after time 4 waitend; return
  }
  after time 0.5 boot
}
proc waitend {} {
  if {[regexp {^A(:.*)?>$} [lastline]]} { after time 1 { shot end; exit }; return }
  if {[string first "Terminate batch file" [lastline]] >= 0} { type "y"; after time 2 waitend; return }
  after time 0.5 waitend
}
set ::exits {}
debug set_bp 0x0005 {[reg C] == 0x62} { set o [open "@DIR@/exits.txt" a]; puts $o "[reg B] [expr {[peek [reg SP]] + 256 * [peek [expr {[reg SP] + 1}]]}]"; close $o }
set throttle off
after time 0.5 boot
after time @LIMIT@ { shot timeout; exit }
'''


def run(name, ip):
    cfg, cmd, want, want_exit, want_text, opts = SCENARIOS[name]
    opts = dict(opts)
    answer, cfg_after, cwd = opts.pop("answer", None), opts.pop("cfg_after", None), opts.pop("cwd", None)
    d = os.path.join(EMU, name)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    img = os.path.join(d, "disk.dsk")
    shutil.copyfile(runprint.base_image(), img)
    im = Fat16Image(img, write=True, part=0)
    try:
        im.put("XFTP.COM", open(COM, "rb").read())
        if cfg:
            im.put("XFTP.CFG", (cfg % {"ip": ip}).encode() + b"\x1a")
        cd = "MD %s\r\nCD %s\r\n" % (cwd, cwd) if cwd else ""        # XFTP run from A:\<cwd>
        im.put("AUTOEXEC.BAT", ("SET PROMPT ON\r\n%sA:\\XFTP %s\r\n" % (cd, cmd % {"ip": ip})).encode() + b"\x1a")
    finally:
        im.close()
    real = opts.get("real")
    srvroot = os.path.join(EMU, "realftp") if real else tempfile.mkdtemp(prefix="xftp_")
    shutil.rmtree(srvroot, ignore_errors=True)
    os.makedirs(os.path.join(srvroot, "pub", "games"))
    for n, b in FILES.items():
        open(os.path.join(srvroot, "pub", n), "wb").write(b)
    log = []
    srv = None if real else FakeFtp(srvroot, PORT, log=log.append, **opts).start()
    tcl = os.path.join(d, "run.tcl")
    dd = d.replace("\\", "/")
    open(tcl, "w").write('catch {hda "%s"} e\nreset\n' % img.replace("\\", "/") +
                         TCL.replace("@DIR@", dd).replace("@LIMIT@", "400") +
                         (KEYS_TCL.replace("@KEYS@", KEYS[name]).replace("@DIR@", dd) if name in KEYS else "") +
                         (ANSWER_TCL.replace("@KEY@", answer) if answer else ""))
    try:
        p = subprocess.Popen([runprint.OPENMSX, "-machine", "Panasonic_FS-A1WX", "-ext", "slotexpander",
                              "-ext", "ram4mb", "-ext", "SMXWiFi", "-ext", "ide", "-script", tcl],
                             stdout=open(os.path.join(d, "openmsx.log"), "w"), stderr=subprocess.STDOUT)
        try:
            p.wait(timeout=900)
        except subprocess.TimeoutExpired:
            p.kill()
    finally:
        if srv:
            srv.stop()
        shutil.rmtree(srvroot, ignore_errors=True)

    ok = True
    screen = ""
    for n in ("screen_end.txt", "screen_timeout.txt"):
        if os.path.exists(os.path.join(d, n)):
            screen = open(os.path.join(d, n), encoding="utf-8", errors="replace").read()
            if n == "screen_timeout.txt":
                print("  TIMEOUT")
                ok = False
    print("\n".join("  | " + l.rstrip() for l in screen.splitlines() if l.strip()))
    # _TERM calls as "code return-address": XFTP's come from its own code (below 4000h)
    exits = [l.split() for l in open(os.path.join(d, "exits.txt"))] if os.path.exists(os.path.join(d, "exits.txt")) else []
    mine = [int(c) for c, ret in exits if 0x100 <= int(ret) < 0x4000]
    code = mine[0] if mine else None
    print("  exit code %s (want %s)" % (code, want_exit))
    ok = ok and (want_exit is None or code == want_exit)
    if want_text.lower() not in screen.lower():
        print("  MISSING on screen: %r" % want_text)
        ok = False
    im = Fat16Image(img, write=False, part=0)
    try:
        for remote, local in LOCAL.items():
            try:
                got = im.get(local)
            except Exception:
                got = None
            if remote in want:
                good = got == FILES[remote]
                print("  %-12s %s" % (local, "ok (%d bytes)" % len(got) if good else
                                      "MISSING" if got is None else "DIFFERENT (%d bytes, want %d)" % (len(got), len(FILES[remote]))))
                ok = ok and good
            elif got is not None:
                print("  %-12s should not be there" % local)
                ok = False
        if cfg_after is not None:
            got = im.get("XFTP.CFG").split(b"\x1a")[0].decode("latin1")
            good = got == cfg_after % {"ip": ip}
            print("  XFTP.CFG     %s" % ("as expected" if good else "DIFFERENT: %r" % got))
            ok = ok and good
            if im.get("XFTP.$$$") is not None:
                print("  XFTP.$$$     should not be there")
                ok = False
    finally:
        im.close()
    open(os.path.join(d, "server.log"), "w").write("\n".join(log))
    print("  server: %s" % (" | ".join(srv.commands) if srv else "(the PC's FTP server)"))
    print("%s: %s" % (name, "PASS" if ok else "FAIL"))
    return ok


def main(names):
    names = names or list(SCENARIOS)
    ip = os.environ.get("XFTP_IP") or runprint.host_ip()
    print("host IP %s, XFTP.COM %d bytes" % (ip, os.path.getsize(COM)))
    failed = [n for n in names if (print("######## " + n) or True) and not run(n, ip)]
    print("SUMMARY %d passed, %d failed%s" % (len(names) - len(failed), len(failed),
                                             (": " + " ".join(failed)) if failed else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
