# XFTP - One-word folder filler

XFTP downloads files from an FTP server to an MSX. It logs in, goes to a remote directory and gets every
file (or those that match one or more masks, `*.ROM,*.DSK`), in binary mode, into the current directory.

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
Back: PayPal/Pix danilo@angelo.eng.br
Connecting to 192.168.0.15... connected!
ALESTE.ROM     131072 bytes
KNIGHTMA.ROM   32768 bytes
NEMESIS2.ROM   131072 bytes
3 files transferred (288 KB).
```

## 💵 Support

XFTP is free software, and it is made in spare time. If it saves you a trip to the disk drive, you can support
its development:

| Method | Account |
|---|---|
| <img src="docs/img/paypal-logo2014.png" height="32" alt="PayPal"> | danilo@angelo.eng.br |
| <img src="docs/img/pix-brazil-logo.svg" height="32" alt="Pix"> | danilo@angelo.eng.br |

## Index

- [XFTP - One-word folder filler](#xftp---one-word-folder-filler)
  - [💵 Support](#-support)
  - [Index](#index)
  - [Installing](#installing)
  - [Manual](#manual)
    - [Quick start without a configuration](#quick-start-without-a-configuration)
    - [Quick start with a configuration](#quick-start-with-a-configuration)
    - [XFTP.CFG](#xftpcfg)
    - [/W and /W\*: saving settings](#w-and-w-saving-settings)
    - [/S: showing the settings](#s-showing-the-settings)
    - [/P: preview](#p-preview)
    - [Your own FTP repository](#your-own-ftp-repository)
      - [Why have one](#why-have-one)
      - [How to create one](#how-to-create-one)
      - [How to organize it](#how-to-organize-it)
      - [Day to day](#day-to-day)
    - [What happens on the wire](#what-happens-on-the-wire)
    - [Exit codes](#exit-codes)
  - [Building](#building)
    - [Memory](#memory)
    - [Tests](#tests)
  - [License](#license)

## Installing

Download `XFTP.COM` from the [latest release](releases/latest) and copy it to a directory in your
`PATH` (for example `A:\UTILS`). This manual describes version 1.0.1 and later: the releases before it (1.0.0.x)
have none of `/W*`, `-KEY`, `/S`, `/S*`, `/P` or the default mask `*.*`, and the file has the same name, so check the
version with `XFTP /V`. Your network adapter's UNAPI driver must be installed and connected (for
the ESP adapters: the Wi-Fi set up in its own tool).

## Manual

```
XFTP [KEY=value ...] [mask ...] [/W | /W*] [/S | /S*] [/P] [/V] [/?]
```

| Setting | Meaning | Default |
|---|---|---|
| `HOST=` | server: IP address or name (a name needs a DNS server in the adapter's setup) | none: required |
| `PORT=` | control port | 21 |
| `USER=` | user name | `anonymous` |
| `PASS=` | password | `xftp@msx` for anonymous |
| `DIR=` | remote directory | the login directory |
| `MASK=` | file masks, `*` and `?`, comma separated: `*.ROM,*.DSK` | `*.*`: every file |
| `-KEY` | puts a setting back to its default: `-USER`, `-DIR`, `-MASK`... (see `/W`) | |
| `CFG=` | settings file to use instead of `XFTP.CFG` | |
| `/W` | checks the settings and saves them as the current folder's line of `XFTP.CFG` (no download) | |
| `/W*` | the same, as the defaults: the `*` line | |
| `/S` | shows the settings of the current folder and where they come from; no connection | |
| `/S*` | the same for the `*` line | |
| `/P` | preview: lists what XFTP would get, with sizes and the free room; nothing transferred | |
| `/V` | shows the FTP dialogue (the password as `****`), the speeds and the version | |
| `/?` or `/H` | short help, with the program's name and version | |

A word without `=` is a mask (except `-KEY`): `XFTP *.ROM *.DSK` is the same as `XFTP MASK=*.ROM,*.DSK`. Case does not
matter in masks; `*.*` also takes names without a dot. Subdirectories of the remote directory are skipped. Masks given on the command line replace the ones of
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
Back: PayPal/Pix danilo@angelo.eng.br
Connecting to 192.168.0.15... connected!
Saved in A:\UTILS\XFTP.CFG:
  A:\GAMES\ROM | HOST=192.168.0.15 | USER=msx | PASS=**** | DIR=/MSX/GAMES | MASK=*.ROM
```

XFTP logs in and goes to the remote directory to check the settings, then saves them as the line of
`A:\GAMES\ROM` in `XFTP.CFG`, next to `XFTP.COM`. Nothing is downloaded yet.

If several folders use the same server, save the server and the login once as the defaults with `/W*`. Then
each folder's line only needs what is its own:

```
A:\>XFTP HOST=192.168.0.15 USER=msx PASS=secret /W*
A:\>CD \GAMES\ROM
A:\GAMES\ROM>XFTP DIR=/MSX/GAMES *.ROM /W
```

**2. From then on, just type `XFTP`** in that folder, whenever the files on the server change:

```
A:\GAMES\ROM>XFTP
XFTP - One-word folder filler
Back: PayPal/Pix danilo@angelo.eng.br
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

### /W and /W*: saving settings

`/W` checks the settings against the server (connection, login and, with `DIR`, the change to the remote
directory) and, if they work, writes the line of the current folder. It downloads nothing: type `XFTP`
afterwards to fill the folder.

* If the check fails (server not reachable, login refused, directory not found, no `HOST` at all), XFTP
  shows the error and asks `Save the settings anyway (Y/N)?`: for a server that is off at the moment.
  The exit code is the error's in both cases. ESC and CTRL+STOP cancel without saving.
* Only the settings that differ from the `*` defaults are written. No mask is needed: the folder takes
  the masks of `*`, or else every file.
* A setting left out keeps its current value (the folder's old line, else `*`): `XFTP *.MX1 /W` changes only
  the masks.
* `-KEY` takes a setting out of the line, so the folder goes back to the value of `*`:
  `XFTP -USER -PASS /W` makes the folder use the login of the `*` line. An empty value (`DIR=`, `PASS=`) is
  not the same: it is saved, and overrides `*` (`DIR=` is the login directory even if `*` has a `DIR`).
* The folder's old line is replaced where it was; the rest of the file (other lines, comments) stays as it is.
* At the end XFTP shows the line it saved, with the password as `****`.

`/W*` does the same for the `*` line, whatever the current folder: the settings given on the command line,
plus the ones the `*` lines already had (`XFTP PASS=newpass /W*` changes only the password). Several `*`
lines become one. Here `-KEY` goes back to XFTP's own default (`-USER -PASS /W*`: anonymous).

The file is written as `XFTP.$$$` and then renamed, so a failure leaves the old one untouched.

### /S: showing the settings

`/S` shows the settings XFTP would use in the current folder and the line they come from, without
connecting. Settings and masks on the same command line are applied too, so `XFTP DIR=/X *.DSK /S` shows the
result of a change before `/W` saves it. `/S*` shows the `*` line.

```
A:\GAMES\ROM>XFTP *.DSK /S
XFTP - One-word folder filler
A:\UTILS\XFTP.CFG, line A:\GAMES\ROM + command line:
  * HOST=192.168.0.15
  - PORT=21
  * USER=msx
  * PASS=****
  F DIR=/MSX/GAMES
  C MASK=*.DSK
F folder  * defaults  - XFTP  C command
```

Every setting is marked with where its value comes from: **F** the folder's own line, **\*** the `*` line,
**-** XFTP's built-in default, **C** the command line. `-KEY` gives the value of the level above, so it
shows as `*` or `-`. The `Go on (Y/N)?` question shows the settings the same way.

### /P: preview

`/P` connects and lists the files a run would get, then quits without transferring anything:

```
A:\GAMES\ROM>XFTP /P
XFTP - One-word folder filler
Back: PayPal/Pix danilo@angelo.eng.br
Connecting to 192.168.0.15... connected!
ALESTE.ROM     131072 bytes   replace
KNIGHTMA.ROM   32768 bytes    same size
NEMESIS2.ROM   131072 bytes   new
3 files to get (288 KB), 1450 KB free.
```

* The names are the local 8.3 ones. **8.3 clash**: an earlier remote name gives the same local name, so
  this file would overwrite that one.
* **new**: not in the folder yet; **replace**: there, with another size (or the size is unknown); **same
  size**: there, with the same size (the contents are not compared).
* The size comes from `SIZE`, or `MLST` on a server without `SIZE`; a server with neither gives `?` and the
  total says "at least".
* A warning if the files do not fit in the free room of the drive (the files they replace count as freed).

`/P` goes with the others: `/S /P` shows the settings, then the preview; `/W /P` saves, then previews.

### Your own FTP repository

XFTP works with any FTP server, but its main use is a **personal repository**: an FTP server on your own PC
(or a NAS, or a small Linux box) that holds your MSX software library, so that every MSX on your network can
fill its folders from it.

#### Why have one

* **One library, every machine.** Your ROMs, disk images, utilities and music live in one place. Any MSX with a
  TCP/IP UNAPI adapter gets them with `XFTP`, without copying files around on SD cards, USB sticks or floppies.
* **Keep it current.** Copy a new build of your project to the server and type `XFTP` on the MSX. This is
  the loop XFTP was made for: edit on the PC, run on the real machine.
* **Same setup everywhere.** `XFTP.CFG` holds the server and the folders; another MSX with the same
  folder layout needs only the same `XFTP.CFG` to get the same files.
* **Your PC is the master copy.** The server is a deployment target: if an MSX disk breaks, its folders come
  back with one command.

#### How to create one

Any FTP server will do. Some common choices:

* **Windows PC**: FileZilla Server (free). Create a user, share a folder with read-only rights for that user,
  and set a range of passive ports.
* **Linux, Raspberry Pi or NAS**: vsftpd or pure-ftpd, or the FTP service of the NAS system (Synology,
  QNAP, ...). For vsftpd, enable `pasv_enable=YES` and a fixed `pasv_min_port`..`pasv_max_port` range.

Steps, whichever server you use:

1. **Put the server on a fixed address.** Reserve an IP address for the PC or NAS in your router, and use it
   for `HOST=`. A name works too, if the adapter's DNS server can resolve it.
2. **Allow passive mode.** XFTP only uses passive connections. Most servers allow them by default; check the
   port range is open in the PC's firewall.
3. **Create a dedicated account for the MSX**, with read-only access to the MSX folder and nothing else. Do
   not use your administrator login. Or allow anonymous access to the same folder, if you are on a private network
   and do not mind that anyone there can read it.
4. **Create the directories and copy the files in**, then test from the MSX:
   `XFTP HOST=192.168.0.15 USER=msx PASS=secret DIR=/MSX/GAMES *.ROM /P` (a preview: nothing is downloaded).
5. **Save the settings** with `/W` (folder by folder) or `/W*` (the server and login as defaults), as in the
   quick starts above.

Keep it on your home network. FTP sends the user name and password without encryption, so a server reachable
from the internet is exposed to anyone who can see the traffic. For access from outside, use a VPN to reach your
home network rather than opening the FTP port to the world.

#### How to organize it

* **One remote directory per local folder.** Mirror the MSX's own layout, so each folder on the MSX has one line
  in `XFTP.CFG` pointing to one directory on the server:

  ```
  /MSX/GAMES/ROM      <-> A:\GAMES\ROM
  /MSX/GAMES/DSK      <-> A:\GAMES\DSK
  /MSX/UTIL           <-> A:\UTILS
  /MSX/MUSIC/MGS      <-> A:\MUSIC
  ```

* **No subdirectories inside a remote directory.** XFTP downloads only the files directly in `DIR` and skips
  the subfolders. Put each set of files in its own directory instead of nesting them.
* **Keep the names 8.3-friendly.** On the MSX a name becomes 8.3 (`LONG_NAM.ROM`): long names are cut, and two
  names that cut to the same name overwrite each other. Name files `NAME.EXT` yourself, and use `/P` to check: it
  warns about 8.3 clashes before you download.
* **Use masks to keep the folders clean.** Put only what the MSX can run in its folder (`MASK=*.ROM` or
  `*.DSK`), and keep PC-only material (sources, readmes, screenshots) elsewhere on the server or not on it at all.
* **Put the server and login in the `*` line** and only the folder's own settings in each folder's line. Changing
  the server then means editing one line.
* **Versions in separate directories.** Give each release its own directory (`/MSX/MYGAME/1.0`,
  `/MSX/MYGAME/1.1`) and move the folder to the new one when you are ready:
  `XFTP DIR=/MSX/MYGAME/1.1 /W`. The old version stays on the server until you delete it, and the MSX
  can still go back with the same command.
* **Check before you fetch.** On a slow link or a full disk, `XFTP /P` shows what would change and how much room
  is needed before anything is written.

#### Day to day

```
(on the PC)   copy the new build into the server's /MSX/GAMES/ROM directory
(on the MSX)  A:\GAMES\ROM>XFTP /P        see what changed
              A:\GAMES\ROM>XFTP           fetch it
```

### What happens on the wire

`USER` / `PASS`, `TYPE I` (binary), `CWD`, then `PASV` + `NLST` for the list of names, and `SIZE` + `PASV` +
`RETR` for every name that matches, then `QUIT`.

* **Sizes**: `SIZE`, and on a server that does not know it (`500`/`502`, e.g. FtpServer by Taoyou) `MLST`
  (RFC 3659), whose reply has a `Size=` fact. A command the server does not know is not sent again.

* **Passive mode only.** The data connection goes to the address of the control connection, not to the one in
  the `227` reply: a server behind NAT often announces its private address.
* **End of a file**: when the size is known (`SIZE`, `MLST`, or `(n bytes)` in the 150 reply) XFTP stops as soon as it
  has it all. Otherwise at the close of the data connection, or, if the network adapter does not report the
  close (some ESP adapters are late or never do), 5 s after the last data once the server's final reply is in.
* **Local names are 8.3**: upper case, the name cut at 8 characters and the extension at 3 (after the last
  dot); characters MSX-DOS refuses become `_` (`Long Name File.rom` -> `LONG_NAM.ROM`). Two remote names that
  give the same local name: the second one overwrites the first. An existing file is overwritten.
* **Subdirectories are skipped** (only the files of `DIR` are downloaded, nothing below it): a name is a
  directory when `MLST` says `Type=dir`, or, on a server without `MLST`, when `SIZE` answers `550`. With
  `/V` XFTP says which names it skipped.
* **Nothing half-written stays**: a transfer that fails, is cancelled or is shorter than its size is deleted.
  The other files go on; the exit code tells.
* **ESC** cancels (at the next pause, which comes within the current read); **CTRL+STOP** / **CTRL+C** too
  (MSX-DOS's abort: XFTP closes the connections and deletes the partial file).
* **Timeouts**: 20 s to connect (and to resolve a name), 30 s to send a command, 60 s without data from the
  server. The byte count is updated about once a second.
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
| 8 | cancelled (ESC, CTRL+STOP, or N at `Go on (Y/N)?`) |

## Building

XFTP is made with SDCC from the MSX-DOS application template of
[MSX-Templates-for-VisualStudio](https://github.com/DamnedAngel/MSX-Templates-for-VisualStudio)
(REL_00.07.00), and uses Konamiman's ASMLIB for the DOS / BIOS / UNAPI calls. The build expects the
template's usual layout: this repository in `<dev>\projects\xftp`, ASMLIB in `<dev>\libs\asmlib`.

```
cd xftp
python Make\make.py Release all          (or Debug)  ->  Release\bin\XFTP.COM
```

The version is `1.0.1.<build>`: every build adds 1 to the number in `xftp/xftpbuild.h` (`tools/buildnum.py`,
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
directory in front, and optionally no `SIZE` (with or without `MLST`), no size in the 150 reply, or a data connection that never
closes. It needs the openMSX helpers `runprint.py` and `fat16img.py` and the disk image of the sibling
project `msxprint` (`..\msxprint\tools`).

Scenarios: settings from `XFTP.CFG` (folder line, folder without drive, defaults with the Y/N question in
both answers, `/W` with good settings and with a bad password in both answers, `/W` with `-USER -PASS`, `/W*`, run from a
subfolder), `/S` and `/S*`, the `/P` preview with files already in the folder and from the command line, masks, bad password, missing
directory, no match, no server, data connection that never closes (with the size from `SIZE`, from `MLST`, and without it), `/P` with the
sizes from `MLST`, no mask (every file, the subdirectory skipped through `SIZE` and through `MLST`), ESC and
CTRL+STOP in the middle of a file, and `real` / `realpreview` / `realall`: a download, a `/P` and a download
without a mask from an FTP server on the PC (port 21, anonymous), with the files in `.emu/realftp` under its
root.

## License

[GNU Affero General Public License v3.0](LICENSE).
