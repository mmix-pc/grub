/* SPDX-License-Identifier: GPL-3.0-or-later */

#ifndef KERNEL_CPU_TIME_HEADER
#define KERNEL_CPU_TIME_HEADER 1
static inline void
grub_cpu_idle (void)
{
  /* Keep polling: SYNC 4 would halt with interrupts disabled. */
  __asm__ volatile ("SWYM 0,0,0");
}
#endif
