/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <grub/dl.h>
#include <grub/elf.h>
#include <grub/misc.h>

/* ELF data and instruction fields need not be naturally aligned. */
static void
write_be (grub_uint8_t *p, grub_uint64_t value, unsigned bytes)
{
  while (bytes)
    {
      p[--bytes] = value;
      value >>= 8;
    }
}

static void
absolute_address (grub_uint8_t *p, unsigned reg, grub_uint64_t value)
{
  static const unsigned opcodes[] = { 0xe3, 0xe6, 0xe5, 0xe4 };
  unsigned i;

  for (i = 0; i < 4; i++)
    {
      p[i * 4] = opcodes[i];
      p[i * 4 + 1] = reg;
      write_be (p + i * 4 + 2, value >> (i * 16), 2);
    }
}

grub_err_t
grub_arch_dl_check_header (void *ehdr)
{
  Elf_Ehdr *e = ehdr;

  if (e->e_ident[EI_CLASS] != ELFCLASS64 ||
      e->e_ident[EI_DATA] != ELFDATA2MSB || e->e_machine != EM_MMIX)
    return grub_error (GRUB_ERR_BAD_OS, "invalid MMIX ELF header");
  return GRUB_ERR_NONE;
}

grub_err_t
grub_arch_dl_get_tramp_got_size (const void *ehdr __attribute__ ((unused)),
                               grub_size_t *tramp, grub_size_t *got)
{
  /* LLVM's expandable transfers reserve their long forms inline. */
  *tramp = *got = 0;
  return GRUB_ERR_NONE;
}

grub_err_t
grub_arch_dl_relocate_symbols (grub_dl_t mod, void *ehdr,
                              Elf_Shdr *section, grub_dl_segment_t seg)
{
  Elf_Rela *rel;
  grub_size_t i, count;

  if (section->sh_type != SHT_RELA ||
      section->sh_entsize != sizeof (Elf_Rela) ||
      section->sh_size % sizeof (Elf_Rela) != 0)
    return grub_error (GRUB_ERR_BAD_MODULE, "invalid MMIX relocation table");
  rel = (Elf_Rela *) ((char *) ehdr + section->sh_offset);
  count = section->sh_size / sizeof (*rel);
  for (i = 0; i < count; i++, rel++)
    {
      Elf_Sym *sym;
      grub_uint64_t value;
      grub_uint8_t *p;
      unsigned type = ELF_R_TYPE (rel->r_info), size = 0, bits = 0;
      grub_int64_t delta;

      if (type == R_MMIX_NONE)
        continue;
      switch (type)
        {
        case R_MMIX_8: case R_MMIX_PC_8: size = 1; bits = 8; break;
        case R_MMIX_16: case R_MMIX_PC_16: size = 2; bits = 16; break;
        case R_MMIX_24: case R_MMIX_PC_24: size = 4; bits = 24; break;
        case R_MMIX_32: case R_MMIX_PC_32: size = 4; bits = 32; break;
        case R_MMIX_64: case R_MMIX_PC_64: size = 8; break;
        case R_MMIX_GETA: size = 16; break;
        case R_MMIX_CBRANCH: size = 24; break;
        case R_MMIX_PUSHJ: case R_MMIX_JMP: size = 20; break;
        case R_MMIX_ADDR19: case R_MMIX_ADDR27:
        case R_MMIX_PUSHJ_STUBBABLE: size = 4; break;
        default:
          return grub_error (GRUB_ERR_NOT_IMPLEMENTED_YET,
                             "unsupported MMIX relocation %u", type);
        }
      if (rel->r_offset > seg->size || size > seg->size - rel->r_offset)
        return grub_error (GRUB_ERR_BAD_MODULE, "MMIX relocation outside segment");
      sym = (Elf_Sym *) ((char *) mod->symtab +
                        mod->symsize * ELF_R_SYM (rel->r_info));
      value = sym->st_value + rel->r_addend;
      p = (grub_uint8_t *) seg->addr + rel->r_offset;
      delta = value - (grub_addr_t) p;
      if (type >= R_MMIX_PC_8 && type <= R_MMIX_PC_64)
        value = delta;
      if (bits && value > ((1ULL << bits) - 1) &&
          value < ~((1ULL << bits) - 1))
        return grub_error (GRUB_ERR_BAD_MODULE, "MMIX data relocation overflow");
      if (type >= R_MMIX_8 && type <= R_MMIX_PC_64)
        {
          if (bits == 24)
            write_be (p + 1, value, 3);
          else
            write_be (p, value, size);
          continue;
        }
      if ((type != R_MMIX_GETA && (value & 3)) || ((grub_addr_t) p & 3))
        return grub_error (GRUB_ERR_BAD_MODULE, "unaligned MMIX instruction relocation");
      if (type == R_MMIX_ADDR19 || type == R_MMIX_ADDR27 ||
          type == R_MMIX_PUSHJ_STUBBABLE)
        {
          unsigned width = type == R_MMIX_ADDR27 ? 24 : 16;
          grub_int64_t limit = 1LL << (width + 2);
          if (delta < -limit || delta >= limit)
            return grub_error (GRUB_ERR_BAD_MODULE, "MMIX branch relocation overflow");
          p[0] = (p[0] & 0xfe) | (delta < 0);
          write_be (p + 4 - width / 8, delta / 4, width / 8);
        }
      else if (type == R_MMIX_GETA)
        absolute_address (p, p[1], value);
      else if (type == R_MMIX_CBRANCH)
        {
          /* Invert condition and prediction; skip the absolute jump. */
          p[0] = (p[0] ^ 0x18) & 0xfe;
          write_be (p + 2, 6, 2);
          absolute_address (p + 4, 255, value);
          write_be (p + 20, 0x9fffff00, 4);
        }
      else
        {
          unsigned reg = p[1];
          absolute_address (p, 255, value);
          write_be (p + 16, type == R_MMIX_PUSHJ ?
                    0xbf00ff00 | (reg << 16) : 0x9fffff00, 4);
        }
    }
  return GRUB_ERR_NONE;
}
