/* SPDX-License-Identifier: GPL-3.0-or-later */

#ifndef GRUB_TYPES_CPU_HEADER
#define GRUB_TYPES_CPU_HEADER 1
#define GRUB_TARGET_SIZEOF_VOID_P 8
#define GRUB_TARGET_SIZEOF_LONG 8
#define GRUB_TARGET_WORDS_BIGENDIAN 1
/* MMIX loads round down addresses; callers must handle unaligned data. */
#undef GRUB_HAVE_UNALIGNED_ACCESS
#endif
