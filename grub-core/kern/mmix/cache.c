/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <grub/cache.h>

void
grub_arch_sync_caches (void *address, grub_size_t len)
{
  grub_uint8_t *p = address;

  while (len)
    {
      grub_size_t n = len > 256 ? 256 : len;
      if (n == 256)
        __asm__ volatile ("SYNCD 255,%0,0\n\tSYNCID 255,%0,0"
                          : : "r" (p) : "memory");
      else
        {
          grub_size_t i;
          for (i = 0; i < n; i++)
            __asm__ volatile ("SYNCD 0,%0,0\n\tSYNCID 0,%0,0"
                              : : "r" (p + i) : "memory");
        }
      p += n;
      len -= n;
    }
}

void
grub_arch_sync_dma_caches (volatile void *address, grub_size_t len)
{
  volatile grub_uint8_t *p = address;

  while (len)
    {
      grub_size_t n = len > 256 ? 256 : len;
      if (n == 256)
        __asm__ volatile ("SYNCD 255,%0,0" : : "r" (p) : "memory");
      else
        {
          grub_size_t i;
          for (i = 0; i < n; i++)
            __asm__ volatile ("SYNCD 0,%0,0" : : "r" (p + i) : "memory");
        }
      p += n;
      len -= n;
    }
  __asm__ volatile ("SYNC 1" : : : "memory");
}
