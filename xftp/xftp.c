// ----------------------------------------------------------
//		xftp.c - by Danilo Angelo, 2026
//
//		XFTP: downloads the files that match a mask from a
//		directory of an FTP server, in binary mode, through
//		the MSX TCP/IP UNAPI. Command line only, MSX-DOS 2.
//
//			XFTP [KEY=value ...] [mask ...] [/W] [/V] [/?]
//
//		Keys (also in XFTP.CFG, one line per folder): HOST PORT USER PASS DIR MASK
//		See README.md.
// ----------------------------------------------------------

#include <string.h>

#include "targetconfig.h"
#include "applicationsettings.h"
#include "printinterface.h"
#include "asm.h"
#include "xftpbuild.h"				// BUILD: tools/buildnum.py, +1 every build

#define VERSION			"1.0.0"

// ----------------------------------------------------------
//	Exit codes (below 40h: MSX-DOS 2 prints its own message for higher ones)
// ----------------------------------------------------------
#define EX_OK			0
#define EX_USAGE		1		// bad command line / configuration, not MSX-DOS 2, no memory
#define EX_NET			2		// no UNAPI, no network, DNS
#define EX_CONNECT		3		// server not reachable, connection lost, timeout
#define EX_LOGIN		4		// login refused
#define EX_DIR			5		// remote directory not found
#define EX_FILES		6		// some files failed
#define EX_DISK			7		// local disk error
#define EX_CANCEL		8		// ESC or CTRL+STOP

// ----------------------------------------------------------
//	MSX system
// ----------------------------------------------------------
#define TPA_TOP			(*(uint*)0x0006)
#define JIFFY			(*(volatile uint*)0xFC9E)
#define EXPTBL			(*(byte*)0xFCC1)
#define BIOS_RDSLT		0x000C
#define BIOS_MSXID1		0x002B		// bit 7: 1 = 50 Hz

#define DOS_INNOE		0x08		// console input, no echo
#define DOS_CONST		0x0B		// console status
#define DOS_TERM		0x62
#define DOS_DOSVER		0x6F
#define DOS_OPEN		0x43
#define DOS_CREATE		0x44
#define DOS_CLOSE		0x45
#define DOS_READ		0x48
#define DOS_WRITE		0x49
#define DOS_DELETE		0x4D
#define DOS_GENV		0x6B
#define DOS_DEFAB		0x63
#define DOS_CURDRV		0x19
#define DOS_GETCD		0x59
#define DOS_RENAME		0x4E

// ----------------------------------------------------------
//	TCP/IP UNAPI
// ----------------------------------------------------------
#define TCPIP_GET_CAPAB	1
#define TCPIP_NET_STATE	3
#define TCPIP_DNS_Q		6
#define TCPIP_DNS_S		7
#define TCPIP_TCP_OPEN	13
#define TCPIP_TCP_CLOSE	14
#define TCPIP_TCP_ABORT	15
#define TCPIP_TCP_STATE	16
#define TCPIP_TCP_SEND	17
#define TCPIP_TCP_RCV	18
#define TCPIP_WAIT		29

#define ERR_OK			0
#define ERR_NOT_IMP		1
#define ERR_NO_NETWORK	2
#define ERR_NO_DNS		7
#define ERR_NO_FREE_CONN 9
#define ERR_NO_CONN		11
#define ERR_BUFFER		13

#define TCP_ESTABLISHED	4

typedef struct {
	byte ip[4];
	uint remotePort;
	uint localPort;
	uint userTimeout;
	byte flags;
	uint hostName;
} TcpParams;

// Everything the UNAPI implementation reads or writes is in page 2: a ROM
// implementation is switched into page 1 while it runs. The program itself
// (code and variables) must end below SHARED (see README.md, "Memory").
#define SHARED			0x8000
__at(SHARED + 0x000) unapi_code_block codeBlock;
__at(SHARED + 0x020) TcpParams tcpParams;
__at(SHARED + 0x040) char cmdBuf[256];			// command to the server
__at(SHARED + 0x140) char ctlBuf[512];			// control connection input
__at(SHARED + 0x340) char hostBuf[128];			// host name for the DNS query
#define NAMES_SIZE		4096
__at(SHARED + 0x400) char names[NAMES_SIZE];	// matching remote names, NUL-terminated (not in the .COM)
#define DATA_BUF		((char*)(SHARED + 0x400 + NAMES_SIZE))	// files and the listing, up to the stack
#define STACK_ROOM		0x0400

// ----------------------------------------------------------
//	Settings and state. Variables without an initial value are NOT zero in
//	the .COM (the build fills that area with FFh): main() clears everything
//	from zeroFirst to zeroLast, so all of them must be declared in between.
// ----------------------------------------------------------
typedef struct {
	char host[64];
	char user[33];
	char pass[33];
	char dir[128];
	char masks[97];
	uint port;
} Settings;

static byte zeroFirst;
static Settings set;							// in use
static Settings def;							// from the "*" lines of XFTP.CFG (for /W)
static byte verbose;
static byte cmdMasks;							// masks came from the command line
static byte writeCfg;							// /W
static byte cfgSaved;
static char cfgPath[80];						// XFTP.CFG, next to XFTP.COM (or CFG=)
static char here[72];							// the current folder: "A:\GAMES\ROM"
static char* cfgEnd;
static char cfgLine[512];						// the line /W writes
static char tmpPath[80];						// XFTP.$$$ while /W writes
static byte tmpOpen, tmpHandle;
static byte folderFound;						// XFTP.CFG has a line for this folder
static byte applyingDefaults;					// reading the "*" lines
static byte fromDefaults;						// SRC_ bits: settings that come from "*"
#define SRC_HOST		0x01
#define SRC_PORT		0x02
#define SRC_USER		0x04
#define SRC_PASS		0x08
#define SRC_DIR			0x10
#define SRC_MASK		0x20

// ----------------------------------------------------------
//	State
// ----------------------------------------------------------
static Z80_registers r;
static byte serverIp[4];
static byte ctl, data;							// connection numbers
static byte ctlOpen, dataOpen, unapiOk;
static byte fileOpen, fileHandle;
static byte openLine;							// a file's line is on the screen without its CR LF
static char localName[13];
static uint ctlLen, ctlPos;
static char line[256];							// last line from the server
static uint bufSize;
static byte hz;
static uint lastJiffy;
static unsigned long now;						// jiffies since start
static unsigned long deadline;
static byte cleaning;

static uint namesLen, nameCount;
static byte namesFull;
static byte closed;
static unsigned long totalBytes, totalTicks;
static uint doneCount, failCount;
static uint keyJiffy;
static byte zeroLast;

// ----------------------------------------------------------
//	Output
// ----------------------------------------------------------
static void out(const char* s)
{
	print((const unsigned char*)s);
}

static void outLn(const char* s)
{
	out(s);
	out("\r\n");
	openLine = 0;
}

// /V: a line of the FTP dialogue, below the file's line if one is open
static void outDialogue(const char* prefix)
{
	if (openLine) {
		out("\r\n");
		openLine = 0;
	}
	out(prefix);
}

static void outU(unsigned long v)
{
	char b[11];
	char* p = b + 10;

	*p = 0;
	do {
		*--p = '0' + (char)(v % 10);
		v /= 10;
	} while (v);
	out(p);
}

// ----------------------------------------------------------
//	Time and keyboard
// ----------------------------------------------------------
static unsigned long ticks(void)
{
	uint j = JIFFY;

	now += (uint)(j - lastJiffy);
	lastJiffy = j;
	return now;
}

static void arm(byte seconds)
{
	deadline = ticks() + (unsigned long)seconds * hz;
}

static void dos(byte fn);

// Through MSX-DOS, not the BIOS key buffer: DOS 2 output takes the keys from that
// buffer into its own while it looks for CTRL+C / CTRL+S. At most once per interrupt.
static byte escPressed(void)
{
	if (JIFFY == keyJiffy) {
		return 0;
	}
	keyJiffy = JIFFY;
	dos(DOS_CONST);
	if (!r.Bytes.A) {
		return 0;
	}
	dos(DOS_INNOE);
	return r.Bytes.A == 27;
}

// ----------------------------------------------------------
//	Leaving
// ----------------------------------------------------------
static void dos(byte fn)
{
	DosCall(fn, &r, REGS_MAIN, REGS_MAIN);
}

static void unapi(byte fn)
{
	UnapiCall(&codeBlock, fn, &r, REGS_MAIN, REGS_MAIN);
}

static void dropData(void)
{
	if (dataOpen) {
		dataOpen = 0;
		r.Bytes.B = data;
		unapi(TCPIP_TCP_ABORT);
	}
}

// Drops the half-written file (a partial file is worse than none)
static void dropFile(void)
{
	if (fileOpen) {
		fileOpen = 0;
		r.Bytes.B = fileHandle;
		dos(DOS_CLOSE);
		r.Words.DE = (int)localName;
		dos(DOS_DELETE);
	}
}

// Also the abort routine of MSX-DOS 2 (CTRL+C / CTRL+STOP, disk errors): through abortHandler
void cleanup(void)
{
	if (cleaning) {
		return;
	}
	cleaning = 1;
	dropFile();
	if (tmpOpen) {								// /W cut short: no half-written XFTP.$$$
		tmpOpen = 0;
		r.Bytes.B = tmpHandle;
		dos(DOS_CLOSE);
		r.Words.DE = (int)tmpPath;
		dos(DOS_DELETE);
	}
	if (unapiOk) {
		dropData();
		if (ctlOpen) {
			ctlOpen = 0;
			r.Bytes.B = ctl;
			unapi(TCPIP_TCP_ABORT);
		}
	}
	cleaning = 0;
}

static void abortHandler(void) __naked
{
	__asm
		push	af
		push	bc
		call	_cleanup
		pop		bc
		pop		af
		ret
	__endasm;
}

static void reportSaved(void);

static void quit(byte code)
{
	cleanup();
	reportSaved();
	r.Bytes.B = code;
	dos(DOS_TERM);
}

static void fail(byte code, const char* msg)
{
	out("\r\nERROR: ");
	outLn(msg);
	quit(code);
}

// The server's own words after a refusal
static void failReply(byte code, const char* msg)
{
	out("\r\nERROR: ");
	outLn(msg);
	out("  Server: ");
	outLn(line);
	quit(code);
}

// One pass of a wait loop: gives the adapter its time slice, checks ESC and the deadline
static void idle(const char* what)
{
	UnapiCall(&codeBlock, TCPIP_WAIT, &r, REGS_NONE, REGS_NONE);
	if (escPressed()) {
		fail(EX_CANCEL, "cancelled.");
	}
	if (ticks() > deadline) {
		out("\r\nERROR: timeout ");
		outLn(what);
		quit(EX_CONNECT);
	}
}

// ----------------------------------------------------------
//	TCP
// ----------------------------------------------------------
static byte tcpOpen(uint remotePort)
{
	memcpy(tcpParams.ip, serverIp, 4);
	tcpParams.remotePort = remotePort;
	tcpParams.localPort = 0xFFFF;
	tcpParams.userTimeout = 0;
	tcpParams.flags = 0;
	tcpParams.hostName = 0;
	r.Words.HL = (int)&tcpParams;
	unapi(TCPIP_TCP_OPEN);
	if (r.Bytes.A == ERR_NO_FREE_CONN) {
		fail(EX_NET, "no free TCP connection (XFTP needs two).");
	}
	if (r.Bytes.A == ERR_NO_NETWORK) {
		fail(EX_NET, "no network connection.");
	}
	if (r.Bytes.A != ERR_OK) {
		fail(EX_CONNECT, "cannot open a connection.");
	}
	return r.Bytes.B;
}

// Waits for ESTABLISHED (or later: a short transfer may already be closing)
static void tcpWait(byte c)
{
	arm(20);
	for (;;) {
		r.Bytes.B = c;
		r.Words.HL = 0;
		unapi(TCPIP_TCP_STATE);
		if (r.Bytes.A != ERR_OK || r.Bytes.B == 0) {
			fail(EX_CONNECT, "connection refused.");
		}
		if (r.Bytes.B >= TCP_ESTABLISHED) {
			return;
		}
		idle("connecting.");
	}
}

static void tcpSend(byte c, const char* buf, uint len)
{
	arm(30);
	for (;;) {
		r.Bytes.B = c;
		r.Words.DE = (int)buf;
		r.Words.HL = len;
		r.Bytes.C = 1;							// PUSH
		unapi(TCPIP_TCP_SEND);
		if (r.Bytes.A == ERR_OK) {
			return;
		}
		if (r.Bytes.A != ERR_BUFFER) {
			fail(EX_CONNECT, "connection lost (send).");
		}
		idle("sending.");
	}
}

// Up to max bytes into buf; 0 with closed = 1 when the other side has closed and all is read
static uint tcpRecv(byte c, char* buf, uint max)
{
	closed = 0;
	r.Bytes.B = c;
	r.Words.DE = (int)buf;
	r.Words.HL = max;
	unapi(TCPIP_TCP_RCV);
	if (r.Bytes.A == ERR_NO_CONN) {
		closed = 1;
		return 0;
	}
	if (r.Bytes.A != ERR_OK) {
		fail(EX_CONNECT, "connection lost (receive).");
	}
	if (r.UWords.BC) {
		return r.UWords.BC;
	}
	r.Bytes.B = c;
	r.Words.HL = 0;
	unapi(TCPIP_TCP_STATE);
	if (r.Bytes.A != ERR_OK || (r.Bytes.B != TCP_ESTABLISHED && r.UWords.HL == 0)) {
		closed = 1;
	}
	return 0;
}

// ----------------------------------------------------------
//	Control connection
// ----------------------------------------------------------

// One line (without CR LF) into line[]
static void getLine(void)
{
	uint i, n;

	arm(60);
	for (;;) {
		for (i = ctlPos; i < ctlLen; i++) {
			if (ctlBuf[i] == '\n') {
				n = i - ctlPos;
				if (n && ctlBuf[i - 1] == '\r') {
					n--;
				}
				if (n > sizeof(line) - 1) {
					n = sizeof(line) - 1;
				}
				memcpy(line, ctlBuf + ctlPos, n);
				line[n] = 0;
				ctlPos = i + 1;
				return;
			}
		}
		if (ctlPos) {							// keeps the partial line at the start
			memmove(ctlBuf, ctlBuf + ctlPos, ctlLen - ctlPos);
			ctlLen -= ctlPos;
			ctlPos = 0;
		}
		if (ctlLen == sizeof(ctlBuf)) {			// a line longer than the buffer: cut it
			ctlBuf[ctlLen - 1] = '\n';
			continue;
		}
		n = tcpRecv(ctl, ctlBuf + ctlLen, sizeof(ctlBuf) - ctlLen);
		if (n) {
			ctlLen += n;
			arm(60);
			continue;
		}
		if (closed) {
			fail(EX_CONNECT, "the server closed the connection.");
		}
		idle("waiting for the server.");
	}
}

static byte isDigit(char c)
{
	return c >= '0' && c <= '9';
}

// Reads a whole reply (also a multi-line one); returns its code
static uint reply(void)
{
	uint code;

	getLine();
	if (verbose) {
		outDialogue("< ");
		outLn(line);
	}
	if (!isDigit(line[0]) || !isDigit(line[1]) || !isDigit(line[2])) {
		failReply(EX_CONNECT, "this does not look like an FTP server.");
	}
	code = (line[0] - '0') * 100 + (line[1] - '0') * 10 + (line[2] - '0');
	if (line[3] == '-') {						// "123-..." up to "123 ..."
		char first[3];
		memcpy(first, line, 3);
		do {
			getLine();
			if (verbose) {
				outDialogue("< ");
				outLn(line);
			}
		} while (memcmp(line, first, 3) != 0 || line[3] == '-');
	}
	return code;
}

static void sendCommand(const char* verb, const char* arg)
{
	uint n = strlen(verb);

	memcpy(cmdBuf, verb, n);
	if (arg) {
		uint a = strlen(arg);
		if (n + a > sizeof(cmdBuf) - 4) {
			a = sizeof(cmdBuf) - 4 - n;
		}
		cmdBuf[n++] = ' ';
		memcpy(cmdBuf + n, arg, a);
		n += a;
	}
	if (verbose) {
		cmdBuf[n] = 0;
		outDialogue("> ");
		outLn(arg && verb[0] == 'P' && verb[1] == 'A' && verb[2] == 'S' ? "PASS ****" : cmdBuf);
	}
	cmdBuf[n++] = '\r';
	cmdBuf[n++] = '\n';
	tcpSend(ctl, cmdBuf, n);
}

static uint command(const char* verb, const char* arg)
{
	sendCommand(verb, arg);
	return reply();
}

// PASV, then opens the data connection (to the server's address: the one in
// the reply may be a private address behind NAT)
static void openData(void)
{
	char* p = line + 3;
	uint v[6];
	byte i;

	if (command("PASV", NULL) != 227) {
		failReply(EX_CONNECT, "the server refused passive mode.");
	}
	while (*p && !isDigit(*p)) {
		p++;
	}
	for (i = 0; i < 6; i++) {
		v[i] = 0;
		if (!isDigit(*p)) {
			failReply(EX_CONNECT, "bad passive mode reply.");
		}
		while (isDigit(*p)) {
			v[i] = v[i] * 10 + (*p++ - '0');
		}
		if (*p == ',') {
			p++;
		}
	}
	data = tcpOpen((v[4] << 8) | v[5]);
	dataOpen = 1;
	tcpWait(data);
}

static void closeData(void)
{
	if (dataOpen) {
		dataOpen = 0;
		r.Bytes.B = data;
		unapi(TCPIP_TCP_CLOSE);
	}
}

// Takes what the control connection has without waiting; 1 when a whole
// line is there (the 226 at the end of a transfer). Changes 'closed'.
static byte ctlLineReady(void)
{
	uint i;

	if (ctlLen < sizeof(ctlBuf)) {
		ctlLen += tcpRecv(ctl, ctlBuf + ctlLen, sizeof(ctlBuf) - ctlLen);
	}
	for (i = ctlPos; i < ctlLen; i++) {
		if (ctlBuf[i] == '\n') {
			return 1;
		}
	}
	return 0;
}

// Nothing more on the data connection, but no close from the adapter either:
// some ESP adapters are late with it, or never tell. The server has already
// sent its final reply and nothing came for a while: the transfer is over.
#define END_QUIET		5						// seconds
static byte dataOver(unsigned long lastData)
{
	return ticks() - lastData > (unsigned long)END_QUIET * hz && ctlLineReady();
}

// ----------------------------------------------------------
//	Names
// ----------------------------------------------------------
static char upper(char c)
{
	return (c >= 'a' && c <= 'z') ? c - 32 : c;
}

// Wildcards * and ?, case does not matter
static byte match(const char* m, const char* s)
{
	while (*m) {
		if (*m == '*') {
			while (*m == '*') {
				m++;
			}
			if (!*m) {
				return 1;
			}
			for (; *s; s++) {
				if (match(m, s)) {
					return 1;
				}
			}
			return 0;
		}
		if (!*s || (*m != '?' && upper(*m) != upper(*s))) {
			return 0;
		}
		m++;
		s++;
	}
	return *s == 0;
}

// Any of the masks (separated by commas); "*.*" also takes names without a dot
static byte matchAny(const char* s)
{
	char one[33];
	const char* m = set.masks;
	byte n;

	while (*m) {
		n = 0;
		while (*m && *m != ',') {
			if (n < sizeof(one) - 1) {
				one[n++] = *m;
			}
			m++;
		}
		if (*m) {
			m++;
		}
		one[n] = 0;
		if (n && (strcmp(one, "*.*") == 0 ? 1 : match(one, s))) {
			return 1;
		}
	}
	return 0;
}

static const char* baseName(const char* s)
{
	const char* b = s;

	for (; *s; s++) {
		if (*s == '/' || *s == '\\') {
			b = s + 1;
		}
	}
	return b;
}

// MSX-DOS 8.3 name: upper case, characters DOS refuses become '_'
static byte dosChar(char c)
{
	return c > ' ' && c < 127 && !strchr("\"*+,./:;<=>?[\\]|", c);
}

static void toLocal(const char* s)
{
	const char* dot = strrchr(s, '.');
	char* p = localName;
	byte n = 0;

	if (dot == s) {								// ".profile": no name part
		dot = NULL;
	}
	for (; *s && s != dot && n < 8; s++) {
		*p++ = dosChar(*s) ? upper(*s) : '_';
		n++;
	}
	if (!n) {
		*p++ = '_';
	}
	if (dot) {
		*p++ = '.';
		for (s = dot + 1, n = 0; *s && n < 3; s++, n++) {
			*p++ = dosChar(*s) ? upper(*s) : '_';
		}
	}
	*p = 0;
}

// One line of the listing. Only the name is kept: some servers put the
// directory in front ("pub/GAME.ROM"), and XFTP is already in it (CWD)
static void addName(char* s)
{
	const char* b = baseName(s);
	uint n = strlen(b) + 1;

	if (!*b || strcmp(b, ".") == 0 || strcmp(b, "..") == 0 || !matchAny(b)) {
		return;
	}
	if (namesLen + n > NAMES_SIZE) {
		namesFull = 1;
		return;
	}
	memcpy(names + namesLen, b, n);
	namesLen += n;
	nameCount++;
}

// NLST over the data connection; the matching names go to names[]
static void listFiles(void)
{
	uint fill = 0, n, i, start;
	uint code;
	unsigned long lastData;

	openData();
	code = command("NLST", NULL);
	if (code == 450 || code == 550) {			// empty directory, for some servers
		closeData();
		return;
	}
	if (code != 125 && code != 150) {
		failReply(EX_CONNECT, "the server refused to list the directory.");
	}
	lastData = ticks();
	arm(60);
	for (;;) {
		n = tcpRecv(data, DATA_BUF + fill, bufSize - 1 - fill);
		if (!n) {
			if (closed || dataOver(lastData)) {
				break;
			}
			idle("listing the directory.");
			continue;
		}
		lastData = ticks();
		arm(60);
		fill += n;
		for (i = 0, start = 0; i < fill; i++) {
			char c = DATA_BUF[i];
			if (c == '\r' || c == '\n') {
				DATA_BUF[i] = 0;
				addName(DATA_BUF + start);
				start = i + 1;
			}
		}
		memmove(DATA_BUF, DATA_BUF + start, fill - start);
		fill -= start;
		if (fill == bufSize - 1) {				// a "name" longer than the buffer: drop it
			fill = 0;
		}
	}
	DATA_BUF[fill] = 0;
	addName(DATA_BUF);
	closeData();
	code = reply();
	if (code / 100 != 2) {
		failReply(EX_CONNECT, "the listing failed.");
	}
}

// ----------------------------------------------------------
//	Download
// ----------------------------------------------------------
static void writeBuf(uint n)
{
	r.Bytes.B = fileHandle;
	r.Words.DE = (int)DATA_BUF;
	r.Words.HL = n;
	dos(DOS_WRITE);
	if (r.Bytes.A != 0 || r.UWords.HL != n) {
		fail(EX_DISK, "cannot write to the disk (full?).");
	}
}

// The local name, padded: the sizes start in column 16 on every line
#define NAME_WIDTH		15
static void outName(void)
{
	byte n = strlen(localName);

	out(localName);
	while (n++ < NAME_WIDTH) {
		out(" ");
	}
}

static void progress(unsigned long got, unsigned long size)
{
	out("\r");
	outName();
	outU(got);
	if (size) {
		out(" of ");
		outU(size);
	}
	out(" bytes\033K");							// ESC K: no leftover of a longer line before
	openLine = 1;
}

// SIZE (in binary mode: the exact length), or 0 if the server does not say
static unsigned long remoteSize(const char* remote)
{
	char* p = line + 4;
	unsigned long v = 0;

	if (command("SIZE", remote) != 213) {
		return 0;
	}
	while (isDigit(*p)) {
		v = v * 10 + (*p++ - '0');
	}
	return v;
}

// "(12345 bytes)" in the 150 reply, or 0
static unsigned long announcedSize(void)
{
	char* p = strchr(line, '(');
	unsigned long v = 0;

	if (!p || !isDigit(p[1])) {
		return 0;
	}
	for (p++; isDigit(*p); p++) {
		v = v * 10 + (*p - '0');
	}
	return v;
}

static void download(const char* remote)
{
	unsigned long got = 0, size, t0, lastData, lastShown;
	uint fill = 0, n, code;

	toLocal(remote);
	outName();
	openLine = 1;
	size = remoteSize(remote);
	openData();
	code = command("RETR", remote);
	if (code != 125 && code != 150) {
		dropData();
		outLn("not downloaded:");
		out("  ");
		outLn(line);
		failCount++;
		return;
	}
	if (!size) {
		size = announcedSize();
	}
	r.Words.DE = (int)localName;
	r.Bytes.A = 0;
	r.Bytes.B = 0;
	dos(DOS_CREATE);
	if (r.Bytes.A != 0) {
		dropData();
		reply();								// 426 (aborted) or 226
		outLn("cannot create the file.");
		failCount++;
		return;
	}
	fileHandle = r.Bytes.B;
	fileOpen = 1;
	t0 = lastData = lastShown = ticks();
	progress(0, size);
	arm(60);
	for (;;) {
		if (size && got >= size) {				// all there: no need to wait for the close
			break;
		}
		n = tcpRecv(data, DATA_BUF + fill, bufSize - fill);
		if (n) {
			arm(60);
			fill += n;
			got += n;
			lastData = ticks();
			if (fill == bufSize) {
				writeBuf(fill);
				fill = 0;
				if (escPressed()) {
					fail(EX_CANCEL, "cancelled.");
				}
			}
			if (lastData - lastShown >= hz) {	// about once a second
				lastShown = lastData;
				progress(got, size);
			}
			continue;
		}
		if (closed || dataOver(lastData)) {
			break;
		}
		idle("receiving the file.");
	}
	if (fill) {
		writeBuf(fill);
	}
	closeData();
	code = reply();
	if (code / 100 != 2 || (size && got != size)) {
		dropFile();
		progress(got, size);
		outLn(": transfer failed:");
		out("  ");
		outLn(line);
		failCount++;
		return;
	}
	fileOpen = 0;
	r.Bytes.B = fileHandle;
	dos(DOS_CLOSE);
	t0 = ticks() - t0;
	totalTicks += t0;
	totalBytes += got;
	doneCount++;
	progress(got, 0);
	if (verbose) {
		out(", ");
		outU(t0 ? got * hz / t0 : got * hz);
		out(" bytes/s");
	}
	outLn("");
}

// ----------------------------------------------------------
//	Settings: XFTP.CFG and the command line
// ----------------------------------------------------------
static void setStr(char* dst, uint size, const char* v)
{
	uint n = strlen(v);

	if (n > size - 1) {
		n = size - 1;
	}
	memcpy(dst, v, n);
	dst[n] = 0;
}

static byte keyIs(const char* k, uint n, const char* name)
{
	byte i;

	for (i = 0; i < n; i++) {
		if (!name[i] || upper(k[i]) != name[i]) {
			return 0;
		}
	}
	return name[n] == 0;
}

// "KEY=value"; 0 if the key is unknown
static byte setting(char* s, byte fromCmd)
{
	char* eq = strchr(s, '=');
	char* v;
	uint n;
	byte src;

	if (!eq) {
		return 0;
	}
	n = eq - s;
	while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) {
		n--;
	}
	v = eq + 1;
	while (*v == ' ' || *v == '\t') {
		v++;
	}
	if (keyIs(s, n, "HOST")) {
		src = SRC_HOST;
		setStr(set.host, sizeof(set.host), v);
	} else if (keyIs(s, n, "PORT")) {
		src = SRC_PORT;
		set.port = 0;
		while (isDigit(*v)) {
			set.port = set.port * 10 + (*v++ - '0');
		}
	} else if (keyIs(s, n, "USER")) {
		src = SRC_USER;
		setStr(set.user, sizeof(set.user), v);
	} else if (keyIs(s, n, "PASS")) {
		src = SRC_PASS;
		setStr(set.pass, sizeof(set.pass), v);
	} else if (keyIs(s, n, "DIR")) {
		src = SRC_DIR;
		setStr(set.dir, sizeof(set.dir), v);
	} else if (keyIs(s, n, "MASK")) {
		src = SRC_MASK;
		if (fromCmd && !cmdMasks) {
			cmdMasks = 1;
			set.masks[0] = 0;
		}
		if (set.masks[0] && !fromCmd) {
			set.masks[0] = 0;						// the last MASK= of the file wins
		}
		if (set.masks[0]) {
			n = strlen(set.masks);
			if (n < sizeof(set.masks) - 1) {
				set.masks[n++] = ',';
				setStr(set.masks + n, sizeof(set.masks) - n, v);
			}
		} else {
			setStr(set.masks, sizeof(set.masks), v);
		}
	} else {
		return 0;
	}
	if (applyingDefaults) {
		fromDefaults |= src;
	} else {
		fromDefaults &= ~src;
	}
	return 1;
}

// ----------------------------------------------------------
//	XFTP.CFG, next to XFTP.COM: one line per local folder,
//		folder | KEY=value | KEY=value ...
//	"*" instead of the folder: defaults for every folder. A folder
//	without its drive ("\GAMES") is that path on any drive. ';' and
//	'#' start a comment line.
// ----------------------------------------------------------

// Spaces and tabs off both ends (in place)
static char* trim(char* s)
{
	uint n;

	while (*s == ' ' || *s == '\t') {
		s++;
	}
	n = strlen(s);
	while (n && (s[n - 1] == ' ' || s[n - 1] == '\t')) {
		s[--n] = 0;
	}
	return s;
}

static byte sameText(const char* a, const char* b)
{
	while (*a && upper(*a) == upper(*b)) {
		a++;
		b++;
	}
	return upper(*a) == upper(*b);
}

// The current folder as "A:\GAMES\ROM" ("A:\" for the root)
static void findHere(void)
{
	char* p;

	dos(DOS_CURDRV);
	here[0] = 'A' + r.Bytes.A;
	here[1] = ':';
	here[2] = '\\';
	r.Bytes.B = 0;
	r.Words.DE = (int)(here + 3);
	dos(DOS_GETCD);
	if (r.Bytes.A != 0) {
		here[3] = 0;
	}
	for (p = here; *p; p++) {
		*p = upper(*p);
	}
}

// XFTP.CFG next to XFTP.COM (PROGRAM variable), or the CFG= file
static void findCfgPath(const char* arg)
{
	char* p;
	char* slash = NULL;

	if (arg) {
		setStr(cfgPath, sizeof(cfgPath), arg);
		return;
	}
	r.Words.HL = (int)"PROGRAM";
	r.Words.DE = (int)line;
	r.Bytes.B = sizeof(line) - 1;			// a byte: 256 would be 0
	dos(DOS_GENV);
	if (r.Bytes.A == 0) {
		for (p = line; *p; p++) {
			if (*p == '\\' || *p == ':') {
				slash = p;
			}
		}
	}
	if (slash && slash + 1 - line + sizeof("XFTP.CFG") <= sizeof(cfgPath)) {
		slash[1] = 0;
		strcpy(cfgPath, line);
	}
	strcat(cfgPath, "XFTP.CFG");
}

// The whole file into DATA_BUF, as it is (up to cfgEnd); 0 if it is not there
static byte loadCfg(void)
{
	char* p;
	uint n;

	r.Words.DE = (int)cfgPath;
	r.Bytes.A = 1;								// read only
	dos(DOS_OPEN);
	if (r.Bytes.A != 0) {
		return 0;
	}
	fileHandle = r.Bytes.B;
	r.Words.DE = (int)DATA_BUF;
	r.Words.HL = bufSize - 1;
	dos(DOS_READ);
	n = r.Bytes.A == 0 ? r.UWords.HL : 0;
	r.Bytes.B = fileHandle;
	dos(DOS_CLOSE);
	if (n == bufSize - 1) {
		fail(EX_USAGE, "XFTP.CFG is too big.");
	}
	cfgEnd = DATA_BUF + n;
	*cfgEnd = 0;
	for (p = DATA_BUF; p < cfgEnd; p++) {
		if (*p == 0x1A) {						// end of file mark
			cfgEnd = p;
			*p = 0;
		}
	}
	return 1;
}

// The line in line[]: returns its folder; *rest = its fields (NULL for a comment or an empty line)
static char* cfgIndex(char** rest)
{
	char* ix = trim(line);
	char* bar;

	if (!*ix || *ix == ';' || *ix == '#') {
		*rest = NULL;
		return ix;
	}
	bar = strchr(ix, '|');
	if (bar) {
		*bar++ = 0;
		*rest = bar;
	} else {
		*rest = ix + strlen(ix);
	}
	return trim(ix);
}

// How well a folder of the file names the current one: 2 the same drive and path,
// 1 the same path on any drive ("\GAMES"), 0 another folder
static byte indexRank(char* ix)
{
	uint n = strlen(ix);

	if (n > 1 && ix[n - 1] == '\\' && !(n == 3 && ix[1] == ':')) {
		ix[n - 1] = 0;							// "A:\GAMES\" is "A:\GAMES"
	}
	if (ix[0] && ix[1] == ':') {
		return sameText(ix, here) ? 2 : 0;
	}
	return ix[0] == '\\' && sameText(ix, here + 2) ? 1 : 0;
}

static void applyFields(char* s)
{
	char* bar;
	char* f;

	while (s) {
		bar = strchr(s, '|');
		if (bar) {
			*bar++ = 0;
		}
		f = trim(s);
		if (*f && !setting(f, 0)) {
			out("WARNING: ");
			out(cfgPath);
			out(": unknown setting ");
			outLn(f);
		}
		s = bar;
	}
}

// The "*" lines (rank 0) or the lines of the current folder with that rank; 1 if there was one
static byte applyLines(byte rank)
{
	char* p;
	char* ix;
	char* rest;
	byte found = 0;

	applyingDefaults = !rank;
	for (p = DATA_BUF; p < cfgEnd; p += strlen(p) + 1) {
		setStr(line, sizeof(line), p);
		ix = cfgIndex(&rest);
		if (!rest) {
			continue;
		}
		if (rank ? indexRank(ix) == rank : strcmp(ix, "*") == 0) {
			applyFields(rest);
			found = 1;
		} else if (!rank && strchr(ix, '=')) {
			out("WARNING: ");
			out(cfgPath);
			out(": no folder before ");
			outLn(ix);
		}
	}
	applyingDefaults = 0;
	return found;
}

// The settings of XFTP.CFG: the "*" lines, then the current folder's line (with
// its drive, or else without). 0 if the file is not there
static byte readCfg(void)
{
	char* p;

	if (!loadCfg()) {
		return 0;
	}
	for (p = DATA_BUF; p < cfgEnd; p++) {
		if (*p == '\r' || *p == '\n') {
			*p = 0;
		}
	}
	applyLines(0);
	memcpy(&def, &set, sizeof(set));
	folderFound = applyLines(2) || applyLines(1);
	return 1;
}

static void showSettings(void)
{
	out("  HOST=");
	outLn(set.host);
	if (set.port != 21) {
		out("  PORT=");
		outU(set.port);
		outLn("");
	}
	if (set.user[0]) {
		out("  USER=");
		outLn(set.user);
	}
	if (set.pass[0]) {
		outLn("  PASS=****");
	}
	out("  DIR=");
	outLn(set.dir[0] ? set.dir : "(login directory)");
	out("  MASK=");
	outLn(set.masks);
}

// No line for this folder, and some settings come from "*": go on with them?
static void confirmDefaults(void)
{
	char c;

	out("No line for ");
	out(here);
	out(" in ");
	outLn(cfgPath);
	outLn("With the defaults:");
	showSettings();
	out("Go on (Y/N)? ");
	for (;;) {
		dos(DOS_INNOE);
		c = upper(r.Bytes.A);
		if (c == 'Y') {
			outLn("Y");
			return;
		}
		if (c == 'N' || c == 27) {
			outLn("N");
			quit(EX_CANCEL);
		}
	}
}

static void addField(const char* key, const char* v)
{
	strcat(cfgLine, " | ");
	strcat(cfgLine, key);
	strcat(cfgLine, v);
}

// The line /W writes: the folder, then what differs from the "*" lines
static void buildLine(byte hidePass)
{
	char num[6];
	char* q = num + 5;
	uint v = set.port;

	strcpy(cfgLine, here);
	if (strcmp(set.host, def.host)) {
		addField("HOST=", set.host);
	}
	if (set.port != def.port) {
		*q = 0;
		do {
			*--q = '0' + v % 10;
			v /= 10;
		} while (v);
		addField("PORT=", q);
	}
	if (strcmp(set.user, def.user)) {
		addField("USER=", set.user);
	}
	if (strcmp(set.pass, def.pass)) {
		addField("PASS=", hidePass ? "****" : set.pass);
	}
	if (strcmp(set.dir, def.dir)) {
		addField("DIR=", set.dir);
	}
	if (strcmp(set.masks, def.masks)) {
		addField("MASK=", set.masks);
	}
}

static void writeTmp(const char* buf, uint n)
{
	r.Bytes.B = tmpHandle;
	r.Words.DE = (int)buf;
	r.Words.HL = n;
	dos(DOS_WRITE);
	if (r.Bytes.A != 0 || r.UWords.HL != n) {
		fail(EX_DISK, "cannot write XFTP.CFG.");
	}
}

// /W: the current folder's line in XFTP.CFG replaced (or added at the end).
// Through XFTP.$$$ and a rename: a failure leaves the old file as it was.
static void saveCfg(void)
{
	char* p;
	char* e;
	char* ix;
	char* rest;
	char* name;
	uint n;
	byte done = 0;

	buildLine(0);
	if (!loadCfg()) {
		cfgEnd = DATA_BUF;						// a new file
	}
	strcpy(tmpPath, cfgPath);
	for (name = tmpPath, p = tmpPath; *p; p++) {
		if (*p == '\\' || *p == ':') {
			name = p + 1;
		}
	}
	strcpy(name, "XFTP.$$$");
	r.Words.DE = (int)tmpPath;
	r.Bytes.A = 0;
	r.Bytes.B = 0;
	dos(DOS_CREATE);
	if (r.Bytes.A != 0) {
		fail(EX_DISK, "cannot write XFTP.CFG.");
	}
	tmpHandle = r.Bytes.B;
	tmpOpen = 1;
	for (p = DATA_BUF; p < cfgEnd; p = e) {
		for (e = p; e < cfgEnd && *e != '\n'; e++) {
		}
		if (e < cfgEnd) {
			e++;
		}
		n = e - p;
		if (n > sizeof(line) - 1) {
			n = sizeof(line) - 1;
		}
		memcpy(line, p, n);
		while (n && (line[n - 1] == '\r' || line[n - 1] == '\n')) {
			n--;
		}
		line[n] = 0;
		ix = cfgIndex(&rest);
		if (rest && indexRank(ix) == 2) {		// the old line of this folder
			if (!done) {
				writeTmp(cfgLine, strlen(cfgLine));
				writeTmp("\r\n", 2);
				done = 1;
			}
			continue;
		}
		writeTmp(p, e - p);
	}
	if (!done) {
		if (cfgEnd > DATA_BUF && cfgEnd[-1] != '\n') {
			writeTmp("\r\n", 2);
		}
		writeTmp(cfgLine, strlen(cfgLine));
		writeTmp("\r\n", 2);
	}
	tmpOpen = 0;
	r.Bytes.B = tmpHandle;
	dos(DOS_CLOSE);
	r.Words.DE = (int)cfgPath;
	dos(DOS_DELETE);							// not there: fine
	for (name = cfgPath, p = cfgPath; *p; p++) {
		if (*p == '\\' || *p == ':') {
			name = p + 1;
		}
	}
	r.Words.DE = (int)tmpPath;
	r.Words.HL = (int)name;
	dos(DOS_RENAME);
	if (r.Bytes.A != 0) {
		fail(EX_DISK, "cannot rename XFTP.$$$ to XFTP.CFG.");
	}
	cfgSaved = 1;
}

// At the end of the run, also after an error
static void reportSaved(void)
{
	if (cfgSaved) {
		cfgSaved = 0;
		buildLine(1);
		out("Saved in ");
		out(cfgPath);
		outLn(":");
		out("  ");
		outLn(cfgLine);
	}
}

// The rest of the header: only with /V and /? (a normal run stays short)
static void credits(void)
{
	outLn("v" VERSION "." BUILD " - (c) 2026 by DamnedAngel");
	outLn("Made with Anthropic Claude");
}

static void usage(void)
{
	outLn("Usage: XFTP [KEY=value ...] [mask ...]");
	outLn("            [/W] [/V]");
	outLn(" HOST=server  PORT=21  DIR=remote dir");
	outLn(" USER=name    PASS=password");
	outLn(" MASK=*.ROM   (or masks alone, comma");
	outLn("              separated: *.ROM,*.DSK)");
	outLn(" CFG=file     settings file (XFTP.CFG)");
	outLn(" /W           save them for this folder");
	outLn(" /V           show the FTP dialogue");
	outLn("Gets the matching files of DIR in binary");
	outLn("mode into the current directory, with");
	outLn("its line of XFTP.CFG (next to XFTP.COM).");
	outLn("ESC cancels.");
}

// ----------------------------------------------------------
//	Network start
// ----------------------------------------------------------
static byte parseIp(const char* s)
{
	byte i;
	uint v;

	for (i = 0; i < 4; i++) {
		if (!isDigit(*s)) {
			return 0;
		}
		for (v = 0; isDigit(*s); s++) {
			v = v * 10 + (*s - '0');
		}
		if (v > 255 || (i < 3 && *s++ != '.')) {
			return 0;
		}
		serverIp[i] = (byte)v;
	}
	return *s == 0;
}

static void netStart(void)
{
	if (UnapiGetCount("TCP/IP") == 0) {
		fail(EX_NET, "no TCP/IP UNAPI implementation found.");
	}
	UnapiBuildCodeBlock(NULL, 1, &codeBlock);
	unapiOk = 1;
	r.Bytes.B = 1;
	unapi(TCPIP_GET_CAPAB);
	if ((r.Bytes.L & (1 << 3)) == 0) {
		fail(EX_NET, "the network adapter cannot open TCP connections.");
	}
	unapi(TCPIP_NET_STATE);
	if (r.Bytes.B == 0 || r.Bytes.B == 3) {
		fail(EX_NET, "no network connection.");
	}
	if (parseIp(set.host)) {
		return;
	}
	setStr(hostBuf, sizeof(hostBuf), set.host);
	r.Words.HL = (int)hostBuf;
	r.Bytes.B = 0;
	unapi(TCPIP_DNS_Q);
	if (r.Bytes.A == ERR_NO_DNS) {
		fail(EX_NET, "no DNS server configured: use the IP address.");
	}
	if (r.Bytes.A != ERR_OK) {
		fail(EX_NET, "cannot resolve the server name.");
	}
	if (r.Bytes.B == 1) {						// it was an IP address
		goto got;
	}
	arm(20);
	for (;;) {
		r.Bytes.B = 0;
		unapi(TCPIP_DNS_S);
		if (r.Bytes.A != ERR_OK) {
			fail(EX_NET, "server name not found.");
		}
		if (r.Bytes.B == 2) {
			break;
		}
		idle("resolving the server name.");
	}
got:
	serverIp[0] = r.Bytes.L;
	serverIp[1] = r.Bytes.H;
	serverIp[2] = r.Bytes.E;
	serverIp[3] = r.Bytes.D;
}

// ----------------------------------------------------------
//	Main
// ----------------------------------------------------------
unsigned char main(char** argv, int argc)
{
	const char* cfg = NULL;
	const char* p;
	uint code;
	int i;

	memset(&zeroFirst, 0, &zeroLast - &zeroFirst);
	outLn("XFTP - One-word folder filler");

	r.Bytes.B = 0;
	dos(DOS_DOSVER);
	if (r.Bytes.B < 2) {
		outLn("ERROR: MSX-DOS 2 or Nextor needed.");
		return EX_USAGE;
	}

	// The data buffer goes from DATA_BUF up to the stack (multiple of 512 bytes: whole sectors)
	code = TPA_TOP - STACK_ROOM;
	if (code < (uint)DATA_BUF + 2048) {
		fail(EX_USAGE, "not enough memory.");
	}
	bufSize = (code - (uint)DATA_BUF) & 0xFE00;

	lastJiffy = JIFFY;
	r.Bytes.A = EXPTBL;
	r.Words.HL = BIOS_MSXID1;
	BiosCall(BIOS_RDSLT, &r, REGS_MAIN);
	__asm
		ei										; RDSLT returns with interrupts off
	__endasm;
	hz = (r.Bytes.A & 0x80) ? 50 : 60;

	for (i = 0; i < argc; i++) {
		p = argv[i];
		if (p[0] == '/' && (p[1] == '?' || upper(p[1]) == 'H')) {
			credits();
			usage();
			return EX_OK;
		}
		if (p[0] == '/' && upper(p[1]) == 'V' && !p[2]) {
			verbose = 1;
		}
		if (keyIs(p, 4, "CFG=")) {
			cfg = p + 4;
		}
		if (p[0] == '/' && upper(p[1]) == 'W' && !p[2]) {
			writeCfg = 1;
		}
	}
	if (verbose) {
		credits();
	}
	set.port = 21;
	findHere();
	findCfgPath(cfg);
	if (!readCfg()) {
		if (cfg && !writeCfg) {
			fail(EX_USAGE, "settings file not found.");
		}
		memcpy(&def, &set, sizeof(set));
	}
	for (i = 0; i < argc; i++) {
		p = argv[i];
		if (p[0] == '/') {
			if (upper(p[1]) == 'V' && !p[2]) {
				verbose = 1;
			} else if (upper(p[1]) == 'W' && !p[2]) {
				continue;
			} else {
				out("ERROR: unknown option ");
				outLn(p);
				usage();
				return EX_USAGE;
			}
		} else if (keyIs(p, 4, "CFG=")) {
			continue;
		} else if (strchr(p, '=')) {
			if (!setting((char*)p, 1)) {
				out("ERROR: unknown setting ");
				outLn(p);
				usage();
				return EX_USAGE;
			}
		} else {
			code = strlen(set.masks);				// a mask alone
			fromDefaults &= ~SRC_MASK;
			if (!cmdMasks) {
				cmdMasks = 1;
				code = 0;
			}
			if (code) {
				set.masks[code++] = ',';
			}
			setStr(set.masks + code, sizeof(set.masks) - code, p);
		}
	}
	if (!set.host[0]) {
		outLn("ERROR: no server (HOST= here or in XFTP.CFG).");
		usage();
		return EX_USAGE;
	}
	if (!set.masks[0]) {
		outLn("ERROR: no file mask (MASK= or on the command line).");
		usage();
		return EX_USAGE;
	}
	if (!folderFound && fromDefaults && !writeCfg) {
		confirmDefaults();
	}

	r.Words.DE = (int)abortHandler;
	dos(DOS_DEFAB);

	out("Connecting to ");
	out(set.host);
	out("...");
	openLine = 1;								// "connected!" goes on this line (/V: below it)
	netStart();
	ctl = tcpOpen(set.port);
	ctlOpen = 1;
	tcpWait(ctl);
	do {
		code = reply();							// 120 "ready in n minutes", then 220
	} while (code / 100 == 1);
	if (code != 220) {
		failReply(EX_CONNECT, "the server does not accept us.");
	}
	outLn(openLine ? " connected!" : "Connected!");

	code = command("USER", set.user[0] ? set.user : "anonymous");
	if (code == 331) {						// anonymous: a password all the same
		code = command("PASS", set.pass[0] || set.user[0] ? set.pass : "xftp@msx");
	}
	if (code / 100 != 2) {
		failReply(EX_LOGIN, "login refused.");
	}
	if (command("TYPE", "I") / 100 != 2) {
		failReply(EX_CONNECT, "the server refused binary mode.");
	}
	if (set.dir[0] && command("CWD", set.dir) / 100 != 2) {
		failReply(EX_DIR, "remote directory not found.");
	}
	if (writeCfg) {
		saveCfg();								// the settings work: they are kept
	}

	listFiles();
	if (namesFull) {
		outLn("WARNING: too many files; the rest is left for another run.");
	}
	if (!nameCount) {
		out("No files match ");
		out(set.masks);
		outLn(".");
	} else {
		if (verbose) {
			outU(nameCount);
			outLn(nameCount == 1 ? " file to get." : " files to get.");
		}
		for (i = 0, p = names; i < (int)nameCount; i++, p += strlen(p) + 1) {
			download(p);
		}
	}

	sendCommand("QUIT", NULL);					// no wait for 221: some servers just close
	ctlOpen = 0;
	r.Bytes.B = ctl;
	unapi(TCPIP_TCP_CLOSE);

	if (nameCount) {
		if (doneCount != nameCount) {
			outU(doneCount);
			out(" of ");
		}
		outU(nameCount);
		out(nameCount == 1 ? " file transferred (" : " files transferred (");
		outU((totalBytes + 1023) / 1024);
		out(" KB");
		if (verbose) {
			out(", ");
			outU(totalTicks ? totalBytes * hz / totalTicks : 0);
			out(" bytes/s");
		}
		outLn(").");
	}
	reportSaved();
	return failCount ? EX_FILES : EX_OK;
}
