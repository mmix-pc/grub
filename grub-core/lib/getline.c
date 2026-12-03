/* main.c - the normal mode main routine */
/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2000,2001,2002,2003,2005,2006,2007,2008,2009,2013  Free Software Foundation, Inc.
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

#include <grub/normal.h>
#include <grub/file.h>
#include <grub/mm.h>
#include <grub/i18n.h>
#include <grub/safemath.h>

/* Read a line from the file FILE.  */
char *
grub_file_getline (grub_file_t file)
{
  char c;
  grub_size_t pos = 0;
  char *cmdline;
  grub_ssize_t n;
  grub_size_t max_len = 64;

  cmdline = grub_malloc (max_len);
  if (!cmdline)
    return NULL;

  while ((n = grub_file_read (file, &c, 1)) == 1)
    {
      if (c == '\0')
	{
	  grub_error (GRUB_ERR_BAD_FILE_TYPE,
		      N_("unexpected NUL byte in text file"));
	  goto fail;
	}

      if (c == '\n')
	{
	  if (pos > 0 && cmdline[pos - 1] == '\r')
	    pos--;
	  break;
	}

      if (pos + 1 == max_len)
	{
	  char *p;

	  if (grub_mul (max_len, 2, &max_len))
	    {
	      grub_error (GRUB_ERR_OUT_OF_RANGE, N_("line is too long"));
	      goto fail;
	    }
	  p = grub_realloc (cmdline, max_len);
	  if (!p)
	    goto fail;
	  cmdline = p;
	}

      cmdline[pos++] = c;
    }

  if (n < 0)
    goto fail;

  if (n == 0)
    {
      if (file->size != GRUB_FILE_SIZE_UNKNOWN && file->offset < file->size)
	{
	  grub_error (GRUB_ERR_READ_ERROR, N_("premature end of file"));
	  goto fail;
	}
      if (pos == 0)
	goto fail;
    }

  cmdline[pos] = '\0';
  return cmdline;

 fail:
  grub_free (cmdline);
  return NULL;
}
