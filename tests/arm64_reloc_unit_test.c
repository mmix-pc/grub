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
#include <grub/misc.h>
#include <grub/elf.h>
#include <grub/arm64/reloc.h>

static void
arm64_adrp_test (void)
{
  /* ADRP x7 with page displacements spanning the signed 21-bit field.  */
  static const struct
  {
    grub_int64_t offset;
    grub_uint32_t expected;
  } cases[] = {
    { -0x100000000LL, 0x90800007 },
    { -0x80001000LL, 0xf0bfffe7 },
    { -0x80000000LL, 0x90c00007 },
    { -0x1000, 0xf0ffffe7 },
    { 0, 0x90000007 },
    { 0x1000, 0xb0000007 },
    { 0x7ffff000, 0xf03fffe7 },
    { 0x80000000LL, 0x90400007 },
    { 0xfffff000LL, 0xf07fffe7 },
  };
  grub_size_t i;

  for (i = 0; i < ARRAY_SIZE (cases); i++)
    {
      grub_uint32_t instruction = grub_cpu_to_le32 (0xf0ffffe7);

      grub_test_assert (grub_arm64_check_hi21_signed (cases[i].offset),
			"valid ADRP displacement rejected in case %lu",
			(unsigned long) i);
      grub_arm64_set_hi21 (&instruction, cases[i].offset);
      grub_test_assert (grub_le_to_cpu32 (instruction) == cases[i].expected,
			"incorrect ADRP immediate in case %lu",
			(unsigned long) i);
    }

  grub_test_assert (!grub_arm64_check_hi21_signed (-0x100001000LL),
		    "ADRP displacement below minimum accepted");
  grub_test_assert (!grub_arm64_check_hi21_signed (0x100000000LL),
		    "ADRP displacement above maximum accepted");
}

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

static void
arm64_got_test (void)
{
  grub_uint64_t got[4];
  grub_uint64_t *end = got;
  grub_uint64_t *first, *second, *entry;

  /* A zero-valued address is an ordinary entry, not an unused slot.  */
  first = grub_arm64_get_got_entry (got, &end, 0);
  second = grub_arm64_get_got_entry (got, &end, 0x123456789abcdef0ULL);
  grub_test_assert (first == got && second == got + 1 && end == got + 2,
		    "distinct addresses did not receive distinct GOT entries");
  grub_test_assert (grub_le_to_cpu64 (got[0]) == 0
		    && grub_le_to_cpu64 (got[1]) == 0x123456789abcdef0ULL,
		    "incorrect GOT contents");

  entry = grub_arm64_get_got_entry (got, &end, 0x123456789abcdef0ULL);
  grub_test_assert (entry == second && end == got + 2,
		    "repeated nonzero address allocated another entry");
  entry = grub_arm64_get_got_entry (got, &end, 0);
  grub_test_assert (entry == first && end == got + 2,
		    "repeated zero address allocated another entry");

  entry = grub_arm64_get_got_entry (got, &end, 0x123456789abcdef8ULL);
  grub_test_assert (entry == got + 2 && end == got + 3,
		    "different addend did not receive a distinct entry");
  entry = grub_arm64_get_got_entry (got, &end, 0x123456789abcdef0ULL);
  grub_test_assert (entry == second && end == got + 3,
		    "later reference did not reuse existing GOT entry");
}

static void
arm64_got_size_test (void)
{
  struct
  {
    Elf64_Ehdr header;
    Elf64_Shdr sections[2];
    Elf64_Rela relocations[3];
  } elf = { 0 };
  grub_size_t tramp, got;

  elf.header.e_shoff = grub_cpu_to_le64 ((char *) elf.sections - (char *) &elf);
  elf.header.e_shnum = grub_cpu_to_le16 (ARRAY_SIZE (elf.sections));
  elf.header.e_shentsize = grub_cpu_to_le16 (sizeof (elf.sections[0]));
  elf.sections[1].sh_type = grub_cpu_to_le32 (SHT_RELA);
  elf.sections[1].sh_offset = grub_cpu_to_le64 ((char *) elf.relocations - (char *) &elf);
  elf.sections[1].sh_size = grub_cpu_to_le64 (sizeof (elf.relocations));
  elf.sections[1].sh_entsize = grub_cpu_to_le64 (sizeof (elf.relocations[0]));
  elf.relocations[0].r_info = grub_cpu_to_le64 (ELF64_R_INFO (1, R_AARCH64_LD64_GOT_LO12_NC));
  elf.relocations[1].r_info = grub_cpu_to_le64 (ELF64_R_INFO (2, R_AARCH64_ADR_GOT_PAGE));
  elf.relocations[2].r_info = grub_cpu_to_le64 (ELF64_R_INFO (3, R_AARCH64_CALL26));

  grub_test_assert (grub_arm64_dl_get_tramp_got_size (&elf, &tramp, &got) == GRUB_ERR_NONE,
		    "GOT sizing failed");
  grub_test_assert (got == 2 * sizeof (grub_uint64_t),
		    "GOT sizing omitted a relocation");
  grub_test_assert (tramp == sizeof (struct grub_arm64_trampoline),
		    "incorrect trampoline size");
}

static void
arm64_reloc_unit_test (void)
{
  arm64_adrp_test ();
  arm64_reloc_test ();
  arm64_got_test ();
  arm64_got_size_test ();
}

GRUB_UNIT_TEST ("arm64_reloc_unit_test", arm64_reloc_unit_test);
