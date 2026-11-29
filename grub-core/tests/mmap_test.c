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

#include <grub/dl.h>
#include <grub/memory.h>
#include <grub/test.h>

GRUB_MOD_LICENSE ("GPLv3+");

struct mmap_test_ctx
{
  grub_uint64_t end;
  unsigned count;
#ifdef GRUB_MACHINE_PCBIOS
  int handle;
#endif
};

static int
check_region (grub_uint64_t addr, grub_uint64_t size,
	      grub_memory_type_t type __attribute__ ((unused)), void *data)
{
  struct mmap_test_ctx *ctx = data;

  grub_test_assert (size != 0 && addr >= ctx->end,
		    "memory regions overlap or are empty");
  ctx->end = addr + size;
  ctx->count++;
#ifdef GRUB_MACHINE_PCBIOS
  /* Like cutmem, add an overlay while visiting the original map.  */
  if (ctx->count == 1)
    {
      ctx->handle = grub_mmap_register (addr, size, GRUB_MEMORY_RESERVED);
      grub_test_assert (ctx->handle != 0, "cannot register memory overlay");
      if (!ctx->handle)
	return 1;
    }
#endif
  return 0;
}

static int
stop_region (grub_uint64_t addr __attribute__ ((unused)),
	     grub_uint64_t size __attribute__ ((unused)),
	     grub_memory_type_t type __attribute__ ((unused)), void *data)
{
  unsigned *count = data;

  (*count)++;
  return 1;
}

static int
fail_region (grub_uint64_t addr, grub_uint64_t size,
	     grub_memory_type_t type, void *data)
{
  stop_region (addr, size, type, data);
  grub_error (GRUB_ERR_BAD_ARGUMENT, "memory map test callback");
  return 1;
}

static void
mmap_test (void)
{
  struct mmap_test_ctx ctx = { 0 };
  unsigned count = 0;
  grub_err_t err;

  err = grub_mmap_iterate (check_region, &ctx);
  grub_test_assert (!err && ctx.count != 0, "cannot enumerate memory map");
#ifdef GRUB_MACHINE_PCBIOS
  if (ctx.handle)
    {
      err = grub_mmap_unregister (ctx.handle);
      grub_test_assert (!err, "cannot unregister memory overlay");
    }
#endif
  err = grub_mmap_iterate (stop_region, &count);
  grub_test_assert (!err && count == 1, "memory map hook did not stop");
  count = 0;
  err = grub_mmap_iterate (fail_region, &count);
  grub_test_assert (err == GRUB_ERR_BAD_ARGUMENT && count == 1,
		    "memory map hook error was not propagated");
  grub_errno = GRUB_ERR_NONE;

#ifdef GRUB_MACHINE_EFI
  count = 0;
  err = grub_efi_mmap_iterate (stop_region, &count, 0);
  grub_test_assert (!err && count == 1, "EFI memory map hook did not stop");
  count = 0;
  err = grub_efi_mmap_iterate (fail_region, &count, 0);
  grub_test_assert (err == GRUB_ERR_BAD_ARGUMENT && count == 1,
		    "EFI memory map hook error was not propagated");
  grub_errno = GRUB_ERR_NONE;
#endif
}

GRUB_FUNCTIONAL_TEST (mmap_test, mmap_test);
