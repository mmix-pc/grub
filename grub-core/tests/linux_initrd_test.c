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

#include <grub/dl.h>
#include <grub/linux.h>
#include <grub/mm.h>
#include <grub/procfs.h>
#include <grub/test.h>

GRUB_MOD_LICENSE ("GPLv3+");

static char *
get_contents (grub_size_t *size)
{
  *size = 1;
  return grub_strdup ("X");
}

static struct grub_procfs_entry entry =
{
  .name = "linux_initrd_test",
  .get_contents = get_contents
};

static void
linux_initrd_test (void)
{
  char paths[][sizeof ("newc:a/bb/w:(proc)/linux_initrd_test")] =
    {
      "newc:a/b/x:(proc)/linux_initrd_test",
      "newc:a/b/y:(proc)/linux_initrd_test",
      "newc:c/b/z:(proc)/linux_initrd_test",
      "newc:a/bb/w:(proc)/linux_initrd_test",
      "(proc)/linux_initrd_test",
      "newc:a/b/q:(proc)/linux_initrd_test"
    };
  char *args[ARRAY_SIZE (paths)];
  /* Expected record offsets in the two newc archives.  */
  static const struct
  {
    grub_size_t offset;
    const char *name;
  } headers[] =
    {
      { 0, "a" },
      { 112, "a/b" },
      { 228, "a/b/x" },
      { 348, "a/b/y" },
      { 468, "c" },
      { 580, "c/b" },
      { 696, "c/b/z" },
      { 816, "a/bb" },
      { 932, "a/bb/w" },
      { 1056, "TRAILER!!!" },
      { 1184, "a" },
      { 1296, "a/b" },
      { 1412, "a/b/q" },
      { 1532, "TRAILER!!!" }
    };
  static const grub_size_t data_offsets[] =
    { 344, 464, 812, 1052, 1180, 1528 };
  const grub_size_t expected_size = 1656;
  struct grub_linux_initrd_context ctx;
  char *buf;
  grub_size_t i;
  grub_err_t err;

  for (i = 0; i < ARRAY_SIZE (paths); i++)
    args[i] = paths[i];

  grub_errno = GRUB_ERR_NONE;
  grub_procfs_register (entry.name, &entry);
  err = grub_initrd_init (ARRAY_SIZE (args), args, &ctx);
  grub_test_assert (err == GRUB_ERR_NONE, "cannot prepare initrd: %s",
		    grub_errmsg);
  if (err)
    goto out;

  grub_test_assert (grub_get_initrd_size (&ctx) == expected_size,
		    "incorrect initrd size");
  if (grub_get_initrd_size (&ctx) != expected_size)
    goto out;

  buf = grub_malloc (expected_size + 4);
  grub_test_assert (buf != NULL, "cannot allocate initrd");
  if (!buf)
    goto out;

  grub_memset (buf, 0xff, expected_size + 4);
  err = grub_initrd_load (&ctx, buf);
  grub_test_assert (err == GRUB_ERR_NONE, "cannot load initrd: %s",
		    grub_errmsg);
  if (err == GRUB_ERR_NONE)
    {
      for (i = 0; i < ARRAY_SIZE (headers); i++)
	{
	  const char *header = buf + headers[i].offset;
	  const char *name = headers[i].name;

	  grub_test_assert (grub_memcmp (header, "070701", 6) == 0,
			    "incorrect newc magic for %s", name);
	  grub_test_assert (grub_memcmp (header + 110, name,
					 grub_strlen (name) + 1) == 0,
			    "incorrect newc name for %s", name);
	}
      for (i = 0; i < ARRAY_SIZE (data_offsets); i++)
	grub_test_assert (grub_memcmp (buf + data_offsets[i], "X\0\0\0", 4) == 0,
			  "incorrect initrd contents or padding at %" PRIuGRUB_SIZE,
			  data_offsets[i]);
      grub_test_assert (grub_memcmp (buf + expected_size, "\xff\xff\xff\xff", 4) == 0,
			"initrd extends beyond its calculated size");
    }
  grub_free (buf);
  grub_error (GRUB_ERR_TEST_FAILURE, "initrd preparation error");
  err = grub_initrd_close (&ctx);
  grub_test_assert (err == GRUB_ERR_TEST_FAILURE,
		    "closing the initrd lost the pending error");
  grub_errno = GRUB_ERR_NONE;

 out:
  grub_initrd_close (&ctx);
  grub_procfs_unregister (&entry);
  grub_errno = GRUB_ERR_NONE;
}

GRUB_FUNCTIONAL_TEST (linux_initrd_test, linux_initrd_test);
