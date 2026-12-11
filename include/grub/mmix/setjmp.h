/* SPDX-License-Identifier: GPL-3.0-or-later */

#ifndef GRUB_SETJMP_CPU_HEADER
#define GRUB_SETJMP_CPU_HEADER 1
/* Frame pointer, return address, stack pointer, register stack, return value. */
typedef unsigned long grub_jmp_buf[5];
int grub_setjmp (grub_jmp_buf env) RETURNS_TWICE;
void grub_longjmp (grub_jmp_buf env, int val) __attribute__ ((noreturn));
#endif
