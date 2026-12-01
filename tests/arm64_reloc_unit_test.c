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
#include <grub/misc.h>
#include <grub/elf.h>
#include <grub/arm64/reloc.h>

static void
arm64_reloc_test (void)
{
  /* ADD and loads addressing byte offset 0xff0 from x1.  */
  static const struct
  {
    grub_uint32_t instruction;
    grub_uint32_t expected;
    unsigned int type;
    bool scaled;
  } cases[] = {
    { 0x91000020, 0x913fc020, R_AARCH64_ADD_ABS_LO12_NC, false },
    { 0x39400020, 0x397fc020, R_AARCH64_LDST8_ABS_LO12_NC, false },
    { 0x79400020, 0x795fe020, R_AARCH64_LDST16_ABS_LO12_NC, true },
    { 0xb9400020, 0xb94ff020, R_AARCH64_LDST32_ABS_LO12_NC, true },
    { 0xf9400020, 0xf947f820, R_AARCH64_LDST64_ABS_LO12_NC, true },
    { 0xf9400020, 0xf947f820, R_AARCH64_LD64_GOT_LO12_NC, true },
    { 0x3dc00020, 0x3dc3fc20, R_AARCH64_LDST128_ABS_LO12_NC, true },
  };
  grub_size_t i;

  for (i = 0; i < ARRAY_SIZE (cases); i++)
    {
      grub_uint32_t instruction = grub_cpu_to_le32 (cases[i].instruction
						  | 0x003ffc00);
      bool ok;

      ok = grub_arm64_set_abs_lo12 (&instruction, 0xfffffffffffffff0ULL,
				   cases[i].type);
      grub_test_assert (ok && grub_le_to_cpu32 (instruction) == cases[i].expected,
			"incorrect low 12-bit relocation for case %lu",
			(unsigned long) i);

      if (cases[i].scaled)
	{
	  ok = grub_arm64_set_abs_lo12 (&instruction, 0xff1, cases[i].type);
	  grub_test_assert (!ok && grub_le_to_cpu32 (instruction) == cases[i].expected,
			    "unaligned relocation changed instruction in case %lu",
			    (unsigned long) i);
	}

      ok = grub_arm64_set_abs_lo12 (&instruction, 0x100000000ULL, cases[i].type);
      grub_test_assert (ok && grub_le_to_cpu32 (instruction) == cases[i].instruction,
			"nonzero immediate for page-aligned address in case %lu",
			(unsigned long) i);
    }
}

GRUB_UNIT_TEST ("arm64_reloc_unit_test", arm64_reloc_test);
