#!/usr/bin/env python3
"""Writes src/roots.h: the root certificates the console plugin trusts for relays, taken by name from a bundle of
the Mozilla roots in PEM form (curl's cacert.pem, or the ca-bundle.crt that comes with Git).

    python tools/make_roots.py BUNDLE > src/roots.h

The list is short on purpose: each root costs the plugin memory. These are the roots most relays chain to; a
player whose relay needs another one puts it in roots.pem beside the plugin (docs/DESIGN.md).
"""
import base64
import re
import sys

WANTED = [
    "ISRG Root X1",
    "ISRG Root X2",
    "GTS Root R1",
    "GTS Root R4",
    "DigiCert Global Root G2",
    "USERTrust RSA Certification Authority",
    "USERTrust ECC Certification Authority",
    "Amazon Root CA 1",
    "GlobalSign Root CA - R3",
    "Go Daddy Root Certificate Authority - G2",
]


def name_in(der: bytes, name: str) -> bool:
    # A root's subject holds its name as plain text; GlobalSign R3's is in its organisational unit.
    return name.encode() in der


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    text = open(sys.argv[1], encoding="utf-8", errors="replace").read()
    blocks = re.findall(r"-----BEGIN CERTIFICATE-----\s*(.*?)\s*-----END CERTIFICATE-----", text, re.S)
    ders = [base64.b64decode("".join(block.split())) for block in blocks]
    out = ["// The root certificates the plugin trusts for relays (from the Mozilla bundle), as PEM.",
           "// Written by tools/make_roots.py; change the list there.",
           "static const char link_roots[] ="]
    missing = []
    for name in WANTED:
        found = [der for der in ders if name_in(der, name)]
        if not found:
            missing.append(name)
            continue
        encoded = base64.b64encode(found[0]).decode()
        out.append(f"\t// {name}")
        out.append('\t"-----BEGIN CERTIFICATE-----\\n"')
        out += [f'\t"{encoded[i:i + 76]}\\n"' for i in range(0, len(encoded), 76)]
        out.append('\t"-----END CERTIFICATE-----\\n"')
    out[-1] += ";"
    print("\n".join(out))
    for name in missing:
        print(f"not in the bundle: {name}", file=sys.stderr)
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
