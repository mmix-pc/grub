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
#ifdef GRUB_MACHINE_EFI
#include <grub/efi/efi.h>
#include <grub/mm.h>
#include <grub/setjmp.h>
#endif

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

#ifdef GRUB_MACHINE_EFI
struct final_map_test_ctx
{
  unsigned count;
  bool valid;
};

static grub_err_t
reject_final_map (const grub_efi_memory_descriptor_t *map,
                  grub_efi_uintn_t size, grub_efi_uintn_t desc_size, void *data)
{
  struct final_map_test_ctx *ctx = data;

  ctx->count++;
  ctx->valid = map && size && desc_size >= sizeof (*map)
    && size % desc_size == 0;
  return GRUB_ERR_BAD_ARGUMENT;
}

/* Simulate EFI errors without terminating the test runner's boot services.  */
enum handoff_failure
{
  MAP_FAILURE,
  MAP_MALFORMED,
  OUTPUT_TOO_SMALL,
  HOOK_REJECTED,
  EXIT_FAILURE,
  RETRY_MAP_FAILURE,
  RETRY_MAP_TOO_LARGE,
  RETRY_MAP_MALFORMED,
  RETRY_OUTPUT_TOO_SMALL,
  RETRY_HOOK_REJECTED,
  RETRY_EXIT_FAILURE
};

static struct
{
  enum handoff_failure failure;
  grub_efi_memory_descriptor_t *map;
  unsigned reads;
  unsigned exits;
  unsigned events;
  char trace[16];
  bool valid;
  bool reset;
  grub_jmp_buf reset_point;
  grub_efi_memory_descriptor_t output[4];
  grub_efi_uintn_t capacity, output_size, key, stride;
  grub_err_t err;
  grub_efi_uint32_t version;
} handoff;

static void
record_event (char event)
{
  if (handoff.events < sizeof (handoff.trace) - 1)
    handoff.trace[handoff.events++] = event;
  else
    handoff.valid = false;
}

static grub_efi_status_t __grub_efi_api
mock_get_memory_map (grub_efi_uintn_t *size,
                     grub_efi_memory_descriptor_t *map,
                     grub_efi_uintn_t *key, grub_efi_uintn_t *stride,
                     grub_efi_uint32_t *version)
{
  grub_efi_uintn_t capacity = *size;

  if (!map)
    {
      record_event ('Q');
      *size = sizeof (*map);
      *stride = sizeof (*map);
      return GRUB_EFI_BUFFER_TOO_SMALL;
    }

  record_event ('M');
  handoff.map = map;
  handoff.reads++;
  *stride = sizeof (*map) + (handoff.exits ? 8 : 0);
  *size = *stride * (handoff.exits ? 2 : 1);
  *key = handoff.reads;
  *version = 1;

  if (handoff.failure == MAP_FAILURE
      || (handoff.exits && handoff.failure == RETRY_MAP_FAILURE))
    return GRUB_EFI_DEVICE_ERROR;
  if (handoff.exits && handoff.failure == RETRY_MAP_TOO_LARGE)
    {
      *size = capacity + *stride;
      return GRUB_EFI_BUFFER_TOO_SMALL;
    }
  if (*size > capacity)
    return GRUB_EFI_BUFFER_TOO_SMALL;

  grub_memset (map, 0, *size);
  map->physical_start = handoff.reads * GRUB_EFI_PAGE_SIZE;
  map->num_pages = 1;
  if (handoff.failure == MAP_MALFORMED
      || (handoff.exits && handoff.failure == RETRY_MAP_MALFORMED))
    *stride = sizeof (*map) - 1;
  return GRUB_EFI_SUCCESS;
}

static grub_err_t
mock_final_map (const grub_efi_memory_descriptor_t *map,
                grub_efi_uintn_t size, grub_efi_uintn_t stride,
                void *data __attribute__ ((unused)))
{
  record_event ('H');
  handoff.valid = handoff.valid && map == handoff.map
    && stride == sizeof (*map) + (handoff.exits ? 8 : 0)
    && size == stride * (handoff.exits ? 2 : 1)
    && map->physical_start == handoff.reads * GRUB_EFI_PAGE_SIZE;
  if (handoff.failure == HOOK_REJECTED
      || (handoff.exits && handoff.failure == RETRY_HOOK_REJECTED))
    return GRUB_ERR_BAD_ARGUMENT;
  return GRUB_ERR_NONE;
}

static grub_efi_status_t __grub_efi_api
mock_exit_boot_services (grub_efi_handle_t image, grub_efi_uintn_t key)
{
  record_event ('E');
  handoff.exits++;
  handoff.valid = handoff.valid && key == handoff.reads
    && image == grub_efi_image_handle;
  if (handoff.failure == EXIT_FAILURE)
    return GRUB_EFI_DEVICE_ERROR;
  return GRUB_EFI_INVALID_PARAMETER;
}

static void __grub_efi_api
mock_reset_system (grub_efi_reset_type_t type, grub_efi_status_t status,
                   grub_efi_uintn_t size, grub_efi_char16_t *data)
{
  record_event ('R');
  handoff.valid = handoff.valid && type == GRUB_EFI_RESET_COLD
    && status == GRUB_EFI_ABORTED && size == 0 && data == NULL;
  handoff.reset = true;
  grub_longjmp (handoff.reset_point, 1);
}

static void
check_handoff_failure (enum handoff_failure failure, const char *trace,
                       grub_err_t expected)
{
  grub_efi_system_table_t *original = grub_efi_system_table;
  grub_efi_system_table_t system = *original;
  grub_efi_boot_services_t boot = *original->boot_services;
  grub_efi_runtime_services_t runtime = *original->runtime_services;
  grub_size_t i;

  grub_memset (&handoff, 0, sizeof (handoff));
  handoff.failure = failure;
  handoff.valid = true;
  handoff.capacity = sizeof (handoff.output);
  if (failure == OUTPUT_TOO_SMALL)
    handoff.capacity = sizeof (handoff.output[0]) - 1;
  else if (failure == RETRY_OUTPUT_TOO_SMALL)
    handoff.capacity = sizeof (handoff.output[0]);
  handoff.output_size = handoff.capacity;
  grub_memset (handoff.output, 0xa5, sizeof (handoff.output));

  boot.get_memory_map = mock_get_memory_map;
  boot.exit_boot_services = mock_exit_boot_services;
  runtime.reset_system = mock_reset_system;
  system.boot_services = &boot;
  system.runtime_services = &runtime;
  grub_efi_system_table = &system;

  if (grub_setjmp (handoff.reset_point) == 0)
    handoff.err = grub_efi_finish_boot_services_with_hook (&handoff.output_size,
                                                           handoff.output,
                                                           &handoff.key,
                                                           &handoff.stride,
                                                           &handoff.version,
                                                           mock_final_map,
                                                           NULL);

  grub_efi_system_table = original;
  /* The production reset path cannot return.  Our mock has unwound it, so
     reclaim the unpublished candidate map ourselves.  */
  if (handoff.reset)
    grub_free (handoff.map);

  grub_test_assert (handoff.valid && grub_strcmp (handoff.trace, trace) == 0,
                    "handoff case %d: expected %s, got %s", failure,
                    trace, handoff.trace);
  grub_test_assert (handoff.reset == (expected == GRUB_ERR_NONE)
                    && (handoff.reset || handoff.err == expected),
                    "handoff case %d: incorrect failure handling", failure);
  grub_test_assert (!grub_efi_is_finished
                    && handoff.output_size == handoff.capacity
                    && handoff.key == 0 && handoff.stride == 0
                    && handoff.version == 0,
                    "handoff case %d: published an unsuccessful map", failure);
  for (i = 0; i < sizeof (handoff.output); i++)
    if (((grub_uint8_t *) handoff.output)[i] != 0xa5)
      {
        grub_test_assert (0, "handoff case %d: modified output buffer", failure);
        break;
      }
  grub_errno = GRUB_ERR_NONE;
}

/* GRUB_ERR_NONE denotes an expected reset, not a successful return.  */
static void
check_handoff_failures (void)
{
  check_handoff_failure (MAP_FAILURE, "QM", GRUB_ERR_IO);
  check_handoff_failure (MAP_MALFORMED, "QM", GRUB_ERR_IO);
  check_handoff_failure (OUTPUT_TOO_SMALL, "QM", GRUB_ERR_IO);
  check_handoff_failure (HOOK_REJECTED, "QMH", GRUB_ERR_BAD_ARGUMENT);
  check_handoff_failure (EXIT_FAILURE, "QMHER", GRUB_ERR_NONE);
  check_handoff_failure (RETRY_MAP_FAILURE, "QMHEMR", GRUB_ERR_NONE);
  check_handoff_failure (RETRY_MAP_TOO_LARGE, "QMHEMR", GRUB_ERR_NONE);
  check_handoff_failure (RETRY_MAP_MALFORMED, "QMHEMR", GRUB_ERR_NONE);
  check_handoff_failure (RETRY_OUTPUT_TOO_SMALL, "QMHEMR", GRUB_ERR_NONE);
  check_handoff_failure (RETRY_HOOK_REJECTED, "QMHEMHR", GRUB_ERR_NONE);
  check_handoff_failure (RETRY_EXIT_FAILURE, "QMHEMHER", GRUB_ERR_NONE);
}
#endif

static void
mmap_test (void)
{
  struct mmap_test_ctx ctx = { 0 };
  unsigned count = 0;
  grub_err_t err;
#ifdef GRUB_MACHINE_EFI
  struct final_map_test_ctx final = { 0 };
#endif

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
  err = grub_efi_finish_boot_services_with_hook (NULL, NULL, NULL, NULL, NULL,
                                                reject_final_map, &final);
  grub_test_assert (err == GRUB_ERR_BAD_ARGUMENT && final.count == 1
                    && final.valid && !grub_efi_is_finished,
                    "final memory map rejection did not cancel handoff");
  grub_errno = GRUB_ERR_NONE;
  check_handoff_failures ();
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
