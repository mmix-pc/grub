/* gpt.c - Read GUID Partition Tables (GPT).  */
/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2002,2005,2006,2007,2008  Free Software Foundation, Inc.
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

#include <grub/disk.h>
#include <grub/misc.h>
#include <grub/mm.h>
#include <grub/partition.h>
#include <grub/dl.h>
#include <grub/msdos_partition.h>
#include <grub/gpt_partition.h>
#include <grub/i18n.h>
#ifdef GRUB_UTIL
#include <grub/emu/misc.h>
#endif

GRUB_MOD_LICENSE ("GPLv3+");

static grub_uint8_t grub_gpt_magic[8] =
  {
    0x45, 0x46, 0x49, 0x20, 0x50, 0x41, 0x52, 0x54
  };

static const grub_guid_t grub_gpt_partition_type_empty = GRUB_GPT_PARTITION_TYPE_EMPTY;

#ifdef GRUB_UTIL
static const grub_guid_t grub_gpt_partition_type_bios_boot = GRUB_GPT_PARTITION_TYPE_BIOS_BOOT;
#endif

/* 512 << 7 = 65536 byte sectors.  */
#define MAX_SECTOR_LOG 7

static struct grub_partition_map grub_gpt_partition_map;

/* Keep partition discovery independent of loadable crypto modules.  */
static grub_uint32_t
gpt_crc32 (grub_uint32_t crc, const void *data, grub_size_t size)
{
  const grub_uint8_t *p = data;
  unsigned int bit;

  while (size--)
    {
      crc ^= *p++;
      for (bit = 0; bit < 8; bit++)
        crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320U : 0);
    }
  return crc;
}

/* Validate a copy before exposing any of its partitions to callers.  LBAs
   in GPT use its logical sector size; disk reads use GRUB's 512-byte units.  */
static grub_err_t
gpt_read_header (grub_disk_t disk, grub_disk_addr_t sector,
                 unsigned int sector_log, struct grub_gpt_header *gpt)
{
  grub_uint64_t size = grub_disk_native_sectors (disk);
  grub_uint64_t blocks = size >> sector_log;
  grub_uint64_t table, bytes, table_blocks, first, last, other;
  grub_uint32_t header_size, entry_size, count, crc;
  grub_uint8_t *header;
  grub_uint8_t buffer[GRUB_DISK_SECTOR_SIZE];

  if (size != GRUB_DISK_SIZE_UNKNOWN && sector >= blocks)
    goto invalid;
  if (grub_disk_read (disk, sector << sector_log, 0, sizeof (*gpt), gpt))
    return grub_errno;
  if (grub_memcmp (gpt->magic, grub_gpt_magic, sizeof (grub_gpt_magic)) != 0)
    goto invalid;

  header_size = grub_le_to_cpu32 (gpt->headersize);
  entry_size = grub_le_to_cpu32 (gpt->partentry_size);
  count = grub_le_to_cpu32 (gpt->maxpart);
  first = grub_le_to_cpu64 (gpt->start);
  last = grub_le_to_cpu64 (gpt->end);
  other = grub_le_to_cpu64 (gpt->backup);
  table = grub_le_to_cpu64 (gpt->partitions);
  if (grub_le_to_cpu32 (gpt->version) != 0x10000 || gpt->unused1 != 0 ||
      header_size < sizeof (*gpt) ||
      header_size > (GRUB_DISK_SECTOR_SIZE << sector_log) ||
      grub_le_to_cpu64 (gpt->primary) != sector ||
      other == sector || other == 0 || first < 2 || first > last ||
      last >= (GRUB_DISK_SIZE_UNKNOWN >> sector_log) ||
      (sector >= first && sector <= last) ||
      (other >= first && other <= last) ||
      entry_size < sizeof (struct grub_gpt_partentry) ||
      (entry_size & (entry_size - 1)) != 0 || count == 0)
    goto invalid;

  bytes = (grub_uint64_t) count * entry_size;
  table_blocks = ((bytes - 1) >> (GRUB_DISK_SECTOR_BITS + sector_log)) + 1;
  if (table < 2 || table > (GRUB_DISK_SIZE_UNKNOWN >> sector_log) ||
      table_blocks > (GRUB_DISK_SIZE_UNKNOWN >> sector_log) - table ||
      (table <= last && table + table_blocks > first) ||
      (table <= sector && table + table_blocks > sector) ||
      (table <= other && table + table_blocks > other))
    goto invalid;
  if (size != GRUB_DISK_SIZE_UNKNOWN &&
      (other >= blocks || last >= blocks || table >= blocks ||
       table_blocks > blocks - table))
    goto invalid;

  header = grub_malloc (header_size);
  if (!header)
    return grub_errno;
  if (grub_disk_read (disk, sector << sector_log, 0, header_size, header))
    {
      grub_free (header);
      return grub_errno;
    }
  ((struct grub_gpt_header *) header)->crc32 = 0;
  crc = gpt_crc32 (~0U, header, header_size) ^ ~0U;
  grub_free (header);
  if (crc != grub_le_to_cpu32 (gpt->crc32))
    goto invalid;

  table <<= sector_log;
  crc = ~0U;
  while (bytes)
    {
      grub_size_t chunk = bytes > sizeof (buffer) ? sizeof (buffer) : bytes;

      if (grub_disk_read (disk, table++, 0, chunk, buffer))
        return grub_errno;
      crc = gpt_crc32 (crc, buffer, chunk);
      bytes -= chunk;
    }
  if ((crc ^ ~0U) != grub_le_to_cpu32 (gpt->partentry_crc32))
    goto invalid;
  return GRUB_ERR_NONE;

invalid:
  return grub_error (GRUB_ERR_BAD_PART_TABLE, "invalid GPT header or partition table");
}



grub_err_t
grub_gpt_partition_map_iterate (grub_disk_t disk,
				grub_partition_iterate_hook_t hook,
				void *hook_data)
{
  struct grub_partition part = { 0 };
  struct grub_gpt_header gpt;
  struct grub_gpt_partentry entry;
  struct grub_msdos_partition_mbr mbr;
  grub_uint64_t entries;
  unsigned int i;
  grub_uint64_t offset;
  grub_uint64_t size = grub_disk_native_sectors (disk);
  int sector_log = 0;

  /* Read the protective MBR.  */
  if (grub_disk_read (disk, 0, 0, sizeof (mbr), &mbr))
    return grub_errno;

  /* Check if it is valid.  */
  if (mbr.signature != grub_cpu_to_le16_compile_time (GRUB_PC_PARTITION_SIGNATURE))
    return grub_error (GRUB_ERR_BAD_PART_TABLE, "no signature");

  /* Make sure the MBR is a protective MBR and not a normal MBR.  */
  for (i = 0; i < 4; i++)
    if (mbr.entries[i].type == GRUB_PC_PARTITION_TYPE_GPT_DISK)
      break;
  if (i == 4)
    return grub_error (GRUB_ERR_BAD_PART_TABLE, "no GPT partition map found");

  /* Try all supported logical sector sizes. An invalid primary must not
     supply the address of its own backup: derive that from the disk size.  */
  for (sector_log = 0; sector_log < MAX_SECTOR_LOG; sector_log++)
    {
      grub_errno = GRUB_ERR_NONE;
      if (gpt_read_header (disk, 1, sector_log, &gpt) == GRUB_ERR_NONE)
        break;
      if (grub_errno == GRUB_ERR_OUT_OF_MEMORY)
        return grub_errno;
      if (size != GRUB_DISK_SIZE_UNKNOWN && (size >> sector_log) > 2 &&
          (size & ((1U << sector_log) - 1)) == 0)
        {
          grub_errno = GRUB_ERR_NONE;
          if (gpt_read_header (disk, (size >> sector_log) - 1,
                               sector_log, &gpt) == GRUB_ERR_NONE)
            {
              grub_dprintf ("gpt", "Using backup GPT header\n");
              break;
            }
          if (grub_errno == GRUB_ERR_OUT_OF_MEMORY)
            return grub_errno;
        }
    }
  if (sector_log == MAX_SECTOR_LOG)
    return grub_error (GRUB_ERR_BAD_PART_TABLE, "no valid GPT header or partition table");

  entries = grub_le_to_cpu64 (gpt.partitions) << sector_log;
  for (i = 0; i < grub_le_to_cpu32 (gpt.maxpart); i++)
    {
      offset = (grub_uint64_t) i * grub_le_to_cpu32 (gpt.partentry_size);
      if (grub_disk_read (disk, entries + (offset >> GRUB_DISK_SECTOR_BITS),
                         offset & (GRUB_DISK_SECTOR_SIZE - 1),
			  sizeof (entry), &entry))
	return grub_errno;

      if (grub_memcmp (&grub_gpt_partition_type_empty, &entry.type,
		       sizeof (grub_gpt_partition_type_empty)))
	{
          if (grub_le_to_cpu64 (entry.start) < grub_le_to_cpu64 (gpt.start) ||
              grub_le_to_cpu64 (entry.end) > grub_le_to_cpu64 (gpt.end) ||
              grub_le_to_cpu64 (entry.start) > grub_le_to_cpu64 (entry.end))
            return grub_error (GRUB_ERR_BAD_PART_TABLE, "GPT partition outside usable range");

	  /* Calculate the first block and the size of the partition.  */
	  part.start = grub_le_to_cpu64 (entry.start) << sector_log;
	  part.len = (grub_le_to_cpu64 (entry.end)
		      - grub_le_to_cpu64 (entry.start) + 1)  << sector_log;
	  part.offset = entries + (offset >> GRUB_DISK_SECTOR_BITS);
	  part.number = i;
	  part.index = offset & (GRUB_DISK_SECTOR_SIZE - 1);
	  part.partmap = &grub_gpt_partition_map;
	  part.parent = disk->partition;

	  grub_dprintf ("gpt", "GPT entry %d: start=%lld, length=%lld\n", i,
			(unsigned long long) part.start,
			(unsigned long long) part.len);

	  if (hook (disk, &part, hook_data))
	    return grub_errno;
	}
    }

  return GRUB_ERR_NONE;
}

#ifdef GRUB_UTIL
/* Context for gpt_partition_map_embed.  */
struct gpt_partition_map_embed_ctx
{
  grub_disk_addr_t start, len;
};

/* Helper for gpt_partition_map_embed.  */
static int
find_usable_region (grub_disk_t disk __attribute__ ((unused)),
		    const grub_partition_t p, void *data)
{
  struct gpt_partition_map_embed_ctx *ctx = data;
  struct grub_gpt_partentry gptdata;
  grub_partition_t p2;

  p2 = disk->partition;
  disk->partition = p->parent;
  if (grub_disk_read (disk, p->offset, p->index,
		      sizeof (gptdata), &gptdata))
    {
      disk->partition = p2;
      return 0;
    }
  disk->partition = p2;

  /* If there's an embed region, it is in a dedicated partition.  */
  if (! grub_memcmp (&gptdata.type, &grub_gpt_partition_type_bios_boot, 16))
    {
      ctx->start = p->start;
      ctx->len = p->len;
      return 1;
    }

  return 0;
}

static grub_err_t
gpt_partition_map_embed (struct grub_disk *disk, unsigned int *nsectors,
			 unsigned int max_nsectors,
			 grub_embed_type_t embed_type,
			 grub_disk_addr_t **sectors,
			 int warn_short)
{
  struct gpt_partition_map_embed_ctx ctx = {
    .start = 0,
    .len = 0
  };
  unsigned i;
  grub_err_t err;

  if (embed_type != GRUB_EMBED_PCBIOS)
    return grub_error (GRUB_ERR_NOT_IMPLEMENTED_YET,
		       "GPT currently supports only PC-BIOS embedding");

  err = grub_gpt_partition_map_iterate (disk, find_usable_region, &ctx);
  if (err)
    return err;

  if (ctx.len == 0)
    return grub_error (GRUB_ERR_FILE_NOT_FOUND,
		       N_("this GPT partition label contains no BIOS Boot Partition;"
			  " embedding won't be possible"));

  if (ctx.len < GRUB_MIN_RECOMMENDED_MBR_GAP)
    grub_util_warn ("Your BIOS Boot Partition is under 1 MiB, please increase its size.");

  if (ctx.len < *nsectors)
    return grub_error (GRUB_ERR_OUT_OF_RANGE,
		       N_("your BIOS Boot Partition is too small;"
			  " embedding won't be possible"));

  *nsectors = ctx.len;
  if (*nsectors > max_nsectors)
    *nsectors = max_nsectors;
  *sectors = grub_calloc (*nsectors, sizeof (**sectors));
  if (!*sectors)
    return grub_errno;
  for (i = 0; i < *nsectors; i++)
    (*sectors)[i] = ctx.start + i;

  return GRUB_ERR_NONE;
}
#endif


/* Partition map type.  */
static struct grub_partition_map grub_gpt_partition_map =
  {
    .name = "gpt",
    .iterate = grub_gpt_partition_map_iterate,
#ifdef GRUB_UTIL
    .embed = gpt_partition_map_embed
#endif
  };

GRUB_MOD_INIT(part_gpt)
{
  COMPILE_TIME_ASSERT(sizeof(grub_guid_t) == 16);
  COMPILE_TIME_ASSERT(sizeof(grub_packed_guid_t) == 16);
  COMPILE_TIME_ASSERT(sizeof(struct grub_gpt_partentry) == 128);
  grub_partition_map_register (&grub_gpt_partition_map);
}

GRUB_MOD_FINI(part_gpt)
{
  grub_partition_map_unregister (&grub_gpt_partition_map);
}
