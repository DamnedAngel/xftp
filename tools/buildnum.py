"""Build number: run by Make before compiling (xftp/Config/BuildEvents.txt, BEFORE_COMPILE_ACTION).
xftp/xftpbuild.h holds the last number; every build adds 1 and writes it back. The file is kept in git,
so the number goes on growing from wherever the project is built."""
import os
import re

P = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "xftp", "xftpbuild.h")
n = 0
if os.path.exists(P):
    m = re.search(r'#define\s+BUILD\s+"(\d+)"', open(P).read())
    if m:
        n = int(m.group(1))
n += 1
with open(P, "w") as f:
    f.write("// build number: tools/buildnum.py adds 1 on every build - do not edit\n")
    f.write("#define BUILD\t\t\t\"%d\"\n" % n)
print("XFTP build %d" % n)
