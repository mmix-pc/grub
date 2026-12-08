#!/usr/bin/env python3
"""Generate the ML-DSA + EdDSA test vectors in pgp_mldsa*_signatures.h.

Copyright (C) 2026  Free Software Foundation, Inc.

GRUB is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

GRUB is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with GRUB.  If not, see <http://www.gnu.org/licenses/>.

Usage: gen_pgp_mldsa_testdata.py [--algo 30|31] [--rfc-cert FILE]
                                 CERT KEY SIG OUTPUT.h

--algo selects the composite algorithm (RFC 9980): 30 for
ML-DSA-65+Ed25519 (the default), whose vectors go in
pgp_mldsa_signatures.h, or 31 for ML-DSA-87+Ed448, whose vectors go in
pgp_mldsa87_signatures.h.

The valid key and signature come from Sequoia sq 1.5 or later built with
ML-DSA support (sequoia-openpgp 2.x with the OpenSSL 3.5 backend):

  sq key generate --own-key --without-password --profile rfc9580 \\
     --cipher-suite mldsa65-ed25519 --name "GRUB test mldsa65" \\
     --output key.asc --rev-cert key.rev
  sq keyring filter --experimental --to-cert --output cert.asc key.asc
  sq packet dearmor --output cert.pgp cert.asc
  printf 'hi\\n' > hi
  sq sign --signer-file key.asc --binary --signature-file hi.sig hi

using --cipher-suite mldsa87-ed448 for algorithm 31, and then:
gen_pgp_mldsa_testdata.py cert.pgp key.asc hi.sig OUTPUT.h

For algorithm 31, --rfc-cert is the Transferable Public Key of RFC 9980,
Appendix A.4.2, binary or ASCII armored.  The script checks its primary
key fingerprint against the one the RFC publishes, and copies its key
packets into the output, so that GRUB is tested with a key that sq did not
make.  (The detached signature of Appendix A.4.4 is a text signature,
which GRUB does not support.)

CERT and SIG may be binary or ASCII armored.  The output is the complete
contents of the header.  Update the PGP_MLDSA*_SHORT_KEYID definition in
signature_test.c to the value this script prints.

Key files are kept to their bare key packets, copied unchanged from CERT.
The other vectors are built from the sq key and signature, because they are
deliberately invalid and sq refuses to create them.  They need the EdDSA
secret key, read from KEY, which must be unencrypted.  No ML-DSA signing is
needed: a vector that needs an ML-DSA component either reuses the one from
SIG, which then does not match its digest, or is rejected before
verification.

The script checks that SIG's EdDSA component verifies over the digest
computed as RFC 9980, section 5.2.2 describes, using the Python
"cryptography" package.  It also imports helpers from
gen_pgp_v6_testdata.py, in the same directory.
"""

import argparse
import base64
import hashlib
import os
import struct
import sys

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import ed448, ed25519

from gen_pgp_v6_testdata import (DATA, PK_ED25519, PK_RSA, SUBPKT_CREATION_TIME,
                                 SUBPKT_ISSUER_FPR, TAG_PUBLIC_KEY,
                                 TAG_PUBLIC_SUBKEY, TAG_SIGNATURE, fingerprint,
                                 key_body, mpi, packet, parse_packets,
                                 short_keyid, subpacket)

PK_ED448 = 28
TAG_SECRET_KEY = 5
TAG_SECRET_SUBKEY = 7

# Primary key fingerprint of RFC 9980, Appendix A.4.1 and A.4.2.
RFC9980_A4_FINGERPRINT = bytes.fromhex(
    "0d7a8be1410cd68eed4845ab487b4b4cfaecd8ebad1a1166a84230499200ee20")

# Composite algorithms (RFC 9980, section 5.3.1 and tables 6 and 7).
ALGOS = {
    30: {"name": "ML-DSA-65+Ed25519", "eddsa_name": "Ed25519",
         "prefix": "mldsa65_ed25519", "native": PK_ED25519,
         "eddsa": ed25519.Ed25519PrivateKey,
         "eddsa_pub": ed25519.Ed25519PublicKey,
         "eddsa_pub_len": 32, "eddsa_sig_len": 64,
         "mldsa_pub_len": 1952, "mldsa_sig_len": 3309,
         "define": "PGP_MLDSA65_ED25519_SHORT_KEYID"},
    31: {"name": "ML-DSA-87+Ed448", "eddsa_name": "Ed448",
         "prefix": "mldsa87_ed448", "native": PK_ED448,
         "eddsa": ed448.Ed448PrivateKey,
         "eddsa_pub": ed448.Ed448PublicKey,
         "eddsa_pub_len": 57, "eddsa_sig_len": 114,
         "mldsa_pub_len": 2592, "mldsa_sig_len": 4627,
         "define": "PGP_MLDSA87_ED448_SHORT_KEYID"},
}

# OpenPGP hash ID: (hashlib name, v6 salt length).
HASHES = {
    10: ("sha512", 32),
    11: ("sha224", 16),
}


def read_pgp(path):
    """Return the binary OpenPGP data in PATH, removing ASCII armor."""
    with open(path, "rb") as f:
        data = f.read()
    if not data.startswith(b"-----BEGIN PGP"):
        return data
    lines = data.decode("ascii").splitlines()
    start = lines.index("") + 1
    b64 = []
    for line in lines[start:]:
        if line.startswith("=") or line.startswith("-----END"):
            break
        b64.append(line.strip())
    return base64.b64decode("".join(b64))


def raw_packets(buf):
    """Yield (tag, body, raw packet) for a buffer of new-format packets."""
    off = 0
    for tag, body in parse_packets(buf):
        l = buf[off + 1]
        hdr = 2 if l < 192 else 3 if l < 224 else 6
        yield tag, body, buf[off:off + hdr + len(body)]
        off += hdr + len(body)


def key_packets(buf):
    """Yield (body, raw packet) for the public key packets in BUF."""
    for tag, body, raw in raw_packets(buf):
        if tag in (TAG_PUBLIC_KEY, TAG_PUBLIC_SUBKEY):
            yield body, raw


def parse_sig(body):
    """Split a v6 signature packet body into its fields."""
    if body[0] != 6:
        sys.exit("expected a v6 signature")
    off = 4
    (hashed_len,) = struct.unpack(">I", body[off:off + 4])
    hashed = body[off + 4:off + 4 + hashed_len]
    off += 4 + hashed_len
    (unhashed_len,) = struct.unpack(">I", body[off:off + 4])
    off += 4 + unhashed_len
    left16 = body[off:off + 2]
    salt_len = body[off + 2]
    salt = body[off + 3:off + 3 + salt_len]
    material = body[off + 3 + salt_len:]
    return {"type": body[1], "algo": body[2], "hash": body[3],
            "hashed": hashed, "left16": left16, "salt": salt,
            "material": material}


def sig_digest(version, algo, hash_id, hashed, salt):
    """Digest of DATA for a binary-document signature (RFC 9580, 5.2.4)."""
    count = ">H" if version == 4 else ">I"
    head = bytes([version, 0x00, algo, hash_id]) + struct.pack(count, len(hashed)) + hashed
    trailer = bytes([version, 0xFF]) + struct.pack(">I", len(head))
    return head, hashlib.new(HASHES[hash_id][0], salt + DATA + head + trailer).digest()


def make_sig(version, algo, hash_id, kbody, material_fn):
    """Binary-document signature over DATA naming KBODY as issuer.

    MATERIAL_FN is called with the digest and returns the signature material.
    """
    hashed = subpacket(SUBPKT_CREATION_TIME, kbody[1:5])
    hashed += subpacket(SUBPKT_ISSUER_FPR, bytes([kbody[0]]) + fingerprint(kbody))
    salt = os.urandom(HASHES[hash_id][1]) if version == 6 else b""
    head, digest = sig_digest(version, algo, hash_id, hashed, salt)
    count = ">H" if version == 4 else ">I"
    body = head + struct.pack(count, 0) + digest[:2]
    if version == 6:
        body += bytes([len(salt)]) + salt
    return packet(TAG_SIGNATURE, body + material_fn(digest))


def flip(data, offset):
    return data[:offset] + bytes([data[offset] ^ 0x01]) + data[offset + 1:]


COMMENT = {30: """\
/*
 * OpenPGP ML-DSA-65+Ed25519 (RFC 9980) test vectors, generated by
 * gen_pgp_mldsa_testdata.py from a key and signature made by Sequoia sq.
 * Every signature is over "hi\\n".
 *
 *   pgp_mldsa65_ed25519_pub:  the v6 key packets of the sq certificate,
 *                             unchanged: ML-DSA-65+Ed25519 primary key,
 *                             ML-DSA-65+Ed25519 signing subkey (short key
 *                             ID {subkey}), a second ML-DSA-65+Ed25519
 *                             subkey, and an ML-KEM-768+X25519 encryption
 *                             subkey, which GRUB skips.
 *   pgp_mldsa65_ed25519_bad_len_pub:  the signing subkey with one octet
 *                             appended to its key material.
 *   pgp_v4_mldsa65_ed25519_pub:  the signing subkey's key material as a v4
 *                             key, which RFC 9980 does not allow.
 *
 *   hi_mldsa65_ed25519_sig:   the sq signature, by the signing subkey,
 *                             SHA2-512.
 *   hi_mldsa65_ed25519_bad_eddsa_sig:  the sq signature with one bit of the
 *                             Ed25519 component flipped.  Its ML-DSA
 *                             component is still valid.
 *   hi_mldsa65_ed25519_bad_mldsa_sig:  the sq signature with one bit of the
 *                             ML-DSA component flipped.  Its Ed25519
 *                             component is still valid.
 *   hi_mldsa65_ed25519_eddsa_only_sig:  algorithm 30 with only a valid
 *                             Ed25519 component.
 *   hi_mldsa65_ed25519_native_eddsa_sig:  a valid native Ed25519
 *                             (algorithm 27) signature, made with the
 *                             signing subkey's Ed25519 secret key and naming
 *                             that subkey as issuer.
 *   hi_mldsa65_ed25519_sha224_sig:  algorithm 30 using SHA2-224, whose
 *                             digest is too short (RFC 9980, section
 *                             5.3.1).  Valid Ed25519 component.
 *   hi_mldsa65_ed25519_claim_rsa_sig:  claims RSA, issuer the signing
 *                             subkey, placeholder MPI s = 1.
 *   hi_pgp_v4_mldsa65_ed25519_sig:  v4 algorithm 30 signature, issuer
 *                             pgp_v4_mldsa65_ed25519_pub.  Valid Ed25519
 *                             component.
 */
""", 31: """\
/*
 * OpenPGP ML-DSA-87+Ed448 (RFC 9980) test vectors, generated by
 * gen_pgp_mldsa_testdata.py from a key and signature made by Sequoia sq,
 * and the sample key of RFC 9980, Appendix A.4.  Every signature is over
 * "hi\\n".  The checks shared with ML-DSA-65+Ed25519 are tested with
 * pgp_mldsa_signatures.h; these vectors cover what depends on the
 * algorithm.
 *
 *   pgp_mldsa87_ed448_pub:    the ML-DSA-87+Ed448 signing subkey packet of
 *                             the sq certificate (short key ID {subkey}),
 *                             unchanged.
 *   pgp_v4_mldsa87_ed448_pub:  its key material as a v4 key, which
 *                             RFC 9980 does not allow.
 *   pgp_mldsa87_ed448_rfc9980_pub:  the key packets of RFC 9980,
 *                             Appendix A.4.2, unchanged: ML-DSA-87+Ed448
 *                             primary key, whose fingerprint the RFC gives,
 *                             and an ML-KEM-1024+X448 encryption subkey,
 *                             which GRUB skips.
 *
 *   hi_mldsa87_ed448_sig:     the sq signature, by the signing subkey,
 *                             SHA2-512.
 *   hi_mldsa87_ed448_bad_eddsa_sig:  the sq signature with one bit of the
 *                             Ed448 component flipped.  Its ML-DSA
 *                             component is still valid.
 *   hi_mldsa87_ed448_bad_mldsa_sig:  the sq signature with one bit of the
 *                             ML-DSA component flipped.  Its Ed448
 *                             component is still valid.
 *   hi_mldsa87_ed448_native_eddsa_sig:  a valid native Ed448
 *                             (algorithm 28) signature, made with the
 *                             signing subkey's Ed448 secret key and naming
 *                             that subkey as issuer.
 */
"""}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--algo", type=int, choices=sorted(ALGOS), default=30,
                        help="composite algorithm ID (default 30)")
    parser.add_argument("--rfc-cert", metavar="FILE",
                        help="RFC 9980 Appendix A.4.2 key, for algorithm 31")
    parser.add_argument("cert", help="sq certificate")
    parser.add_argument("key", help="sq secret key, unencrypted")
    parser.add_argument("sig", help="sq signature over \"hi\\n\"")
    parser.add_argument("output", help="header file to write")
    args = parser.parse_args()

    a = ALGOS[args.algo]
    algo = args.algo
    prefix = a["prefix"]
    eddsa_sig_len = a["eddsa_sig_len"]
    eddsa_pub_len = a["eddsa_pub_len"]
    composite_pub_len = eddsa_pub_len + a["mldsa_pub_len"]
    composite_sig_len = eddsa_sig_len + a["mldsa_sig_len"]
    if algo == 31 and args.rfc_cert is None:
        sys.exit("--rfc-cert is needed for algorithm 31")

    cert = read_pgp(args.cert)
    sq_sig_raw = read_pgp(args.sig)
    sigs = list(parse_packets(sq_sig_raw))
    if len(sigs) != 1 or sigs[0][0] != TAG_SIGNATURE:
        sys.exit("SIG must hold exactly one signature packet")
    sig = parse_sig(sigs[0][1])
    if (sig["type"], sig["algo"], sig["hash"]) != (0, algo, 10):
        sys.exit("SIG must be a binary %s SHA2-512 signature" % a["name"])
    if len(sig["material"]) != composite_sig_len:
        sys.exit("unexpected signature material length")

    # The issuer: the Issuer Fingerprint subpacket in the hashed area.
    issuer = None
    off, hashed = 0, sig["hashed"]
    while off < len(hashed):
        ln = hashed[off]
        if ln >= 192:
            sys.exit("long subpackets are not supported")
        if hashed[off + 1] & 0x7F == SUBPKT_ISSUER_FPR:
            issuer = hashed[off + 3:off + 1 + ln]
        off += 1 + ln

    all_key_packets = []
    signer = signer_raw = None
    for body, raw in key_packets(cert):
        all_key_packets.append(raw)
        if fingerprint(body) == issuer:
            signer, signer_raw = body, raw
    if signer is None or signer[5] != algo:
        sys.exit("the signing key is not a %s key in CERT" % a["name"])
    material = signer[10:]
    if len(material) != composite_pub_len:
        sys.exit("unexpected key material length")

    # Check the EdDSA component of the sq signature (RFC 9980, 5.2.2).
    _, digest = sig_digest(6, sig["algo"], sig["hash"], sig["hashed"], sig["salt"])
    if digest[:2] != sig["left16"]:
        sys.exit("digest mismatch: hashing does not match sq")
    ed_pub = a["eddsa_pub"].from_public_bytes(material[:eddsa_pub_len])
    ed_pub.verify(sig["material"][:eddsa_sig_len], digest)
    print("sq signature: %s component verifies over the digest" % a["eddsa_name"],
          file=sys.stderr)

    # The signing subkey's EdDSA secret: v6, unencrypted (S2K usage 0),
    # secret material is the EdDSA secret then the ML-DSA seed.
    ed_priv = None
    for tag, body in parse_packets(read_pgp(args.key)):
        if tag not in (TAG_SECRET_KEY, TAG_SECRET_SUBKEY):
            continue
        pub_end = 10 + struct.unpack(">I", body[6:10])[0]
        if fingerprint(body[:pub_end]) != issuer:
            continue
        if body[pub_end] != 0:
            sys.exit("KEY must be unencrypted")
        ed_priv = a["eddsa"].from_private_bytes(
            body[pub_end + 1:pub_end + 1 + eddsa_pub_len])
    if ed_priv is None:
        sys.exit("signing key not found in KEY")
    if ed_priv.public_key().public_bytes(
            serialization.Encoding.Raw,
            serialization.PublicFormat.Raw) != material[:eddsa_pub_len]:
        sys.exit("%s secret key does not match the certificate" % a["eddsa_name"])

    sq_material = sig["material"]
    sq_mldsa = sq_material[eddsa_sig_len:]

    def eddsa_plus_sq_mldsa(d):
        return ed_priv.sign(d) + sq_mldsa

    def bad_sig(new_material):
        return packet(TAG_SIGNATURE, sigs[0][1][:-composite_sig_len] + new_material)

    ctime = struct.unpack(">I", signer[1:5])[0]
    v4_key = key_body(4, algo, material, ctime)

    if algo == 30:
        bad_len = key_body(6, algo, material + b"\0", ctime)
        vectors = [
            ("pgp_mldsa65_ed25519_pub", b"".join(all_key_packets)),
            ("pgp_mldsa65_ed25519_bad_len_pub", packet(TAG_PUBLIC_SUBKEY, bad_len)),
            ("pgp_v4_mldsa65_ed25519_pub", packet(TAG_PUBLIC_KEY, v4_key)),
            ("hi_mldsa65_ed25519_sig", sq_sig_raw),
            ("hi_mldsa65_ed25519_bad_eddsa_sig", bad_sig(flip(sq_material, 0))),
            ("hi_mldsa65_ed25519_bad_mldsa_sig",
             bad_sig(flip(sq_material, eddsa_sig_len + 1000))),
            ("hi_mldsa65_ed25519_eddsa_only_sig",
             make_sig(6, algo, 10, signer, ed_priv.sign)),
            ("hi_mldsa65_ed25519_native_eddsa_sig",
             make_sig(6, a["native"], 10, signer, ed_priv.sign)),
            ("hi_mldsa65_ed25519_sha224_sig",
             make_sig(6, algo, 11, signer, eddsa_plus_sq_mldsa)),
            ("hi_mldsa65_ed25519_claim_rsa_sig",
             make_sig(6, PK_RSA, 10, signer, lambda d: mpi(1))),
            ("hi_pgp_v4_mldsa65_ed25519_sig",
             make_sig(4, algo, 10, v4_key, eddsa_plus_sq_mldsa)),
        ]
    else:
        rfc_keys = list(key_packets(read_pgp(args.rfc_cert)))
        if not rfc_keys or fingerprint(rfc_keys[0][0]) != RFC9980_A4_FINGERPRINT:
            sys.exit("--rfc-cert is not the RFC 9980, Appendix A.4.2 key")
        print("RFC 9980 A.4.2 primary key fingerprint matches", file=sys.stderr)
        vectors = [
            ("pgp_%s_pub" % prefix, signer_raw),
            ("pgp_v4_%s_pub" % prefix, packet(TAG_PUBLIC_KEY, v4_key)),
            ("pgp_%s_rfc9980_pub" % prefix, b"".join(raw for _, raw in rfc_keys)),
            ("hi_%s_sig" % prefix, sq_sig_raw),
            ("hi_%s_bad_eddsa_sig" % prefix, bad_sig(flip(sq_material, 0))),
            ("hi_%s_bad_mldsa_sig" % prefix,
             bad_sig(flip(sq_material, eddsa_sig_len + 1000))),
            ("hi_%s_native_eddsa_sig" % prefix,
             make_sig(6, a["native"], 10, signer, ed_priv.sign)),
        ]

    subkey = short_keyid(signer)
    with open(args.output, "w", encoding="ascii") as out:
        out.write(COMMENT[algo].format(subkey=subkey))
        for name, data in vectors:
            out.write("\nstatic unsigned char %s[] = {\n" % name)
            for i in range(0, len(data), 16):
                out.write(" ".join("0x%02x," % b for b in data[i:i + 16]) + "\n")
            out.write("};\n")

    print("Definition for signature_test.c:")
    print('#define %s\t"%s"' % (a["define"], subkey))


if __name__ == "__main__":
    main()
