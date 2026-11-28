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
#include <grub/mm.h>
#include <grub/normal.h>
#include <grub/procfs.h>

GRUB_MOD_LICENSE ("GPLv3+");

static char *
get_test_text (grub_size_t *size)
{
  const char text[] = "a\r\nb\rc\n\r\nlast\r";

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
      check_line (file, "last\r");
      check_line (file, NULL);
      grub_file_close (file);
    }
  grub_procfs_unregister (&test_text);
  grub_errno = GRUB_ERR_NONE;
}

GRUB_FUNCTIONAL_TEST (getline_test, getline_test);
