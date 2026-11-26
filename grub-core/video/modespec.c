/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2006,2007,2008,2009,2026 Free Software Foundation, Inc.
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
#include <grub/misc.h>
#include <grub/mm.h>
#include <grub/types.h>
#include <grub/video.h>

#include "modespec.h"

static int
parse_modespec_int (const char *str, const char *until, unsigned long max)
{
  const char *end;
  unsigned long parsed;

  parsed = grub_strtoul (str, &end, 0);
  if (grub_errno == GRUB_ERR_NONE && end != str && parsed <= max)
    {
      while (grub_isspace (*end))
	end++;
      if (end == until)
	return parsed;
    }
  return -1;
}

#define PARSED_DEPTH_MASK (GRUB_VIDEO_MODE_TYPE_DEPTH_MASK >> GRUB_VIDEO_MODE_TYPE_DEPTH_POS)

/* Would be rejected as ambiguous hex, but actually used in the wild. */
#define AUTO_ALIAS_NODEPTH "0x0"
#define AUTO_ALIAS_DEPTH "0x0x0"

/* Parse <width>x<height>[x<depth>].  */
grub_err_t
grub_video_parse_modespec (const char *current_mode, int *width,
			   int *height, int *depth)
{
  const char *value, *end;
  const char *param = current_mode;

  end = param + grub_strlen (param);
  *width = *height = *depth = -1;

  if (grub_strcmp (param, "auto") == 0 || grub_strcmp (param, AUTO_ALIAS_NODEPTH) == 0)
    {
      *width = *height = 0;
      return GRUB_ERR_NONE;
    }
  if (grub_strcmp (param, AUTO_ALIAS_DEPTH) == 0)
    {
      *width = *height = *depth = 0;
      return GRUB_ERR_NONE;
    }

  /* Find width value.  */
  value = param;
  param = grub_strchr (param, 'x');
  if (param == NULL)
    return grub_error (GRUB_ERR_BAD_ARGUMENT,
		       N_("invalid video mode specification `%s'"),
		       current_mode);
  *width = parse_modespec_int (value, param, GRUB_INT_MAX);
  if (*width == -1)
    return grub_error (GRUB_ERR_BAD_ARGUMENT,
		       N_("invalid video mode specification `%s'"),
		       current_mode);

  /* Find height value.  */
  param++;
  value = param;
  param = grub_strchr (param, 'x');
  if (param == NULL)
    {
      *height = parse_modespec_int (value, end, GRUB_INT_MAX);
      if (*height == -1)
	return grub_error (GRUB_ERR_BAD_ARGUMENT,
			   N_("invalid video mode specification `%s'"),
			   current_mode);
    }
  else
    {
      /* We have optional color depth value.  */
      *height = parse_modespec_int (value, param, GRUB_INT_MAX);
      if (*height == -1)
	return grub_error (GRUB_ERR_BAD_ARGUMENT,
			   N_("invalid video mode specification `%s'"),
			   current_mode);

      /* Convert color depth value.  */
      param++;
      *depth = parse_modespec_int (param, end, PARSED_DEPTH_MASK);
      if (*depth == -1)
	return grub_error (GRUB_ERR_BAD_ARGUMENT,
			   N_("invalid video mode specification `%s'"),
			   current_mode);
    }
  return GRUB_ERR_NONE;
}
