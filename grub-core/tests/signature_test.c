/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2013  Free Software Foundation, Inc.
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

#include <grub/time.h>
#include <grub/misc.h>
#include <grub/dl.h>
#include <grub/command.h>
#include <grub/env.h>
#include <grub/test.h>
#include <grub/mm.h>
#include <grub/procfs.h>

#include "signatures.h"
#include "pgp_mldsa_signatures.h"
#include "pgp_mldsa87_signatures.h"

GRUB_MOD_LICENSE ("GPLv3+");

#define CREATE_PROC_SIGFILE(_name, _fname)               \
  static char *                                          \
  get_##_name (grub_size_t *sz)                          \
  {                                                      \
    char *ret;                                           \
    *sz = sizeof (_name);                                \
    ret = grub_malloc (sizeof (_name));                  \
    if (ret)                                             \
      grub_memcpy (ret, (_name), sizeof (_name));        \
    return ret;                                          \
  }                                                      \
  static struct grub_procfs_entry _name##_entry =        \
  {                                                      \
    .name = _fname,                                      \
    .get_contents = get_##_name                          \
  }

CREATE_PROC_SIGFILE (hi_dsa_sig, "hi_dsa.sig");
CREATE_PROC_SIGFILE (hi_dsa_pub, "hi_dsa.pub");
CREATE_PROC_SIGFILE (hi_rsa_sig, "hi_rsa.sig");
CREATE_PROC_SIGFILE (hi_rsa_pub, "hi_rsa.pub");
CREATE_PROC_SIGFILE (hi_rsa_sequoia_sig, "hi_rsa_sequoia.sig");
CREATE_PROC_SIGFILE (hi_rsa_sequoia_pub, "hi_rsa_sequoia.pub");
CREATE_PROC_SIGFILE (rsa_secret_key, "rsa_secret.key");
CREATE_PROC_SIGFILE (pgp_v6_rsa_pub, "pgp_v6_rsa.pub");
CREATE_PROC_SIGFILE (pgp_v6_ed25519_rsa_pub, "pgp_v6_ed25519_rsa.pub");
CREATE_PROC_SIGFILE (pgp_v6_bad_len_pub, "pgp_v6_bad_len.pub");
CREATE_PROC_SIGFILE (pgp_v4_rsa_pub, "pgp_v4_rsa.pub");
CREATE_PROC_SIGFILE (hi_pgp_v6_primary_sha256_sig, "hi_pgp_v6_primary_sha256.sig");
CREATE_PROC_SIGFILE (hi_pgp_v6_primary_keyid_sig, "hi_pgp_v6_primary_keyid.sig");
CREATE_PROC_SIGFILE (hi_pgp_v6_subkey_sha512_sig, "hi_pgp_v6_subkey_sha512.sig");
CREATE_PROC_SIGFILE (hi_pgp_v6_subkey_sha3_256_sig, "hi_pgp_v6_subkey_sha3_256.sig");
CREATE_PROC_SIGFILE (hi_pgp_v4_rsa_sig, "hi_pgp_v4_rsa.sig");
CREATE_PROC_SIGFILE (hi_pgp_v6_sig_v4_key_sig, "hi_pgp_v6_sig_v4_key.sig");
CREATE_PROC_SIGFILE (hi_pgp_v4_sig_v6_key_sig, "hi_pgp_v4_sig_v6_key.sig");
CREATE_PROC_SIGFILE (pgp_v4_dsa_pub, "pgp_v4_dsa.pub");
CREATE_PROC_SIGFILE (pgp_v6_dsa_pub, "pgp_v6_dsa.pub");
CREATE_PROC_SIGFILE (pgp_v6_dsa_rsa_pub, "pgp_v6_dsa_rsa.pub");
CREATE_PROC_SIGFILE (hi_pgp_v4_dsa_sig, "hi_pgp_v4_dsa.sig");
CREATE_PROC_SIGFILE (hi_pgp_v6_dsa_sig, "hi_pgp_v6_dsa.sig");
CREATE_PROC_SIGFILE (hi_pgp_v4_dsa_claim_rsa_key_sig, "hi_pgp_v4_dsa_claim_rsa_key.sig");
CREATE_PROC_SIGFILE (hi_pgp_v4_rsa_claim_dsa_key_sig, "hi_pgp_v4_rsa_claim_dsa_key.sig");
CREATE_PROC_SIGFILE (hi_pgp_v4_rsa_sign_only_sig, "hi_pgp_v4_rsa_sign_only.sig");
CREATE_PROC_SIGFILE (hi_pgp_v4_md5_sig, "hi_pgp_v4_md5.sig");
CREATE_PROC_SIGFILE (pgp_v4_collide_a_pub, "pgp_v4_collide_a.pub");
CREATE_PROC_SIGFILE (pgp_v4_collide_b_pub, "pgp_v4_collide_b.pub");
CREATE_PROC_SIGFILE (pgp_mldsa65_ed25519_pub, "pgp_mldsa65_ed25519.pub");
CREATE_PROC_SIGFILE (pgp_mldsa65_ed25519_bad_len_pub,
		     "pgp_mldsa65_ed25519_bad_len.pub");
CREATE_PROC_SIGFILE (pgp_v4_mldsa65_ed25519_pub, "pgp_v4_mldsa65_ed25519.pub");
CREATE_PROC_SIGFILE (hi_mldsa65_ed25519_sig, "hi_mldsa65_ed25519.sig");
CREATE_PROC_SIGFILE (hi_mldsa65_ed25519_bad_eddsa_sig,
		     "hi_mldsa65_ed25519_bad_eddsa.sig");
CREATE_PROC_SIGFILE (hi_mldsa65_ed25519_bad_mldsa_sig,
		     "hi_mldsa65_ed25519_bad_mldsa.sig");
CREATE_PROC_SIGFILE (hi_mldsa65_ed25519_eddsa_only_sig,
		     "hi_mldsa65_ed25519_eddsa_only.sig");
CREATE_PROC_SIGFILE (hi_mldsa65_ed25519_native_eddsa_sig,
		     "hi_mldsa65_ed25519_native_eddsa.sig");
CREATE_PROC_SIGFILE (hi_mldsa65_ed25519_sha224_sig,
		     "hi_mldsa65_ed25519_sha224.sig");
CREATE_PROC_SIGFILE (hi_mldsa65_ed25519_claim_rsa_sig,
		     "hi_mldsa65_ed25519_claim_rsa.sig");
CREATE_PROC_SIGFILE (hi_pgp_v4_mldsa65_ed25519_sig,
		     "hi_pgp_v4_mldsa65_ed25519.sig");
CREATE_PROC_SIGFILE (pgp_mldsa87_ed448_pub, "pgp_mldsa87_ed448.pub");
CREATE_PROC_SIGFILE (pgp_v4_mldsa87_ed448_pub, "pgp_v4_mldsa87_ed448.pub");
CREATE_PROC_SIGFILE (pgp_mldsa87_ed448_rfc9980_pub,
		     "pgp_mldsa87_ed448_rfc9980.pub");
CREATE_PROC_SIGFILE (hi_mldsa87_ed448_sig, "hi_mldsa87_ed448.sig");
CREATE_PROC_SIGFILE (hi_mldsa87_ed448_bad_eddsa_sig,
		     "hi_mldsa87_ed448_bad_eddsa.sig");
CREATE_PROC_SIGFILE (hi_mldsa87_ed448_bad_mldsa_sig,
		     "hi_mldsa87_ed448_bad_mldsa.sig");
CREATE_PROC_SIGFILE (hi_mldsa87_ed448_native_eddsa_sig,
		     "hi_mldsa87_ed448_native_eddsa.sig");

/*
 * Identifiers of the keys in signatures.h, as printed by
 * gen_pgp_v6_testdata.py when it generated the v6 vectors.  Short key IDs
 * and key IDs are the end of a v4 fingerprint and the start of a v6 one.
 */
#define PGP_V6_RSA_SHORT_KEYID		"70ba7589"
#define PGP_V6_RSA_SUBKEY_SHORT_KEYID	"69005d81"
#define PGP_V6_DSA_SHORT_KEYID		"143b29ec"
#define PGP_V6_RSA_FPR			\
  "70ba 7589 1e84 a310 02aa fcca 20a5 423b " \
  "af2c e41c 644f 1ed1 c6a0 3e83 0edb d270"
#define PGP_V6_RSA_SUBKEY_KEYID		"69005d8141cc9cd8"
#define PGP_V6_RSA_KEYID_LOW32		"1e84a310"
#define PGP_V4_RSA_SHORT_KEYID		"0b5d177e"
#define PGP_V4_RSA_KEYID		"2eda68c90b5d177e"
#define PGP_V4_RSA_FPR_GROUPS		\
  "bc7a", "8ad7", "127f", "1a48", "e46b", \
  "df4a", "2eda", "68c9", "0b5d", "177e"
#define PGP_V4_COLLIDE_SHORT_KEYID	"6377f6b3"
#define PGP_V4_COLLIDE_A_KEYID		"3170c8a66377f6b3"

/*
 * Short key ID of the ML-DSA-65+Ed25519 signing subkey in
 * pgp_mldsa65_ed25519_pub, as printed by gen_pgp_mldsa_testdata.py.
 */
#define PGP_MLDSA65_ED25519_SHORT_KEYID	"9698b61d"

/*
 * Short key ID of the ML-DSA-87+Ed448 signing subkey in pgp_mldsa87_ed448_pub,
 * as printed by gen_pgp_mldsa_testdata.py, and the primary key fingerprint of
 * RFC 9980, Appendix A.4.1, as the RFC gives it.
 */
#define PGP_MLDSA87_ED448_SHORT_KEYID	"a35271c9"
#define PGP_RFC9980_A4_FPR \
  "0d7a8be1410cd68eed4845ab487b4b4c" \
  "faecd8ebad1a1166a84230499200ee20"

static struct grub_procfs_entry *pgp_v6_entries[] =
  {
    &pgp_v6_rsa_pub_entry,
    &pgp_v6_ed25519_rsa_pub_entry,
    &pgp_v6_bad_len_pub_entry,
    &pgp_v4_rsa_pub_entry,
    &hi_pgp_v6_primary_sha256_sig_entry,
    &hi_pgp_v6_primary_keyid_sig_entry,
    &hi_pgp_v6_subkey_sha512_sig_entry,
    &hi_pgp_v6_subkey_sha3_256_sig_entry,
    &hi_pgp_v4_rsa_sig_entry,
    &hi_pgp_v6_sig_v4_key_sig_entry,
    &hi_pgp_v4_sig_v6_key_sig_entry,
    &pgp_v4_dsa_pub_entry,
    &pgp_v6_dsa_pub_entry,
    &pgp_v6_dsa_rsa_pub_entry,
    &hi_pgp_v4_dsa_sig_entry,
    &hi_pgp_v6_dsa_sig_entry,
    &hi_pgp_v4_dsa_claim_rsa_key_sig_entry,
    &hi_pgp_v4_rsa_claim_dsa_key_sig_entry,
    &hi_pgp_v4_rsa_sign_only_sig_entry,
    &hi_pgp_v4_md5_sig_entry,
    &pgp_v4_collide_a_pub_entry,
    &pgp_v4_collide_b_pub_entry,
  };

static struct grub_procfs_entry *pgp_mldsa_entries[] =
  {
    &pgp_mldsa65_ed25519_pub_entry,
    &pgp_mldsa65_ed25519_bad_len_pub_entry,
    &pgp_v4_mldsa65_ed25519_pub_entry,
    &hi_mldsa65_ed25519_sig_entry,
    &hi_mldsa65_ed25519_bad_eddsa_sig_entry,
    &hi_mldsa65_ed25519_bad_mldsa_sig_entry,
    &hi_mldsa65_ed25519_eddsa_only_sig_entry,
    &hi_mldsa65_ed25519_native_eddsa_sig_entry,
    &hi_mldsa65_ed25519_sha224_sig_entry,
    &hi_mldsa65_ed25519_claim_rsa_sig_entry,
    &hi_pgp_v4_mldsa65_ed25519_sig_entry,
  };

static struct grub_procfs_entry *pgp_mldsa87_entries[] =
  {
    &pgp_mldsa87_ed448_pub_entry,
    &pgp_v4_mldsa87_ed448_pub_entry,
    &pgp_mldsa87_ed448_rfc9980_pub_entry,
    &hi_mldsa87_ed448_sig_entry,
    &hi_mldsa87_ed448_bad_eddsa_sig_entry,
    &hi_mldsa87_ed448_bad_mldsa_sig_entry,
    &hi_mldsa87_ed448_native_eddsa_sig_entry,
  };

static char *
get_hi (grub_size_t *sz)
{
  *sz = 3;
  return grub_strdup ("hi\n");
}

struct grub_procfs_entry hi =
{
  .name = "hi",
  .get_contents = get_hi
};

static char *
get_hj (grub_size_t *sz)
{
  *sz = 3;
  return grub_strdup ("hj\n");
}

struct grub_procfs_entry hj =
{
  .name = "hj",
  .get_contents = get_hj
};

/*
 * Run command NAME and check its result.  If EXPECT_MSG is not NULL, the
 * error message must also contain it, to tell apart failures that return
 * the same error code.
 */
static void
do_cmd (const char *name, int argc, char **args, grub_err_t expect_result,
	const char *expect_msg)
{
  grub_command_t cmd;
  grub_err_t err;

  cmd = grub_command_find (name);
  if (!cmd)
    {
      grub_test_assert (0, "can't find command `%s'", name);
      return;
    }
  err = (cmd->func) (cmd, argc, args);

  grub_test_assert (err == expect_result,
		    "`%s' failed: %d: %s", name, grub_errno, grub_errmsg);
  if (expect_msg != NULL)
    grub_test_assert (grub_strstr (grub_errmsg, expect_msg) != NULL,
		      "`%s': expected error containing `%s', got: %s",
		      name, expect_msg, grub_errmsg);
  grub_errno = GRUB_ERR_NONE;
}

/* With PUB set to NULL, the signature is checked against the trusted keys.  */
static void
do_verify_msg (const char *f, const char *sig, const char *pub,
	       grub_err_t expect_result, const char *expect_msg)
{
  char *args[] = { (char *) f, (char *) sig,
		   (char *) pub, NULL };

  do_cmd ("verify_detached", pub ? 3 : 2, args, expect_result, expect_msg);
}

static void
do_verify (const char *f, const char *sig, const char *pub, grub_err_t expect_result)
{
  do_verify_msg (f, sig, pub, expect_result, NULL);
}

/* distrust key identifiers.  Needs the pgp_v6_entries files.  */
static void
pgp_distrust_test (void)
{
  char *trust_v6_args[] = { (char *) "--skip-sig",
			    (char *) "(proc)/pgp_v6_rsa.pub", NULL };
  char *trust_v4_args[] = { (char *) "--skip-sig",
			    (char *) "(proc)/pgp_v4_rsa.pub", NULL };
  char *trust_a_args[] = { (char *) "--skip-sig",
			   (char *) "(proc)/pgp_v4_collide_a.pub", NULL };
  char *trust_b_args[] = { (char *) "--skip-sig",
			   (char *) "(proc)/pgp_v4_collide_b.pub", NULL };
  char *v6_fpr_args[] = { (char *) PGP_V6_RSA_FPR, NULL };
  char *v6_keyid_args[] = { (char *) PGP_V6_RSA_SUBKEY_KEYID, NULL };
  char *v6_low32_args[] = { (char *) PGP_V6_RSA_KEYID_LOW32, NULL };
  const char *v4_fpr_args[] = { PGP_V4_RSA_FPR_GROUPS, NULL };
  char *v4_keyid_args[] = { (char *) PGP_V4_RSA_KEYID, NULL };
  char *v4_short_args[] = { (char *) PGP_V4_RSA_SHORT_KEYID, NULL };
  char *collide_args[] = { (char *) PGP_V4_COLLIDE_SHORT_KEYID, NULL };
  char *collide_a_args[] = { (char *) PGP_V4_COLLIDE_A_KEYID, NULL };
  char *too_short_args[] = { (char *) "1234567", NULL };
  char *hex_prefix_args[] = { (char *) "0x" PGP_V4_RSA_SHORT_KEYID, NULL };
  char *not_hex_args[] = { (char *) "1234567g", NULL };

  /*
   * A v6 key ID is the start of the fingerprint, so the end of the key ID
   * does not identify the key.  The full fingerprint does, with the spaces
   * list_trusted prints.
   */
  do_cmd ("trust", 2, trust_v6_args, GRUB_ERR_NONE, NULL);
  do_cmd ("distrust", 1, v6_low32_args, GRUB_ERR_BAD_SIGNATURE, "not found");
  do_cmd ("distrust", 1, v6_fpr_args, GRUB_ERR_NONE, NULL);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v6_subkey_sha512.sig", NULL,
	     GRUB_ERR_BAD_SIGNATURE);

  /* The 64-bit key ID of a subkey removes the whole key file.  */
  do_cmd ("trust", 2, trust_v6_args, GRUB_ERR_NONE, NULL);
  do_cmd ("distrust", 1, v6_keyid_args, GRUB_ERR_NONE, NULL);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v6_primary_sha256.sig", NULL,
	     GRUB_ERR_BAD_SIGNATURE);

  /*
   * V4 key identifiers are the end of the fingerprint.  The fingerprint
   * groups may also be separate arguments.
   */
  do_cmd ("trust", 2, trust_v4_args, GRUB_ERR_NONE, NULL);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v4_rsa.sig", NULL, GRUB_ERR_NONE);
  do_cmd ("distrust", ARRAY_SIZE (v4_fpr_args) - 1, (char **) v4_fpr_args,
	  GRUB_ERR_NONE, NULL);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v4_rsa.sig", NULL,
	     GRUB_ERR_BAD_SIGNATURE);
  do_cmd ("trust", 2, trust_v4_args, GRUB_ERR_NONE, NULL);
  do_cmd ("distrust", 1, v4_keyid_args, GRUB_ERR_NONE, NULL);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v4_rsa.sig", NULL,
	     GRUB_ERR_BAD_SIGNATURE);

  /* A key trusted twice is removed both times.  */
  do_cmd ("trust", 2, trust_v4_args, GRUB_ERR_NONE, NULL);
  do_cmd ("trust", 2, trust_v4_args, GRUB_ERR_NONE, NULL);
  do_cmd ("distrust", 1, v4_short_args, GRUB_ERR_NONE, NULL);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v4_rsa.sig", NULL,
	     GRUB_ERR_BAD_SIGNATURE);

  /* A "0x" prefix, as earlier versions of GRUB accepted, is ignored.  */
  do_cmd ("trust", 2, trust_v4_args, GRUB_ERR_NONE, NULL);
  do_cmd ("distrust", 1, hex_prefix_args, GRUB_ERR_NONE, NULL);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v4_rsa.sig", NULL,
	     GRUB_ERR_BAD_SIGNATURE);

  do_cmd ("distrust", 1, too_short_args, GRUB_ERR_BAD_ARGUMENT,
	  "at least 8");
  do_cmd ("distrust", 1, not_hex_args, GRUB_ERR_BAD_ARGUMENT,
	  "invalid key ID");

  /*
   * Two different keys with the same short key ID: the short key ID is
   * refused, and a longer identifier picks one.
   */
  do_cmd ("trust", 2, trust_a_args, GRUB_ERR_NONE, NULL);
  do_cmd ("trust", 2, trust_b_args, GRUB_ERR_NONE, NULL);
  do_cmd ("distrust", 1, collide_args, GRUB_ERR_BAD_ARGUMENT,
	  "more than one");
  do_cmd ("distrust", 1, collide_a_args, GRUB_ERR_NONE, NULL);
  do_cmd ("distrust", 1, collide_args, GRUB_ERR_NONE, NULL);
  do_cmd ("distrust", 1, collide_args, GRUB_ERR_BAD_SIGNATURE, "not found");
}

static void
pgp_v6_test (void)
{
  char *trust_args[] = { (char *) "--skip-sig", (char *) "(proc)/pgp_v6_rsa.pub", NULL };
  char *distrust_args[] = { (char *) PGP_V6_RSA_SHORT_KEYID, NULL };
  char *trust_dsa_args[] = { (char *) "--skip-sig", (char *) "(proc)/pgp_v6_dsa.pub", NULL };
  char *trust_dsa_rsa_args[] = { (char *) "--skip-sig", (char *) "(proc)/pgp_v6_dsa_rsa.pub", NULL };
  char *distrust_dsa_args[] = { (char *) PGP_V6_DSA_SHORT_KEYID, NULL };
  char *distrust_subkey_args[] = { (char *) PGP_V6_RSA_SUBKEY_SHORT_KEYID, NULL };
  grub_size_t i;

  for (i = 0; i < ARRAY_SIZE (pgp_v6_entries); i++)
    grub_procfs_register (pgp_v6_entries[i]->name, pgp_v6_entries[i]);

  /* V6 signatures by the primary key and by the subkey of a v6 key.  */
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v6_primary_sha256.sig",
	     "(proc)/pgp_v6_rsa.pub", GRUB_ERR_NONE);
  do_verify ("(proc)/hj", "(proc)/hi_pgp_v6_primary_sha256.sig",
	     "(proc)/pgp_v6_rsa.pub", GRUB_ERR_BAD_SIGNATURE);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v6_primary_keyid.sig",
	     "(proc)/pgp_v6_rsa.pub", GRUB_ERR_NONE);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v6_subkey_sha512.sig",
	     "(proc)/pgp_v6_rsa.pub", GRUB_ERR_NONE);
  do_verify ("(proc)/hj", "(proc)/hi_pgp_v6_subkey_sha512.sig",
	     "(proc)/pgp_v6_rsa.pub", GRUB_ERR_BAD_SIGNATURE);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v6_subkey_sha3_256.sig",
	     "(proc)/pgp_v6_rsa.pub", GRUB_ERR_NONE);

  /* The Ed25519 primary key is unsupported and must be skipped cleanly.  */
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v6_subkey_sha512.sig",
	     "(proc)/pgp_v6_ed25519_rsa.pub", GRUB_ERR_NONE);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v6_primary_sha256.sig",
	     "(proc)/pgp_v6_ed25519_rsa.pub", GRUB_ERR_BAD_SIGNATURE);

  /* A wrong v6 key material length fails at key loading.  */
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v6_primary_sha256.sig",
	     "(proc)/pgp_v6_bad_len.pub", GRUB_ERR_BAD_SIGNATURE);

  /* Signature and key versions must match.  */
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v4_rsa.sig",
	     "(proc)/pgp_v4_rsa.pub", GRUB_ERR_NONE);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v6_sig_v4_key.sig",
	     "(proc)/pgp_v4_rsa.pub", GRUB_ERR_BAD_SIGNATURE);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v4_sig_v6_key.sig",
	     "(proc)/pgp_v6_rsa.pub", GRUB_ERR_BAD_SIGNATURE);

  /*
   * DSA is accepted for v4 only.  The v4 key and signature use the same DSA
   * key material as the v6 ones, so the v6 failure is due to the version.
   */
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v4_dsa.sig",
	     "(proc)/pgp_v4_dsa.pub", GRUB_ERR_NONE);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v6_dsa.sig",
	     "(proc)/pgp_v6_dsa.pub", GRUB_ERR_BAD_SIGNATURE);

  /* Trusting a file with no supported keys fails and adds nothing.  */
  do_cmd ("trust", 2, trust_dsa_args, GRUB_ERR_BAD_FILE_TYPE,
	  "no supported keys");

  /* A v6 DSA key is skipped; other keys in the same file still load.  */
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v6_subkey_sha512.sig",
	     "(proc)/pgp_v6_dsa_rsa.pub", GRUB_ERR_NONE);
  do_cmd ("trust", 2, trust_dsa_rsa_args, GRUB_ERR_NONE, NULL);
  do_cmd ("distrust", 1, distrust_dsa_args, GRUB_ERR_BAD_SIGNATURE, NULL);
  do_cmd ("distrust", 1, distrust_subkey_args, GRUB_ERR_NONE, NULL);

  /*
   * The signature's public-key algorithm must match the key's.  Otherwise
   * the key's MPIs would be given to the wrong verifier; for a DSA signature
   * and an RSA key, two of them would be NULL.  The error message shows the
   * check rejected them, rather than the verifier.
   */
  do_verify_msg ("(proc)/hi", "(proc)/hi_pgp_v4_dsa_claim_rsa_key.sig",
		 "(proc)/pgp_v4_rsa.pub", GRUB_ERR_BAD_SIGNATURE,
		 "does not match key algorithm");
  do_verify_msg ("(proc)/hi", "(proc)/hi_pgp_v4_rsa_claim_dsa_key.sig",
		 "(proc)/pgp_v4_dsa.pub", GRUB_ERR_BAD_SIGNATURE,
		 "does not match key algorithm");
  /* RSA and RSA Sign-Only keys have the same key material.  */
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v4_rsa_sign_only.sig",
	     "(proc)/pgp_v4_rsa.pub", GRUB_ERR_NONE);

  /*
   * MD5 signatures are rejected (RFC 9580, section 9.5).  The same key's
   * SHA2-256 signature, hi_pgp_v4_rsa.sig, verifies above.
   */
  do_verify_msg ("(proc)/hi", "(proc)/hi_pgp_v4_md5.sig",
		 "(proc)/pgp_v4_rsa.pub", GRUB_ERR_BAD_SIGNATURE,
		 "MD5 signatures are not accepted");

  /* Trusted key store: trust, verify, distrust by v6 short key ID.  */
  do_cmd ("trust", 2, trust_args, GRUB_ERR_NONE, NULL);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v6_subkey_sha512.sig", NULL,
	     GRUB_ERR_NONE);
  do_cmd ("distrust", 1, distrust_args, GRUB_ERR_NONE, NULL);
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v6_subkey_sha512.sig", NULL,
	     GRUB_ERR_BAD_SIGNATURE);

  pgp_distrust_test ();

  for (i = 0; i < ARRAY_SIZE (pgp_v6_entries); i++)
    grub_procfs_unregister (pgp_v6_entries[i]);
}

/* Composite ML-DSA-65+Ed25519 keys and signatures (RFC 9980).  */
static void
pgp_mldsa_test (void)
{
  char *trust_args[] = { (char *) "--skip-sig",
			 (char *) "(proc)/pgp_mldsa65_ed25519.pub", NULL };
  char *trust_v4_args[] = { (char *) "--skip-sig",
			    (char *) "(proc)/pgp_v4_mldsa65_ed25519.pub",
			    NULL };
  char *distrust_args[] = { (char *) PGP_MLDSA65_ED25519_SHORT_KEYID, NULL };
  grub_size_t i;

  for (i = 0; i < ARRAY_SIZE (pgp_mldsa_entries); i++)
    grub_procfs_register (pgp_mldsa_entries[i]->name, pgp_mldsa_entries[i]);

  /*
   * A signature made by sq, with the key packets of the sq certificate.  The
   * certificate also has an ML-KEM-768+X25519 subkey, which is skipped.
   */
  do_verify ("(proc)/hi", "(proc)/hi_mldsa65_ed25519.sig",
	     "(proc)/pgp_mldsa65_ed25519.pub", GRUB_ERR_NONE);
  do_verify ("(proc)/hj", "(proc)/hi_mldsa65_ed25519.sig",
	     "(proc)/pgp_mldsa65_ed25519.pub", GRUB_ERR_BAD_SIGNATURE);

  /* Both component signatures must be valid (RFC 9980, section 5.2.3).  */
  do_verify ("(proc)/hi", "(proc)/hi_mldsa65_ed25519_bad_eddsa.sig",
	     "(proc)/pgp_mldsa65_ed25519.pub", GRUB_ERR_BAD_SIGNATURE);
  do_verify ("(proc)/hi", "(proc)/hi_mldsa65_ed25519_bad_mldsa.sig",
	     "(proc)/pgp_mldsa65_ed25519.pub", GRUB_ERR_BAD_SIGNATURE);

  /*
   * The Ed25519 component never verifies on its own: not as a composite
   * signature without the ML-DSA component, and not as a native Ed25519
   * signature, even one made with the composite key's Ed25519 secret key.
   */
  do_verify ("(proc)/hi", "(proc)/hi_mldsa65_ed25519_eddsa_only.sig",
	     "(proc)/pgp_mldsa65_ed25519.pub", GRUB_ERR_BAD_SIGNATURE);
  do_verify ("(proc)/hi", "(proc)/hi_mldsa65_ed25519_native_eddsa.sig",
	     "(proc)/pgp_mldsa65_ed25519.pub", GRUB_ERR_BAD_SIGNATURE);

  /* The digest must be at least 256 bits (RFC 9980, section 5.3.1).  */
  do_verify_msg ("(proc)/hi", "(proc)/hi_mldsa65_ed25519_sha224.sig",
		 "(proc)/pgp_mldsa65_ed25519.pub", GRUB_ERR_BAD_SIGNATURE,
		 "too short");

  /* An RSA signature naming the composite key as issuer.  */
  do_verify_msg ("(proc)/hi", "(proc)/hi_mldsa65_ed25519_claim_rsa.sig",
		 "(proc)/pgp_mldsa65_ed25519.pub", GRUB_ERR_BAD_SIGNATURE,
		 "does not match key algorithm");

  /* Composite key material has a fixed length.  */
  do_verify ("(proc)/hi", "(proc)/hi_mldsa65_ed25519.sig",
	     "(proc)/pgp_mldsa65_ed25519_bad_len.pub", GRUB_ERR_BAD_SIGNATURE);

  /* Composite keys and signatures are v6 only (RFC 9980, section 5.3).  */
  do_cmd ("trust", 2, trust_v4_args, GRUB_ERR_BAD_FILE_TYPE,
	  "no supported keys");
  do_verify ("(proc)/hi", "(proc)/hi_pgp_v4_mldsa65_ed25519.sig",
	     "(proc)/pgp_v4_mldsa65_ed25519.pub", GRUB_ERR_BAD_SIGNATURE);

  /*
   * Trusted key store, as used by check_signatures=enforce: the native
   * Ed25519 signature is still rejected while the composite key is trusted.
   */
  do_cmd ("trust", 2, trust_args, GRUB_ERR_NONE, NULL);
  do_verify ("(proc)/hi", "(proc)/hi_mldsa65_ed25519.sig", NULL,
	     GRUB_ERR_NONE);
  do_verify ("(proc)/hi", "(proc)/hi_mldsa65_ed25519_native_eddsa.sig", NULL,
	     GRUB_ERR_BAD_SIGNATURE);
  do_cmd ("distrust", 1, distrust_args, GRUB_ERR_NONE, NULL);
  do_verify ("(proc)/hi", "(proc)/hi_mldsa65_ed25519.sig", NULL,
	     GRUB_ERR_BAD_SIGNATURE);

  for (i = 0; i < ARRAY_SIZE (pgp_mldsa_entries); i++)
    grub_procfs_unregister (pgp_mldsa_entries[i]);
}

/*
 * Composite ML-DSA-87+Ed448 keys and signatures (RFC 9980).  The checks that
 * do not depend on the algorithm are tested by pgp_mldsa_test.
 */
static void
pgp_mldsa87_test (void)
{
  char *trust_args[] = { (char *) "--skip-sig",
			 (char *) "(proc)/pgp_mldsa87_ed448.pub", NULL };
  char *trust_v4_args[] = { (char *) "--skip-sig",
			    (char *) "(proc)/pgp_v4_mldsa87_ed448.pub", NULL };
  char *trust_rfc_args[] = { (char *) "--skip-sig",
			     (char *) "(proc)/pgp_mldsa87_ed448_rfc9980.pub",
			     NULL };
  char *distrust_args[] = { (char *) PGP_MLDSA87_ED448_SHORT_KEYID, NULL };
  char *distrust_rfc_args[] = { (char *) PGP_RFC9980_A4_FPR, NULL };
  grub_size_t i;

  for (i = 0; i < ARRAY_SIZE (pgp_mldsa87_entries); i++)
    grub_procfs_register (pgp_mldsa87_entries[i]->name,
			  pgp_mldsa87_entries[i]);

  /* A signature made by sq.  */
  do_verify ("(proc)/hi", "(proc)/hi_mldsa87_ed448.sig",
	     "(proc)/pgp_mldsa87_ed448.pub", GRUB_ERR_NONE);
  do_verify ("(proc)/hj", "(proc)/hi_mldsa87_ed448.sig",
	     "(proc)/pgp_mldsa87_ed448.pub", GRUB_ERR_BAD_SIGNATURE);

  /* Both component signatures must be valid (RFC 9980, section 5.2.3).  */
  do_verify ("(proc)/hi", "(proc)/hi_mldsa87_ed448_bad_eddsa.sig",
	     "(proc)/pgp_mldsa87_ed448.pub", GRUB_ERR_BAD_SIGNATURE);
  do_verify ("(proc)/hi", "(proc)/hi_mldsa87_ed448_bad_mldsa.sig",
	     "(proc)/pgp_mldsa87_ed448.pub", GRUB_ERR_BAD_SIGNATURE);

  /* A native Ed448 signature made with the composite key's Ed448 secret.  */
  do_verify ("(proc)/hi", "(proc)/hi_mldsa87_ed448_native_eddsa.sig",
	     "(proc)/pgp_mldsa87_ed448.pub", GRUB_ERR_BAD_SIGNATURE);

  /* Composite keys are v6 only (RFC 9980, section 5.3).  */
  do_cmd ("trust", 2, trust_v4_args, GRUB_ERR_BAD_FILE_TYPE,
	  "no supported keys");

  /* Trusted key store, as used by check_signatures=enforce.  */
  do_cmd ("trust", 2, trust_args, GRUB_ERR_NONE, NULL);
  do_verify ("(proc)/hi", "(proc)/hi_mldsa87_ed448.sig", NULL,
	     GRUB_ERR_NONE);
  do_verify ("(proc)/hi", "(proc)/hi_mldsa87_ed448_native_eddsa.sig", NULL,
	     GRUB_ERR_BAD_SIGNATURE);
  do_cmd ("distrust", 1, distrust_args, GRUB_ERR_NONE, NULL);
  do_verify ("(proc)/hi", "(proc)/hi_mldsa87_ed448.sig", NULL,
	     GRUB_ERR_BAD_SIGNATURE);

  /*
   * The sample key of RFC 9980, Appendix A.4: distrust finds it by the
   * fingerprint the RFC gives, so GRUB computes the same fingerprint.
   */
  do_cmd ("trust", 2, trust_rfc_args, GRUB_ERR_NONE, NULL);
  do_cmd ("distrust", 1, distrust_rfc_args, GRUB_ERR_NONE, NULL);
  do_cmd ("distrust", 1, distrust_rfc_args, GRUB_ERR_BAD_SIGNATURE,
	  "not found");

  for (i = 0; i < ARRAY_SIZE (pgp_mldsa87_entries); i++)
    grub_procfs_unregister (pgp_mldsa87_entries[i]);
}

static void
signature_test (void)
{
  grub_procfs_register ("hi", &hi);
  grub_procfs_register ("hj", &hj);
  grub_procfs_register ("hi_dsa.pub", &hi_dsa_pub_entry);
  grub_procfs_register ("hi_dsa.sig", &hi_dsa_sig_entry);
  grub_procfs_register ("hi_rsa.pub", &hi_rsa_pub_entry);
  grub_procfs_register ("hi_rsa.sig", &hi_rsa_sig_entry);
  grub_procfs_register ("hi_rsa_sequoia.pub", &hi_rsa_sequoia_pub_entry);
  grub_procfs_register ("hi_rsa_sequoia.sig", &hi_rsa_sequoia_sig_entry);
  grub_procfs_register ("rsa_secret.key", &rsa_secret_key_entry);

  do_verify ("(proc)/hi", "(proc)/hi_dsa.sig", "(proc)/hi_dsa.pub",
             GRUB_ERR_NONE);
  do_verify ("(proc)/hi", "(proc)/hi_dsa.sig", "(proc)/hi_dsa.pub",
             GRUB_ERR_NONE);
  do_verify ("(proc)/hj", "(proc)/hi_dsa.sig", "(proc)/hi_dsa.pub",
             GRUB_ERR_BAD_SIGNATURE);

  do_verify ("(proc)/hi", "(proc)/hi_rsa.sig", "(proc)/hi_rsa.pub",
             GRUB_ERR_NONE);
  do_verify ("(proc)/hj", "(proc)/hi_rsa.sig", "(proc)/hi_rsa.pub",
             GRUB_ERR_BAD_SIGNATURE);

  /*
   * RSA key/signature generated by Sequoia-PGP. These have somewhat different
   * format compared to GnuPG output: packet headers use "new format" encoding
   * and signature packet has the key ID in the hashed data subsection.
   */
  do_verify ("(proc)/hi", "(proc)/hi_rsa_sequoia.sig", "(proc)/hi_rsa_sequoia.pub",
             GRUB_ERR_NONE);
  do_verify ("(proc)/hj", "(proc)/hi_rsa_sequoia.sig", "(proc)/hi_rsa_sequoia.pub",
             GRUB_ERR_BAD_SIGNATURE);

  /*
   * Using a key file with secret key should fail. We don't create a separate
   * .sig file because failure is expected at the key loading phase.
   */
  do_verify ("(proc)/hi", "(proc)/hi_rsa.sig", "(proc)/rsa_secret.key",
             GRUB_ERR_BAD_FILE_TYPE);

  pgp_v6_test ();
  pgp_mldsa_test ();
  pgp_mldsa87_test ();

  grub_procfs_unregister (&hi);
  grub_procfs_unregister (&hj);
  grub_procfs_unregister (&hi_dsa_sig_entry);
  grub_procfs_unregister (&hi_dsa_pub_entry);
  grub_procfs_unregister (&hi_rsa_sig_entry);
  grub_procfs_unregister (&hi_rsa_pub_entry);
  grub_procfs_unregister (&hi_rsa_sequoia_sig_entry);
  grub_procfs_unregister (&hi_rsa_sequoia_pub_entry);
  grub_procfs_unregister (&rsa_secret_key_entry);
}

GRUB_FUNCTIONAL_TEST (signature_test, signature_test);
