#!/usr/bin/env python3
"""isoextract.py IMAGE NAME OUT — copy one file of the root directory of an
ISO 9660 volume to OUT. IMAGE is a plain .iso (2048-byte sectors) or a CHD;
a CHD is read through discread ($ROR_DISCREAD, else
build/recomp/tools/discread; recomp/tools/discread.c says how to build it).
NAME is matched without the ";1" version suffix, e.g. SLES_542.18."""
import os, struct, subprocess, sys

def reader(image):
    """read(lsn, size) for the image"""
    f = open(image, 'rb')
    if f.read(8) != b'MComprHD':
        def read(lsn, size):
            f.seek(lsn * 2048); return f.read(size)
        return read
    tool = os.environ.get('ROR_DISCREAD') or os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'build', 'recomp', 'tools', 'discread')
    if not os.path.exists(tool):
        raise SystemExit('isoextract: %s is a CHD and %s is not built (see recomp/tools/discread.c)' % (image, os.path.normpath(tool)))
    def read(lsn, size):
        p = subprocess.run([tool, image, str(lsn), str((size + 2047) // 2048)], stdout=subprocess.PIPE)
        if p.returncode != 0: raise SystemExit('isoextract: cannot read %s' % image)
        return p.stdout[:size]
    return read

def extract(image, name, out):
    read = reader(image)
    pvd = read(16, 2048)
    if pvd[1:6] != b'CD001': raise SystemExit('isoextract: %s is not an ISO 9660 image' % image)
    lba, size = struct.unpack_from('<I', pvd, 156 + 2)[0], struct.unpack_from('<I', pvd, 156 + 10)[0]
    d = read(lba, size); o = 0
    while o < len(d):
        n = d[o]
        if n == 0: o = (o // 2048 + 1) * 2048; continue
        flen = d[o + 32]; fname = d[o + 33:o + 33 + flen].decode('latin1').split(';')[0]
        if fname.upper() == name.upper() and not d[o + 25] & 2:
            flba, fsize = struct.unpack_from('<I', d, o + 2)[0], struct.unpack_from('<I', d, o + 10)[0]
            data = read(flba, fsize)
            if len(data) != fsize: raise SystemExit('isoextract: %s is truncated' % image)
            open(out, 'wb').write(data); return
        o += n
    raise SystemExit('isoextract: %s has no %s in its root directory (not that edition of Rule of Rose?)' % (image, name))

if __name__ == '__main__':
    extract(sys.argv[1], sys.argv[2], sys.argv[3])
