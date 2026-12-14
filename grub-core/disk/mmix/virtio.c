/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Polling, read-only virtio 1.0 MMIO transport for QEMU MMIX virt. */
#include <grub/disk.h>
#include <grub/fdt.h>
#include <grub/mm.h>
#include <grub/misc.h>
#include <grub/time.h>
#include <grub/machine/kernel.h>

#define QUEUE_SIZE 8
struct descriptor {
  grub_uint64_t address;
  grub_uint32_t length;
  grub_uint16_t flags, next;
};
struct block_device {
  volatile grub_uint8_t *mmio;
  struct descriptor desc[QUEUE_SIZE] __attribute__ ((aligned (16)));
  struct { grub_uint16_t flags, index, ring[QUEUE_SIZE], event; } avail;
  struct { grub_uint16_t flags, index;
    struct { grub_uint32_t id, length; } ring[QUEUE_SIZE];
    grub_uint16_t event;
  } used __attribute__ ((aligned (4)));
  struct { grub_uint32_t type, reserved; grub_uint64_t sector; } request;
  volatile grub_uint8_t status;
  grub_uint16_t index;
  grub_uint64_t sectors;
  int failed;
};
static struct block_device *devices[GRUB_MMIX_VIRTIO_COUNT];
static unsigned device_count;

void grub_mmix_virtio_init (void);
void grub_mmix_virtio_fini (void);

static grub_uint32_t
read_reg (struct block_device *d, unsigned offset)
{
  return grub_le_to_cpu32 (*(volatile grub_uint32_t *) (d->mmio + offset));
}
static void
write_reg (struct block_device *d, unsigned offset, grub_uint32_t value)
{
  *(volatile grub_uint32_t *) (d->mmio + offset) = grub_cpu_to_le32 (value);
}
static grub_uint64_t
physical (const void *address)
{
  return (grub_addr_t) address & 0x7fffffffffffffffULL;
}
static void
queue_address (struct block_device *d, unsigned offset, const void *p)
{
  grub_uint64_t addr = physical (p);
  write_reg (d, offset, addr);
  write_reg (d, offset + 4, addr >> 32);
}
static int
iterate (grub_disk_dev_iterate_hook_t hook, void *data, grub_disk_pull_t pull)
{
  unsigned i;
  char name[16];
  if (pull != GRUB_DISK_PULL_NONE)
    return 0;
  for (i = 0; i < device_count; i++)
    {
      grub_snprintf (name, sizeof (name), "hd%u", i);
      if (hook (name, data))
        return 1;
    }
  return 0;
}
static grub_err_t
open_disk (const char *name, grub_disk_t disk)
{
  char *end;
  unsigned long id;
  if (name[0] != 'h' || name[1] != 'd' || name[2] < '0' || name[2] > '9')
    return grub_error (GRUB_ERR_UNKNOWN_DEVICE, "not an MMIX virtio disk");
  id = grub_strtoul (name + 2, &end, 10);
  if (*end || id >= device_count)
    return grub_error (GRUB_ERR_UNKNOWN_DEVICE, "unknown MMIX virtio disk");
  disk->id = id;
  disk->data = devices[id];
  disk->total_sectors = devices[id]->sectors;
  disk->log_sector_size = 9;
  disk->max_agglomerate = 1;
  return GRUB_ERR_NONE;
}
static grub_err_t
read_disk (grub_disk_t disk, grub_disk_addr_t sector, grub_size_t count, char *buf)
{
  struct block_device *d = disk->data;
  grub_uint64_t deadline;
  volatile grub_uint16_t *used_index = &d->used.index;
  if (d->failed)
    return grub_error (GRUB_ERR_READ_ERROR, "MMIX virtio disk requires reset");
  if (sector > d->sectors || count > d->sectors - sector || count > 0x7fffff)
    return grub_error (GRUB_ERR_OUT_OF_RANGE, "MMIX virtio read outside disk");
  if (!count)
    return GRUB_ERR_NONE;
  d->request.type = 0;
  d->request.sector = grub_cpu_to_le64 (sector);
  d->status = 255;
  d->desc[0] = (struct descriptor) {
    grub_cpu_to_le64 (physical (&d->request)), grub_cpu_to_le32 (16),
    grub_cpu_to_le16 (1), grub_cpu_to_le16 (1) };
  d->desc[1] = (struct descriptor) {
    grub_cpu_to_le64 (physical (buf)), grub_cpu_to_le32 (count * 512),
    grub_cpu_to_le16 (3), grub_cpu_to_le16 (2) };
  d->desc[2] = (struct descriptor) {
    grub_cpu_to_le64 (physical ((const void *) &d->status)), grub_cpu_to_le32 (1),
    grub_cpu_to_le16 (2), 0 };
  d->avail.ring[d->index % QUEUE_SIZE] = 0;
  __asm__ volatile ("SYNC 1" : : : "memory");
  d->avail.index = grub_cpu_to_le16 (d->index + 1);
  __asm__ volatile ("SYNC 1" : : : "memory");
  write_reg (d, 0x50, 0);
  deadline = grub_get_time_ms () + 10000;
  while (grub_le_to_cpu16 (*used_index) == d->index)
    {
      if (grub_get_time_ms () >= deadline)
        {
          write_reg (d, 0x70, 0);
          d->failed = 1;
          return grub_error (GRUB_ERR_TIMEOUT, "MMIX virtio read timed out");
        }
    }
  __asm__ volatile ("SYNC 1" : : : "memory");
  if (grub_le_to_cpu16 (*used_index) != (grub_uint16_t) (d->index + 1) ||
      grub_le_to_cpu32 (d->used.ring[d->index % QUEUE_SIZE].id) != 0 ||
      grub_le_to_cpu32 (d->used.ring[d->index % QUEUE_SIZE].length) != count * 512 + 1 ||
      d->status != 0)
    {
      write_reg (d, 0x70, 0);
      d->failed = 1;
      return grub_error (GRUB_ERR_READ_ERROR, "invalid MMIX virtio completion");
    }
  d->index++;
  write_reg (d, 0x64, read_reg (d, 0x60));
  return GRUB_ERR_NONE;
}
static grub_err_t
write_disk (grub_disk_t disk __attribute__ ((unused)),
            grub_disk_addr_t sector __attribute__ ((unused)),
            grub_size_t count __attribute__ ((unused)),
            const char *buf __attribute__ ((unused)))
{
  return grub_error (GRUB_ERR_WRITE_ERROR, "MMIX boot disks are read-only in GRUB");
}
static struct grub_disk_dev driver = {
  .name = "mmix-virtio", .id = GRUB_DISK_DEVICE_VIRTIO_MMIO_ID,
  .disk_iterate = iterate, .disk_open = open_disk,
  .disk_read = read_disk, .disk_write = write_disk
};
void
grub_mmix_virtio_init (void)
{
  unsigned slot;
  for (slot = 0; slot < GRUB_MMIX_VIRTIO_COUNT; slot++)
    {
      struct block_device probe = { .mmio = (void *) (GRUB_MMIX_VIRTIO_BASE +
                                   slot * GRUB_MMIX_VIRTIO_STRIDE) };
      struct block_device *d;
      if (read_reg (&probe, 0) != 0x74726976 || read_reg (&probe, 8) != 2)
        continue;
      if (read_reg (&probe, 4) != 2)
        {
          grub_printf ("MMIX GRUB requires virtio-mmio.force-legacy=false\n");
          continue;
        }
      d = grub_memalign (16, sizeof (*d));
      if (!d)
        grub_fatal ("cannot allocate MMIX virtqueue");
      grub_memset (d, 0, sizeof (*d));
      d->mmio = probe.mmio;
      write_reg (d, 0x70, 0);
      write_reg (d, 0x70, 3);
      write_reg (d, 0x14, 1);
      if (!(read_reg (d, 0x10) & 1))
        { write_reg (d, 0x70, 0); grub_free (d); continue; }
      write_reg (d, 0x24, 0);
      write_reg (d, 0x20, 0);
      write_reg (d, 0x24, 1);
      write_reg (d, 0x20, 1);
      write_reg (d, 0x70, 11);
      if (!(read_reg (d, 0x70) & 8))
        { write_reg (d, 0x70, 0); grub_free (d); continue; }
      write_reg (d, 0x30, 0);
      if (read_reg (d, 0x34) < QUEUE_SIZE)
        { write_reg (d, 0x70, 0); grub_free (d); continue; }
      write_reg (d, 0x38, QUEUE_SIZE);
      queue_address (d, 0x80, d->desc);
      queue_address (d, 0x90, &d->avail);
      queue_address (d, 0xa0, &d->used);
      write_reg (d, 0x44, 1);
      write_reg (d, 0x70, 15);
      d->sectors = read_reg (d, 0x100) | ((grub_uint64_t) read_reg (d, 0x104) << 32);
      devices[device_count++] = d;
    }
  grub_disk_dev_register (&driver);
}
/* Firmware disk boot identifies the transport, not a GRUB disk number.
   Older fw_cfg handoffs have no bootpath and are unambiguous only with one disk. */
char *
grub_mmix_virtio_boot_disk (void)
{
  int chosen, soc, node;
  grub_uint32_t len;
  const char *path, *compatible;
  const grub_uint64_t *reg;
  grub_uint64_t base;
  unsigned int i;

  chosen = grub_fdt_find_subnode (grub_mmix_fdt, 0, "chosen");
  path = chosen < 0 ? NULL : grub_fdt_get_prop (grub_mmix_fdt, chosen,
                                              "bootpath", &len);
  if (!path)
    {
      if (device_count != 1)
        {
          grub_error (GRUB_ERR_BAD_DEVICE,
                      "firmware bootpath is required unless exactly one disk is present");
          return NULL;
        }
      return grub_strdup ("hd0");
    }

  if (len < 7 || path[len - 1] != '\0' || grub_strlen (path) != len - 1 ||
      grub_strncmp (path, "/soc/", 5) != 0 || grub_strchr (path + 5, '/'))
    goto invalid;
  soc = grub_fdt_find_subnode (grub_mmix_fdt, 0, "soc");
  if (soc < 0)
    goto invalid;
  node = grub_fdt_find_subnode (grub_mmix_fdt, soc, path + 5);
  if (node < 0)
    goto invalid;
  compatible = grub_fdt_get_prop (grub_mmix_fdt, node, "compatible", &len);
  if (!compatible || len != sizeof ("virtio,mmio") ||
      grub_memcmp (compatible, "virtio,mmio", len) != 0)
    goto invalid;
  reg = grub_fdt_get_prop (grub_mmix_fdt, node, "reg", &len);
  if (!reg || len != 16)
    goto invalid;
  base = grub_be_to_cpu64 (grub_get_unaligned64 (reg));
  for (i = 0; i < device_count; i++)
    if (physical ((const void *) devices[i]->mmio) == base)
      return grub_xasprintf ("hd%u", i);

invalid:
  grub_error (GRUB_ERR_BAD_DEVICE, "invalid or unavailable firmware boot disk");
  return NULL;
}

void
grub_mmix_virtio_fini (void)
{
  unsigned i;
  for (i = 0; i < device_count; i++)
    write_reg (devices[i], 0x70, 0);
}
