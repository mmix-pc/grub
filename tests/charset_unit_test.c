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
			    sizeof (surrogate), 0);
  grub_test_assert (len != 0, "missing replacement for surrogate");
  for (i = 0; i < len; i++)
    grub_test_assert (utf16[i] == '?', "surrogate decoded as UTF-16");

  len = grub_utf8_to_ucs4 (ucs4, ARRAY_SIZE (ucs4), out_of_range,
			   sizeof (out_of_range), 0);
  grub_test_assert (len != 0, "missing replacement for invalid scalar");
  for (i = 0; i < len; i++)
    grub_test_assert (ucs4[i] == '?', "invalid scalar decoded as UCS-4");
}

static void
utf8_prefix_test (void)
{
  static const struct
  {
    const grub_uint8_t bytes[2];
    unsigned int len;
  } invalid[] =
    {
      {{0xc0}, 1}, {{0xf5}, 1}, {{0xff}, 1},
      {{0xe0, 0x9f}, 2}, {{0xed, 0xa0}, 2},
      {{0xf0, 0x8f}, 2}, {{0xf4, 0x90}, 2}
    };
  grub_size_t i;

  for (i = 0; i < ARRAY_SIZE (invalid); i++)
    {
      grub_uint32_t code = 0;
      int count = 0;
      unsigned int j;

      for (j = 0; j + 1 < invalid[i].len; j++)
	grub_test_assert (grub_utf8_process (invalid[i].bytes[j], &code,
					    &count), "rejected a valid prefix");
      grub_test_assert (!grub_utf8_process (invalid[i].bytes[j], &code,
					     &count) && count == 0,
			"accepted invalid prefix %" PRIuGRUB_SIZE, i);
    }
}

static void
utf8_conversion_boundaries_test (void)
{
  static const grub_uint8_t truncated[] = { 'A', 0xf0, 0x90, 0x80 };
  static const grub_uint8_t terminated[] = { 0xe0, 0xa0, 0 };
  static const grub_uint8_t invalid[] = { 0xed, 0xa0, 0x80, 'B' };
  static const grub_uint8_t supplementary[] = { 'A', 0xf0, 0x90, 0x80, 0x80 };
  grub_uint16_t utf16[4];
  grub_uint32_t ucs4[4];
  const grub_uint8_t *end;
  grub_size_t len;

  len = grub_utf8_to_utf16 (utf16, ARRAY_SIZE (utf16), truncated,
			    sizeof (truncated), &end);
  grub_test_assert (len == 2 && utf16[0] == 'A' && utf16[1] == '?'
		    && end == truncated + sizeof (truncated),
		    "lost truncated UTF-8 input in UTF-16 conversion");
  len = grub_utf8_to_ucs4 (ucs4, ARRAY_SIZE (ucs4), truncated,
			   sizeof (truncated), &end);
  grub_test_assert (len == 2 && ucs4[0] == 'A' && ucs4[1] == '?'
		    && end == truncated + sizeof (truncated),
		    "lost truncated UTF-8 input in UCS-4 conversion");
  len = grub_utf8_to_utf16 (utf16, ARRAY_SIZE (utf16), terminated,
			    -1, &end);
  grub_test_assert (len == 1 && utf16[0] == '?'
		    && end == terminated + sizeof (terminated),
		    "incorrect null-terminated UTF-8 conversion");
  len = grub_utf8_to_ucs4 (ucs4, ARRAY_SIZE (ucs4), terminated,
			   -1, &end);
  grub_test_assert (len == 1 && ucs4[0] == '?'
		    && end == terminated + sizeof (terminated),
		    "incorrect null-terminated UCS-4 conversion");
  len = grub_utf8_to_utf16 (utf16, ARRAY_SIZE (utf16), invalid,
			    sizeof (invalid), &end);
  grub_test_assert (len == 4 && utf16[0] == '?' && utf16[1] == '?'
		    && utf16[2] == '?' && utf16[3] == 'B'
		    && end == invalid + sizeof (invalid),
		    "incorrect replacement of invalid UTF-8 prefixes");
  len = grub_utf8_to_ucs4 (ucs4, ARRAY_SIZE (ucs4), invalid,
			   sizeof (invalid), &end);
  grub_test_assert (len == 4 && ucs4[0] == '?' && ucs4[1] == '?'
		    && ucs4[2] == '?' && ucs4[3] == 'B'
		    && end == invalid + sizeof (invalid),
		    "incorrect replacement of invalid UTF-8 prefixes");
  utf16[1] = 0x1234;
  len = grub_utf8_to_utf16 (utf16, 2, supplementary,
			    sizeof (supplementary), &end);
  grub_test_assert (len == 1 && utf16[0] == 'A' && utf16[1] == 0x1234
		    && end == supplementary + 1,
		    "consumed a scalar that could not fit in UTF-16");
  len = grub_utf8_to_utf16 (utf16, 2, end, sizeof (supplementary) - 1,
			    &end);
  grub_test_assert (len == 2 && utf16[0] == 0xd800 && utf16[1] == 0xdc00
		    && end == supplementary + sizeof (supplementary),
		    "could not resume UTF-16 conversion");
}

static void
ucs4_to_utf8_test (void)
{
  static const grub_uint32_t src[] =
    { 0x7f, 0x80, 0x800, 0xd800, 0xdfff, 0x10ffff, 0x110000, 0xffffffff };
  static const grub_uint8_t expected[] =
    { 0x7f, 0xc2, 0x80, 0xe0, 0xa0, 0x80, '?', '?',
      0xf4, 0x8f, 0xbf, 0xbf, '?', '?', 0 };
  grub_uint8_t dest[sizeof (expected)];
  grub_size_t len;

  grub_test_assert (grub_get_num_of_utf8_bytes (src, ARRAY_SIZE (src))
		    == sizeof (expected) - 1, "incorrect UTF-8 length");
  grub_memset (dest, 0x7f, sizeof (dest));
  len = grub_ucs4_to_utf8 (src, ARRAY_SIZE (src), dest, 0);
  grub_test_assert (len == 0 && dest[0] == 0x7f,
		    "write to a zero-sized destination");
  len = grub_ucs4_to_utf8 (src, ARRAY_SIZE (src), dest, sizeof (dest));
  grub_test_assert (len == sizeof (expected) - 1
		    && grub_memcmp (dest, expected, sizeof (expected)) == 0,
		    "incorrect UTF-8 encoding");
  grub_test_assert (grub_encode_utf8_character (dest, dest + sizeof (dest),
					       0x110000) == -1,
		    "encoded a value beyond Unicode's maximum");
}

static void
charset_test (void)
{
  charset_validation_test ();
  utf8_to_utf16_test ();
  utf8_to_ucs4_test ();
  utf8_scalar_test ();
  utf8_prefix_test ();
  utf8_conversion_boundaries_test ();
  ucs4_to_utf8_test ();
}

GRUB_UNIT_TEST ("charset_test", charset_test);
