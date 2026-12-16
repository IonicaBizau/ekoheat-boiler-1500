#!/usr/bin/env python3
"""Build clock-only images whose Info line proves they were installed.

Same idle-expiry change as patch_v17x_no_clock.py, plus the Info build-date
text (a "%s" argument used only by the Info sprintf) replaced with a marker.
The numeric version arguments (1, 72/73) are untouched, so Info reads e.g.
"v1.73  no-clock" instead of "v1.73  Jul 13 2016".

Run from the repository root. Writes update-v1.7x-no-clock-marked/.
"""
import hashlib
import struct
import zlib
from pathlib import Path

WRAPPER = 25            # 'AVR32' + 16 fixed bytes + big-endian CRC32 of [25:]
VA_DELTA = 0x80007FE7   # virtual address = file offset + VA_DELTA
MARKER = b'no-clock'

BUILDS = [
    dict(name='1.72', src='DTX9003 v1.72',
         sha='b5ab1b7380f2486c29cf6708954cdb5bbaa2d7798fd0103f845fa254da51a5e8',
         lic='fafba0527c3953c4b6e0e5b5739ba83612f8053bcdc9466730193cd1d590b408',
         idle=0x397D, idle_ctx=('fef902ac3008b208', 'fef902ac3648b208'),
         date=0xCCD5, date_text=b'Dec  3 2014', date_ref=0x800164CC),
    dict(name='1.73', src='DTX9003 v1.73',
         sha='e57bb9517c66e8f37ecb864daca5735bc14e3ef6a2614c94a962dc62809f2e3a',
         lic='8075e4bc145fadd645f7edfe2ec00c0b644b5a6edef3349531d5ff4cc155c3b5',
         idle=0x3AA7, idle_ctx=('fef902f23008b208', 'fef902f23648b208'),
         date=0xD159, date_text=b'Jul 13 2016', date_ref=0x800169B0),
]


def sha(b):
    return hashlib.sha256(b).hexdigest()


def need(cond, msg):
    if not cond:
        raise SystemExit('FAIL: ' + msg)


def marked(cfg, marker=MARKER):
    """Return (original image, license, patched image, allowed changed offsets)."""
    src = Path(cfg['src'])
    orig = (src / 'DTX9003.uc3').read_bytes()
    lic = (src / 'license.key').read_bytes()
    need(sha(orig) == cfg['sha'] and sha(lic) == cfg['lic'], cfg['name'] + ' source pair differs')
    need(struct.unpack_from('>I', orig, 21)[0] == zlib.crc32(orig[WRAPPER:]), 'source CRC32')

    i, d, n = cfg['idle'], cfg['date'], len(cfg['date_text'])
    need(orig[i - 4:i + 4].hex() == cfg['idle_ctx'][0], 'idle instruction context')
    need(orig[d:d + n + 1] == cfg['date_text'] + b'\0', 'date string')
    need(orig[d - 16:d].startswith(b'v%d.%02d  %s\0'), 'Info format string')
    # The date string must have exactly one literal-pool reference: the Info sprintf.
    ptr = struct.pack('>I', d + VA_DELTA)
    refs = [j for j in range(len(orig) - 3) if orig[j:j + 4] == ptr]
    need([r + VA_DELTA for r in refs] == [cfg['date_ref']], 'date string has other users')

    out = bytearray(orig)
    out[i:i + 2] = bytes.fromhex('3648')                      # MOV R8,0 -> MOV R8,100
    need(len(marker) <= n, 'marker longer than the date slot')
    out[d:d + n] = marker.ljust(n, b'\0')                     # same 12-byte slot, NUL padded
    struct.pack_into('>I', out, 21, zlib.crc32(out[WRAPPER:]))

    # Independent post-checks.
    changed = {k for k in range(len(orig)) if orig[k] != out[k]}
    allowed = set(range(21, 25)) | {i, i + 1} | set(range(d, d + n))
    need(changed <= allowed, 'unexpected changed bytes')
    need(out[i - 4:i + 4].hex() == cfg['idle_ctx'][1], 'patched idle context')
    need(out[:21] == orig[:21] and len(out) == len(orig), 'wrapper/size changed')
    need(struct.unpack_from('>I', out, 21)[0] == zlib.crc32(out[WRAPPER:]), 'output CRC32')
    need(out[d - 16:d] == orig[d - 16:d] and out[d + n:d + n + 4] == orig[d + n:d + n + 4],
         'neighbouring strings changed')
    return orig, lic, out, allowed


def write_pair(dest, image, lic):
    dest = Path(dest)
    if dest.exists():
        need(dest.is_dir() and not dest.is_symlink(), str(dest) + ' is not a directory')
        need({p.name for p in dest.iterdir()} <= {'DTX9003.uc3', 'license.key'},
             str(dest) + ' has unexpected entries')
    dest.mkdir(exist_ok=True)
    (dest / 'DTX9003.uc3').write_bytes(bytes(image))
    (dest / 'license.key').write_bytes(lic)


def build(cfg):
    orig, lic, out, _ = marked(cfg)
    dest = Path('update-v{}-no-clock-marked'.format(cfg['name']))
    write_pair(dest, out, lic)
    changed = sum(a != b for a, b in zip(orig, out))
    print('{}: {} sha256={} crc32={:08X} changed={} Info="v{}  {}"'.format(
        cfg['name'], dest, sha(out), zlib.crc32(out[WRAPPER:]), changed,
        cfg['name'], MARKER.decode()))


if __name__ == '__main__':
    for c in BUILDS:
        build(c)
