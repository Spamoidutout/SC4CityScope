#!/usr/bin/env python3
"""test28: the pieces of the game's code CityScope compares (LoaderArea's kRestart and kInfo tables in src/main.cpp),
checked against the real sc4.exe (exe/sc4.exe, never shipped). The bench writes the same bytes as main.cpp at the same
addresses, so it cannot see a wrong address or a wrong byte: this script can (test26's refusal: an entry at 0x495DBF
holding the bytes of 0x495DB7).

Usage: python3 tools/check_sigs.py [src/main.cpp]   (SC4_EXE overrides the exe path, as for tools/re/sc4dis.py)
Prints one line per piece and "SIGS OK" or "SIGS ECHEC"; exit code 0 / 1.
"""
import os
import re
import sys

here = os.path.dirname(os.path.abspath(__file__))
exe = os.environ.get('SC4_EXE', os.path.join(here, '..', '..', 'exe', 'sc4.exe'))
if not os.path.isfile(exe):  # the kit never carries the game's exe (copyrighted): ask the user for it
    print('SIGS SKIPPED (no %s: put the SimCity 4 1.1.641 exe there, never in a zip)' % os.path.normpath(exe))
    sys.exit(0)
sys.path.insert(0, os.path.join(here, 're'))
from sc4dis import img, B  # noqa: E402  (memory-mapped image of the exe, its base address)

src = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, '..', 'src', 'main.cpp')
text = open(src, encoding='utf-8', errors='replace').read()
start = text.index('namespace LoaderArea {')
end = text.index('}  // namespace LoaderArea', start)
body = text[start:end]

entry = re.compile(r'\{\s*(0x[0-9A-Fa-f]+),\s*(\d+),\s*"([^"]*)",\s*\{([^}]*)\}\s*\}', re.S)
bad = 0
count = 0
for m in entry.finditer(body):
    at, n, what = int(m.group(1), 16), int(m.group(2)), m.group(3)
    expected = [int(x, 16) for x in re.findall(r'0x([0-9A-Fa-f]{2})\b', m.group(4))]
    count += 1
    if len(expected) != n:
        print('  ECHEC 0x%08X (%s): %d bytes listed, count says %d' % (at, what, len(expected), n))
        bad += 1
        continue
    found = list(img[at - B:at - B + n])
    if found == expected:
        print('  OK    0x%08X (%s): %d bytes as in the exe' % (at, what, n))
    else:
        first = next(i for i in range(n) if found[i] != expected[i])
        print('  ECHEC 0x%08X (%s): byte %d differs from the exe (exe %s, main.cpp %s)' % (
            at, what, first, ' '.join('%02X' % b for b in found[first:first + 8]),
            ' '.join('%02X' % b for b in expected[first:first + 8])))
        bad += 1
if count == 0:
    print('  ECHEC no piece found in LoaderArea')
    bad = 1
print('SIGS %s (%d piece(s), %d wrong)' % ('OK' if bad == 0 else 'ECHEC', count, bad))
sys.exit(1 if bad else 0)
