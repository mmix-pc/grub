/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright © 2026 coopi <coldsideofyourpillow@disroot.org>
 *
 *  GRUB is free software: you can redistribute it and/or modify it under the
 *  terms of the GNU General Public License as published by the Free Software
 *  Foundation, either version 3 of the License, or (at your option) any later
 *  version.
 *
 *  GRUB is distributed in the hope that it will be useful, but WITHOUT ANY
 *  WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 *  FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
 *  details.
 *
 *  You should have received a copy of the GNU General Public License along with
 *  GRUB.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <grub/lib/cmdline.h>
#include <grub/test.h>

GRUB_MOD_LICENSE ("GPLv3+");

static unsigned int verified;

static grub_err_t
verify_string (char *str __attribute__ ((unused)),
	       enum grub_verify_string_type type)
{
  if (type == GRUB_VERIFY_KERNEL_CMDLINE)
    verified++;
  return GRUB_ERR_NONE;
}

static struct grub_file_verifier verifier =
{
  .name = "loader_cmdline_test",
  .verify_string = verify_string
};

static void
check_cmdline (int argc, char *argv[], const char *expected)
{
  grub_size_t required = grub_strlen (expected) + 1;
  grub_size_t size;
  char buf[64], guard[64];

  grub_memset (guard, 0x7f, sizeof (guard));

  grub_test_assert (grub_loader_cmdline_size (argc, argv) == required,
		    "incorrect size for '%s'", expected);

  for (size = 0; size <= required + 1; size++)
    {
      grub_err_t err;

      grub_memset (buf, 0x7f, sizeof (buf));
      grub_errno = GRUB_ERR_NONE;
      verified = 0;
      err = grub_create_loader_cmdline (argc, argv, buf, size,
				       GRUB_VERIFY_KERNEL_CMDLINE);
      if (size < required)
	{
	  grub_test_assert (err == GRUB_ERR_OUT_OF_RANGE,
			    "accepted '%s' with size %lu", expected,
			    (unsigned long) size);
	  grub_test_assert (verified == 0, "verified incomplete command line");
	}
      else
	{
	  grub_test_assert (err == GRUB_ERR_NONE, "serialization failed");
	  grub_test_assert (grub_memcmp (buf, expected, required) == 0,
			    "incorrect command line for '%s'", expected);
	  grub_test_assert (verified == 1, "command line not verified once");
	}
      grub_test_assert (grub_memcmp (buf + size, guard,
				     sizeof (buf) - size) == 0,
			"write beyond size %lu", (unsigned long) size);
    }
  grub_errno = GRUB_ERR_NONE;
}

static void
loader_cmdline_test (void)
{
  char *empty[] = { (char *) "" };
  char *word[] = { (char *) "quiet" };
  char *words[] = { (char *) "quiet", (char *) "splash" };
  char *quoted[] = { (char *) "a b", (char *) "c" };
  char *trailing_empty[] = { (char *) "a", (char *) "" };
  char *two_empty[] = { (char *) "", (char *) "" };
  char *mixed[] = { (char *) "", (char *) " a  b ", (char *) "c", (char *) "" };
  char *tab[] = { (char *) "a\tb" };

  grub_verifier_register (&verifier);
  check_cmdline (0, NULL, "");
  check_cmdline (1, empty, "");
  check_cmdline (1, word, "quiet");
  check_cmdline (2, words, "quiet splash");
  check_cmdline (2, quoted, "\"a b\" c");
  check_cmdline (2, trailing_empty, "a ");
  check_cmdline (2, two_empty, " ");
  check_cmdline (4, mixed, " \" a  b \" c ");
  check_cmdline (1, tab, "a\tb");
  grub_verifier_unregister (&verifier);
}

GRUB_FUNCTIONAL_TEST (loader_cmdline_test, loader_cmdline_test);
