# XFTP - One-word folder filler

XFTP downloads files from an FTP server to an MSX. It logs in, goes to a remote directory and gets every
file that matches one or more masks (`*.ROM,*.DSK`), in binary mode, into the current directory.

It was made to deploy whole directories to the MSX with a single command: once a folder is configured, typing
`XFTP` in it brings over everything that matches its masks. That makes it especially useful for directories
that change all the time, such as a project under development, a game library or a music collection: update
the files on the PC's FTP server, then type `XFTP` on the MSX.

* Command line program for **MSX-DOS 2** or **Nextor**.
* Works with any **TCP/IP UNAPI** network adapter: GR8NET, Obsonet, SM-X / MSXPICO Wi-Fi (ESP8266), ...
* **One settings file for every folder**: `XFTP.CFG`, next to `XFTP.COM`, has a line per local folder (which
  server, which remote directory, which masks), so `CD A:\GAMES\ROM` + `XFTP` brings that folder up to date.
  `/W` writes the line for you.
* Passive mode, works with servers behind NAT. 8.3 local names made from long remote names.
* Never leaves a half-written file: a failed, short or cancelled transfer is deleted.
* ESC or CTRL+STOP cancel at any time; distinct exit codes for batch files.

```
A:\GAMES\ROM>XFTP
XFTP - One-word folder filler
Connecting to 192.168.0.15... connected!
ALESTE.ROM     131072 bytes
KNIGHTMA.ROM   32768 bytes
NEMESIS2.ROM   131072 bytes
3 files transferred (288 KB).
```

## Installing

Download `XFTP.COM` from the [latest release](../../releases/latest) and copy it to a directory in your
`PATH` (for example `A:\UTILS`). Your network adapter's UNAPI driver must be installed and connected (for
the ESP adapters: the Wi-Fi set up in its own tool).

## Manual

```
XFTP [KEY=value ...] [mask ...] [/W] [/V] [/?]
```

| Setting | Meaning | Default |
|---|---|---|
| `HOST=` | server: IP address or name (a name needs a DNS server in the adapter's setup) | none: required |
| `PORT=` | control port | 21 |
| `USER=` | user name | `anonymous` |
| `PASS=` | password | `xftp@msx` for anonymous |
| `DIR=` | remote directory | the login directory |
| `MASK=` | file masks, `*` and `?`, comma separated: `*.ROM,*.DSK` | none: required |
| `CFG=` | settings file to use instead of `XFTP.CFG` | |
| `/W` | saves the settings as the current folder's line of `XFTP.CFG` | |
| `/V` | shows the FTP dialogue (the password as `****`), the speeds and the version | |
| `/?` | short help | |

A word without `=` is a mask: `XFTP *.ROM *.DSK` is the same as `XFTP MASK=*.ROM,*.DSK`. Case does not
matter in masks; `*.*` also takes names without a dot. Masks given on the command line replace the ones of
the settings file.

### Quick start without a configuration

Everything on the command line, nothing saved: good for a one-off download.

```
A:\>CD \GAMES\ROM
A:\GAMES\ROM>XFTP HOST=192.168.0.15 USER=msx PASS=secret DIR=/MSX/GAMES *.ROM
```

The ROMs of `/MSX/GAMES` land in `A:\GAMES\ROM`. Leave out `USER` and `PASS` for an anonymous server.

### Quick start with a configuration

**1. Configure the folder once**, with the same command plus `/W`:

```
A:\GAMES\ROM>XFTP HOST=192.168.0.15 USER=msx PASS=secret DIR=/MSX/GAMES *.ROM /W
XFTP - One-word folder filler
Connecting to 192.168.0.15... connected!
ALESTE.ROM     131072 bytes
KNIGHTMA.ROM   32768 bytes
2 files transferred (160 KB).
Saved in A:\UTILS\XFTP.CFG:
  A:\GAMES\ROM | HOST=192.168.0.15 | USER=msx | PASS=**** | DIR=/MSX/GAMES | MASK=*.ROM
```

This downloads the ROMs and saves the settings as the line of `A:\GAMES\ROM` in `XFTP.CFG`, next to
`XFTP.COM`. (Put the server and the login on the `*` line instead, and every folder shares them: see
below.)

**2. From then on, just type `XFTP`** in that folder, whenever the files on the server change:

```
A:\GAMES\ROM>XFTP
XFTP - One-word folder filler
Connecting to 192.168.0.15... connected!
ALESTE.ROM     131072 bytes
KNIGHTMA.ROM   32768 bytes
NEMESIS2.ROM   131072 bytes
3 files transferred (288 KB).
```

### XFTP.CFG

One file, in the directory of `XFTP.COM` (found through the `PROGRAM` variable of MSX-DOS 2), with one line
per local folder: the folder, then its settings, separated by `|`:

```
; my servers
*             | HOST=192.168.0.15 | USER=msx | PASS=my secret
A:\GAMES\ROM  | DIR=/MSX/GAMES    | MASK=*.ROM,*.MX1
A:\GAMES\DSK  | DIR=/MSX/GAMES    | MASK=*.DSK
\MUSIC        | HOST=ftp.example.org | DIR=/pub/mgs | MASK=*.MGS
```

* **`*`** holds the defaults of every folder. A folder's own line overrides them, and the command line
  overrides both: in `A:\GAMES\ROM`, `XFTP *.DSK` gets the disk images from the same place.
* **The folder** is the full path of the current directory, compared exactly: a line does not cover the
  subfolders. Case and a final `\` do not matter. Without a drive (`\MUSIC`) it is that path on any drive,
  for when the drive letters move (a USB stick plugged in under Nextor); a line with the drive wins.
* Spaces around `|` do not count; spaces inside a value do (a password with spaces). A line that starts with
  `;` or `#` is a comment.
* **A folder without a line**: if the defaults and the command line are enough, XFTP shows the settings it
  would use and asks `Go on (Y/N)?` (N or ESC: exit code 8). It does not ask when no value comes from `*`.

### /W: saving a folder's settings

`/W` runs with the given settings and, once the login and the change to the remote directory have worked,
writes the line of the current folder:

* only the settings that differ from the `*` defaults are written;
* a setting left out keeps its current value (the folder's old line, else `*`): `XFTP *.MX1 /W` changes only
  the masks;
* the folder's old line is replaced where it was; the rest of the file (other lines, comments) stays as it is;
* at the end XFTP shows the line it saved, with the password as `****`.

The file is written as `XFTP.$$$` and then renamed, so a failure leaves the old one untouched.

### What happens on the wire

`USER` / `PASS`, `TYPE I` (binary), `CWD`, then `PASV` + `NLST` for the list of names, and `SIZE` + `PASV` +
`RETR` for every name that matches, then `QUIT`.

* **Passive mode only.** The data connection goes to the address of the control connection, not to the one in
  the `227` reply: a server behind NAT often announces its private address.
* **End of a file**: when the size is known (`SIZE`, or `(n bytes)` in the 150 reply) XFTP stops as soon as it
  has it all. Otherwise at the close of the data connection, or, if the network adapter does not report the
  close (some ESP adapters are late or never do), 5 s after the last data once the server's final reply is in.
* **Local names are 8.3**: upper case, the name cut at 8 characters and the extension at 3 (after the last
  dot); characters MSX-DOS refuses become `_` (`Long Name File.rom` -> `LONG_NAM.ROM`). Two remote names that
  give the same local name: the second one overwrites the first. An existing file is overwritten.
* **Nothing half-written stays**: a transfer that fails, is cancelled or is shorter than its size is deleted.
  The other files go on; the exit code tells.
* **ESC** cancels (at the next pause or after the current 16 KB block); **CTRL+STOP** / **CTRL+C** too
  (MSX-DOS's abort: XFTP closes the connections and deletes the partial file).
* **Timeouts**: 20 s to connect, 60 s without data from the server. The byte count is updated about once a
  second.
* A directory with more than about 4 KB of matching names: XFTP gets those that fit and says so.

### Exit codes

| Code | |
|---|---|
| 0 | done (also: no file matched) |
| 1 | bad command line or settings, not MSX-DOS 2, not enough memory |
| 2 | no UNAPI, no network, no free TCP connection, name not resolved |
| 3 | server not reachable, connection lost, timeout |
| 4 | login refused |
| 5 | remote directory not found |
| 6 | some files were not downloaded |
| 7 | disk error (full?) |
| 8 | cancelled (ESC, CTRL+STOP, or N at the question) |

## Building

XFTP is made with SDCC from the MSX-DOS application template of
[MSX-Templates-for-VisualStudio](https://github.com/DamnedAngel/MSX-Templates-for-VisualStudio)
(REL_00.07.00), and uses Konamiman's ASMLIB for the DOS / BIOS / UNAPI calls. The build expects the
template's usual layout: this repository in `<dev>\projects\xftp`, ASMLIB in `<dev>\libs\asmlib`.

```
cd xftp
python Make\make.py Release all          (or Debug)  ->  Release\bin\XFTP.COM
```

The version is `1.0.0.<build>`: every build adds 1 to the number in `xftp/xftpbuild.h` (`tools/buildnum.py`,
run before compiling). The file is kept in git, so the number goes on growing wherever it is built.

### Memory

Everything the UNAPI implementation reads or writes is in page 2 (a ROM implementation is switched into
page 1 while it runs): the UNAPI code block, the TCP parameters, the command and reply buffers and the host
name at 8000h-83FFh, the list of names at 8400h-93FFh, the file buffer from 9400h (about 15 KB, up to 1 KB
below the top of the TPA; written to disk in whole 512-byte sectors). The program itself (code and
variables) must end below 8000h; it ends at about 4100h.

The template's build fills the variables without an initial value with FFh, not zero: `main()` clears the
block from `zeroFirst` to `zeroLast`, so every such variable of `xftp.c` must be declared between the two.

### Tests

```
python tools\runxftp.py [scenario ...]          (default: all)
```

`tools/runxftp.py` boots openMSX (Panasonic FS-A1WX + SM-X Wi-Fi, an emulated ESP using the PC's network)
from an MSX-DOS 2 disk image, runs XFTP against `tools/fakeftp.py` and compares every downloaded file with
the original. The fake server has a multi-line greeting, a private address in the PASV reply, names with the
directory in front, and optionally no `SIZE`, no size in the 150 reply, or a data connection that never
closes. It needs the openMSX helpers `runprint.py` and `fat16img.py` and the disk image of the sibling
project `msxprint` (`..\msxprint\tools`).

Scenarios: settings from `XFTP.CFG` (folder line, folder without drive, defaults with the Y/N question in
both answers, `/W`, run from a subfolder) and from the command line, masks, bad password, missing
directory, no match, no server, data connection that never closes (with and without the size), ESC and
CTRL+STOP in the middle of a file, and `real`: an FTP server on the PC (port 21, anonymous), with the files
in `.emu/realftp` under its root.

## License

[GNU Affero General Public License v3.0](LICENSE).
