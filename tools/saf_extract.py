"""Extract a .saf archive: 'FFAS' u32 ver, u32 blobsize, blob, index.
Index: u32 ?, u32 ?, u32 count, then per entry u32 off, u32 size, 16b md5, u16 namelen, name\0.
Offsets are relative to the start of the file."""
import hashlib, struct, sys
from pathlib import Path

def main(src, dst):
    d = Path(src).read_bytes()
    assert d[:4] == b'FFAS'
    blob = struct.unpack_from('<I', d, 8)[0]
    o = 12 + blob
    _, _, count = struct.unpack_from('<III', d, o); o += 12
    out = Path(dst); bad = 0
    for _ in range(count):
        off, size = struct.unpack_from('<II', d, o); md5 = d[o+8:o+24]
        n = struct.unpack_from('<H', d, o+24)[0]
        name = d[o+26:o+26+n].rstrip(b'\0').decode(); o += 26 + n
        data = d[off:off+size]
        bad += hashlib.md5(data).digest() != md5
        p = out / name; p.parent.mkdir(parents=True, exist_ok=True); p.write_bytes(data)
    print(f'{count} files, {bad} md5 mismatches, index end {o}/{len(d)}')

main(*sys.argv[1:3])
