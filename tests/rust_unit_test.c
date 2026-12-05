/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2026  Free Software Foundation, Inc.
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
 * Runs the example module written in Rust (grub-core/hello_rust) in a host
 * program.  This tests the Rust support of the host tools, which is what file
 * system drivers written in Rust use in grub-fstest, and the grub crate
 * itself, without needing an emulator.
 */

#include <stdlib.h>
#include <string.h>

#include <grub/command.h>
#include <grub/env.h>
#include <grub/err.h>
#include <grub/misc.h>
#include <grub/test.h>

#ifdef GRUB_RUST_UTIL

/* Defined by grub::module! in grub-core/hello_rust/lib.rs.  */
void grub_hello_rust_init (void);
void grub_hello_rust_fini (void);

static char output[256];
static int chunks;
static int split_chunks;

static void
capture (const char *s)
{
  /*
   * The console decodes each string passed to grub_xputs() separately, so a
   * string must not start in the middle of a UTF-8 character.
   */
  if (((unsigned char) s[0] & 0xc0) == 0x80)
    split_chunks++;
  chunks++;
  strncat (output, s, sizeof (output) - strlen (output) - 1);
}

static grub_err_t
run (int argc, const char **argv)
{
  output[0] = '\0';
  chunks = 0;
  split_chunks = 0;
  grub_errno = GRUB_ERR_NONE;
  return grub_command_execute ("rust_hello", argc, (char **) argv);
}

static void
rust_test (void)
{
  void (*saved_xputs) (const char *str) = grub_xputs;
  const char *names[] = { "Alice", "Bob", "Carol" };
  const char *invalid[] = { "\xff" };
  const char *too_long[] = { "ThisNameIsLongerThanThirtyTwoBytes" };
  /*
   * "Hello, " and the first three names and separators are 112 bytes, so the
   * two byte U+00E9 is at offsets 126 and 127, across the end of the
   * 127 bytes which are buffered before calling grub_xputs().
   */
  const char *long_names[] = { "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
			       "BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB",
			       "CCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCC",
			       "DDDDDDDDDDDDDD\xc3\xa9" "DD" };
  grub_err_t err;

  grub_xputs = capture;
  grub_hello_rust_init ();

  grub_test_assert (grub_command_find ("rust_hello") != NULL,
		    "rust_hello was not registered");

  err = run (0, NULL);
  grub_test_assert (err == GRUB_ERR_NONE, "unexpected error %d", err);
  grub_test_assert (strcmp (output, "Hello from Rust!\n") == 0,
		    "unexpected output `%s'", output);

  err = run (3, names);
  grub_test_assert (err == GRUB_ERR_NONE, "unexpected error %d", err);
  grub_test_assert (strcmp (output, "Hello, Alice, Bob and Carol!\n") == 0,
		    "unexpected output `%s'", output);

  /* Invalid UTF-8 is replaced by U+FFFD.  */
  err = run (1, invalid);
  grub_test_assert (err == GRUB_ERR_NONE, "unexpected error %d", err);
  grub_test_assert (strcmp (output, "Hello, \xef\xbf\xbd!\n") == 0,
		    "unexpected output `%s'", output);

  /* Long output is passed to grub_xputs() in pieces, between characters.  */
  err = run (4, long_names);
  grub_test_assert (err == GRUB_ERR_NONE, "unexpected error %d", err);
  grub_test_assert (strcmp (output, "Hello, AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA, "
				    "BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB, "
				    "CCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCC and "
				    "DDDDDDDDDDDDDD\xc3\xa9" "DD!\n") == 0,
		    "unexpected output `%s'", output);
  grub_test_assert (chunks > 1, "output in %d pieces", chunks);
  grub_test_assert (split_chunks == 0, "%d characters split", split_chunks);

  /* Errors are reported like grub_error() does.  */
  err = run (1, too_long);
  grub_test_assert (err == GRUB_ERR_BAD_ARGUMENT, "unexpected error %d", err);
  grub_test_assert (grub_errno == GRUB_ERR_BAD_ARGUMENT,
		    "grub_errno is %d", grub_errno);
  grub_test_assert (strstr (grub_errmsg, "name too long: 34 bytes, at most 32")
		    != NULL, "unexpected error message `%s'", grub_errmsg);
  grub_test_assert (output[0] == '\0', "unexpected output `%s'", output);
  grub_errno = GRUB_ERR_NONE;

  /* Debug output (grub::dprintln!) only appears if enabled.  */
  err = run (2, names);
  grub_test_assert (err == GRUB_ERR_NONE, "unexpected error %d", err);
  grub_test_assert (strstr (output, "rust_hello: ") == NULL,
		    "unexpected debug output `%s'", output);
  grub_env_set ("debug", "rust_hello");
  err = run (2, names);
  grub_env_unset ("debug");
  grub_test_assert (err == GRUB_ERR_NONE, "unexpected error %d", err);
  grub_test_assert (strstr (output, ":rust_hello: 2 names\n"
				    "Hello, Alice and Bob!\n") != NULL,
		    "unexpected output `%s'", output);

  /* Unloading unregisters the command, loading registers it again.  */
  grub_hello_rust_fini ();
  grub_test_assert (grub_command_find ("rust_hello") == NULL,
		    "rust_hello is still registered");
  grub_hello_rust_init ();
  err = run (1, names);
  grub_test_assert (err == GRUB_ERR_NONE, "unexpected error %d", err);
  grub_test_assert (strcmp (output, "Hello, Alice!\n") == 0,
		    "unexpected output `%s'", output);
  grub_hello_rust_fini ();

  grub_xputs = saved_xputs;
}

#else

static void
rust_test (void)
{
  /* Rust is not enabled for the host tools: skip.  */
  exit (77);
}

#endif

GRUB_UNIT_TEST ("rust_unit_test", rust_test);
