/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2026 Free Software Foundation, Inc.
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

#include <grub/test.h>
#include <grub/types.h>

#include "../grub-core/video/modespec.h"

static void
video_modespec_test (void)
{
  static const struct
  {
    const char *input;
    int width, height, depth;
  } valid[] = {
    { "auto", 0, 0, -1 },
    { "0x0", 0, 0, -1 },
    { "0x0x0", 0, 0, -1 },
    { "1024x768", 1024, 768, -1 },

    /* Whitespace is allowed */
    { "1024x768 ", 1024, 768, -1 },
    { "1024 x 768 x 32 ", 1024, 768, 32 },
    { "1024\t x\t768\t", 1024, 768, -1 },

    { "02000x01400", 1024, 768, -1 },     /* octal */
    { "1024x768x0x20", 1024, 768, 32 },   /* hex */
    { "1024x768x32", 1024, 768, 32 },
    { "1024x768x255", 1024, 768, 255 },
    { "2147483647x2147483647", GRUB_INT_MAX, GRUB_INT_MAX, -1 },
    { "2147483647x2147483647x255", GRUB_INT_MAX, GRUB_INT_MAX, 255 },
  };
  static const char *const invalid[] = {
    "x768",                 /* missing width */
    "1024x",                /* missing height */
    "1024x768x",            /* missing depth  */
    "01920x1080",           /* octal contains 9 */
    "abc1024x768",          /* leading garbage */

    /* ambiguous: is 0x a hex prefix, or is x a field separator?  */
    "0x1080",
    "0x1080x32",
    "1024x0x32",

    /* trailing garbage */
    "1024foox768",
    "1024x768foox32",
    "1024x768foo",
    "1024x768x32foo"

    /* out of range */,
    "2147483648x768",
    "1024x2147483648",
    "1024x768x256",
    "18446744073709551616x768", /* above 64-bit  */
  };
  grub_size_t i;
  grub_err_t err;
  int width, height, depth;

  for (i = 0; i < ARRAY_SIZE (valid); i++)
    {
      grub_errno = GRUB_ERR_NONE;
      err = grub_video_parse_modespec (valid[i].input, &width, &height, &depth);
      grub_test_assert (err == GRUB_ERR_NONE, "Could not parse `%s'", valid[i].input);
      grub_test_assert (width == valid[i].width && height == valid[i].height
			&& depth == valid[i].depth,
			"`%s': expected %dx%dx%d, got %dx%dx%d", valid[i].input,
			valid[i].width, valid[i].height, valid[i].depth, width, height, depth);
    }

  for (i = 0; i < ARRAY_SIZE (invalid); i++)
    {
      grub_errno = GRUB_ERR_NONE;
      err = grub_video_parse_modespec (invalid[i], &width, &height, &depth);
      grub_test_assert (err == GRUB_ERR_BAD_ARGUMENT, "Accepted invalid mode `%s'", invalid[i]);
    }
  grub_errno = GRUB_ERR_NONE;
}

GRUB_UNIT_TEST ("video_modespec_unit_test", video_modespec_test);
