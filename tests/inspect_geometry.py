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
    cp=max([first,first+512],key=lambda x: qword(block(x),0))
    c=block(cp)
    end=block(cp+word(c,136)-1)
    assert qword(c,0)==qword(end,0)
    for p in (c,end):
        assert word(p,164)==4092
        assert (zlib.crc32(p[:4092],0xf2f52010^0xffffffff)^0xffffffff)==word(p,4092)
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
