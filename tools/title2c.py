#!/usr/bin/env python3
"""title2c.py TITLE.PTV out.c - the start's title film into the firmware (flash)"""
import sys
data = open(sys.argv[1], 'rb').read()
assert data[:4] == b'PTV1'
with open(sys.argv[2], 'w') as f:
    f.write('// generated from %s by tools/title2c.py - do not edit\n#include <stdint.h>\n' % sys.argv[1].split('/')[-1])
    f.write('const uint32_t title_ptv_size = %d;\n' % len(data))
    f.write('const uint8_t title_ptv[%d] = {\n' % len(data))
    for i in range(0, len(data), 24):
        f.write(','.join('%d' % b for b in data[i:i+24]) + ',\n')
    f.write('};\n')
