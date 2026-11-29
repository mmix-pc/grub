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

#include <grub/charset.h>
#include <grub/test.h>

static void
charset_validation_test (void)
{
  static const struct
  {
    const char *str;
    int valid;
  } cases[] =
    {
      {"", 1},
      {"ASCII", 1},
      {"\xc2\x80", 1},
      {"\xdf\xbf", 1},
      {"\xe0\xa0\x80", 1},
      {"\xed\x9f\xbf", 1},
      {"\xee\x80\x80", 1},
      {"\xf0\x90\x80\x80", 1},
      {"\xf4\x8f\xbf\xbf", 1},
      {"\x80", 0},
      {"\xc0\x80", 0},
      {"\xe0\x9f\xbf", 0},
      {"\xf0\x8f\xbf\xbf", 0},
      {"\xed\xa0\x80", 0},
      {"\xed\xbf\xbf", 0},
      {"\xf4\x90\x80\x80", 0},
      {"\xf5\x80\x80\x80", 0},
      {"\xff", 0},
      {"\xc2", 0},
      {"\xe0\xa0", 0},
      {"\xf0\x90\x80", 0},
      {"\xc2" "A", 0}
    };
  grub_size_t i;

  for (i = 0; i < ARRAY_SIZE (cases); i++)
    {
      const grub_uint8_t *str = (const grub_uint8_t *) cases[i].str;
      grub_size_t len = grub_strlen (cases[i].str);

      grub_test_assert (grub_is_valid_utf8 (str, len) == cases[i].valid,
			"unexpected bounded validation result for case %" PRIuGRUB_SIZE,
			i);
      grub_test_assert (grub_is_valid_utf8 (str, -1) == cases[i].valid,
			"unexpected string validation result for case %" PRIuGRUB_SIZE,
			i);
    }
}

static void
utf8_to_utf16_test (void)
{
  const grub_uint8_t invalid[] = { 0xc2, 'A' };
  const grub_uint8_t valid[] = { 'A', 0xc2, 0xa3, 0xf0, 0x9f, 0x98, 0x80 };
  const grub_uint16_t expected[] = { 'A', 0x00a3, 0xd83d, 0xde00 };
  grub_uint16_t dest[ARRAY_SIZE (valid)];
  const grub_uint8_t *end;
  grub_size_t len;

  len = grub_utf8_to_utf16 (dest, ARRAY_SIZE (dest), invalid,
			    sizeof (invalid), &end);
  grub_test_assert (len == 2 && dest[0] == '?' && dest[1] == 'A',
		    "valid byte after an incomplete sequence was lost");
  grub_test_assert (end == invalid + sizeof (invalid),
		    "incorrect end of bounded UTF-8 input");

  len = grub_utf8_to_utf16 (dest, ARRAY_SIZE (dest), valid,
			    sizeof (valid), &end);
  grub_test_assert (len == ARRAY_SIZE (expected)
		    && grub_memcmp (dest, expected, sizeof (expected)) == 0,
		    "incorrect UTF-16 conversion");
  grub_test_assert (end == valid + sizeof (valid),
		    "incorrect end of valid UTF-8 input");
}

static void
utf8_to_ucs4_test (void)
{
  const grub_uint8_t invalid[] = { 0xc2, 'A' };
  grub_uint32_t dest[ARRAY_SIZE (invalid)];
  const grub_uint8_t *end;
  grub_size_t len;

  len = grub_utf8_to_ucs4 (dest, ARRAY_SIZE (dest), invalid,
			   sizeof (invalid), &end);
  grub_test_assert (len == 2 && dest[0] == '?' && dest[1] == 'A',
		    "valid byte after an incomplete sequence was lost");
  grub_test_assert (end == invalid + sizeof (invalid),
		    "incorrect end of bounded UTF-8 input");
}

static void
utf8_scalar_test (void)
{
  static const grub_uint8_t surrogate[] = { 0xed, 0xa0, 0x80 };
  static const grub_uint8_t out_of_range[] = { 0xf4, 0x90, 0x80, 0x80 };
  grub_uint16_t utf16[ARRAY_SIZE (out_of_range)];
  grub_uint32_t ucs4[ARRAY_SIZE (out_of_range)];
  grub_size_t len, i;

  len = grub_utf8_to_utf16 (utf16, ARRAY_SIZE (utf16), surrogate,
			    sizeof (surrogate), NULL);
  grub_test_assert (len != 0, "missing replacement for surrogate");
  for (i = 0; i < len; i++)
    grub_test_assert (utf16[i] == '?', "surrogate decoded as UTF-16");

  len = grub_utf8_to_ucs4 (ucs4, ARRAY_SIZE (ucs4), out_of_range,
			   sizeof (out_of_range), NULL);
  grub_test_assert (len != 0, "missing replacement for invalid scalar");
  for (i = 0; i < len; i++)
    grub_test_assert (ucs4[i] == '?', "invalid scalar decoded as UCS-4");
}

static void
charset_test (void)
{
  charset_validation_test ();
  utf8_to_utf16_test ();
  utf8_to_ucs4_test ();
  utf8_scalar_test ();
}

GRUB_UNIT_TEST ("charset_test", charset_test);
