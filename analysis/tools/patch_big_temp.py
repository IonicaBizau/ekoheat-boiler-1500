#!/usr/bin/env python3
"""Build clock-only images that also show the boiler temperature in a larger font.

Starts from the marked clock-only change (patch_no_clock_marked.py) with the
Info marker "nc big-temp", then edits the boiler-temperature text widget on the
main screen (screen 21) and its values-only twin (screen 30):

  * font byte  0xFF -> 0x04  (0xFF keeps the default font 2, 11 px tall; the
                              firmware uses byte + 1, so 0x04 selects font 5,
                              17 px, the font of "Stopped". It is the largest
                              font that has the degree sign 0xB0.)
  * clear width 43 -> 54 px  (the widget erases x..x+width-1 before redrawing;
                              the larger text reaches past 43 px, and 54 px
                              ends just before the DHW box at x=212)

Widget record layout (type 8, value text), as read by 0x8005AE80 in 1.72:
  08 50 03 42 20 00 08 00 | width u16 | 00 00 | x u16 | y u16 | font | var u16

Run from the repository root. Writes update-v1.7x-no-clock-big-temp/.
"""
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from patch_no_clock_marked import BUILDS, VA_DELTA, WRAPPER, need, sha, marked, write_pair  # noqa: E402

MARKER = b'nc big-temp'
WIDTH, FONT = 8, 16                       # offsets inside the 19-byte record
NEW_WIDTH, NEW_FONT = 54, 0x04

# Record start addresses (screen 21 main screen, screen 30 values-only refresh).
RECORDS = {
    '1.72': dict(var=0x14, records=[0x8002DB8B, 0x8002DE40]),
    '1.73': dict(var=0x15, records=[0x8002E57F, 0x8002E834]),
}


def record_bytes(var):
    return bytes.fromhex('08 50 03 42 20 00 08 00 2b 00 00 00 9e 00 59 00 ff') + struct.pack('<H', var)


def build(cfg):
    spec = RECORDS[cfg['name']]
    orig, lic, out, allowed = marked(cfg, MARKER)
    old = record_bytes(spec['var'])
    # The two records must be the only copies of this widget in the image.
    found = [j + VA_DELTA for j in range(len(orig)) if orig[j:j + len(old)] == old]
    need(found == spec['records'], 'temperature widget records moved or duplicated')

    for va in spec['records']:
        r = va - VA_DELTA
        need(out[r:r + len(old)] == old, 'temperature widget record at {:08X}'.format(va))
        struct.pack_into('<H', out, r + WIDTH, NEW_WIDTH)
        out[r + FONT] = NEW_FONT
        allowed |= {r + WIDTH, r + FONT}
    struct.pack_into('>I', out, 21, zlib.crc32(out[WRAPPER:]))

    changed = {k for k in range(len(orig)) if orig[k] != out[k]}
    need(changed <= allowed, 'unexpected changed bytes')
    need(out[:21] == orig[:21] and len(out) == len(orig), 'wrapper/size changed')
    need(struct.unpack_from('>I', out, 21)[0] == zlib.crc32(out[WRAPPER:]), 'output CRC32')

    dest = Path('update-v{}-no-clock-big-temp'.format(cfg['name']))
    write_pair(dest, out, lic)
    print('{}: {} sha256={} crc32={:08X} changed={} Info="v{}  {}"'.format(
        cfg['name'], dest, sha(out), zlib.crc32(out[WRAPPER:]), len(changed),
        cfg['name'], MARKER.decode()))


if __name__ == '__main__':
    for c in BUILDS:
        build(c)
