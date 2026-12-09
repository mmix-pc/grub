/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2026 Free Software Foundation, Inc.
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

#include <grub/test.h>
#include <grub/dl.h>
#include <grub/file.h>
#include <grub/fs.h>
#include <grub/mm.h>
#include <grub/normal.h>
#include <grub/procfs.h>

GRUB_MOD_LICENSE ("GPLv3+");

static char *
get_test_text (grub_size_t *size)
{
  const char text[] = "a\r\nb\rc\n\r\n"
    "0123456789012345678901234567890123456789012345678901234567890123456789\n"
    "last\r";

  *size = sizeof (text) - 1;
  return grub_strdup (text);
}

static struct grub_procfs_entry test_text =
{
  .name = "getline-test.txt",
  .get_contents = get_test_text
};

static void
check_line (grub_file_t file, const char *expected)
{
  char *line = grub_file_getline (file);

  grub_test_assert (grub_errno == GRUB_ERR_NONE, "unexpected read error: %s",
		    grub_errmsg);
  grub_test_assert (expected ? line && grub_strcmp (line, expected) == 0 :
		    line == NULL, "unexpected line");
  grub_free (line);
  grub_errno = GRUB_ERR_NONE;
}

/* A reader that stops after one byte, either with EOF or a read error.  */
static grub_ssize_t
short_read (grub_file_t file, char *buf,
            grub_size_t len __attribute__ ((unused)))
{
  if (file->offset == 0)
    {
      *buf = 'x';
      return 1;
    }
  if (file->data)
    {
      grub_error (GRUB_ERR_READ_ERROR, "test read error");
      return -1;
    }
  return 0;
}

static void
check_short_read (grub_off_t size, int read_error, grub_err_t expected)
{
  struct grub_fs fs = { .fs_read = short_read };
  struct grub_file file = { .fs = &fs, .size = size };
  char *line;

  if (read_error)
    file.data = &file;

  grub_errno = GRUB_ERR_NONE;
  line = grub_file_getline (&file);
  if (expected != GRUB_ERR_NONE)
    {
      grub_test_assert (line == NULL, "incomplete line returned");
      grub_test_assert (grub_errno == expected,
			"unexpected read status: %d", grub_errno);
    }
  else
    {
      grub_test_assert (line && grub_strcmp (line, "x") == 0,
			"final line missing");
      grub_test_assert (grub_errno == GRUB_ERR_NONE,
			"unexpected read error: %s", grub_errmsg);
    }
  grub_free (line);
  grub_errno = GRUB_ERR_NONE;
}

static grub_ssize_t
nul_read (grub_file_t file, char *buf,
          grub_size_t len __attribute__ ((unused)))
{
  const char text[] = "x\0y\n";

  *buf = text[file->offset];
  return 1;
}

static void
check_nul (void)
{
  struct grub_fs fs = { .fs_read = nul_read };
  struct grub_file file = { .fs = &fs, .size = 4 };
  char *line;

  grub_errno = GRUB_ERR_NONE;
  line = grub_file_getline (&file);
  grub_test_assert (line == NULL && grub_errno == GRUB_ERR_BAD_FILE_TYPE,
                    "accepted a NUL byte in a text file");
  grub_free (line);
  grub_errno = GRUB_ERR_NONE;
}

static void
getline_test (void)
{
  grub_file_t file;

  grub_procfs_register (test_text.name, &test_text);
  file = grub_file_open ("(proc)/getline-test.txt", GRUB_FILE_TYPE_CONFIG);
  grub_test_assert (file != NULL, "cannot open test file: %s", grub_errmsg);
  if (file)
    {
      check_line (file, "a");
      check_line (file, "b\rc");
      check_line (file, "");
      check_line (file, "0123456789012345678901234567890123456789"
                        "012345678901234567890123456789");
      check_line (file, "last\r");
      check_line (file, NULL);
      grub_file_close (file);
    }
  grub_procfs_unregister (&test_text);
  grub_errno = GRUB_ERR_NONE;

  check_nul ();
  check_short_read (1, 0, GRUB_ERR_NONE);
  check_short_read (2, 0, GRUB_ERR_READ_ERROR);
  check_short_read (2, 1, GRUB_ERR_READ_ERROR);
  check_short_read (GRUB_FILE_SIZE_UNKNOWN, 0, GRUB_ERR_NONE);
  check_short_read (GRUB_FILE_SIZE_UNKNOWN, 1, GRUB_ERR_READ_ERROR);
}

GRUB_FUNCTIONAL_TEST (getline_test, getline_test);
