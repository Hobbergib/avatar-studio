#!/usr/bin/env python3
"""Packs the certificates of the authorities that vouch for web servers.

    python3 tools/make_roots.py cacert.pem assets/roots.bin

cacert.pem is Mozilla's list, as published in the Python package certifi
(version 2026.11.20 was used; MPL 2.0).
Out: for every certificate its length as a 32-bit number and its DER bytes.
"""
import base64
import re
import struct
import sys

if len(sys.argv) != 3:
    sys.exit(__doc__)
pem = open(sys.argv[1]).read()
found = re.findall(r"-----BEGIN CERTIFICATE-----(.+?)-----END CERTIFICATE-----", pem, re.S)
with open(sys.argv[2], "wb") as out:
    for text in found:
        der = base64.b64decode(text)
        out.write(struct.pack("<I", len(der)) + der)
print(f"{len(found)} certificates")
