#!/usr/bin/env python3
"""Inspect the published checkpoint of the independent f2fs-tools fixtures."""
import struct
import sys
import zlib

with open(sys.argv[1],"rb") as fp:
    def block(i):
        fp.seek(4096*i)
        p=fp.read(4096)
        assert len(p)==4096
        return p
    def word(p,i):return struct.unpack_from('<I',p,i)[0]
    def qword(p,i):return struct.unpack_from('<Q',p,i)[0]
    s=block(0)[1024:]
    assert s==block(1)[1024:]
    total=word(s,68)
    first=word(s,76)
    def valid(page):
        if word(page, 164) != 4092:
            return False
        crc = zlib.crc32(page[:4092], 0xf2f52010 ^ 0xffffffff)
        return (crc ^ 0xffffffff) == word(page, 4092)

    packs = []
    for start in (first, first + 512):
        head = block(start)
        length = word(head, 136)
        tail = block(start + length - 1) if 3 <= length <= 512 else None
        ok = valid(head) and tail is not None and valid(tail) and head[:8] == tail[:8]
        print("Pack", start, "version", qword(head, 0), "valid", ok)
        if ok:
            packs.append((start, head))
    if not packs:
        raise ValueError("no CRC-verified checkpoint pair")
    cp, c = packs[0]
    if len(packs) == 2:
        delta = (qword(packs[1][1], 0) - qword(c, 0)) % (1 << 64)
        if 0 < delta < (1 << 63):
            cp, c = packs[1]
        elif not delta:
            print("Equal checkpoint versions, identical bodies", c == packs[1][1])
    print("Selected", cp)
    print("Geometry",struct.unpack_from("<IHH7IQ18I",s),word(s,2180))
    print("Commit",struct.unpack_from("<QQQIII8I8H8I8H9IQ16B",c))
    print("Journal",block(cp+word(c,140))[:43].hex())
    print("SIT",block(word(s,80))[:12].hex())
    print("NAT",block(word(s,84))[:54].hex())
    for k in range(3):
        seg=word(c,36+4*k)
        assert seg<total
        p=block(word(s,92)+seg*512)
        print("Node",k,seg,p[:100].hex(),p[356:380].hex(),p[4072:].hex())
    d=block(word(s,92)+word(c,84)*512)
    print("Root directory",d[27:97].hex())
