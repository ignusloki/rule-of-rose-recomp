#!/usr/bin/env python3
"""mkchd.py ISO OUT [--layout dvd|hd|cd|cdraw] [--codec none|zlib|lzma|cdzl]

Writes a CHD (version 5) of an .iso, for testing the CHD reader
(recomp/rt/chd.c) where MAME's chdman is not at hand. The layouts are those
chdman produces:

  dvd    2048-byte units, 4096-byte hunks (chdman createdvd)
  hd     512-byte units, 4096-byte hunks (chdman createhd on an .iso)
  cd     2448-byte frames, cooked MODE1 sectors (chdman createcd on an .iso)
  cdraw  2448-byte frames, raw MODE1 sectors with their 16-byte header

and the codecs: none (an uncompressed CHD), zlib or lzma (dvd, hd), cdzl
(cd, cdraw). The file's SHA-1 fields are left zero; readers do not need
them, chdman verify would complain."""
import argparse, lzma, struct, sys, zlib

CD_FRAME, CD_DATA, CD_SUB = 2448, 2352, 96


def crc16(data):
    crc = 0xffff
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021 if crc & 0x8000 else crc << 1) & 0xffff
    return crc


try:                                    # the same CRC, much faster
    import binascii
    if binascii.crc_hqx(b'123456789', 0xffff) == crc16(b'123456789'):
        crc16 = lambda data: binascii.crc_hqx(data, 0xffff)
except ImportError:
    pass


class Bits:
    def __init__(self):
        self.acc, self.n, self.out = 0, 0, bytearray()

    def put(self, value, bits):
        self.acc = (self.acc << bits) | (value & ((1 << bits) - 1)); self.n += bits
        while self.n >= 8:
            self.n -= 8; self.out.append((self.acc >> self.n) & 0xff)
        self.acc &= (1 << self.n) - 1

    def done(self):
        if self.n: self.put(0, 8 - self.n)
        return bytes(self.out)


def deflate(data):
    c = zlib.compressobj(9, zlib.DEFLATED, -15)
    return c.compress(data) + c.flush()


def lzma_raw(data, hunk):
    # what the reader assumes: lc 3, lp 0, pb 2, a dictionary no smaller than the hunk
    f = [{'id': lzma.FILTER_LZMA1, 'lc': 3, 'lp': 0, 'pb': 2, 'dict_size': max(hunk, 4096)}]
    return lzma.compress(data, format=lzma.FORMAT_RAW, filters=f)


def frames(iso, layout, sectors):
    """the logical data of the CHD, hunk by hunk"""
    if layout in ('dvd', 'hd'):
        while True:
            h = iso.read(4096)
            if not h: return
            yield h.ljust(4096, b'\0')
    else:
        lsn = 0
        while lsn < sectors:
            hunk = bytearray()
            for _ in range(8):
                data = iso.read(2048).ljust(2048, b'\0') if lsn < sectors else bytes(2048)
                if layout == 'cd':
                    f = data + bytes(CD_DATA - 2048)
                else:
                    m, s, fr = (lsn + 150) // 4500, (lsn + 150) // 75 % 60, (lsn + 150) % 75
                    bcd = lambda v: (v // 10 % 10) << 4 | v % 10      # a DVD-sized image runs past 99 minutes; the reader does not look
                    f = b'\0' + b'\xff' * 10 + b'\0' + bytes([bcd(m), bcd(s), bcd(fr), 1]) + data + bytes(288)
                hunk += f + bytes(CD_SUB)
                lsn += 1
            yield bytes(hunk)


def pack_cd(hunk, codec):
    """a CD hunk as the cdzl codec stores it: no ECC flags, the 2352-byte parts, then the subcode"""
    n = len(hunk) // CD_FRAME
    base = b''.join(hunk[i * CD_FRAME:i * CD_FRAME + CD_DATA] for i in range(n))
    sub = b''.join(hunk[i * CD_FRAME + CD_DATA:(i + 1) * CD_FRAME] for i in range(n))
    cb = deflate(base)
    return bytes((n + 7) // 8) + struct.pack('>H', len(cb)) + cb + deflate(sub)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('iso'); ap.add_argument('out')
    ap.add_argument('--layout', default='dvd', choices=['dvd', 'hd', 'cd', 'cdraw'])
    ap.add_argument('--codec', default='zlib', choices=['none', 'zlib', 'lzma', 'cdzl'])
    a = ap.parse_args()
    cd = a.layout in ('cd', 'cdraw')
    if (a.codec == 'cdzl') != cd and a.codec != 'none':
        sys.exit('mkchd: cdzl goes with the cd layouts, zlib and lzma with dvd and hd')
    unit = {'dvd': 2048, 'hd': 512, 'cd': CD_FRAME, 'cdraw': CD_FRAME}[a.layout]
    hunk_bytes = 8 * CD_FRAME if cd else 4096
    tag = {'none': 0, 'zlib': 0x7a6c6962, 'lzma': 0x6c7a6d61, 'cdzl': 0x63647a6c}[a.codec]

    with open(a.iso, 'rb') as iso, open(a.out, 'wb') as out:
        iso.seek(0, 2); size = iso.tell(); iso.seek(0)
        sectors = (size + 2047) // 2048
        logical = (sectors + 7) // 8 * 8 * CD_FRAME if cd else (size + 4095) // 4096 * 4096
        out.write(bytes(124))
        entries, pos = [], 124
        for h in frames(iso, a.layout, sectors):
            comp = None
            if a.codec == 'zlib': comp = deflate(h)
            elif a.codec == 'lzma': comp = lzma_raw(h, hunk_bytes)
            elif a.codec == 'cdzl': comp = pack_cd(h, a.codec)
            if comp is not None and len(comp) < len(h):
                entries.append((0, len(comp), pos, crc16(h))); out.write(comp); pos += len(comp)
            else:
                if a.codec == 'none' and pos % hunk_bytes:             # an uncompressed map counts in hunks
                    pad = hunk_bytes - pos % hunk_bytes; out.write(bytes(pad)); pos += pad
                entries.append((4, len(h), pos, crc16(h))); out.write(h); pos += len(h)
        map_off = pos
        if a.codec == 'none':
            out.write(b''.join(struct.pack('>I', e[2] // hunk_bytes) for e in entries))
        else:
            raw = b''.join(bytes([c]) + l.to_bytes(3, 'big') + o.to_bytes(6, 'big') + struct.pack('>H', crc)
                           for c, l, o, crc in entries)
            b = Bits()
            for _ in range(16): b.put(4, 4)                             # the tree: sixteen codes of four bits
            for c, _, _, _ in entries: b.put(c, 4)
            for c, l, _, crc in entries:
                if c == 0: b.put(l, 24)
                b.put(crc, 16)
            body = b.done()
            out.write(struct.pack('>I', len(body)) + (124).to_bytes(6, 'big') + struct.pack('>HBBBB', crc16(raw), 24, 0, 0, 0) + body)
        meta_off = out.tell()
        if cd:
            text = ('TRACK:1 TYPE:%s SUBTYPE:NONE FRAMES:%d PREGAP:0 PGTYPE:MODE1 PGSUB:NONE POSTGAP:0'
                    % ('MODE1' if a.layout == 'cd' else 'MODE1_RAW', sectors)).encode() + b'\0'
            mtag = b'CHT2'
        elif a.layout == 'dvd':
            text, mtag = b'\0', b'DVD '
        else:
            text, mtag = ('CYLS:%d,HEADS:16,SECS:63,BPS:512' % (logical // (16 * 63 * 512) + 1)).encode() + b'\0', b'GDDD'
        out.write(mtag + b'\x01' + len(text).to_bytes(3, 'big') + bytes(8) + text)
        out.seek(0)
        out.write(b'MComprHD' + struct.pack('>II4IQQQII', 124, 5, tag, 0, 0, 0, logical, map_off, meta_off, hunk_bytes, unit))
    print('mkchd: %s: %s, %s, %d hunks' % (a.out, a.layout, a.codec, len(entries)), file=sys.stderr)


if __name__ == '__main__':
    main()
