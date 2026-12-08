#!/usr/bin/env python3
"""Generate the OpenPGP v6 test vectors in grub-core/tests/signatures.h.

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

Usage: gen_pgp_v6_testdata.py [--rfc9580 rfc9580.txt] OUTPUT.h

The script builds the keys and signatures directly because most of the
vectors are deliberately invalid (mismatched versions or algorithms, a bad
key material length, MD5), and OpenPGP tools refuse to create those.  It
needs the Python "cryptography" package.

The output is the complete v6 block for the end of signatures.h: a comment
describing each vector, then the arrays.  To regenerate, replace everything
from the "OpenPGP v6 (RFC 9580) test vectors" comment to the end of
signatures.h with OUTPUT.h, and update the PGP_V4_* and PGP_V6_* definitions
in signature_test.c to the values this script prints.  Keys are random, so
every run produces different vectors.

With --rfc9580, the v6 fingerprint code is first checked against the sample
certificate in RFC 9580, Appendix A.3, using the plain text RFC from
https://www.rfc-editor.org/rfc/rfc9580.txt.

Key files hold bare key packets without binding signatures, which GRUB does
not check.  Every signature is over "hi\\n", as in signature_test.c.
"""

import argparse
import base64
import hashlib
import os
import re
import struct
import sys
import time

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import dsa, ed25519, padding, rsa, utils

DATA = b"hi\n"

# Public-key algorithms (RFC 9580, section 9.1).
PK_RSA = 1
PK_RSA_SIGN = 3
PK_DSA = 17
PK_ED25519 = 27

# OpenPGP hash ID: (hashlib name, cryptography hash, v6 salt length).
HASHES = {
    1: ("md5", hashes.MD5(), 0),
    8: ("sha256", hashes.SHA256(), 16),
    10: ("sha512", hashes.SHA512(), 32),
    12: ("sha3_256", hashes.SHA3_256(), 16),
}

# Packet tags.
TAG_SIGNATURE = 2
TAG_PUBLIC_KEY = 6
TAG_USER_ID = 13
TAG_PUBLIC_SUBKEY = 14

# Signature subpacket types.
SUBPKT_CREATION_TIME = 2
SUBPKT_ISSUER = 16
SUBPKT_ISSUER_FPR = 33


def mpi(n):
    return struct.pack(">H", n.bit_length()) + n.to_bytes((n.bit_length() + 7) // 8, "big")


def new_len(n):
    if n < 192:
        return bytes([n])
    if n < 8384:
        n -= 192
        return bytes([(n >> 8) + 192, n & 0xFF])
    return b"\xff" + struct.pack(">I", n)


def packet(tag, body):
    return bytes([0xC0 | tag]) + new_len(len(body)) + body


def parse_packets(buf):
    """Yield (tag, body) for a buffer of new-format packets."""
    off = 0
    while off < len(buf):
        ctb = buf[off]
        if ctb & 0xC0 != 0xC0:
            raise ValueError("expected a new-format packet header")
        l = buf[off + 1]
        if l < 192:
            hdr, ln = 2, l
        elif l < 224:
            hdr, ln = 3, ((l - 192) << 8) + buf[off + 2] + 192
        elif l == 255:
            hdr, ln = 6, struct.unpack(">I", buf[off + 2:off + 6])[0]
        else:
            raise ValueError("partial body lengths are not supported")
        yield ctb & 0x3F, buf[off + hdr:off + hdr + ln]
        off += hdr + ln


def subpacket(typ, body):
    return new_len(len(body) + 1) + bytes([typ]) + body


def fingerprint(body):
    if body[0] == 6:
        return hashlib.sha256(b"\x9b" + struct.pack(">I", len(body)) + body).digest()
    return hashlib.sha1(b"\x99" + struct.pack(">H", len(body)) + body).digest()


def keyid(body):
    fpr = fingerprint(body)
    return fpr[:8] if body[0] == 6 else fpr[12:]


def short_keyid(body):
    """The 8 hex digit short key ID distrust accepts.

    It is the end of a v4 fingerprint and the start of a v6 one, like the
    64-bit key ID.
    """
    return keyid(body)[4:].hex() if body[0] == 4 else keyid(body)[:4].hex()


def fingerprint_groups(body):
    """The fingerprint as list_trusted prints it: groups of 4 hex digits."""
    fpr = fingerprint(body).hex()
    return [fpr[i:i + 4] for i in range(0, len(fpr), 4)]


def short_keyid_collision(material, ctime):
    """Two v4 RSA key bodies whose short key IDs are the same.

    The keys share MATERIAL and differ in creation time, going back from
    CTIME, which is how such collisions are forged.  About 2^16 tries are
    needed.
    """
    seen = {}
    t = ctime
    while True:
        body = key_body(4, PK_RSA, material, t)
        sid = short_keyid(body)
        if sid in seen:
            return key_body(4, PK_RSA, material, seen[sid]), body
        seen[sid] = t
        t -= 1


def check_rfc9580(path):
    """Check fingerprint() against RFC 9580, Appendix A.3."""
    with open(path, encoding="utf-8") as f:
        text = f.read()
    # The heading also appears, indented, in the table of contents.
    sec = text[text.index("\nA.3.  Sample Version 6 Certificate"):]
    begin = sec.index("-----BEGIN PGP PUBLIC KEY BLOCK-----")
    end = sec.index("-----END PGP PUBLIC KEY BLOCK-----")
    want = re.findall(r"^\s+([0-9A-F]{64})\s*$", sec[:begin], re.M)
    b64 = "".join(line.strip() for line in sec[begin:end].splitlines()[1:])
    got = [fingerprint(body).hex().upper()
           for tag, body in parse_packets(base64.b64decode(b64))
           if tag in (TAG_PUBLIC_KEY, TAG_PUBLIC_SUBKEY)]
    if len(want) != 2 or got != want:
        sys.exit("RFC 9580 A.3 fingerprint check failed: got %s, want %s" % (got, want))
    print("RFC 9580 A.3 fingerprints match", file=sys.stderr)


def key_body(version, algo, material, ctime, material_len_delta=0):
    body = bytes([version]) + struct.pack(">I", ctime) + bytes([algo])
    if version == 6:
        body += struct.pack(">I", len(material) + material_len_delta)
    return body + material


def rsa_material(key):
    pub = key.public_key().public_numbers()
    return mpi(pub.n) + mpi(pub.e)


def dsa_material(key):
    pub = key.public_key().public_numbers()
    params = pub.parameter_numbers
    return mpi(params.p) + mpi(params.q) + mpi(params.g) + mpi(pub.y)


def make_sig(version, key, kbody, hash_id, ctime, issuer="fpr", claim_algo=None):
    """Binary-document signature over DATA by KEY, whose packet body is KBODY.

    CLAIM_ALGO puts a different public-key algorithm in the signature.  If
    KEY cannot sign with it, the signature material is placeholder MPIs of
    the claimed algorithm's shape (value 1), as an attacker would supply.
    """
    hname, chash, salt_len = HASHES[hash_id]
    key_algo = kbody[5]
    algo = key_algo if claim_algo is None else claim_algo

    hashed = subpacket(SUBPKT_CREATION_TIME, struct.pack(">I", ctime))
    if issuer == "fpr":
        hashed += subpacket(SUBPKT_ISSUER_FPR, bytes([kbody[0]]) + fingerprint(kbody))
    else:
        hashed += subpacket(SUBPKT_ISSUER, keyid(kbody))

    count = ">H" if version == 4 else ">I"
    head = bytes([version, 0x00, algo, hash_id]) + struct.pack(count, len(hashed)) + hashed
    trailer = bytes([version, 0xFF]) + struct.pack(">I", len(head))
    salt = os.urandom(salt_len) if version == 6 else b""
    digest = hashlib.new(hname, salt + DATA + head + trailer).digest()

    rsa_algos = (PK_RSA, PK_RSA_SIGN)
    if algo == PK_DSA and key_algo != PK_DSA:
        material = mpi(1) + mpi(1)
    elif algo in rsa_algos and key_algo not in rsa_algos:
        material = mpi(1)
    elif algo == PK_DSA:
        r, s = utils.decode_dss_signature(key.sign(digest, utils.Prehashed(chash)))
        material = mpi(r) + mpi(s)
    else:
        s = key.sign(digest, padding.PKCS1v15(), utils.Prehashed(chash))
        material = mpi(int.from_bytes(s, "big"))

    body = head + struct.pack(count, 0) + digest[:2]
    if version == 6:
        body += bytes([len(salt)]) + salt
    return packet(TAG_SIGNATURE, body + material)


COMMENT = """\
/*
 * OpenPGP v6 (RFC 9580) test vectors, generated by gen_pgp_v6_testdata.py.
 * Every signature is over "hi\\n".  The key files hold bare key packets
 * without binding signatures, which GRUB does not check.
 *
 *   pgp_v6_rsa_pub:          v6 RSA-3072 primary key (short key ID
 *                            {rsa_primary}), user ID, v6 RSA-3072 subkey
 *                            (short key ID {rsa_subkey}).
 *   pgp_v6_ed25519_rsa_pub:  v6 Ed25519 primary key (unsupported by GRUB, so
 *                            skipped), user ID, the same v6 RSA subkey.
 *   pgp_v6_bad_len_pub:      v6 RSA key whose key material length is one too
 *                            large.
 *   pgp_v4_rsa_pub:          bare v4 RSA-2048 key.
 *   pgp_v4_dsa_pub:          bare v4 DSA-3072 key.
 *   pgp_v6_dsa_pub:          the same DSA key as a v6 key (short key ID
 *                            {dsa}), which RFC 9580 does not allow.
 *   pgp_v6_dsa_rsa_pub:      that v6 DSA key as primary key, user ID, the
 *                            v6 RSA subkey.
 *   pgp_v4_collide_a_pub,
 *   pgp_v4_collide_b_pub:    bare v4 RSA keys with the key material of
 *                            pgp_v4_rsa_pub and different creation times,
 *                            chosen so that their short key IDs are both
 *                            {collide}.
 *
 *   hi_pgp_v6_primary_sha256_sig:   v6, primary key, SHA2-256, Issuer
 *                                   Fingerprint subpacket.
 *   hi_pgp_v6_primary_keyid_sig:    v6, primary key, SHA2-256, Issuer Key ID
 *                                   subpacket only.
 *   hi_pgp_v6_subkey_sha512_sig:    v6, subkey, SHA2-512.
 *   hi_pgp_v6_subkey_sha3_256_sig:  v6, subkey, SHA3-256.
 *   hi_pgp_v4_rsa_sig:              v4, pgp_v4_rsa_pub.
 *   hi_pgp_v6_sig_v4_key_sig:       v6 signature made with the v4 RSA key.
 *   hi_pgp_v4_sig_v6_key_sig:       v4 signature made with the v6 primary key.
 *   hi_pgp_v4_dsa_sig:              v4, pgp_v4_dsa_pub, SHA2-256.
 *   hi_pgp_v6_dsa_sig:              v6, pgp_v6_dsa_pub, SHA2-256.
 *
 * Signatures whose public-key algorithm differs from the issuer key's:
 *
 *   hi_pgp_v4_dsa_claim_rsa_key_sig:  claims DSA, issuer pgp_v4_rsa_pub,
 *                                     placeholder MPIs r = s = 1.
 *   hi_pgp_v4_rsa_claim_dsa_key_sig:  claims RSA, issuer pgp_v4_dsa_pub,
 *                                     placeholder MPI s = 1.
 *   hi_pgp_v4_rsa_sign_only_sig:      genuine signature by pgp_v4_rsa_pub
 *                                     (RSA) labelled RSA Sign-Only, which
 *                                     has the same key material.
 *
 *   hi_pgp_v4_md5_sig:  genuine v4 signature by pgp_v4_rsa_pub using MD5,
 *                       which must not validate (RFC 9580, section 9.5).
 */
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--rfc9580", metavar="FILE",
                        help="plain text RFC 9580, to check the fingerprint code first")
    parser.add_argument("output", help="file to write the signatures.h block to")
    args = parser.parse_args()

    if args.rfc9580:
        check_rfc9580(args.rfc9580)

    ctime = int(time.time())

    k6p = rsa.generate_private_key(public_exponent=65537, key_size=3072)
    k6s = rsa.generate_private_key(public_exponent=65537, key_size=3072)
    k4 = rsa.generate_private_key(public_exponent=65537, key_size=2048)
    kdsa = dsa.generate_private_key(key_size=3072)
    ed = ed25519.Ed25519PrivateKey.generate().public_key().public_bytes(
        serialization.Encoding.Raw, serialization.PublicFormat.Raw)

    b6p = key_body(6, PK_RSA, rsa_material(k6p), ctime)
    b6s = key_body(6, PK_RSA, rsa_material(k6s), ctime)
    b6ed = key_body(6, PK_ED25519, ed, ctime)
    b4 = key_body(4, PK_RSA, rsa_material(k4), ctime)
    b4dsa = key_body(4, PK_DSA, dsa_material(kdsa), ctime)
    b6dsa = key_body(6, PK_DSA, dsa_material(kdsa), ctime)
    uid = packet(TAG_USER_ID, b"GRUB test key <test@example.org>")
    subkey = packet(TAG_PUBLIC_SUBKEY, b6s)

    collide_a, collide_b = short_keyid_collision(rsa_material(k4), ctime)

    vectors = [
        ("pgp_v6_rsa_pub", packet(TAG_PUBLIC_KEY, b6p) + uid + subkey),
        ("pgp_v6_ed25519_rsa_pub", packet(TAG_PUBLIC_KEY, b6ed) + uid + subkey),
        ("pgp_v6_bad_len_pub", packet(TAG_PUBLIC_KEY,
                                      key_body(6, PK_RSA, rsa_material(k6p), ctime,
                                               material_len_delta=1))),
        ("pgp_v4_rsa_pub", packet(TAG_PUBLIC_KEY, b4)),
        ("pgp_v4_dsa_pub", packet(TAG_PUBLIC_KEY, b4dsa)),
        ("pgp_v6_dsa_pub", packet(TAG_PUBLIC_KEY, b6dsa)),
        ("pgp_v6_dsa_rsa_pub", packet(TAG_PUBLIC_KEY, b6dsa) + uid + subkey),
        ("hi_pgp_v6_primary_sha256_sig", make_sig(6, k6p, b6p, 8, ctime)),
        ("hi_pgp_v6_primary_keyid_sig", make_sig(6, k6p, b6p, 8, ctime, issuer="keyid")),
        ("hi_pgp_v6_subkey_sha512_sig", make_sig(6, k6s, b6s, 10, ctime)),
        ("hi_pgp_v6_subkey_sha3_256_sig", make_sig(6, k6s, b6s, 12, ctime)),
        ("hi_pgp_v4_rsa_sig", make_sig(4, k4, b4, 8, ctime)),
        ("hi_pgp_v6_sig_v4_key_sig", make_sig(6, k4, b4, 8, ctime)),
        ("hi_pgp_v4_sig_v6_key_sig", make_sig(4, k6p, b6p, 8, ctime)),
        ("hi_pgp_v4_dsa_sig", make_sig(4, kdsa, b4dsa, 8, ctime)),
        ("hi_pgp_v6_dsa_sig", make_sig(6, kdsa, b6dsa, 8, ctime)),
        ("hi_pgp_v4_dsa_claim_rsa_key_sig", make_sig(4, k4, b4, 8, ctime, claim_algo=PK_DSA)),
        ("hi_pgp_v4_rsa_claim_dsa_key_sig", make_sig(4, kdsa, b4dsa, 8, ctime, claim_algo=PK_RSA)),
        ("hi_pgp_v4_rsa_sign_only_sig", make_sig(4, k4, b4, 8, ctime, claim_algo=PK_RSA_SIGN)),
        ("hi_pgp_v4_md5_sig", make_sig(4, k4, b4, 1, ctime)),
        ("pgp_v4_collide_a_pub", packet(TAG_PUBLIC_KEY, collide_a)),
        ("pgp_v4_collide_b_pub", packet(TAG_PUBLIC_KEY, collide_b)),
    ]

    short = {"rsa_primary": short_keyid(b6p), "rsa_subkey": short_keyid(b6s),
             "dsa": short_keyid(b6dsa), "collide": short_keyid(collide_a)}

    with open(args.output, "w", encoding="ascii") as out:
        out.write(COMMENT.format(**short))
        for name, data in vectors:
            out.write("\nstatic unsigned char %s[] = {\n" % name)
            for i in range(0, len(data), 16):
                out.write(" ".join("0x%02x," % b for b in data[i:i + 16]) + "\n")
            out.write("};\n")

    print_definitions(b6p, b6s, b6dsa, b4, collide_a)


def print_definitions(b6p, b6s, b6dsa, b4, collide_a):
    """Print the key identifier definitions signature_test.c uses."""
    print("Definitions for signature_test.c:")
    print('#define PGP_V6_RSA_SHORT_KEYID\t\t"%s"' % short_keyid(b6p))
    print('#define PGP_V6_RSA_SUBKEY_SHORT_KEYID\t"%s"' % short_keyid(b6s))
    print('#define PGP_V6_DSA_SHORT_KEYID\t\t"%s"' % short_keyid(b6dsa))
    groups = fingerprint_groups(b6p)
    print('#define PGP_V6_RSA_FPR\t\t\t\\\n  "%s " \\\n  "%s"'
          % (" ".join(groups[:8]), " ".join(groups[8:])))
    print('#define PGP_V6_RSA_SUBKEY_KEYID\t\t"%s"' % keyid(b6s).hex())
    print('#define PGP_V6_RSA_KEYID_LOW32\t\t"%s"' % keyid(b6p)[4:].hex())
    print('#define PGP_V4_RSA_SHORT_KEYID\t\t"%s"' % short_keyid(b4))
    print('#define PGP_V4_RSA_KEYID\t\t"%s"' % keyid(b4).hex())
    groups = ['"%s"' % g for g in fingerprint_groups(b4)]
    print('#define PGP_V4_RSA_FPR_GROUPS\t\t\\\n  %s, \\\n  %s'
          % (", ".join(groups[:5]), ", ".join(groups[5:])))
    print('#define PGP_V4_COLLIDE_SHORT_KEYID\t"%s"' % short_keyid(collide_a))
    print('#define PGP_V4_COLLIDE_A_KEYID\t\t"%s"' % keyid(collide_a).hex())


if __name__ == "__main__":
    main()
