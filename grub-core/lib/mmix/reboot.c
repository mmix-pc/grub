/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <grub/misc.h>
#include <grub/kernel.h>
#include <grub/machine/kernel.h>
#include <grub/loader.h>
void
grub_reboot (void)
{
  grub_machine_fini (GRUB_LOADER_FLAG_NORETURN);
  *(volatile grub_uint32_t *) GRUB_MMIX_POWER_COMMAND = GRUB_MMIX_POWER_RESET;
  for (;;)
    __asm__ volatile ("SYNC 4");
}
