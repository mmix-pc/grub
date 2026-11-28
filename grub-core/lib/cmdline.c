/* cmdline.c - linux command line handling */
/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2010  Free Software Foundation, Inc.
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

#include <grub/i18n.h>
#include <grub/lib/cmdline.h>
#include <grub/misc.h>
#include <grub/safemath.h>

/* The size of each argument includes its following separator or NUL.  */
static bool
arg_size_overflow (const char *arg, bool *quoted, grub_size_t *size)
{
  *quoted = grub_strchr (arg, ' ') != NULL;
  return grub_add (grub_strlen (arg), *quoted ? 3 : 1, size);
}

grub_size_t
grub_loader_cmdline_size (int argc, char *argv[])
{
  int i;
  grub_size_t size = 0;

  for (i = 0; i < argc; i++)
    {
      bool quoted;
      grub_size_t len;

      if (arg_size_overflow (argv[i], &quoted, &len) || grub_add (size, len, &size))
	{
	  grub_error (GRUB_ERR_OUT_OF_RANGE, N_("command line is too long"));
	  return 0;
	}
    }

  return size ? size : 1;
}

grub_err_t
grub_create_loader_cmdline (int argc, char *argv[], char *buf,
			    grub_size_t size,
			    enum grub_verify_string_type type)
{
  int i;
  char *orig_buf = buf;

  if (size == 0)
    goto too_long;

  for (i = 0; i < argc; i++)
    {
      const char *arg = argv[i];
      bool quoted;
      grub_size_t len;

      if (arg_size_overflow (arg, &quoted, &len) || len > size)
	goto too_long;

      size -= len;

      if (quoted)
	*buf++ = '"';

      while (*arg)
	*buf++ = *arg++;

      if (quoted)
	*buf++ = '"';

      if (i + 1 < argc)
	*buf++ = ' ';
    }

  *buf = '\0';

  return grub_verify_string (orig_buf, type);

 too_long:
  return grub_error (GRUB_ERR_OUT_OF_RANGE, N_("command line is too long"));
}
