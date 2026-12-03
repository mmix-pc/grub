/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2013, 2026  Free Software Foundation, Inc.
 *
 *  GRUB is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  GRUB is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with GRUB.  If not, see <http://www.gnu.org/licenses/>.
 */

/*
 * OpenPGP detached signature verification.
 *
 * Provides the verify_detached, trust, distrust and list_trusted commands,
 * and the "pgp" file verifier: with check_signatures=enforce, every file
 * GRUB opens must have a valid FILE.sig made by a trusted key.  Trusted keys
 * are embedded with grub-mkimage --pubkey or added with "trust".
 *
 * Standards: RFC 4880 (OpenPGP, v4 keys and signatures), RFC 9580
 * (OpenPGP, adds v6 keys and signatures) and RFC 9980 (post-quantum
 * algorithms in OpenPGP).
 *
 * Supported: binary (unarmored) v4 and v6 keys and binary-document
 * signatures (type 0x00); RSA, DSA for v4 only, and composite
 * ML-DSA-65+Ed25519 and ML-DSA-87+Ed448 for v6 only; SHA2 and SHA3-256/512
 * hashes.  Keys with other algorithms, including native EdDSA, are
 * skipped.
 *
 * Known limitations:
 *  - Certificates are not validated: binding signatures, key flags,
 *    expiry and revocation are ignored, so any supported key or subkey in a
 *    trusted key file can verify signatures, including encryption subkeys.
 *  - Signature times are not checked; GRUB has no trusted clock.
 *  - The issuer is matched by 64-bit key ID, and only the first matching
 *    key is tried.
 *  - Not fully RFC 9580 compliant: v4 signatures using SHA-1 or RIPEMD-160
 *    are accepted (section 9.5), and unknown critical subpackets are not
 *    rejected (section 5.2.5). SHA-1 and RIPEMD-160 are considered deprecated
 *    and may be removed in a future release.
 *  - Subpacket areas are limited to 4096 octets and MPIs to 4094 octets.
 */

#include <grub/types.h>
#include <grub/misc.h>
#include <grub/mm.h>
#include <grub/err.h>
#include <grub/dl.h>
#include <grub/file.h>
#include <grub/command.h>
#include <grub/crypto.h>
#include <grub/i18n.h>
#include <grub/gcrypt/gcrypt.h>
#include <grub/pubkey.h>
#include <grub/env.h>
#include <grub/kernel.h>
#include <grub/extcmd.h>
#include <grub/verify.h>
#include <grub/time.h>

GRUB_MOD_LICENSE ("GPLv3+");

enum
  {
    OPTION_SKIP_SIG = 0
  };

static const struct grub_arg_option options[] =
  {
    {"skip-sig", 's', 0,
     N_("Skip signature-checking of the public key file."), 0, ARG_TYPE_NONE},
    {0, 0, 0, 0, 0, 0}
  };

/* OpenPGP packet tags (RFC 4880, section 4.3).  */
#define GRUB_PGP_PACKET_SIGNATURE	2
#define GRUB_PGP_PACKET_SECRET_KEY	5
#define GRUB_PGP_PACKET_PUBLIC_KEY	6
#define GRUB_PGP_PACKET_SECRET_SUBKEY	7
#define GRUB_PGP_PACKET_PUBLIC_SUBKEY	14

/* Pseudo packet types returned by read_packet_header ().  */
#define GRUB_PGP_PACKET_EOF		0xff	/* End of file reached.  */
#define GRUB_PGP_PACKET_SKIP		0xfe	/* Zero octet; skip it.  */

/* Packet header octet (RFC 4880, section 4.2).  */
#define GRUB_PGP_HDR_ALWAYS_SET		0x80
#define GRUB_PGP_HDR_NEW_FORMAT		0x40
#define GRUB_PGP_HDR_NEW_TAG_MASK	0x3f
#define GRUB_PGP_HDR_OLD_TAG_SHIFT	2
#define GRUB_PGP_HDR_OLD_TAG_MASK	0x0f
#define GRUB_PGP_HDR_OLD_LEN_TYPE_MASK	0x03

/* Old format length types (RFC 4880, section 4.2.1).  */
#define GRUB_PGP_OLD_LEN_1OCTET		0
#define GRUB_PGP_OLD_LEN_2OCTET		1
#define GRUB_PGP_OLD_LEN_4OCTET		2

/*
 * First-octet thresholds for new format packet lengths and signature
 * subpacket lengths (RFC 4880, sections 4.2.2 and 5.2.3.1).
 */
#define GRUB_PGP_LEN_2OCTET_MIN		192
#define GRUB_PGP_LEN_PARTIAL_MIN	224
#define GRUB_PGP_LEN_5OCTET		255

/* Packet versions.  */
#define GRUB_PGP_VERSION_4		4
#define GRUB_PGP_VERSION_6		6

/* Signature types (RFC 4880, section 5.2.1).  */
#define GRUB_PGP_SIG_TYPE_BINARY	0x00

/* Public-key algorithms (RFC 4880, section 9.1, and RFC 9980, section 11).  */
#define GRUB_PGP_PK_RSA			1
#define GRUB_PGP_PK_RSA_SIGN		3
#define GRUB_PGP_PK_DSA			17
#define GRUB_PGP_PK_MLDSA65_ED25519	30
#define GRUB_PGP_PK_MLDSA87_ED448	31

/* Hash algorithms (RFC 9580, section 9.5).  */
#define GRUB_PGP_HASH_MD5		1
#define GRUB_PGP_HASH_SHA1		2
#define GRUB_PGP_HASH_RIPEMD160		3
#define GRUB_PGP_HASH_SHA256		8
#define GRUB_PGP_HASH_SHA384		9
#define GRUB_PGP_HASH_SHA512		10
#define GRUB_PGP_HASH_SHA224		11
#define GRUB_PGP_HASH_SHA3_256		12
#define GRUB_PGP_HASH_SHA3_512		14

/*
 * Signature subpacket types (RFC 9580, section 5.2.3.7).  Bit 7 of the
 * type octet is the "critical" flag, not part of the type.
 */
#define GRUB_PGP_SUBPKT_TYPE_MASK	0x7f
#define GRUB_PGP_SUBPKT_ISSUER		16
#define GRUB_PGP_SUBPKT_ISSUER_FPR	33

/*
 * Octet written to the hash before the signature trailer length, after the
 * version octet (RFC 9580, section 5.2.4).  Used by v4 and v6 signatures.
 */
#define GRUB_PGP_SIG_TRAILER_MAGIC	0xff

/*
 * V4 fingerprints are the SHA-1 hash of 0x99, a two-octet length and the
 * public key packet body.  The key ID is the low-order 64 bits of the
 * fingerprint (RFC 4880, section 12.2).
 */
#define GRUB_PGP_FINGERPRINT_PREFIX	0x99
#define GRUB_PGP_FINGERPRINT_SIZE	20
#define GRUB_PGP_KEYID_SIZE		8
#define GRUB_PGP_KEYID_OFFSET		\
  (GRUB_PGP_FINGERPRINT_SIZE - GRUB_PGP_KEYID_SIZE)
/*
 * The short key ID, the shortest key identifier distrust accepts, is 4
 * octets: the end of a v4 fingerprint or the start of a v6 one.
 */
#define GRUB_PGP_SHORT_KEYID_SIZE	4

/*
 * V6 fingerprints are the SHA-256 hash of 0x9b, a four-octet length and the
 * public key packet body.  The key ID is the high-order 64 bits of the
 * fingerprint (RFC 9580, section 5.5.4.3).
 */
#define GRUB_PGP_V6_FINGERPRINT_PREFIX	0x9b
#define GRUB_PGP_V6_FINGERPRINT_SIZE	32

#define GRUB_PGP_MAX_FINGERPRINT_SIZE	GRUB_PGP_V6_FINGERPRINT_SIZE

/* Maximum number of MPIs stored for a public key or a signature.  */
#define GRUB_PGP_MAX_MPIS		10

/* Suffix of detached signature files checked by the verifier.  */
#define GRUB_PGP_SIG_SUFFIX		".sig"

/* Largest v6 signature salt (RFC 9580, section 9.5).  */
#define GRUB_PGP_V6_MAX_SALT_LEN	32

/*
 * OpenPGP hash algorithm IDs, the matching libgcrypt digest and the salt
 * size v6 signatures must use with it.  A salt size of 0 means the hash
 * must not be used in v6 signatures (RFC 9580, section 9.5).
 */
static const struct
{
  int gcry_algo;
  grub_uint8_t v6_salt_len;
} pgp_hashes[] =
  {
    [GRUB_PGP_HASH_SHA1] =	{ GCRY_MD_SHA1, 0 },
    [GRUB_PGP_HASH_RIPEMD160] =	{ GCRY_MD_RMD160, 0 },
    [GRUB_PGP_HASH_SHA256] =	{ GCRY_MD_SHA256, 16 },
    [GRUB_PGP_HASH_SHA384] =	{ GCRY_MD_SHA384, 24 },
    [GRUB_PGP_HASH_SHA512] =	{ GCRY_MD_SHA512, 32 },
    [GRUB_PGP_HASH_SHA224] =	{ GCRY_MD_SHA224, 16 },
    [GRUB_PGP_HASH_SHA3_256] =	{ GCRY_MD_SHA3_256, 16 },
    [GRUB_PGP_HASH_SHA3_512] =	{ GCRY_MD_SHA3_512, 32 },
  };

static grub_err_t
read_packet_header (grub_file_t sig, grub_uint8_t *out_type, grub_size_t *len)
{
  grub_uint8_t type;
  grub_uint8_t l;
  grub_uint16_t l16;
  grub_uint32_t l32;

  /* New format.  */
  switch (grub_file_read (sig, &type, sizeof (type)))
    {
    case 1:
      break;
    case 0:
      {
	*out_type = GRUB_PGP_PACKET_EOF;
	return 0;
      }
    default:
      if (grub_errno)
	return grub_errno;
      /* TRANSLATORS: it's about GNUPG signatures.  */
      return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
    }

  if (type == 0)
    {
      *out_type = GRUB_PGP_PACKET_SKIP;
      return 0;
    }

  if (!(type & GRUB_PGP_HDR_ALWAYS_SET))
    return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
  if (type & GRUB_PGP_HDR_NEW_FORMAT) /* Bit 6 set: new format packet length */
    {
      *out_type = (type & GRUB_PGP_HDR_NEW_TAG_MASK);
      if (grub_file_read (sig, &l, sizeof (l)) != 1)
	return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
      if (l < GRUB_PGP_LEN_2OCTET_MIN)
	{
	  *len = l;
	  return 0;
	}
      if (l < GRUB_PGP_LEN_PARTIAL_MIN)
	{
          /* RFC4880 2-octet length: ((b1 - 192) << 8) + (b2 + 192) */
	  *len = (l - GRUB_PGP_LEN_2OCTET_MIN) << GRUB_CHAR_BIT;
	  if (grub_file_read (sig, &l, sizeof (l)) != 1)
	    return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	  *len = (*len | l) + GRUB_PGP_LEN_2OCTET_MIN;
	  return 0;
	}
      if (l == GRUB_PGP_LEN_5OCTET)
	{
	  if (grub_file_read (sig, &l32, sizeof (l32)) != sizeof (l32))
	    return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	  *len = grub_be_to_cpu32 (l32);
	  return 0;
	}
      return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
    }

  /* Bit 6 unset: old format packet length */
  *out_type = ((type >> GRUB_PGP_HDR_OLD_TAG_SHIFT)
	       & GRUB_PGP_HDR_OLD_TAG_MASK);
  switch (type & GRUB_PGP_HDR_OLD_LEN_TYPE_MASK)
    {
    case GRUB_PGP_OLD_LEN_1OCTET:
      if (grub_file_read (sig, &l, sizeof (l)) != sizeof (l))
	return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
      *len = l;
      return 0;
    case GRUB_PGP_OLD_LEN_2OCTET:
      if (grub_file_read (sig, &l16, sizeof (l16)) != sizeof (l16))
	return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
      *len = grub_be_to_cpu16 (l16);
      return 0;
    case GRUB_PGP_OLD_LEN_4OCTET:
      if (grub_file_read (sig, &l32, sizeof (l32)) != sizeof (l32))
	return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
      *len = grub_be_to_cpu32 (l32);
      return 0;
    }
  return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
}

/*
 * Fixed fields following the version octet of a v4 or v6 signature packet
 * (RFC 9580, sections 5.2.3.1 and 5.2.3.2).  The rest of the packet is
 * variable length:
 *
 *   v4: hashed count (2) | hashed subpackets | unhashed count (2) |
 *       unhashed subpackets | left 16 bits of hash (2) | signature MPIs
 *
 *   v6: hashed count (4) | hashed subpackets | unhashed count (4) |
 *       unhashed subpackets | left 16 bits of hash (2) | salt length (1) |
 *       salt | signature material
 */
struct signature_header
{
  grub_uint8_t type;
  grub_uint8_t pkeyalgo;
  grub_uint8_t hash;
} GRUB_PACKED;

/*
 * Composite ML-DSA + EdDSA algorithms (RFC 9980, section 5.3).  The key and
 * signature material are fixed-length octet strings: the EdDSA component
 * followed by the ML-DSA component.  Both components sign the same digest,
 * and a signature is valid only if both component signatures are.
 */
struct pgp_composite
{
  /* libgcrypt curve name and PureEdDSA hash of the EdDSA component.  */
  const char *eddsa_curve;
  const char *eddsa_hash;
  grub_size_t eddsa_pub_len;
  grub_size_t eddsa_sig_len;
  /* libgcrypt name of the ML-DSA parameter set.  */
  const char *mldsa_name;
  grub_size_t mldsa_pub_len;
  grub_size_t mldsa_sig_len;
};

static const struct pgp_composite pgp_mldsa65_ed25519 =
  { "Ed25519", "sha512", 32, 64, "dilithium3", 1952, 3309 };

static const struct pgp_composite pgp_mldsa87_ed448 =
  { "Ed448", "shake256", 57, 114, "dilithium5", 2592, 4627 };

/*
 * Composite signatures must use a digest of at least 256 bits
 * (RFC 9980, section 5.3.1).
 */
#define GRUB_PGP_COMPOSITE_MIN_DIGEST_SIZE	32

/* Packet versions an algorithm may be used with, for pkalgos[].versions.  */
#define GRUB_PGP_ALLOW_V4	(1 << 0)
#define GRUB_PGP_ALLOW_V6	(1 << 1)

struct
{
  const char *name;
  const char *sigsexp;
  grub_size_t nmpisig;
  const char *pubsexp;
  grub_size_t nmpipub;
  struct gcry_pk_spec **algo;
  const char *padding;
  const char *module;
  /* GRUB_PGP_ALLOW_* flags.  */
  int versions;
  /* For composite algorithms, which have no MPIs, the components.  */
  const struct pgp_composite *composite;
} pkalgos[] =
  {
    [GRUB_PGP_PK_RSA] = {
      .name = "rsa",
      .sigsexp = "(sig-val (rsa (s %M)))",
      .nmpisig = 1,
      .pubsexp = "(public-key (rsa (n %M) (e %M)))",
      .nmpipub = 2,
      .algo = &grub_crypto_pk_rsa,
      .padding = "pkcs1",
      .module = "gcry_rsa",
      .versions = GRUB_PGP_ALLOW_V4 | GRUB_PGP_ALLOW_V6
    },
    [GRUB_PGP_PK_RSA_SIGN] = {
      .name = "rsa",
      .sigsexp = "(sig-val (rsa (s %M)))",
      .nmpisig = 1,
      .pubsexp = "(public-key (rsa (n %M) (e %M)))",
      .nmpipub = 2,
      .algo = &grub_crypto_pk_rsa,
      .padding = "pkcs1",
      .module = "gcry_rsa",
      .versions = GRUB_PGP_ALLOW_V4 | GRUB_PGP_ALLOW_V6
    },
    /* RFC 9580, section 12.5: DSA is deprecated; accepted for v4 only.  */
    [GRUB_PGP_PK_DSA] = {
      .name = "dsa",
      .sigsexp = "(sig-val (dsa (r %M) (s %M)))",
      .nmpisig = 2,
      .pubsexp = "(public-key (dsa (p %M) (q %M) (g %M) (y %M)))",
      .nmpipub = 4,
      .algo = &grub_crypto_pk_dsa,
      .padding = "raw",
      .module = "gcry_dsa",
      .versions = GRUB_PGP_ALLOW_V4
    },
    /*
     * RFC 9980, section 5.3: v6 only.  Native EdDSA algorithms are not
     * supported, so the EdDSA component never verifies on its own.
     */
    [GRUB_PGP_PK_MLDSA65_ED25519] = {
      .name = "mldsa65-ed25519",
      .versions = GRUB_PGP_ALLOW_V6,
      .composite = &pgp_mldsa65_ed25519
    },
    [GRUB_PGP_PK_MLDSA87_ED448] = {
      .name = "mldsa87-ed448",
      .versions = GRUB_PGP_ALLOW_V6,
      .composite = &pgp_mldsa87_ed448
    }
  };

/*
 * Whether public-key algorithm PK is supported for keys and signatures of
 * packet version VERSION.
 */
static int
is_pkalgo_supported (grub_uint8_t pk, grub_uint8_t version)
{
  if (pk >= ARRAY_SIZE (pkalgos) || pkalgos[pk].name == NULL)
    return 0;
  if (version == GRUB_PGP_VERSION_4)
    return (pkalgos[pk].versions & GRUB_PGP_ALLOW_V4) != 0;
  return (pkalgos[pk].versions & GRUB_PGP_ALLOW_V6) != 0;
}

/*
 * Whether a signature made with public-key algorithm SIG_ALGO can be checked
 * with a key of algorithm KEY_ALGO.  The key's MPIs are passed to the
 * signature algorithm's verifier, so the two must have the same key
 * material.  RSA and RSA Sign-Only keys do.
 */
static int
is_pkalgo_compatible (grub_uint8_t key_algo, grub_uint8_t sig_algo)
{
  if (key_algo == sig_algo)
    return 1;
  return (key_algo == GRUB_PGP_PK_RSA || key_algo == GRUB_PGP_PK_RSA_SIGN)
	 && (sig_algo == GRUB_PGP_PK_RSA || sig_algo == GRUB_PGP_PK_RSA_SIGN);
}

struct grub_public_key
{
  struct grub_public_key *next;
  struct grub_public_subkey *subkeys;
};

struct grub_public_subkey
{
  struct grub_public_subkey *next;
  /* Public-key algorithm of the key packet.  */
  grub_uint8_t pkalgo;
  /* Key packet version: GRUB_PGP_VERSION_4 or GRUB_PGP_VERSION_6.  */
  grub_uint8_t version;
  grub_uint8_t fingerprint[GRUB_PGP_MAX_FINGERPRINT_SIZE];
  grub_size_t fingerprint_len;
  gcry_mpi_t mpis[GRUB_PGP_MAX_MPIS];
  /* Key material of composite algorithms, which have no MPIs.  */
  grub_uint8_t *material;
  grub_size_t material_len;
};

/*
 * The 8-octet key ID within a subkey's fingerprint: the last 8 octets for
 * v4 keys and the first 8 for v6 keys.
 */
static const grub_uint8_t *
get_subkey_keyid (const struct grub_public_subkey *sk)
{
  if (sk->version == GRUB_PGP_VERSION_6)
    return sk->fingerprint;
  return sk->fingerprint + GRUB_PGP_KEYID_OFFSET;
}

static void
free_subkey (struct grub_public_subkey *sk)
{
  grub_size_t i;

  for (i = 0; i < ARRAY_SIZE (sk->mpis); i++)
    if (sk->mpis[i])
      _gcry_mpi_release (sk->mpis[i]);
  grub_free (sk->material);
  grub_free (sk);
}

static void
free_pk (struct grub_public_key *pk)
{
  struct grub_public_subkey *nsk, *sk;
  for (sk = pk->subkeys; sk; sk = nsk)
    {
      nsk = sk->next;
      free_subkey (sk);
    }
  grub_free (pk);
}

#define READBUF_SIZE 4096

/*
 * Public key packet layout (RFC 9580, section 5.5.2):
 *
 *   v4: version (1) | creation time (4) | algorithm (1) | key material
 *   v6: version (1) | creation time (4) | algorithm (1) |
 *       key material length (4) | key material
 *
 * The fingerprint covers the whole packet body; see the
 * GRUB_PGP_*FINGERPRINT* definitions.
 */
struct grub_public_key *
grub_load_public_key (grub_file_t f)
{
  grub_err_t err;
  struct grub_public_key *ret;
  struct grub_public_subkey **last = 0;
  struct grub_public_subkey *sk = NULL;
  void *fingerprint_context = NULL;
  grub_uint8_t *buffer = NULL;

  ret = grub_zalloc (sizeof (*ret));
  if (!ret)
    return NULL;

  buffer = grub_zalloc (READBUF_SIZE);
  fingerprint_context = grub_zalloc (grub_max (GRUB_MD_SHA1->contextsize,
					       GRUB_MD_SHA256->contextsize));

  if (!buffer || !fingerprint_context)
    goto fail;

  last = &ret->subkeys;

  while (1)
    {
      grub_uint8_t type;
      grub_size_t len;
      grub_uint8_t v, pk;
      grub_uint32_t creation_time;
      grub_uint32_t material_len_be = 0;
      grub_size_t material_len = 0, material_read = 0;
      grub_off_t pend;
      grub_size_t i;
      const gcry_md_spec_t *fpr_md;

      err = read_packet_header (f, &type, &len);

      if (err)
	goto fail;
      if (type == GRUB_PGP_PACKET_SKIP)
	continue;
      if (type == GRUB_PGP_PACKET_EOF)
	{
	  grub_free (fingerprint_context);
	  grub_free (buffer);
	  return ret;
	}

      grub_dprintf ("crypt", "len = %x\n", (int) len);

      pend = grub_file_tell (f) + len;
      switch (type) {
      case GRUB_PGP_PACKET_PUBLIC_KEY:
      case GRUB_PGP_PACKET_PUBLIC_SUBKEY:
        /* Public (sub)key: fall through to parsing */
        break;

      case GRUB_PGP_PACKET_SECRET_KEY:
      case GRUB_PGP_PACKET_SECRET_SUBKEY:
        /*
         * Secret (sub)key packets embed the public key in the same leading
         * format, so signature checking still works with them. Reject them
         * because having a secret key in /boot provides no security.
         */
        grub_error (GRUB_ERR_BAD_FILE_TYPE,
                    N_("secret key packet found in signing key file; "
                       "use the corresponding public key instead"));
        goto fail;

      default:
        /* Unhandled packet type: jump over it */
        grub_file_seek (f, pend);
        continue;
      }

      if (grub_file_read (f, &v, sizeof (v)) != sizeof (v))
	{
	  grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	  goto fail;
	}

      grub_dprintf ("crypt", "v = %x\n", v);

      if (v != GRUB_PGP_VERSION_4 && v != GRUB_PGP_VERSION_6)
	{
	  grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	  goto fail;
	}
      if (grub_file_read (f, &creation_time, sizeof (creation_time)) != sizeof (creation_time))
	{
	  grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	  goto fail;
	}

      grub_dprintf ("crypt", "time = %x\n", creation_time);

      if (grub_file_read (f, &pk, sizeof (pk)) != sizeof (pk))
	{
	  grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	  goto fail;
	}

      grub_dprintf ("crypt", "pk = %x\n", pk);

      if (v == GRUB_PGP_VERSION_6)
	{
	  const grub_size_t hdr_len = sizeof (v) + sizeof (creation_time)
				      + sizeof (pk) + sizeof (material_len_be);

	  if (grub_file_read (f, &material_len_be, sizeof (material_len_be))
	      != sizeof (material_len_be))
	    {
	      grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	      goto fail;
	    }
	  material_len = grub_be_to_cpu32 (material_len_be);

	  /* The key material is the rest of the packet.  */
	  if (len < hdr_len || material_len != len - hdr_len)
	    {
	      grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	      goto fail;
	    }
	}
      else if (len > GRUB_TYPE_U_MAX (grub_uint16_t))
	{
	  /* A v4 fingerprint covers a two-octet packet length.  */
	  grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	  goto fail;
	}

      /*
       * Skip keys with unsupported algorithms, including ones not allowed
       * for this key version, so other keys in the file remain usable.
       */
      if (!is_pkalgo_supported (pk, v))
	{
	  grub_dprintf ("crypt", "skipping v%d key with algorithm %d\n", v, pk);
	  grub_file_seek (f, pend);
	  continue;
	}

      sk = grub_zalloc (sizeof (struct grub_public_subkey));
      if (!sk)
	goto fail;
      sk->version = v;
      sk->pkalgo = pk;

      fpr_md = (v == GRUB_PGP_VERSION_6) ? GRUB_MD_SHA256 : GRUB_MD_SHA1;
      grub_memset (fingerprint_context, 0, fpr_md->contextsize);
      fpr_md->init (fingerprint_context, 0);
      if (v == GRUB_PGP_VERSION_6)
	{
	  grub_uint8_t fp_prefix = GRUB_PGP_V6_FINGERPRINT_PREFIX;
	  grub_uint32_t len_be = grub_cpu_to_be32 ((grub_uint32_t) len);

	  fpr_md->write (fingerprint_context, &fp_prefix, sizeof (fp_prefix));
	  fpr_md->write (fingerprint_context, &len_be, sizeof (len_be));
	}
      else
	{
	  grub_uint8_t fp_prefix = GRUB_PGP_FINGERPRINT_PREFIX;
	  grub_uint16_t len_be = grub_cpu_to_be16 ((grub_uint16_t) len);

	  fpr_md->write (fingerprint_context, &fp_prefix, sizeof (fp_prefix));
	  fpr_md->write (fingerprint_context, &len_be, sizeof (len_be));
	}
      fpr_md->write (fingerprint_context, &v, sizeof (v));
      fpr_md->write (fingerprint_context, &creation_time,
		     sizeof (creation_time));
      fpr_md->write (fingerprint_context, &pk, sizeof (pk));
      if (v == GRUB_PGP_VERSION_6)
	fpr_md->write (fingerprint_context, &material_len_be,
		       sizeof (material_len_be));

      /*
       * Composite key material is a fixed-length octet string.  Composite
       * algorithms are v6 only, so material_len has been read.
       */
      if (pkalgos[pk].composite != NULL)
	{
	  const struct pgp_composite *c = pkalgos[pk].composite;

	  if (material_len != c->eddsa_pub_len + c->mldsa_pub_len)
	    {
	      grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	      goto fail;
	    }
	  sk->material = grub_malloc (material_len);
	  if (sk->material == NULL)
	    goto fail;
	  if (grub_file_read (f, sk->material, material_len)
	      != (grub_ssize_t) material_len)
	    {
	      grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	      goto fail;
	    }
	  sk->material_len = material_len;
	  fpr_md->write (fingerprint_context, sk->material, material_len);
	  material_read = material_len;
	}

      for (i = 0; i < pkalgos[pk].nmpipub; i++)
	{
	  grub_uint16_t l;
	  grub_size_t lb;
	  if (grub_file_read (f, &l, sizeof (l)) != sizeof (l))
	    {
	      grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	      goto fail;
	    }

	  lb = (grub_be_to_cpu16 (l) + GRUB_CHAR_BIT - 1) / GRUB_CHAR_BIT;
	  if (lb > READBUF_SIZE - sizeof (grub_uint16_t))
	    {
	      grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	      goto fail;
	    }
	  if (grub_file_read (f, buffer + sizeof (grub_uint16_t), lb) != (grub_ssize_t) lb)
	    {
	      grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	      goto fail;
	    }
	  grub_memcpy (buffer, &l, sizeof (l));
	  material_read += lb + sizeof (grub_uint16_t);

	  fpr_md->write (fingerprint_context, buffer,
			 lb + sizeof (grub_uint16_t));

	  if (_gcry_mpi_scan (&sk->mpis[i], GCRYMPI_FMT_PGP,
			     buffer, lb + sizeof (grub_uint16_t), 0))
	    {
	      grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	      goto fail;
	    }
	}

      /* The MPIs must fill the declared v6 key material exactly.  */
      if (v == GRUB_PGP_VERSION_6 && material_read != material_len)
	{
	  grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	  goto fail;
	}

      fpr_md->final (fingerprint_context);

      sk->fingerprint_len = fpr_md->mdlen;
      grub_memcpy (sk->fingerprint, fpr_md->read (fingerprint_context),
		   sk->fingerprint_len);

      *last = sk;
      last = &sk->next;
      sk = NULL;

      grub_dprintf ("crypt", "actual pos: %x, expected: %x\n", (int)grub_file_tell (f), (int)pend);

      grub_file_seek (f, pend);
    }
 fail:
  if (sk)
    free_subkey (sk);
  free_pk (ret);
  grub_free (fingerprint_context);
  grub_free (buffer);
  return NULL;
}

struct grub_public_key *grub_pk_trusted;

struct grub_public_subkey *
grub_crypto_pk_locate_subkey (grub_uint64_t keyid, struct grub_public_key *pkey)
{
  struct grub_public_subkey *sk;
  for (sk = pkey->subkeys; sk; sk = sk->next)
    if (grub_memcmp (get_subkey_keyid (sk), &keyid, GRUB_PGP_KEYID_SIZE) == 0)
      return sk;
  return 0;
}

struct grub_public_subkey *
grub_crypto_pk_locate_subkey_in_trustdb (grub_uint64_t keyid)
{
  struct grub_public_key *pkey;
  struct grub_public_subkey *sk;
  for (pkey = grub_pk_trusted; pkey; pkey = pkey->next)
    {
      sk = grub_crypto_pk_locate_subkey (keyid, pkey);
      if (sk)
	return sk;
    }
  return 0;
}

struct grub_pubkey_context
{
  grub_file_t sig;
  grub_uint8_t v;
  struct signature_header hdr;
  /* Hashed subpacket area; fed to the hash after the signed data.  */
  grub_uint8_t *hashed;
  grub_size_t hashed_len;
  /* Left 16 bits of the signed hash value.  */
  grub_uint8_t hash_start[2];
  /* Issuer key ID, as raw fingerprint octets.  */
  grub_uint64_t keyid;
  const gcry_md_spec_t *hash;
  void *hash_context;
};

/*
 * Read a signature subpacket area: a 2-octet (v4) or 4-octet (v6)
 * big-endian count followed by that many octets.  On success, *out is
 * NULL if the area is empty and otherwise a buffer the caller must free.
 */
static grub_err_t
read_subpacket_area (grub_file_t sig, grub_uint8_t version,
		     grub_uint8_t **out, grub_size_t *out_len)
{
  grub_size_t len;
  grub_uint8_t *buf;

  *out = NULL;
  *out_len = 0;

  if (version == GRUB_PGP_VERSION_4)
    {
      grub_uint16_t l16;

      if (grub_file_read (sig, &l16, sizeof (l16)) != sizeof (l16))
	return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
      len = grub_be_to_cpu16 (l16);
    }
  else
    {
      grub_uint32_t l32;

      if (grub_file_read (sig, &l32, sizeof (l32)) != sizeof (l32))
	return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
      len = grub_be_to_cpu32 (l32);
    }

  if (len > READBUF_SIZE)
    return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
  if (len == 0)
    return GRUB_ERR_NONE;

  buf = grub_malloc (len);
  if (!buf)
    return grub_errno;
  if (grub_file_read (sig, buf, len) != (grub_ssize_t) len)
    {
      grub_free (buf);
      return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
    }

  *out = buf;
  *out_len = len;
  return GRUB_ERR_NONE;
}

/*
 * Find the issuer key ID in a subpacket area, from either an Issuer Key ID
 * subpacket or an Issuer Fingerprint subpacket.
 */
static grub_err_t
parse_signature_keyid (grub_uint64_t *keyid,
                       const grub_uint8_t *readbuf,
                       const grub_ssize_t len)
{
  const grub_uint8_t *ptr;
  grub_uint32_t l;

  if (readbuf == NULL || len <= 0)
    return GRUB_ERR_EOF;

  for (ptr = readbuf; ptr < readbuf + len; ptr += l)
    {
      if (*ptr < GRUB_PGP_LEN_2OCTET_MIN)
        l = *ptr++;
      else if (*ptr < GRUB_PGP_LEN_5OCTET)
        {
          if (ptr + 1 >= readbuf + len)
            return GRUB_ERR_EOF;
          l = (((ptr[0] - GRUB_PGP_LEN_2OCTET_MIN) << GRUB_CHAR_BIT) | ptr[1])
	      + GRUB_PGP_LEN_2OCTET_MIN;
          ptr += 2;
        }
      else
        {
          if (ptr + 5 >= readbuf + len)
            return GRUB_ERR_EOF;
          l = grub_be_to_cpu32 (grub_get_unaligned32 (ptr + 1));
          ptr += 5;
        }

      if (l == 0)
        return GRUB_ERR_OUT_OF_RANGE;
      /* will need l bytes in readbuf (l includes 1 byte subpkt type) */
      if (l > ((readbuf + len) - ptr))
        return GRUB_ERR_EOF;

      switch (*ptr & GRUB_PGP_SUBPKT_TYPE_MASK)
	{
	case GRUB_PGP_SUBPKT_ISSUER:
	  if (l >= 1 + GRUB_PGP_KEYID_SIZE)
	    {
	      *keyid = grub_get_unaligned64 (ptr + 1);
	      return GRUB_ERR_NONE;
	    }
	  break;

	case GRUB_PGP_SUBPKT_ISSUER_FPR:
	  /* Key version octet, then the fingerprint.  */
	  if (l >= 2 + GRUB_PGP_FINGERPRINT_SIZE
	      && ptr[1] == GRUB_PGP_VERSION_4)
	    {
	      *keyid = grub_get_unaligned64 (ptr + 2 + GRUB_PGP_KEYID_OFFSET);
	      return GRUB_ERR_NONE;
	    }
	  if (l >= 2 + GRUB_PGP_V6_FINGERPRINT_SIZE
	      && ptr[1] == GRUB_PGP_VERSION_6)
	    {
	      *keyid = grub_get_unaligned64 (ptr + 2);
	      return GRUB_ERR_NONE;
	    }
	  break;
	}
    }

  return GRUB_ERR_EOF;
}

static grub_err_t
grub_verify_signature_init (struct grub_pubkey_context *ctxt, grub_file_t sig)
{
  grub_size_t len;
  grub_uint8_t h;
  grub_uint8_t pk;
  grub_err_t err;
  grub_uint8_t type = 0;
  grub_uint8_t *unhashed = NULL;
  grub_size_t unhashed_len;
  grub_uint8_t salt[GRUB_PGP_V6_MAX_SALT_LEN];
  grub_uint8_t salt_len = 0;

  grub_memset (ctxt, 0, sizeof (*ctxt));

  err = read_packet_header (sig, &type, &len);
  if (err)
    return err;

  if (type != GRUB_PGP_PACKET_SIGNATURE)
    return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));

  if (grub_file_read (sig, &ctxt->v, sizeof (ctxt->v)) != sizeof (ctxt->v))
    return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));

  if (ctxt->v != GRUB_PGP_VERSION_4 && ctxt->v != GRUB_PGP_VERSION_6)
    return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));

  if (grub_file_read (sig, &ctxt->hdr, sizeof (ctxt->hdr))
      != sizeof (ctxt->hdr))
    return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));

  h = ctxt->hdr.hash;
  pk = ctxt->hdr.pkeyalgo;

  if (ctxt->hdr.type != GRUB_PGP_SIG_TYPE_BINARY)
    return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));

  if (!is_pkalgo_supported (pk, ctxt->v))
    return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));

  /*
   * MD5 is broken, and signatures that depend on it must not validate
   * (RFC 9580, sections 5.2.5 and 9.5).
   */
  if (h == GRUB_PGP_HASH_MD5)
    return grub_error (GRUB_ERR_BAD_SIGNATURE,
		       N_("MD5 signatures are not accepted"));

  if (h >= ARRAY_SIZE (pgp_hashes) || pgp_hashes[h].gcry_algo == 0)
    return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("hash `%d' not loaded"), h);

  /* SHA-1 and RIPEMD-160 are not allowed in v6 signatures.  */
  if (ctxt->v == GRUB_PGP_VERSION_6 && pgp_hashes[h].v6_salt_len == 0)
    return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));

  ctxt->hash = grub_crypto_lookup_md_by_algo (pgp_hashes[h].gcry_algo);
  if (!ctxt->hash)
    return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("hash `%d' not loaded"), h);

  if (pkalgos[pk].composite != NULL
      && ctxt->hash->mdlen < GRUB_PGP_COMPOSITE_MIN_DIGEST_SIZE)
    return grub_error (GRUB_ERR_BAD_SIGNATURE,
		       N_("hash `%d' is too short for public-key algorithm %d"),
		       h, pk);

  /*
   * Read the rest of the packet up to the signature material now.  V6
   * signatures hash the salt before the signed data, and the salt comes
   * after both subpacket areas.
   */
  err = read_subpacket_area (sig, ctxt->v, &ctxt->hashed, &ctxt->hashed_len);
  if (err)
    goto fail;

  err = read_subpacket_area (sig, ctxt->v, &unhashed, &unhashed_len);
  if (err)
    goto fail;

  if (grub_file_read (sig, ctxt->hash_start, sizeof (ctxt->hash_start))
      != sizeof (ctxt->hash_start))
    {
      err = grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
      goto fail;
    }

  if (ctxt->v == GRUB_PGP_VERSION_6)
    {
      /* The salt size is fixed by the hash algorithm.  */
      if (grub_file_read (sig, &salt_len, sizeof (salt_len))
	  != sizeof (salt_len)
	  || salt_len != pgp_hashes[h].v6_salt_len
	  || grub_file_read (sig, salt, salt_len) != salt_len)
	{
	  err = grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
	  goto fail;
	}
    }

  /* The issuer may be in either the hashed or the unhashed area.  */
  if (parse_signature_keyid (&ctxt->keyid, ctxt->hashed,
			     ctxt->hashed_len) != GRUB_ERR_NONE
      && parse_signature_keyid (&ctxt->keyid, unhashed,
				unhashed_len) != GRUB_ERR_NONE)
    {
      err = grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
      goto fail;
    }

  grub_free (unhashed);
  unhashed = NULL;

  grub_dprintf ("crypt", "alive\n");

  ctxt->hash_context = grub_zalloc (ctxt->hash->contextsize);
  if (!ctxt->hash_context)
    {
      err = grub_errno;
      goto fail;
    }

  ctxt->hash->init (ctxt->hash_context, 0);
  if (salt_len)
    ctxt->hash->write (ctxt->hash_context, salt, salt_len);
  ctxt->sig = sig;

  return GRUB_ERR_NONE;

 fail:
  grub_free (unhashed);
  grub_free (ctxt->hashed);
  ctxt->hashed = NULL;
  return err;
}

static grub_err_t
grub_pubkey_write (void *ctxt_, void *buf, grub_size_t size)
{
  struct grub_pubkey_context *ctxt = ctxt_;
  ctxt->hash->write (ctxt->hash_context, buf, size);
  return GRUB_ERR_NONE;
}

/* Load module NAME if *SPEC is not set yet, and return whether it is set.  */
static int
load_pk_module (struct gcry_pk_spec **spec, const char *name)
{
  if (*spec == NULL)
    {
      grub_dl_load (name);
      grub_errno = GRUB_ERR_NONE;
    }
  if (*spec == NULL)
    {
      grub_error (GRUB_ERR_BAD_SIGNATURE, N_("module `%s' isn't loaded"),
		  name);
      return 0;
    }
  return 1;
}

/*
 * Verify composite signature material SIG, made over DIGEST, with key SK
 * (RFC 9980, section 5.2.3).  Both component signatures must be valid.
 */
static grub_err_t
verify_composite (const struct pgp_composite *c,
		  const struct grub_public_subkey *sk, const grub_uint8_t *sig,
		  const grub_uint8_t *digest, grub_size_t digest_len)
{
  const grub_uint8_t *eddsa_pub = sk->material;
  const grub_uint8_t *mldsa_pub = sk->material + c->eddsa_pub_len;
  const grub_uint8_t *eddsa_sig = sig;
  const grub_uint8_t *mldsa_sig = sig + c->eddsa_sig_len;
  /* An EdDSA signature is R followed by S, of equal size.  */
  int half = c->eddsa_sig_len / 2;
  gcry_sexp_t s_pub = NULL, s_sig = NULL, s_data = NULL;
  grub_size_t errof;
  grub_err_t err = GRUB_ERR_BAD_SIGNATURE;

  if (sk->material == NULL
      || sk->material_len != c->eddsa_pub_len + c->mldsa_pub_len)
    return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));

  if (!load_pk_module (&grub_crypto_pk_ecc, "gcry_ecc")
      || !load_pk_module (&grub_crypto_pk_mldsa, "gcry_pubkey_dilithium"))
    return grub_errno;
  if (grub_crypto_pk_mldsa->raw_verify == NULL)
    return grub_error (GRUB_ERR_BUG, "ML-DSA raw verify is not available");

  /* PureEdDSA over the digest, with an empty context (section 5.1.1).  */
  if (_gcry_sexp_build (&s_pub, &errof,
			"(public-key (ecc (curve %s) (flags eddsa) (q %b)))",
			c->eddsa_curve, (int) c->eddsa_pub_len, eddsa_pub)
      || _gcry_sexp_build (&s_sig, &errof, "(sig-val (eddsa (r %b) (s %b)))",
			   half, eddsa_sig, half, eddsa_sig + half)
      || _gcry_sexp_build (&s_data, &errof,
			   "(data (flags eddsa) (hash-algo %s) (value %b))",
			   c->eddsa_hash, (int) digest_len, digest)
      || grub_crypto_pk_ecc->verify (s_sig, s_data, s_pub))
    goto out;

  _gcry_sexp_release (s_pub);
  _gcry_sexp_release (s_sig);
  s_pub = s_sig = NULL;

  /*
   * Pure ML-DSA over the digest, with an empty context (section 5.1.2).
   * raw_verify uses the empty context string when the context is NULL.
   */
  if (_gcry_sexp_build (&s_pub, &errof, "(%s (p %b))", c->mldsa_name,
			(int) c->mldsa_pub_len, mldsa_pub)
      || _gcry_sexp_build (&s_sig, &errof, "(sig-val (%s (s %b)))",
			   c->mldsa_name, (int) c->mldsa_sig_len, mldsa_sig)
      || grub_crypto_pk_mldsa->raw_verify (s_sig, s_pub, digest, digest_len,
					   NULL, 0))
    goto out;

  err = GRUB_ERR_NONE;

 out:
  _gcry_sexp_release (s_pub);
  _gcry_sexp_release (s_sig);
  _gcry_sexp_release (s_data);
  return err;
}

static grub_err_t
grub_verify_signature_real (struct grub_pubkey_context *ctxt,
			    struct grub_public_key *pkey)
{
  gcry_mpi_t mpis[GRUB_PGP_MAX_MPIS] = {NULL};
  grub_uint8_t *sig_material = NULL;
  gcry_sexp_t hsexp = NULL, pubkey = NULL, sig = NULL;
  grub_size_t errof;
  grub_uint8_t pk = ctxt->hdr.pkeyalgo;
  grub_size_t i;
  grub_uint8_t *readbuf = NULL;
  unsigned char *hval;
  grub_uint32_t headlen;
  grub_uint8_t s;
  struct grub_public_subkey *sk;

  readbuf = grub_malloc (READBUF_SIZE);
  if (!readbuf)
    goto fail;

  /* Hashed part of the packet: version, fixed fields, hashed subpackets.  */
  ctxt->hash->write (ctxt->hash_context, &ctxt->v, sizeof (ctxt->v));
  ctxt->hash->write (ctxt->hash_context, &ctxt->hdr, sizeof (ctxt->hdr));
  if (ctxt->v == GRUB_PGP_VERSION_4)
    {
      grub_uint16_t count = grub_cpu_to_be16 ((grub_uint16_t) ctxt->hashed_len);

      ctxt->hash->write (ctxt->hash_context, &count, sizeof (count));
      headlen = sizeof (ctxt->v) + sizeof (ctxt->hdr) + sizeof (count);
    }
  else
    {
      grub_uint32_t count = grub_cpu_to_be32 ((grub_uint32_t) ctxt->hashed_len);

      ctxt->hash->write (ctxt->hash_context, &count, sizeof (count));
      headlen = sizeof (ctxt->v) + sizeof (ctxt->hdr) + sizeof (count);
    }
  if (ctxt->hashed_len)
    ctxt->hash->write (ctxt->hash_context, ctxt->hashed, ctxt->hashed_len);

  /* Trailer: version, 0xff, then the length of the hashed part.  */
  headlen = grub_cpu_to_be32 (headlen + (grub_uint32_t) ctxt->hashed_len);
  ctxt->hash->write (ctxt->hash_context, &ctxt->v, sizeof (ctxt->v));
  s = GRUB_PGP_SIG_TRAILER_MAGIC;
  ctxt->hash->write (ctxt->hash_context, &s, sizeof (s));
  ctxt->hash->write (ctxt->hash_context, &headlen, sizeof (headlen));

  ctxt->hash->final (ctxt->hash_context);

  grub_dprintf ("crypt", "alive\n");

  hval = ctxt->hash->read (ctxt->hash_context);

  if (grub_memcmp (hval, ctxt->hash_start, sizeof (ctxt->hash_start)) != 0)
    goto fail;

  grub_dprintf ("crypt", "@ %x\n", (int)grub_file_tell (ctxt->sig));

  for (i = 0; i < pkalgos[pk].nmpisig; i++)
    {
      grub_uint16_t l;
      grub_size_t lb;
      grub_dprintf ("crypt", "alive\n");
      if (grub_file_read (ctxt->sig, &l, sizeof (l)) != sizeof (l))
	goto fail;
      grub_dprintf ("crypt", "alive\n");
      lb = (grub_be_to_cpu16 (l) + GRUB_CHAR_BIT - 1) / GRUB_CHAR_BIT;
      grub_dprintf ("crypt", "l = 0x%04x\n", grub_be_to_cpu16 (l));
      if (lb > READBUF_SIZE - sizeof (grub_uint16_t))
	goto fail;
      grub_dprintf ("crypt", "alive\n");
      if (grub_file_read (ctxt->sig, readbuf + sizeof (grub_uint16_t), lb) != (grub_ssize_t) lb)
	goto fail;
      grub_dprintf ("crypt", "alive\n");
      grub_memcpy (readbuf, &l, sizeof (l));
      grub_dprintf ("crypt", "alive\n");

      if (_gcry_mpi_scan (&mpis[i], GCRYMPI_FMT_PGP,
			 readbuf, lb + sizeof (grub_uint16_t), 0))
	goto fail;
      grub_dprintf ("crypt", "alive\n");
    }

  /* Composite signature material is a fixed-length octet string.  */
  if (pkalgos[pk].composite != NULL)
    {
      const struct pgp_composite *c = pkalgos[pk].composite;
      grub_size_t sig_len = c->eddsa_sig_len + c->mldsa_sig_len;

      sig_material = grub_malloc (sig_len);
      if (sig_material == NULL)
	goto fail;
      if (grub_file_read (ctxt->sig, sig_material, sig_len)
	  != (grub_ssize_t) sig_len)
	goto fail;
    }

  if (pkey)
    sk = grub_crypto_pk_locate_subkey (ctxt->keyid, pkey);
  else
    sk = grub_crypto_pk_locate_subkey_in_trustdb (ctxt->keyid);
  if (!sk)
    {
      /* TRANSLATORS: %08x is 32-bit key id.  */
      grub_error (GRUB_ERR_BAD_SIGNATURE,
		  N_("public key %08" PRIxGRUB_UINT64_T " not found"),
		  ctxt->keyid);
      goto fail;
    }

  /*
   * V4 keys make v4 signatures and v6 keys make v6 signatures
   * (RFC 9580, section 5.2).
   */
  if (sk->version != ctxt->v)
    goto fail;

  if (!is_pkalgo_compatible (sk->pkalgo, pk))
    {
      grub_error (GRUB_ERR_BAD_SIGNATURE,
		  N_("signature algorithm %d does not match key algorithm %d"),
		  pk, sk->pkalgo);
      goto fail;
    }

  if (pkalgos[pk].composite != NULL)
    {
      if (verify_composite (pkalgos[pk].composite, sk, sig_material, hval,
			    ctxt->hash->mdlen) != GRUB_ERR_NONE)
	goto fail;
      goto verified;
    }

  if (!load_pk_module (pkalgos[pk].algo, pkalgos[pk].module))
    goto fail;

  if(_gcry_sexp_build(&hsexp, &errof, "(data (flags %s) (hash %s %b))", pkalgos[pk].padding, ctxt->hash->name, ctxt->hash->mdlen, hval))
    goto fail;

  if(_gcry_sexp_build(&pubkey, &errof, pkalgos[pk].pubsexp, sk->mpis[0], sk->mpis[1], sk->mpis[2], sk->mpis[3]))
    goto fail;

  if(_gcry_sexp_build(&sig, &errof, pkalgos[pk].sigsexp, mpis[0], mpis[1]))
    goto fail;

  _gcry_sexp_dump(sig);
  _gcry_sexp_dump(hsexp);
  _gcry_sexp_dump(pubkey);

  if ((*pkalgos[pk].algo)->verify (sig, hsexp, pubkey))
    goto fail;

 verified:
  for (i = 0; i < pkalgos[pk].nmpisig; i++)
    _gcry_mpi_release (mpis[i]);
  _gcry_sexp_release (sig);
  _gcry_sexp_release (hsexp);
  _gcry_sexp_release (pubkey);
  grub_free (sig_material);
  grub_free (readbuf);

  return GRUB_ERR_NONE;

 fail:
  for (i = 0; i < pkalgos[pk].nmpisig; i++)
    _gcry_mpi_release (mpis[i]);
  _gcry_sexp_release (sig);
  _gcry_sexp_release (hsexp);
  _gcry_sexp_release (pubkey);
  grub_free (sig_material);
  grub_free (readbuf);
  if (!grub_errno)
    return grub_error (GRUB_ERR_BAD_SIGNATURE, N_("bad signature"));
  return grub_errno;
}

static void
grub_pubkey_close_real (struct grub_pubkey_context *ctxt)
{
  if (ctxt->sig)
    grub_file_close (ctxt->sig);
  if (ctxt->hash_context)
    grub_free (ctxt->hash_context);
  grub_free (ctxt->hashed);
}

static void
grub_pubkey_close (void *ctxt)
{
  grub_pubkey_close_real (ctxt);
  grub_free (ctxt);
}

grub_err_t
grub_verify_signature (grub_file_t f, const char *fsig,
		       struct grub_public_key *pkey)
{
  grub_file_t sig;
  grub_err_t err;
  struct grub_pubkey_context ctxt;
  grub_uint8_t *readbuf = NULL;

  sig = grub_file_open (fsig,
			GRUB_FILE_TYPE_SIGNATURE
			| GRUB_FILE_TYPE_NO_DECOMPRESS);
  if (!sig)
    return grub_errno;

  err = grub_verify_signature_init (&ctxt, sig);
  if (err)
    {
      grub_file_close (sig);
      return err;
    }

  readbuf = grub_zalloc (READBUF_SIZE);
  if (!readbuf)
    goto fail;

  while (1)
    {
      grub_ssize_t r;
      r = grub_file_read (f, readbuf, READBUF_SIZE);
      if (r < 0)
	goto fail;
      if (r == 0)
	break;
      err = grub_pubkey_write (&ctxt, readbuf, r);
      if (err)
	goto fail;
    }

  grub_verify_signature_real (&ctxt, pkey);
 fail:
  if (readbuf)
    grub_free(readbuf);
  grub_pubkey_close_real (&ctxt);
  return grub_errno;
}

static grub_err_t
grub_cmd_trust (grub_extcmd_context_t ctxt,
		int argc, char **args)
{
  grub_file_t pkf;
  struct grub_public_key *pk = NULL;

  if (argc < 1)
    return grub_error (GRUB_ERR_BAD_ARGUMENT, N_("one argument expected"));

  pkf = grub_file_open (args[0],
			GRUB_FILE_TYPE_PUBLIC_KEY_TRUST
			| GRUB_FILE_TYPE_NO_DECOMPRESS
			| (ctxt->state[OPTION_SKIP_SIG].set
			   ? GRUB_FILE_TYPE_SKIP_SIGNATURE
			   : GRUB_FILE_TYPE_NONE));
  if (!pkf)
    return grub_errno;
  pk = grub_load_public_key (pkf);
  if (!pk)
    {
      grub_file_close (pkf);
      return grub_errno;
    }
  grub_file_close (pkf);

  /*
   * Keys with unsupported algorithms are skipped when loading.  If none is
   * left, the file adds nothing; an empty entry could never verify a
   * signature or be removed with distrust, so fail instead of adding one.
   */
  if (pk->subkeys == NULL)
    {
      free_pk (pk);
      return grub_error (GRUB_ERR_BAD_FILE_TYPE,
			 N_("no supported keys in `%s'"), args[0]);
    }

  pk->next = grub_pk_trusted;
  grub_pk_trusted = pk;

  return GRUB_ERR_NONE;
}

static grub_err_t
grub_cmd_list (grub_command_t cmd  __attribute__ ((unused)),
	       int argc __attribute__ ((unused)),
	       char **args __attribute__ ((unused)))
{
  struct grub_public_key *pk = NULL;
  struct grub_public_subkey *sk = NULL;

  for (pk = grub_pk_trusted; pk; pk = pk->next)
    for (sk = pk->subkeys; sk; sk = sk->next)
      {
	unsigned i;
	for (i = 0; i + 1 < sk->fingerprint_len; i += 2)
	  grub_printf ("%02x%02x ", sk->fingerprint[i], sk->fingerprint[i + 1]);
	grub_printf ("\n");
      }

  return GRUB_ERR_NONE;
}

/*
 * Whether ID, ID_LEN lowercase hexadecimal digits, identifies key SK.  A v4
 * key ID is the end of the fingerprint and a v6 key ID the start
 * (RFC 9580, section 5.5.4), so ID must be the end of a v4 fingerprint or
 * the start of a v6 one.  This accepts the 32-bit short key ID, the 64-bit
 * key ID and the full fingerprint.
 */
static int
is_keyid_match (const struct grub_public_subkey *sk, const char *id,
		grub_size_t id_len)
{
  static const char hexdigits[] = "0123456789abcdef";
  char hex[2 * GRUB_PGP_MAX_FINGERPRINT_SIZE];
  grub_size_t hex_len = 2 * sk->fingerprint_len;
  grub_size_t i;

  if (id_len > hex_len)
    return 0;
  for (i = 0; i < sk->fingerprint_len; i++)
    {
      hex[2 * i] = hexdigits[sk->fingerprint[i] >> 4];
      hex[2 * i + 1] = hexdigits[sk->fingerprint[i] & 0xf];
    }
  if (sk->version == GRUB_PGP_VERSION_6)
    return grub_memcmp (hex, id, id_len) == 0;
  return grub_memcmp (hex + hex_len - id_len, id, id_len) == 0;
}

/* Whether key SK has fingerprint FPR of FPR_LEN octets.  */
static int
has_fingerprint (const struct grub_public_subkey *sk, const grub_uint8_t *fpr,
		 grub_size_t fpr_len)
{
  return sk->fingerprint_len == fpr_len
	 && grub_memcmp (sk->fingerprint, fpr, fpr_len) == 0;
}

static grub_err_t
grub_cmd_distrust (grub_command_t cmd  __attribute__ ((unused)),
		   int argc, char **args)
{
  char id[2 * GRUB_PGP_MAX_FINGERPRINT_SIZE + 1];
  grub_size_t id_len = 0;
  struct grub_public_key **pkey;
  struct grub_public_subkey *sk;
  grub_uint8_t match[GRUB_PGP_MAX_FINGERPRINT_SIZE];
  grub_size_t match_len = 0;
  int i;

  if (argc < 1)
    return grub_error (GRUB_ERR_BAD_ARGUMENT, N_("one argument expected"));

  /*
   * Join the arguments and drop spaces, so that a fingerprint copied from
   * list_trusted, which prints it in groups, works with or without quotes.
   * Earlier versions of GRUB accepted a "0x" prefix, so ignore one.
   */
  for (i = 0; i < argc; i++)
    {
      const char *p = args[i];

      if (i == 0 && p[0] == '0' && (p[1] == 'x' || p[1] == 'X'))
	p += 2;
      for (; *p != '\0'; p++)
	{
	  if (*p == ' ')
	    continue;
	  if (!grub_isxdigit (*p))
	    return grub_error (GRUB_ERR_BAD_ARGUMENT,
			       N_("invalid key ID `%s'"), args[i]);
	  if (id_len == sizeof (id) - 1)
	    return grub_error (GRUB_ERR_BAD_ARGUMENT, N_("key ID is too long"));
	  id[id_len++] = grub_tolower (*p);
	}
    }
  id[id_len] = '\0';

  /* Shorter IDs match too many keys to be useful.  */
  if (id_len < 2 * GRUB_PGP_SHORT_KEYID_SIZE)
    return grub_error (GRUB_ERR_BAD_ARGUMENT,
		       N_("key ID must have at least %d hexadecimal digits"),
		       2 * GRUB_PGP_SHORT_KEYID_SIZE);

  /*
   * Short key IDs are easy to forge, so refuse an ID that matches more than
   * one key rather than remove the wrong one.
   */
  for (pkey = &grub_pk_trusted; *pkey; pkey = &((*pkey)->next))
    for (sk = (*pkey)->subkeys; sk; sk = sk->next)
      {
	if (!is_keyid_match (sk, id, id_len))
	  continue;
	if (match_len != 0 && !has_fingerprint (sk, match, match_len))
	  return grub_error (GRUB_ERR_BAD_ARGUMENT,
			     N_("key ID %s matches more than one trusted key; "
				"use the full fingerprint"), id);
	match_len = sk->fingerprint_len;
	grub_memcpy (match, sk->fingerprint, match_len);
      }

  if (match_len == 0)
    return grub_error (GRUB_ERR_BAD_SIGNATURE,
		       N_("public key %s not found"), id);

  /*
   * Remove every trusted key file holding the key, with all its keys, in
   * case the same key was trusted more than once.
   */
  pkey = &grub_pk_trusted;
  while (*pkey)
    {
      struct grub_public_key *next = (*pkey)->next;

      for (sk = (*pkey)->subkeys; sk; sk = sk->next)
	if (has_fingerprint (sk, match, match_len))
	  break;
      if (sk == NULL)
	{
	  pkey = &((*pkey)->next);
	  continue;
	}
      free_pk (*pkey);
      *pkey = next;
    }

  return GRUB_ERR_NONE;
}

static grub_err_t
grub_cmd_verify_signature (grub_extcmd_context_t ctxt,
			   int argc, char **args)
{
  grub_file_t f = NULL;
  grub_err_t err = GRUB_ERR_NONE;
  struct grub_public_key *pk = NULL;

  grub_dprintf ("crypt", "alive\n");

  if (argc < 2)
    return grub_error (GRUB_ERR_BAD_ARGUMENT, N_("two arguments expected"));

  grub_dprintf ("crypt", "alive\n");

  if (argc > 2)
    {
      grub_file_t pkf;
      pkf = grub_file_open (args[2],
			    GRUB_FILE_TYPE_PUBLIC_KEY
			    | GRUB_FILE_TYPE_NO_DECOMPRESS
			    | (ctxt->state[OPTION_SKIP_SIG].set
			       ? GRUB_FILE_TYPE_SKIP_SIGNATURE
			       : GRUB_FILE_TYPE_NONE));
      if (!pkf)
	return grub_errno;
      pk = grub_load_public_key (pkf);
      if (!pk)
	{
	  grub_file_close (pkf);
	  return grub_errno;
	}
      grub_file_close (pkf);
    }

  f = grub_file_open (args[0], GRUB_FILE_TYPE_VERIFY_SIGNATURE);
  if (!f)
    {
      err = grub_errno;
      goto fail;
    }

  err = grub_verify_signature (f, args[1], pk);
 fail:
  if (f)
    grub_file_close (f);
  if (pk)
    free_pk (pk);
  return err;
}

static int sec = 0;

static grub_err_t
grub_pubkey_init (grub_file_t io, enum grub_file_type type __attribute__ ((unused)),
		  void **context, enum grub_verify_flags *flags)
{
  grub_file_t sig;
  char *fsuf, *ptr;
  grub_err_t err;
  struct grub_pubkey_context *ctxt;

  if (!sec)
    {
      *flags = GRUB_VERIFY_FLAGS_SKIP_VERIFICATION;
      return GRUB_ERR_NONE;
    }

  fsuf = grub_malloc (grub_strlen (io->name) + sizeof (GRUB_PGP_SIG_SUFFIX));
  if (!fsuf)
    return grub_errno;
  ptr = grub_stpcpy (fsuf, io->name);
  grub_memcpy (ptr, GRUB_PGP_SIG_SUFFIX, sizeof (GRUB_PGP_SIG_SUFFIX));

  sig = grub_file_open (fsuf, GRUB_FILE_TYPE_SIGNATURE);
  grub_free (fsuf);
  if (!sig)
    return grub_errno;

  ctxt = grub_malloc (sizeof (*ctxt));
  if (!ctxt)
    {
      grub_file_close (sig);
      return grub_errno;
    }
  err = grub_verify_signature_init (ctxt, sig);
  if (err)
    {
      grub_free (ctxt);
      grub_file_close (sig);
      return err;
    }
  *context = ctxt;
  return GRUB_ERR_NONE;
}

static grub_err_t
grub_pubkey_fini (void *ctxt)
{
  return grub_verify_signature_real (ctxt, NULL);
}

static char *
grub_env_write_sec (struct grub_env_var *var __attribute__ ((unused)),
		    const char *val)
{
  sec = (*val == '1') || (*val == 'e');
  return grub_strdup (sec ? "enforce" : "no");
}

static grub_ssize_t
pseudo_read (struct grub_file *file, char *buf, grub_size_t len)
{
  grub_memcpy (buf, (grub_uint8_t *) file->data + file->offset, len);
  return len;
}


/* Filesystem descriptor.  */
struct grub_fs pseudo_fs =
  {
    .name = "pseudo",
    .fs_read = pseudo_read
  };

struct grub_file_verifier grub_pubkey_verifier =
  {
    .name = "pgp",
    .init = grub_pubkey_init,
    .fini = grub_pubkey_fini,
    .write = grub_pubkey_write,
    .close = grub_pubkey_close,
  };

static grub_extcmd_t cmd, cmd_trust;
static grub_command_t cmd_distrust, cmd_list;

GRUB_MOD_INIT(pgp)
{
  const char *val;
  struct grub_module_header *header;

  val = grub_env_get ("check_signatures");
  if (val && (val[0] == '1' || val[0] == 'e'))
    sec = 1;
  else
    sec = 0;

  grub_register_variable_hook ("check_signatures", 0, grub_env_write_sec);
  grub_env_export ("check_signatures");

  grub_pk_trusted = 0;
  FOR_MODULES (header)
  {
    struct grub_file pseudo_file;
    struct grub_public_key *pk = NULL;

    grub_memset (&pseudo_file, 0, sizeof (pseudo_file));

    /* Not an ELF module, skip.  */
    if (header->type != OBJ_TYPE_GPG_PUBKEY)
      continue;

    pseudo_file.fs = &pseudo_fs;
    pseudo_file.size = (header->size - sizeof (struct grub_module_header));
    pseudo_file.data = (char *) header + sizeof (struct grub_module_header);

    pk = grub_load_public_key (&pseudo_file);
    if (!pk)
      grub_fatal ("error loading initial key: %s\n", grub_errmsg);
    /* As for trust: an empty key could never verify a signature.  */
    if (pk->subkeys == NULL)
      grub_fatal ("error loading initial key: no supported keys\n");

    pk->next = grub_pk_trusted;
    grub_pk_trusted = pk;
  }

  if (!val)
    grub_env_set ("check_signatures", grub_pk_trusted ? "enforce" : "no");

  cmd = grub_register_extcmd ("verify_detached", grub_cmd_verify_signature, 0,
			      N_("[-s|--skip-sig] FILE SIGNATURE_FILE [PUBKEY_FILE]"),
			      N_("Verify detached signature."),
			      options);
  cmd_trust = grub_register_extcmd ("trust", grub_cmd_trust, 0,
				     N_("[-s|--skip-sig] PUBKEY_FILE"),
				     N_("Add PUBKEY_FILE to trusted keys."),
				     options);
  cmd_list = grub_register_command ("list_trusted", grub_cmd_list,
				    0,
				    N_("Show the list of trusted keys."));
  cmd_distrust = grub_register_command ("distrust", grub_cmd_distrust,
					N_("PUBKEY_ID"),
					N_("Remove PUBKEY_ID from trusted keys."));

  grub_verifier_register (&grub_pubkey_verifier);
}

GRUB_MOD_FINI(pgp)
{
  grub_register_variable_hook ("check_signatures", NULL, NULL);
  grub_env_unset ("check_signatures");
  grub_verifier_unregister (&grub_pubkey_verifier);
  grub_unregister_extcmd (cmd);
  grub_unregister_extcmd (cmd_trust);
  grub_unregister_command (cmd_list);
  grub_unregister_command (cmd_distrust);
}
