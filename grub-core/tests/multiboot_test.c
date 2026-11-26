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

#include <grub/command.h>
#include <grub/dl.h>
#include <grub/loader.h>
#include <grub/mm.h>
#include <grub/procfs.h>
#include <grub/test.h>
#include <grub/verify.h>

GRUB_MOD_LICENSE ("GPLv3+");

/* Use a file without a Multiboot header to distinguish the two errors.  */
static char *
get_test_kernel (grub_size_t *size)
{
  *size = 64;
  return grub_zalloc (*size);
}

static struct grub_procfs_entry test_kernel =
{
  .name = "multiboot-test-kernel",
  .get_contents = get_test_kernel
};

static grub_err_t
verify_init (grub_file_t file __attribute__ ((unused)),
	     enum grub_file_type type __attribute__ ((unused)),
	     void **context __attribute__ ((unused)),
	     enum grub_verify_flags *flags)
{
  *flags = GRUB_VERIFY_FLAGS_SKIP_VERIFICATION;
  return GRUB_ERR_NONE;
}

static grub_err_t
verify_string (char *str __attribute__ ((unused)),
	       enum grub_verify_string_type type)
{
  if (type == GRUB_VERIFY_KERNEL_CMDLINE)
    return grub_error (GRUB_ERR_BAD_SIGNATURE, "rejected test command line");

  return GRUB_ERR_NONE;
}

static struct grub_file_verifier verifier =
{
  .name = "multiboot_test",
  .init = verify_init,
  .verify_string = verify_string
};

static void
check_load_error (const char *name, grub_err_t expected)
{
  char *argv[] = { (char *) "(proc)/multiboot-test-kernel", (char *) "test" };
  grub_err_t err, saved_errno;

  grub_errno = GRUB_ERR_NONE;
  err = grub_command_execute (name, ARRAY_SIZE (argv), argv);
  saved_errno = grub_errno;
  grub_test_assert (err == expected && saved_errno == expected,
		    "%s: expected error %d, got %d (grub_errno %d)",
		    name, expected, err, saved_errno);
  grub_test_assert (!grub_loader_is_loaded (), "%s: kernel loaded", name);
  grub_loader_unset ();
  grub_errno = GRUB_ERR_NONE;
}

static void
test_init_failure (const char *name)
{
  grub_errno = GRUB_ERR_NONE;
  if (!grub_dl_load (name))
    {
      grub_test_assert (0, "cannot load %s: %s", name, grub_errmsg);
      grub_errno = GRUB_ERR_NONE;
      return;
    }

  check_load_error (name, GRUB_ERR_BAD_ARGUMENT);

  grub_verifier_register (&verifier);
  check_load_error (name, GRUB_ERR_BAD_SIGNATURE);
  grub_verifier_unregister (&verifier);
}

static void
multiboot_test (void)
{
  if (grub_loader_is_loaded ())
    {
      grub_test_assert (0, "kernel already loaded");
      return;
    }

  grub_procfs_register (test_kernel.name, &test_kernel);
#if defined (__i386__) || defined (__x86_64__)
  test_init_failure ("multiboot");
#endif
  test_init_failure ("multiboot2");
  grub_procfs_unregister (&test_kernel);
}

GRUB_FUNCTIONAL_TEST (multiboot_test, multiboot_test);
