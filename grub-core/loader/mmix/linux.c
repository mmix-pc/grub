/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <grub/command.h>
#include <grub/dl.h>
#include <grub/elfload.h>
#include <grub/fdt.h>
#include <grub/loader.h>
#include <grub/machine/kernel.h>
#include <grub/mm.h>
#include <grub/cache.h>
#include <grub/lib/cmdline.h>

GRUB_MOD_LICENSE ("GPLv3+");
static grub_dl_t module;
static grub_command_t linux_command;
static void *linux_fdt;
static grub_addr_t linux_entry;

static grub_err_t
unload_kernel (void)
{
  grub_free (linux_fdt);
  linux_fdt = 0;
  linux_entry = 0;
  grub_dl_unref (module);
  return GRUB_ERR_NONE;
}

static grub_err_t
boot_kernel (void)
{
  grub_printf ("MMIX GRUB: entering Linux at 0x%lx\n", linux_entry);
  grub_mmix_enter_linux ((grub_addr_t) linux_fdt & 0x7fffffffffffffffULL,
                         linux_entry);
}

static grub_err_t
linux_cmd (grub_command_t cmd __attribute__ ((unused)), int argc, char **argv)
{
  grub_elf_t elf = 0;
  Elf64_Ehdr *eh;
  Elf64_Phdr *ph;
  void *fdt = 0;
  char *args = 0;
  grub_size_t fdt_size, args_size;
  grub_addr_t entry;
  unsigned i, j;
  int entry_valid = 0, chosen;
  grub_err_t err = GRUB_ERR_NONE;

  if (!argc)
    return grub_error (GRUB_ERR_BAD_ARGUMENT, "Linux image path required");
  elf = grub_elf_open (argv[0], GRUB_FILE_TYPE_LINUX_KERNEL);
  if (!elf)
    return grub_errno;
  eh = &elf->ehdr.ehdr64;
  if (!grub_elf_is_elf64 (elf) || eh->e_ident[EI_DATA] != ELFDATA2MSB ||
      eh->e_type != ET_EXEC || eh->e_machine != EM_MMIX ||
      eh->e_phentsize != sizeof (Elf64_Phdr) || !eh->e_phnum ||
      eh->e_phnum > 128 || eh->e_phoff > elf->file->size ||
      (grub_uint64_t) eh->e_phnum * sizeof (Elf64_Phdr) > elf->file->size - eh->e_phoff)
    { err = grub_error (GRUB_ERR_BAD_OS, "invalid MMIX Linux ELF"); goto out; }
  if (grub_elf64_load_phdrs (elf))
    { err = grub_errno; goto out; }
  ph = elf->phdrs;
  entry = eh->e_entry;
  for (i = 0; i < eh->e_phnum; i++)
    {
      if (ph[i].p_type != PT_LOAD)
        continue;
      /* Reserve low firmware memory and the high GRUB core/heap. */
      if (!ph[i].p_memsz || ph[i].p_paddr < 0x10000 ||
          ph[i].p_paddr >= 0x10000000 ||
          ph[i].p_memsz > 0x10000000 - ph[i].p_paddr ||
          ph[i].p_vaddr != (0x8000000000000000ULL | ph[i].p_paddr) ||
          ph[i].p_filesz > ph[i].p_memsz || ph[i].p_offset > elf->file->size ||
          ph[i].p_filesz > elf->file->size - ph[i].p_offset)
        { err = grub_error (GRUB_ERR_BAD_OS, "invalid MMIX Linux load range"); goto out; }
      if (ph[i].p_align > 1 &&
          ((ph[i].p_align & (ph[i].p_align - 1)) ||
           (ph[i].p_vaddr % ph[i].p_align != ph[i].p_offset % ph[i].p_align)))
        { err = grub_error (GRUB_ERR_BAD_OS, "invalid MMIX Linux segment alignment"); goto out; }
      for (j = 0; j < i; j++)
        if (ph[j].p_type == PT_LOAD &&
            ph[i].p_paddr < ph[j].p_paddr + ph[j].p_memsz &&
            ph[j].p_paddr < ph[i].p_paddr + ph[i].p_memsz)
          { err = grub_error (GRUB_ERR_BAD_OS, "overlapping MMIX Linux segments"); goto out; }
      if ((ph[i].p_flags & PF_X) && !(entry & 3) && ph[i].p_memsz >= 4 &&
          entry >= ph[i].p_vaddr && entry - ph[i].p_vaddr <= ph[i].p_memsz - 4)
        entry_valid = 1;
    }
  if (!entry_valid)
    { err = grub_error (GRUB_ERR_BAD_OS, "invalid MMIX Linux entry"); goto out; }
  args_size = grub_loader_cmdline_size (argc - 1, argv + 1);
  if (args_size > 2048)
    { err = grub_error (GRUB_ERR_BAD_ARGUMENT, "MMIX Linux command line too long"); goto out; }
  args = grub_malloc (args_size);
  if (!args)
    { err = grub_errno; goto out; }
  err = grub_create_loader_cmdline (argc - 1, argv + 1, args, args_size,
                                    GRUB_VERIFY_KERNEL_CMDLINE);
  if (err)
    goto out;
  fdt_size = grub_fdt_get_totalsize (grub_mmix_fdt);
  if (fdt_size > 0x1fe000)
    { err = grub_error (GRUB_ERR_BAD_FIRMWARE, "MMIX FDT exceeds boot limit"); goto out; }
  fdt = grub_memalign (8192, fdt_size + 8192);
  if (!fdt)
    { err = grub_errno; goto out; }
  grub_memcpy (fdt, grub_mmix_fdt, fdt_size);
  grub_fdt_set_totalsize (fdt, fdt_size + 8192);
  chosen = grub_fdt_find_subnode (fdt, 0, "chosen");
  if (chosen < 0 || grub_fdt_set_prop (fdt, chosen, "bootargs", args, grub_strlen (args) + 1))
    { err = grub_error (GRUB_ERR_BAD_FIRMWARE, "cannot set MMIX Linux bootargs"); goto out; }

  /* Do not leave the old loader active if a later disk read fails. */
  grub_loader_unset ();
  for (i = 0; i < eh->e_phnum; i++)
    {
      void *dest;
      if (ph[i].p_type != PT_LOAD)
        continue;
      dest = (void *) ph[i].p_vaddr;
      if (grub_file_seek (elf->file, ph[i].p_offset) == (grub_off_t) -1 ||
          grub_file_read (elf->file, dest, ph[i].p_filesz) != (grub_ssize_t) ph[i].p_filesz)
        { err = grub_error (GRUB_ERR_READ_ERROR, "incomplete MMIX Linux segment"); goto out; }
      grub_memset ((char *) dest + ph[i].p_filesz, 0, ph[i].p_memsz - ph[i].p_filesz);
      grub_arch_sync_caches (dest, ph[i].p_memsz);
    }
  linux_fdt = fdt;
  fdt = 0;
  linux_entry = entry;
  grub_dl_ref (module);
  grub_loader_set (boot_kernel, unload_kernel, GRUB_LOADER_FLAG_NORETURN);
  grub_printf ("MMIX GRUB: loaded %s from disk\n", argv[0]);
out:
  grub_free (args);
  grub_free (fdt);
  grub_elf_close (elf);
  return err;
}

GRUB_MOD_INIT (linux)
{
  module = mod;
  linux_command = grub_register_command ("linux", linux_cmd, "FILE [ARGS...]",
                                         "Load an MMIX Linux ELF from disk.");
}
GRUB_MOD_FINI (linux)
{
  grub_unregister_command (linux_command);
}
