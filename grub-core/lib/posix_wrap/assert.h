/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2009, 2010  Free Software Foundation, Inc.
 *
 *  GRUB is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  GRUB is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with GRUB.  If not, see <http://www.gnu.org/licenses/>.
 */

#if defined (GRUB_UTIL) || !defined (GRUB_MACHINE)
/*
 * These builds include gnulib's config-util.h, whose static_assert shim
 * includes <assert.h> while <grub/symbol.h> is still being read, so this
 * must not pull in GRUB headers. Use the C library's assert instead. This
 * is deliberately outside the include guard: the shim undefines assert,
 * and a later #include <assert.h> has to define it again.
 */
#include_next <assert.h>
#else

#ifndef GRUB_POSIX_ASSERT_H
#define GRUB_POSIX_ASSERT_H	1

#include <grub/misc.h>

#define assert(x) assert_real(__FILE__, __LINE__, x)

static inline void
assert_real (const char *file, int line, int cond)
{
  if (!cond)
    grub_printf ("Assertion failed at %s:%d\n", file, line);
}

#endif

#endif
