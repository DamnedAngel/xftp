"""Runs XFTP.COM in openMSX (Panasonic FS-A1WX + SM-X WiFi: an emulated ESP over this PC's network)
against fakeftp.py, then reads the downloaded files back from the disk image and compares them.

    python tools/runxftp.py [scenario ...]        (default: all)

Uses the shared disk images in DEV\shared: base10.dsk (bootable MSX-DOS 2, copied once from msxprint)
and xftp-test.dsk, the one test disk, reset from base10.dsk before every scenario. The openMSX path is
the one of msxprint/tools.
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
SHARED = os.path.normpath(os.path.join(ROOT, "..", "..", "shared"))   # DEV\shared: disk images for all the tests
BASE = os.path.join(SHARED, "base10.dsk")                             # bootable MSX-DOS 2, never written to
WORK = os.path.join(SHARED, "xftp-test.dsk")                          # the one test disk, reset from BASE per run
PORT = 2121


def shared_base():
    os.makedirs(SHARED, exist_ok=True)
    if not os.path.exists(BASE):
        shutil.copyfile(runprint.base_image(), BASE)
    return BASE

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

# /W after N: the file as it was; after Y: saved with the password that failed
CFG_WRITTEN_PASS = ("* | HOST=%(ip)s | PORT=2121 | USER=msx | PASS=Secret1\r\nA:\\ | PASS=wrong | DIR=pub | MASK=*.ROM\r\n"
                    "; a comment that stays\r\nC:\\X | DIR=keep")
# /W*: two "*" lines (the second one dropped), a folder line that stays
CFG_STAR = "* | HOST=%(ip)s\r\nA:\\ | DIR=pub | MASK=*.ROM\r\n* | PORT=2121\r\n"
CFG_STAR_WRITTEN = "* | HOST=%(ip)s | PORT=2121 | USER=msx | PASS=Secret1\r\nA:\\ | DIR=pub | MASK=*.ROM\r\n"

# a folder line with its own login, then -USER -PASS /W
CFG_UNSET = "* | HOST=%(ip)s | PORT=2121 | USER=msx | PASS=Secret1\r\nA:\\ | USER=bob | PASS=bad | DIR=pub | MASK=*.ROM\r\n"
CFG_UNSET_WRITTEN = "* | HOST=%(ip)s | PORT=2121 | USER=msx | PASS=Secret1\r\nA:\\ | DIR=pub | MASK=*.ROM\r\n"
# no MASK anywhere: *.*, every file of pub (its subdirectory "games" is skipped)
CFG_ALL = "* | HOST=%(ip)s | PORT=2121 | USER=msx | PASS=Secret1\r\nA:\\ | DIR=pub\r\n"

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
    # /W: checks the settings (login, CWD) and saves them; no download
    "write": (CFG_WRITE, "DIR=pub *.ROM /W", [], 0, "| DIR=pub | MASK=*.ROM",
              {"cfg_after": CFG_WRITTEN}),   # the screen shows \ as a yen sign
    # /W with settings that fail: saved only after Y
    "writefail": (CFG_WRITE, "DIR=pub *.ROM PASS=wrong /W", [], 4, "Save the settings anyway (Y/N)? Y",
                  {"cfg_after": CFG_WRITTEN_PASS, "answer": "y"}),
    "writefailno": (CFG_WRITE, "DIR=pub *.ROM PASS=wrong /W", [], 4, "Save the settings anyway (Y/N)? N",
                    {"cfg_after": CFG_WRITE, "answer": "n"}),
    # -USER -PASS /W: the folder's own login goes, the "*" one is used (and checked)
    "writeunset": (CFG_UNSET, "-USER -PASS /W", [], 0, "| DIR=pub | MASK=*.ROM",
                   {"cfg_after": CFG_UNSET_WRITTEN}),
    # /W*: the "*" lines become one, with the old values and the new ones; the folder lines stay
    "writestar": (CFG_STAR, "USER=msx PASS=Secret1 /W*", [], 0, "* | HOST=",
                  {"cfg_after": CFG_STAR_WRITTEN}),
    # run from A:\SUB: XFTP.CFG is found through PROGRAM (in A:\), the folder line is A:\SUB; the files go to
    # A:\SUB (not checked: the image reader only sees the root), A:\ gets nothing
    "subdir": (CFG + "A:\\SUB\\ | DIR=pub | MASK=small.rom\r\n", "", [], 0, "1 file transferred (", {"cwd": "SUB"}),
    # /S: the settings and where they come from; nothing on the network
    # every setting with its source: F folder, * defaults, - XFTP, C command line
    "show": (CFG, "/S", [], 0, ["line A:", "* HOST=", "* PORT=2121", "* PASS=****", "F DIR=pub", "F MASK=*.ROM"], {}),
    "showstar": (CFG, "/S* USER=anna", [], 0, ["line * + command line", "C USER=anna", "* PASS=****",
                                                "- DIR=(login directory)", "- MASK=*.*"], {}),
    # -USER: back to the "*" value; a mask of the command line; the folder's own password
    "showunset": (CFG_UNSET, "-USER *.DSK /S", [], 0, ["* USER=msx", "F PASS=****", "F DIR=pub", "C MASK=*.DSK"], {}),
    # /P: sizes, new / same size / replace, the total; nothing transferred (GAME.ROM already there, the same;
    # SMALL.ROM there, different)
    "preview": (CFG, "/P", ["GAME.ROM"], 0, ["Back: PayPal/Pix danilo@angelo.eng.br", "same size", "replace", "new",
                                              "4 files to get (", "KB free."],
                {"local": {"GAME.ROM": FILES["GAME.ROM"], "SMALL.ROM": b"old!"}}),
    # a server without SIZE (500) and no size in the 150, but MLST (FtpServer by Taoyou): sizes from MLST,
    # SIZE only once; the downloads end on the size although the data connection stays open
    "mlstpreview": (CFG, "/P", [], 0, ["GAME.ROM       40000 bytes", "4 files to get (42 KB)"],
                    {"size_cmd": False, "mlst": True, "announce": False, "cmd_count": {"SIZE": 1, "MLST": 4}}),
    "mlst": (CFG, "*.ROM,*.BIN", ["GAME.ROM", "small.rom", "empty.rom", "big.bin", "Long Name File.rom", "crlf.bin"],
             0, "6 files transferred (", {"size_cmd": False, "mlst": True, "announce": False, "hold_data": True,
                                          "cmd_count": {"SIZE": 1, "MLST": 6}}),
    # default mask *.*: all the files, the subdirectory skipped without an error: known by the 550 to SIZE
    # (no MLST), or by Type=dir (MLST, no SIZE)
    "allmask": (CFG_ALL, "", list(FILES), 0, "7 files transferred (", {"cmd_count": {"RETR": 7}}),
    "allmlst": (CFG_ALL, "", list(FILES), 0, "7 files transferred (",
                {"size_cmd": False, "mlst": True, "announce": False, "cmd_count": {"RETR": 7}}),
    "allpreview": (CFG_ALL, "/P", [], 0, "7 files to get (", {}),
    "badpass": (CFG, "PASS=wrong", [], 4, "login refused", {}),
    "nodir": (CFG, "DIR=nothere", [], 5, "remote directory not found", {}),
    "nomatch": (CFG, "*.XYZ", [], 0, "No files match", {}),
    "noserver": (None, "*.ROM", [], 1, "no server", {}),
    "help": (None, "/?", [], 0, ["XFTP v1.1.0 - One-word folder filler", "v1.1.0.", "Made with Anthropic Claude",
                                 "Back: PayPal/Pix danilo@angelo.eng.br", "Usage: XFTP", "ESC cancels."], {}),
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
    # the same server, /P: the sizes (the PC's server may only give them through MLST)
    "realpreview": ("*|HOST=%(ip)s\r\nA:\\|DIR=/DEV/projects/xftp/.emu/realftp/pub|MASK=*.ROM,*.BIN\r\n", "/P",
                    [], 0, ["GAME.ROM       40000 bytes", "BIG.BIN        150000 bytes", "6 files to get (194 KB)"],
                    {"real": True}),
    # the same server, no mask: *.*, its subdirectory "games" skipped
    "realall": ("*|HOST=%(ip)s\r\nA:\\|DIR=/DEV/projects/xftp/.emu/realftp/pub\r\n", "", list(FILES), 0,
                "7 files transferred (", {"real": True}),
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
    cmd_count = opts.pop("cmd_count", {})     # verb -> how many times the fake server must get it
    pre = opts.pop("local", {})                 # local name -> content, on the disk before the run
    if isinstance(want_text, str):
        want_text = [want_text]
    d = os.path.join(EMU, name)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    img = WORK                                  # the shared test disk: reset from the shared base, not a new file
    shutil.copyfile(shared_base(), img)
    im = Fat16Image(img, write=True, part=0)
    try:
        im.put("XFTP.COM", open(COM, "rb").read())
        for n, b in pre.items():
            im.put(n, b)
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
    # _TERM calls as "code return-address": XFTP's come from its own code
    exits = [l.split() for l in open(os.path.join(d, "exits.txt"))] if os.path.exists(os.path.join(d, "exits.txt")) else []
    top = 0x100 + os.path.getsize(COM)          # XFTP.COM ends here (its variables are inside)
    mine = [int(c) for c, ret in exits if 0x100 <= int(ret) < top]
    code = mine[0] if mine else None
    print("  exit code %s (want %s)" % (code, want_exit))
    ok = ok and (want_exit is None or code == want_exit)
    for t in want_text:
        if t.lower() not in screen.lower():
            print("  MISSING on screen: %r" % t)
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
            elif local in pre:                  # there before, not downloaded: as it was
                good = got == pre[local]
                print("  %-12s %s" % (local, "unchanged" if good else "CHANGED"))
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
    for verb, n in cmd_count.items():
        got = sum(1 for c in srv.commands if c.split()[0] == verb)
        if got != n:
            print("  %s sent %d times, want %d" % (verb, got, n))
            ok = False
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
