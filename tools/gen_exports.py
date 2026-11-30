"""Regenerate src/winmm_exports.inc from the system's 32-bit winmm.dll.

Every name listed there is exported by the proxy and forwarded to the real
SysWOW64\\winmm.dll. joyGetPosEx and joyGetDevCapsA are skipped because the
proxy implements them itself.

Usage:  pip install pefile
        python tools/gen_exports.py
"""
import os
import pefile

SRC = os.path.join(os.environ.get("SystemRoot", r"C:\Windows"), "SysWOW64", "winmm.dll")
OUT = os.path.join(os.path.dirname(__file__), "..", "src", "winmm_exports.inc")
SKIP = {"joyGetPosEx", "joyGetDevCapsA"}

pe = pefile.PE(SRC, fast_load=True)
pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"]])
names = sorted(s.name.decode() for s in pe.DIRECTORY_ENTRY_EXPORT.symbols if s.name)

with open(OUT, "w", newline="\n") as f:
    f.write("/* generated from SysWOW64\\winmm.dll export table */\n")
    for n in names:
        if n not in SKIP:
            f.write("FWD(%s)\n" % n)

print("wrote %d exports to %s" % (len(names) - len(SKIP & set(names)), os.path.normpath(OUT)))
