#!/usr/bin/env python3
"""Build the ESP-IDF x509 certificate bundle the firmware verifies HTTPS with.

Input : data/cert/cacert.pem  - Mozilla's CA list (as shipped by curl/certifi)
Output: data/cert/x509_crt_bundle.bin

Format (ESP-IDF esp_crt_bundle; the same in IDF 4.4 and 5.x, i.e. arduino-esp32
2.0.x and 3.x - the latter takes the size too: setCACertBundle(ptr, size)):
  u16be  number of certificates
  per certificate, sorted by subject DER bytes (the reader binary-searches):
    u16be  subject name length
    u16be  public key length
    subject Name (DER)
    SubjectPublicKeyInfo (DER)

Stdlib only (a minimal DER walker instead of the `cryptography` package that
ESP-IDF's gen_crt_bundle.py uses). `--check` exits 1 if the committed .bin is
not what the committed .pem produces - CI runs it.

    python3 scripts/gen_crt_bundle.py            # regenerate
    python3 scripts/gen_crt_bundle.py --check    # verify
"""
import argparse
import base64
import os
import re
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PEM = os.path.join(ROOT, "data", "cert", "cacert.pem")
BIN = os.path.join(ROOT, "data", "cert", "x509_crt_bundle.bin")


def tlv(buf, pos):
    """Return (tag, header_len, value_len) of the DER element at pos."""
    tag = buf[pos]
    first = buf[pos + 1]
    if first < 0x80:
        return tag, 2, first
    n = first & 0x7F
    if n == 0 or n > 4:
        raise ValueError("unsupported DER length")
    return tag, 2 + n, int.from_bytes(buf[pos + 2:pos + 2 + n], "big")


def children(buf, pos):
    """Yield (start, end) of each element inside the constructed element at pos."""
    _, hl, vl = tlv(buf, pos)
    p, end = pos + hl, pos + hl + vl
    while p < end:
        _, h, v = tlv(buf, p)
        yield p, p + h + v
        p += h + v


def subject_and_spki(der):
    cert = list(children(der, 0))
    tbs_start = cert[0][0]
    fields = list(children(der, tbs_start))
    i = 1 if der[fields[0][0]] == 0xA0 else 0  # optional [0] version
    # serial, signature, issuer, validity, subject, spki
    subject = fields[i + 4]
    spki = fields[i + 5]
    return der[subject[0]:subject[1]], der[spki[0]:spki[1]]


def build(pem_text):
    ders = [base64.b64decode("".join(b.split()))
            for b in re.findall(r"-----BEGIN CERTIFICATE-----(.*?)-----END CERTIFICATE-----", pem_text, re.S)]
    entries = {}
    for der in ders:
        name, key = subject_and_spki(der)
        entries.setdefault(name, key)  # first wins on a duplicate subject
    out = bytearray(struct.pack(">H", len(entries)))
    for name in sorted(entries):
        key = entries[name]
        out += struct.pack(">HH", len(name), len(key)) + name + key
    return bytes(out), len(ders), len(entries)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()
    with open(PEM) as f:
        data, n_in, n_out = build(f.read())
    if a.check:
        with open(BIN, "rb") as f:
            same = f.read() == data
        print(f"{'ok' if same else 'STALE'}: {n_out} certificates ({n_in} in PEM), {len(data)} bytes")
        return 0 if same else 1
    with open(BIN, "wb") as f:
        f.write(data)
    print(f"wrote {BIN}: {n_out} certificates ({n_in} in PEM), {len(data)} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
