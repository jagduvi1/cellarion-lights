# SPDX-License-Identifier: AGPL-3.0-or-later
"""Build the root certificate bundle the firmware checks https servers against.

    python tools/gen_crt_bundle.py [data/cert/cacert.pem] [data/cert/x509_crt_bundle.bin]

Input: Mozilla's list of trusted root certificates as PEM (the file curl
publishes at https://curl.se/ca/cacert.pem). Output: the binary format that
the ESP32 Arduino core's WiFiClientSecure reads (setCACertBundle):

    2 bytes   number of certificates, big-endian
    for each certificate, sorted by its subject (DER, byte by byte):
      2 bytes   length of the subject (DER)
      2 bytes   length of the public key (DER, SubjectPublicKeyInfo)
      subject, then public key

The verifier finds the root by binary search on the subject, so the sort
order is part of the format. Only the public key of each root is kept,
which is all the verifier needs; the bundle is about a third of the PEM.

Needs the Python package `cryptography`.
"""
import struct
import sys

from cryptography import x509
from cryptography.hazmat.primitives import serialization


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else 'data/cert/cacert.pem'
    dst = sys.argv[2] if len(sys.argv) > 2 else 'data/cert/x509_crt_bundle.bin'
    certs = x509.load_pem_x509_certificates(open(src, 'rb').read())

    entries = {}
    for cert in certs:
        subject = cert.subject.public_bytes()
        key = cert.public_key().public_bytes(
            serialization.Encoding.DER, serialization.PublicFormat.SubjectPublicKeyInfo)
        if len(subject) > 0xFFFF or len(key) > 0xFFFF:
            continue
        # Two roots with the same subject (a re-issued root) cannot both be
        # found by the binary search: keep the first, as the list orders them.
        entries.setdefault(subject, key)

    out = bytearray(struct.pack('>H', len(entries)))
    for subject in sorted(entries):
        key = entries[subject]
        out += struct.pack('>HH', len(subject), len(key)) + subject + key
    open(dst, 'wb').write(out)
    print(f'{len(entries)} roots from {len(certs)} certificates, {len(out)} bytes -> {dst}')


if __name__ == '__main__':
    main()
