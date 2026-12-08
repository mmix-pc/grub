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
  grub_uint64_t overlay_addr;
  bool overlay_seen;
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
  /* Like cutmem, add an overlay while visiting the original map.  Leave
     conventional memory available for the BIOS memory map hook itself.  */
  if (!ctx->handle && addr >= 0x100000 && size >= 4096
      && type == GRUB_MEMORY_AVAILABLE)
    {
      ctx->overlay_addr = addr;
      ctx->handle = grub_mmap_register (addr, 4096, GRUB_MEMORY_RESERVED);
      grub_test_assert (ctx->handle != 0, "cannot register memory overlay");
      if (!ctx->handle)
	return 1;
    }
#endif
  return 0;
}

#ifdef GRUB_MACHINE_PCBIOS
static int
check_overlay (grub_uint64_t addr, grub_uint64_t size,
               grub_memory_type_t type, void *data)
{
  struct mmap_test_ctx *ctx = data;

  if (type == GRUB_MEMORY_RESERVED && addr <= ctx->overlay_addr
      && addr + size >= ctx->overlay_addr + 4096)
    ctx->overlay_seen = true;
  return 0;
}

struct coalesced_range
{
  grub_uint64_t start;
  bool found;
};

static int
find_coalesced_range (grub_uint64_t addr, grub_uint64_t size,
                      grub_memory_type_t type, void *data)
{
  struct coalesced_range *range = data;

  if (addr >= 0x100000 && size >= 8192 && type == GRUB_MEMORY_AVAILABLE)
    {
      range->start = addr;
      return 1;
    }
  return 0;
}

static int
check_coalesced_range (grub_uint64_t addr, grub_uint64_t size,
                       grub_memory_type_t type, void *data)
{
  struct coalesced_range *range = data;

  if (type == GRUB_MEMORY_AVAILABLE && addr <= range->start
      && addr + size >= range->start + 8192)
    {
      range->found = true;
      return 1;
    }
  return 0;
}

static void
check_coincident_events (void)
{
  struct coalesced_range range = { 0 };
  int reserved, available;
  grub_err_t err;

  err = grub_mmap_iterate (find_coalesced_range, &range);
  grub_test_assert (!err && range.start, "no suitable memory region for overlays");
  if (err || !range.start)
    return;

  /* Both overlays end at the same address in an available region.  */
  reserved = grub_mmap_register (range.start, 4096, GRUB_MEMORY_RESERVED);
  grub_test_assert (reserved != 0, "cannot register reserved overlay");
  if (!reserved)
    return;

  available = grub_mmap_register (range.start, 4096, GRUB_MEMORY_AVAILABLE);
  grub_test_assert (available != 0, "cannot register available overlay");
  if (available)
    {
      err = grub_mmap_iterate (check_coalesced_range, &range);
      grub_test_assert (!err && range.found, "available memory region was split");
      err = grub_mmap_unregister (available);
      grub_test_assert (!err, "cannot unregister available overlay");
    }
  err = grub_mmap_unregister (reserved);
  grub_test_assert (!err, "cannot unregister reserved overlay");
}
#endif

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
/* Use a descriptor stride larger than the EFI-defined structure.  */
struct padded_descriptor
{
  grub_efi_memory_descriptor_t desc;
  grub_uint64_t padding;
};

static void
check_normalized_map (void)
{
  const struct padded_descriptor map[] = {
    { .desc = { .type = GRUB_EFI_RUNTIME_SERVICES_CODE,
                .physical_start = 0x5000, .num_pages = 1 }, .padding = 0x1234 },
    { .desc = { .type = GRUB_EFI_BOOT_SERVICES_DATA,
                .physical_start = 0x2000, .num_pages = 2 } },
    { .desc = { .type = GRUB_EFI_CONVENTIONAL_MEMORY,
                .physical_start = 0x1000, .num_pages = 1 } },
    { .desc = { .type = GRUB_EFI_CONVENTIONAL_MEMORY,
                .physical_start = 0x3000, .num_pages = 0 } },
    { .desc = { .type = GRUB_EFI_RESERVED_MEMORY_TYPE,
                .physical_start = 0x4000, .num_pages = 1 } },
    { .desc = { .type = GRUB_EFI_LOADER_CODE,
                .physical_start = 0x8000, .num_pages = 1 } },
    { .desc = { .type = GRUB_EFI_PERSISTENT_MEMORY,
                .physical_start = 0x100000000ULL, .num_pages = 2 } }
  };
  const struct grub_efi_mmap_region expected[] = {
    { .addr = 0x1000, .size = 0x3000, .type = GRUB_MEMORY_AVAILABLE },
    { .addr = 0x4000, .size = 0x1000, .type = GRUB_MEMORY_RESERVED },
    { .addr = 0x5000, .size = 0x1000, .type = GRUB_MEMORY_CODE },
    { .addr = 0x8000, .size = 0x1000, .type = GRUB_MEMORY_AVAILABLE },
    { .addr = 0x100000000ULL, .size = 0x2000, .type = GRUB_MEMORY_PERSISTENT }
  };
  struct padded_descriptor input[ARRAY_SIZE (map)];
  struct grub_efi_mmap_region regions[ARRAY_SIZE (map) + 1];
  grub_size_t i, count = 0;
  grub_err_t err;

  grub_memcpy (input, map, sizeof (map));
  grub_memset (regions, 0xa5, sizeof (regions));
  err = grub_efi_mmap_normalize (&input[0].desc, sizeof (input),
                                 sizeof (input[0]), regions,
                                 ARRAY_SIZE (map), &count);
  grub_test_assert (!err && count == ARRAY_SIZE (expected),
                    "incorrect normalized memory map size");
  if (!err && count == ARRAY_SIZE (expected))
    for (i = 0; i < count; i++)
      grub_test_assert (regions[i].addr == expected[i].addr
                        && regions[i].size == expected[i].size
                        && regions[i].type == expected[i].type,
                        "incorrect normalized memory region %lu", (unsigned long) i);
  grub_test_assert (grub_memcmp (input, map, sizeof (map)) == 0,
                    "normalization modified the firmware descriptors");
  for (i = 0; i < sizeof (regions[0]); i++)
    if (((const grub_uint8_t *) &regions[ARRAY_SIZE (map)])[i] != 0xa5)
      {
        grub_test_assert (0, "normalization exceeded output capacity");
        break;
      }

  /* A subsequent candidate map must replace the previous count.  */
  err = grub_efi_mmap_normalize (&input[0].desc, sizeof (input[0]),
                                 sizeof (input[0]), regions, 1, &count);
  grub_test_assert (!err && count == 1 && regions[0].addr == 0x5000
                    && regions[0].size == 0x1000
                    && regions[0].type == GRUB_MEMORY_CODE,
                    "normalization did not replace the previous map");
  err = grub_efi_mmap_normalize (&input[3].desc, sizeof (input[3]),
                                 sizeof (input[3]), regions, 1, &count);
  grub_test_assert (!err && count == 0, "empty descriptor was not ignored");
  count = 1;
  err = grub_efi_mmap_normalize (NULL, 0, sizeof (input[0]), NULL, 0, &count);
  grub_test_assert (!err && count == 0, "empty map was not normalized");
}

static void
check_normalization_errors (void)
{
  const grub_efi_memory_descriptor_t valid[] = {
    { .type = GRUB_EFI_CONVENTIONAL_MEMORY,
      .physical_start = 0x1000, .num_pages = 2 },
    { .type = GRUB_EFI_RESERVED_MEMORY_TYPE,
      .physical_start = 0x3000, .num_pages = 1 }
  };
  const struct
  {
    grub_efi_uintn_t size, stride;
    grub_size_t capacity;
    grub_efi_physical_address_t addr;
    grub_efi_uint64_t pages;
    grub_err_t err;
  } cases[] = {
    { sizeof (valid), 0, 2, 0x3000, 1, GRUB_ERR_BAD_ARGUMENT },
    { sizeof (valid), sizeof (valid[0]) - 1, 2, 0x3000, 1, GRUB_ERR_BAD_ARGUMENT },
    { sizeof (valid) - 1, sizeof (valid[0]), 2, 0x3000, 1, GRUB_ERR_BAD_ARGUMENT },
    { sizeof (valid), sizeof (valid[0]), 1, 0x3000, 1, GRUB_ERR_OUT_OF_RANGE },
    { sizeof (valid), sizeof (valid[0]), 2, 0x2000, 1, GRUB_ERR_BAD_OS },
    { sizeof (valid), sizeof (valid[0]), 2, 0x1000, 1, GRUB_ERR_BAD_OS },
    { sizeof (valid), sizeof (valid[0]), 2, 0x3000,
      (~(grub_uint64_t) 0) / GRUB_EFI_PAGE_SIZE + 1, GRUB_ERR_OUT_OF_RANGE },
    { sizeof (valid), sizeof (valid[0]), 2,
      (~(grub_uint64_t) 0) - GRUB_EFI_PAGE_SIZE + 1, 1, GRUB_ERR_OUT_OF_RANGE }
  };
  grub_size_t i;

  for (i = 0; i < ARRAY_SIZE (cases); i++)
    {
      grub_efi_memory_descriptor_t input[ARRAY_SIZE (valid)], saved[ARRAY_SIZE (valid)];
      struct grub_efi_mmap_region regions[ARRAY_SIZE (valid)];
      grub_size_t count = 17;
      grub_err_t err;

      grub_memcpy (input, valid, sizeof (valid));
      input[1].physical_start = cases[i].addr;
      input[1].num_pages = cases[i].pages;
      grub_memcpy (saved, input, sizeof (input));
      err = grub_efi_mmap_normalize (input, cases[i].size, cases[i].stride,
                                     regions, cases[i].capacity, &count);
      grub_test_assert (err == cases[i].err && count == 17,
                        "normalization case %lu: incorrect error or count",
                        (unsigned long) i);
      grub_test_assert (grub_memcmp (input, saved, sizeof (input)) == 0,
                        "normalization case %lu: modified input", (unsigned long) i);
    }
}

/* Supply a padded map through the firmware interface, exercising the same
   acquisition and iteration path as an ordinary caller.  */
static struct padded_descriptor iterator_map[] = {
  { .desc = { .type = GRUB_EFI_BOOT_SERVICES_CODE,
              .physical_start = 0x5000, .num_pages = 1 } },
  { .desc = { .type = GRUB_EFI_BOOT_SERVICES_DATA,
              .physical_start = 0x1000, .num_pages = 2 } },
  { .desc = { .type = GRUB_EFI_CONVENTIONAL_MEMORY,
              .physical_start = 0x3000, .num_pages = 0 } },
  { .desc = { .type = GRUB_EFI_CONVENTIONAL_MEMORY,
              .physical_start = 0x100000000ULL, .num_pages = 3 } }
};

static grub_efi_status_t __grub_efi_api
iterator_get_memory_map (grub_efi_uintn_t *size,
                         grub_efi_memory_descriptor_t *map,
                         grub_efi_uintn_t *key, grub_efi_uintn_t *stride,
                         grub_efi_uint32_t *version)
{
  grub_efi_uintn_t capacity = *size;

  *size = sizeof (iterator_map);
  *stride = sizeof (iterator_map[0]);
  *key = 1;
  *version = 1;
  if (!map || capacity < *size)
    return GRUB_EFI_BUFFER_TOO_SMALL;
  grub_memcpy (map, iterator_map, *size);
  return GRUB_EFI_SUCCESS;
}

enum map_alloc_result
{
  MAP_ALLOC_SUCCESS,
  MAP_ALLOC_READ_FAILURE,
  MAP_ALLOC_NO_GROWTH
};

static struct
{
  enum map_alloc_result result;
  unsigned queries, reads;
} map_alloc;

static grub_efi_status_t __grub_efi_api
alloc_get_memory_map (grub_efi_uintn_t *size,
                      grub_efi_memory_descriptor_t *map,
                      grub_efi_uintn_t *key, grub_efi_uintn_t *stride,
                      grub_efi_uint32_t *version)
{
  if (!map)
    map_alloc.queries++;
  else
    {
      map_alloc.reads++;
      if (map_alloc.reads == 1 && map_alloc.result == MAP_ALLOC_NO_GROWTH)
	return GRUB_EFI_BUFFER_TOO_SMALL;
      if (map_alloc.reads <= 2)
	{
	  *size += GRUB_EFI_PAGE_SIZE;
	  return GRUB_EFI_BUFFER_TOO_SMALL;
	}
      if (map_alloc.result == MAP_ALLOC_READ_FAILURE)
	return GRUB_EFI_DEVICE_ERROR;
    }
  return iterator_get_memory_map (size, map, key, stride, version);
}

static void
check_map_alloc (enum map_alloc_result result)
{
  grub_efi_system_table_t *original = grub_efi_system_table;
  grub_efi_system_table_t system = *original;
  grub_efi_boot_services_t boot = *original->boot_services;
  grub_efi_memory_descriptor_t *map;
  grub_efi_uintn_t size = 1, stride = 2;
  unsigned expected_reads = result == MAP_ALLOC_NO_GROWTH ? 1 : 3;
  grub_err_t err;

  grub_memset (&map_alloc, 0, sizeof (map_alloc));
  map_alloc.result = result;
  boot.get_memory_map = alloc_get_memory_map;
  system.boot_services = &boot;
  grub_efi_system_table = &system;
  map = grub_efi_get_memory_map_alloc (&size, &stride);
  err = grub_errno;
  grub_efi_system_table = original;
  grub_errno = GRUB_ERR_NONE;

  grub_test_assert (map_alloc.queries == 1
		    && map_alloc.reads == expected_reads,
		    "map allocation case %d: unexpected query/read count", result);
  if (result == MAP_ALLOC_SUCCESS)
    {
      grub_test_assert (map && size == sizeof (iterator_map)
                        && stride == sizeof (iterator_map[0])
                        && grub_memcmp (map, iterator_map, size) == 0,
                        "map allocation: incorrect snapshot");
    }
  else
    {
      grub_test_assert (!map && err == GRUB_ERR_IO && size == 1 && stride == 2,
                        "map allocation case %d: failure modified outputs",
                        result);
    }
  grub_free (map);
}

struct iterator_test_ctx
{
  const struct grub_efi_mmap_region *expected;
  grub_size_t count;
  grub_size_t capacity;
};

static int
check_iterated_region (grub_uint64_t addr, grub_uint64_t size,
                       grub_memory_type_t type, void *data)
{
  struct iterator_test_ctx *ctx = data;
  const struct grub_efi_mmap_region *region;

  if (ctx->count >= ctx->capacity)
    {
      grub_test_assert (0, "unexpected EFI memory region");
      return 1;
    }
  region = &ctx->expected[ctx->count++];
  grub_test_assert (addr == region->addr && size == region->size
                    && type == region->type, "incorrect EFI memory region");
  return 0;
}

static void
check_efi_iterator (void)
{
  grub_efi_system_table_t *original = grub_efi_system_table;
  grub_efi_system_table_t system = *original;
  grub_efi_boot_services_t boot = *original->boot_services;
  const grub_efi_memory_descriptor_t saved = iterator_map[3].desc;
  struct grub_efi_mmap_region expected[] = {
    { .addr = 0x5000, .size = 0x1000, .type = GRUB_MEMORY_AVAILABLE },
    { .addr = 0x1000, .size = 0x2000, .type = GRUB_MEMORY_AVAILABLE },
    { .addr = 0x100000000ULL, .size = 0x3000, .type = GRUB_MEMORY_AVAILABLE }
  };
  struct iterator_test_ctx ctx = { expected, 0, ARRAY_SIZE (expected) };
  grub_err_t err;
  unsigned count = 0;

  boot.get_memory_map = iterator_get_memory_map;
  system.boot_services = &boot;
  grub_efi_system_table = &system;

  err = grub_efi_mmap_iterate (check_iterated_region, &ctx, 0);
  grub_test_assert (!err && ctx.count == ARRAY_SIZE (expected),
                    "incorrect EFI memory map count");

  ctx.count = 0;
  expected[0].type = GRUB_MEMORY_CODE;
  expected[1].type = GRUB_MEMORY_RESERVED;
  err = grub_efi_mmap_iterate (check_iterated_region, &ctx, 1);
  grub_test_assert (!err && ctx.count == ARRAY_SIZE (expected),
                    "incorrect boot-services-aware memory map count");

  ctx.count = 0;
  ctx.capacity = 2;
  iterator_map[3].desc.num_pages = ~(grub_uint64_t) 0 / GRUB_EFI_PAGE_SIZE + 1;
  err = grub_efi_mmap_iterate (check_iterated_region, &ctx, 1);
  grub_test_assert (err == GRUB_ERR_OUT_OF_RANGE && ctx.count == 2,
                    "EFI iterator accepted a region length overflow");
  grub_errno = GRUB_ERR_NONE;

  ctx.count = 0;
  iterator_map[3].desc.num_pages = 1;
  iterator_map[3].desc.physical_start = ~(grub_uint64_t) 0 - GRUB_EFI_PAGE_SIZE + 1;
  err = grub_efi_mmap_iterate (check_iterated_region, &ctx, 1);
  grub_test_assert (err == GRUB_ERR_OUT_OF_RANGE && ctx.count == 2,
                    "EFI iterator accepted a region end overflow");
  grub_errno = GRUB_ERR_NONE;

  err = grub_mmap_iterate (stop_region, &count);
  grub_test_assert (err == GRUB_ERR_OUT_OF_RANGE && count == 0,
                    "memory map iterator published an invalid map");
  grub_errno = GRUB_ERR_NONE;

  err = grub_efi_mmap_iterate (stop_region, &count, 0);
  grub_test_assert (!err && count == 1, "EFI iterator did not stop early");

  iterator_map[3].desc = saved;
  grub_efi_system_table = original;
}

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

/* Exercise the heap reader with firmware-owned buffers.  */
static struct
{
  grub_efi_boot_services_t *boot;
  grub_efi_physical_address_t map;
  grub_efi_uintn_t pages;
  unsigned reads, frees;
  bool valid, fail;
} heap_map;

static grub_efi_status_t __grub_efi_api
heap_get_memory_map (grub_efi_uintn_t *size,
                     grub_efi_memory_descriptor_t *map,
                     grub_efi_uintn_t *key, grub_efi_uintn_t *stride,
                     grub_efi_uint32_t *version)
{
  heap_map.valid = heap_map.valid && heap_map.map == 0 && map != NULL;
  heap_map.map = (grub_addr_t) map;
  heap_map.pages = 2 * (*size / GRUB_EFI_PAGE_SIZE);
  heap_map.reads++;
  if (heap_map.fail)
    return GRUB_EFI_DEVICE_ERROR;
  if (heap_map.reads <= 2)
    {
      *size += GRUB_EFI_PAGE_SIZE;
      return GRUB_EFI_BUFFER_TOO_SMALL;
    }
  return heap_map.boot->get_memory_map (size, map, key, stride, version);
}

static grub_efi_status_t __grub_efi_api
heap_free_pages (grub_efi_physical_address_t addr, grub_efi_uintn_t pages)
{
  grub_efi_status_t status = heap_map.boot->free_pages (addr, pages);

  if (heap_map.map && addr == heap_map.map)
    {
      heap_map.valid = heap_map.valid && pages == heap_map.pages
        && status == GRUB_EFI_SUCCESS;
      heap_map.map = 0;
      heap_map.frees++;
    }
  return status;
}

static void
check_heap_map (bool fail)
{
  grub_efi_system_table_t *original = grub_efi_system_table;
  grub_efi_system_table_t system = *original;
  grub_efi_boot_services_t boot = *original->boot_services;
  grub_err_t err;

  grub_memset (&heap_map, 0, sizeof (heap_map));
  heap_map.boot = original->boot_services;
  heap_map.valid = true;
  heap_map.fail = fail;
  boot.get_memory_map = heap_get_memory_map;
  boot.free_pages = heap_free_pages;
  system.boot_services = &boot;
  grub_efi_system_table = &system;
  err = grub_mm_add_region_fn (GRUB_EFI_PAGE_SIZE,
                              GRUB_MM_ADD_REGION_CONSECUTIVE);
  grub_efi_system_table = original;

  grub_test_assert (err == (fail ? GRUB_ERR_IO : GRUB_ERR_NONE),
                    "heap map: unexpected result %d", err);
  grub_test_assert (heap_map.valid && heap_map.map == 0
                    && heap_map.reads == heap_map.frees
                    && (fail ? heap_map.reads == 1 : heap_map.reads >= 3),
                    "heap map: %u reads, %u releases",
                    heap_map.reads, heap_map.frees);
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
  grub_test_assert (ctx.handle != 0, "no suitable memory region for overlay");
  if (ctx.handle)
    {
      err = grub_mmap_iterate (check_overlay, &ctx);
      grub_test_assert (!err && ctx.overlay_seen, "memory overlay not visible");
      err = grub_mmap_unregister (ctx.handle);
      grub_test_assert (!err, "cannot unregister memory overlay");
    }
  check_coincident_events ();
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
  check_map_alloc (MAP_ALLOC_SUCCESS);
  check_map_alloc (MAP_ALLOC_READ_FAILURE);
  check_map_alloc (MAP_ALLOC_NO_GROWTH);
  check_heap_map (false);
  check_heap_map (true);
  check_handoff_failures ();
  check_normalized_map ();
  check_normalization_errors ();
  check_efi_iterator ();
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
