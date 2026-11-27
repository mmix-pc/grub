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

GRUB_MOD_LICENSE ("GPLv3+");

struct test_input
{
  const char *text;
  grub_off_t error_offset;
};

static grub_ssize_t
read_test_input (grub_file_t file, char *buf, grub_size_t len)
{
  struct test_input *input = file->data;

  if (file->offset == input->error_offset)
    {
      grub_error (GRUB_ERR_READ_ERROR, "test read error");
      return -1;
    }
  grub_memcpy (buf, input->text + file->offset, len);
  return len;
}

static struct grub_fs test_fs = { .fs_read = read_test_input };

static void
check_line (grub_file_t file, const char *expected, grub_err_t error)
{
  char *line;

  grub_errno = GRUB_ERR_NONE;
  line = grub_file_getline (file);
  grub_test_assert (grub_errno == error, "unexpected read error %d", grub_errno);
  grub_test_assert (expected ? line && grub_strcmp (line, expected) == 0 :
		    line == NULL, "unexpected line");
  grub_free (line);
  grub_errno = GRUB_ERR_NONE;
}

static void
getline_test (void)
{
  struct test_input input = { "a\r\nb\rc\n\r\nlast\r", GRUB_FILE_SIZE_UNKNOWN };
  struct grub_file file = { .fs = &test_fs, .data = &input,
			    .size = grub_strlen (input.text) };

  check_line (&file, "a", GRUB_ERR_NONE);
  check_line (&file, "b\rc", GRUB_ERR_NONE);
  check_line (&file, "", GRUB_ERR_NONE);
  check_line (&file, "last\r", GRUB_ERR_NONE);
  check_line (&file, NULL, GRUB_ERR_NONE);

  file.offset = 0;
  input.error_offset = 1;
  check_line (&file, NULL, GRUB_ERR_READ_ERROR);
}

GRUB_FUNCTIONAL_TEST (getline_test, getline_test);
