#!/usr/bin/env python3
"""Describe the actual native package for the GamePad's HTTPS updater."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import zlib


def describe(path):
    data=Path(path).read_bytes()
    if len(data)<236:
        raise ValueError('truncated GamePad package')
    magic,header,offset,size,crc=struct.unpack_from('<5I',data)
    version=data[96:112].split(b'\0',1)[0].decode('ascii')
    if (magic!=0x30505557 or not 216<=header<=offset<=len(data) or not size or
        size>len(data)-offset or len(data)>2*1024*1024 or
        data[32:64].split(b'\0',1)[0]!=b'Dualscreen' or
        not struct.unpack_from('<I',data,212)[0]&1 or
        not re.fullmatch(r'\d{1,4}\.\d{1,4}\.\d{1,4}',version) or
        zlib.crc32(data[offset:offset+size])!=crc):
        raise ValueError('invalid Dualscreen GamePad package')
    return {'version':version,'size':len(data),'sha256':hashlib.sha256(data).hexdigest()}


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package')
    parser.add_argument('--output',required=True)
    args=parser.parse_args()
    Path(args.output).write_text(json.dumps(describe(args.package),sort_keys=True)+'\n')
