#!/usr/bin/env python3
# PicoTube - dual_uf2.py: one .uf2 with PicoAmp and PicoTube
#
#   python3 tools/dual_uf2.py picoamp.uf2 build-dual/picotube.uf2 PICOAMP-PICOTUBE.UF2
#
# picoamp.uf2: the LoadROM tool's (loadrom -pa [-w]), whose firmware starts
# PicoTube when PicoAmp's Y asks for it; picotube.uf2: PicoTube built with
# -DPICOTUBE_DUAL=ON (linked at 8 MB into the flash). The blocks are put one
# after the other and numbered again (block number, the count), as one file;
# the two must not overlap and must be for the same chip (the family).
import struct
import sys

MAGIC0, MAGIC1, MAGIC_END = 0x0A324655, 0x9E5D5157, 0x0AB16F30
FAMILY_FLAG = 0x00002000


def blocks(path):
    d = open(path, 'rb').read()
    if len(d) % 512:
        sys.exit('%s: not a .uf2 (size)' % path)
    out = []
    for i in range(0, len(d), 512):
        b = d[i:i + 512]
        m0, m1, flags, addr, size, no, count, fam = struct.unpack('<8I', b[:32])
        if m0 != MAGIC0 or m1 != MAGIC1 or struct.unpack('<I', b[508:])[0] != MAGIC_END:
            sys.exit('%s: block %d is not UF2' % (path, i // 512))
        out.append((flags, addr, size, fam, b))
    return out


def span(bl):
    return min(b[1] for b in bl), max(b[1] + b[2] for b in bl)


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__ or 'dual_uf2.py picoamp.uf2 picotube.uf2 out.uf2')
    amp, tube = blocks(sys.argv[1]), blocks(sys.argv[2])
    fams = {b[3] for b in amp + tube if b[0] & FAMILY_FLAG}
    if len(fams) != 1:
        sys.exit('more than one family: %s' % ', '.join('%08X' % f for f in fams))
    a0, a1 = span(amp)
    t0, t1 = span(tube)
    print('PicoAmp  %08X-%08X (%d blocks)' % (a0, a1, len(amp)))
    print('PicoTube %08X-%08X (%d blocks)' % (t0, t1, len(tube)))
    if t0 != 0x10800000:
        sys.exit('PicoTube does not start at 10800000h: build it with -DPICOTUBE_DUAL=ON')
    if a1 > t0:
        sys.exit('PicoAmp reaches into PicoTube')
    if t1 > 0x10900000:
        sys.exit('PicoTube reaches its settings at 9 MB')
    allb = amp + tube
    with open(sys.argv[3], 'wb') as f:
        for n, (flags, addr, size, fam, b) in enumerate(allb):
            f.write(b[:20] + struct.pack('<2I', n, len(allb)) + b[28:])
    print('%s: %d blocks' % (sys.argv[3], len(allb)))


if __name__ == '__main__':
    main()
