/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <grub/kernel.h>
#include <grub/device.h>
#include <grub/file.h>
#include <grub/gpt_partition.h>
#include <grub/msdos_partition.h>
#include <grub/machine/kernel.h>
#include <grub/memory.h>
#include <grub/mm.h>
#include <grub/misc.h>
#include <grub/term.h>
#include <grub/terminfo.h>
#include <grub/time.h>
#include <grub/fdt.h>

void grub_mmix_virtio_init (void);
void grub_mmix_virtio_fini (void);
void grub_ext2_init (void);
void grub_part_gpt_init (void);

extern grub_uint64_t grub_mmix_loader_stack;
void *grub_mmix_fdt;
grub_addr_t grub_modbase;
static grub_uint8_t heap[16 * 1024 * 1024] __attribute__ ((aligned (8192)));
static grub_uint64_t ram_size;

static void
serial_put (struct grub_term_output *term __attribute__ ((unused)), int c)
{
  volatile grub_uint8_t *uart = (void *) GRUB_MMIX_UART_BASE;
  while (!(uart[5] & 0x20))
    grub_cpu_idle ();
  uart[0] = c;
}

static int
serial_get (struct grub_term_input *term __attribute__ ((unused)))
{
  volatile grub_uint8_t *uart = (void *) GRUB_MMIX_UART_BASE;
  return (uart[5] & 1) ? uart[0] : -1;
}

static struct grub_terminfo_input_state input_state = { .readkey = serial_get };
static struct grub_terminfo_output_state output_state = {
  .put = serial_put, .size = {80, 24}
};
static struct grub_term_input input = {
  .name = "console", .getkey = grub_terminfo_getkey,
  .init = grub_terminfo_input_init, .data = &input_state
};
static struct grub_term_output output = {
  .name = "console", .putchar = grub_terminfo_putchar,
  .getwh = grub_terminfo_getwh, .getxy = grub_terminfo_getxy,
  .gotoxy = grub_terminfo_gotoxy, .cls = grub_terminfo_cls,
  .setcolorstate = grub_terminfo_setcolorstate,
  .setcursor = grub_terminfo_setcursor,
  .flags = GRUB_TERM_CODE_TYPE_ASCII, .data = &output_state
};

static grub_uint64_t
get_time_ms (void)
{
  return *(volatile grub_uint64_t *) 0x8001000020000000ULL / 1000000;
}

void
grub_machine_init (void)
{
  const grub_uint64_t *reg;
  grub_uint32_t len;
  int memory, cpus, node, cpu0, reserved;
  const grub_uint32_t *stack_handle, *handle;
  unsigned cpu_count = 0;

  grub_mm_init_region (heap, sizeof (heap));
  grub_install_get_time_ms (get_time_ms);
  grub_terminfo_init ();
  grub_terminfo_output_init (&output);
  grub_terminfo_output_register (&output, "vt100");
  grub_term_register_input ("console", &input);
  grub_term_register_output ("console", &output);
  if (grub_fdt_check_header_nosize (grub_mmix_fdt))
    grub_fatal ("invalid MMIX firmware FDT");
  memory = grub_fdt_find_subnode (grub_mmix_fdt, 0, "memory@0");
  if (memory < 0)
    grub_fatal ("missing MMIX memory node");
  reg = grub_fdt_get_prop (grub_mmix_fdt, memory, "reg", &len);
  if (!reg || len != 16 || grub_get_unaligned64 (reg) != 0)
    grub_fatal ("invalid MMIX memory range");
  ram_size = grub_be_to_cpu64 (grub_get_unaligned64 (reg + 1));
  cpus = grub_fdt_find_subnode (grub_mmix_fdt, 0, "cpus");
  if (cpus < 0)
    grub_fatal ("missing MMIX CPU topology");
  for (node = grub_fdt_first_node (grub_mmix_fdt, cpus); node >= 0;
       node = grub_fdt_next_node (grub_mmix_fdt, node))
    {
      const char *name = grub_fdt_get_nodename (grub_mmix_fdt, node);
      if (name && grub_strncmp (name, "cpu@", 4) == 0)
        cpu_count++;
    }
  if (cpu_count != 1)
    grub_fatal ("MMIX GRUB currently requires one CPU");
  cpu0 = grub_fdt_find_subnode (grub_mmix_fdt, cpus, "cpu@0");
  reserved = grub_fdt_find_subnode (grub_mmix_fdt, 0, "reserved-memory");
  if (cpu0 < 0 || reserved < 0)
    grub_fatal ("missing MMIX loader stack description");
  stack_handle = grub_fdt_get_prop (grub_mmix_fdt, cpu0,
                                    "qemu,initial-register-stack", &len);
  if (!stack_handle || len != 4)
    grub_fatal ("missing MMIX loader stack handle");
  for (node = grub_fdt_first_node (grub_mmix_fdt, reserved); node >= 0;
       node = grub_fdt_next_node (grub_mmix_fdt, node))
    {
      handle = grub_fdt_get_prop (grub_mmix_fdt, node, "phandle", &len);
      if (!handle || len != 4 || *handle != *stack_handle)
        continue;
      reg = grub_fdt_get_prop (grub_mmix_fdt, node, "reg", &len);
      if (!reg || len != 16 || grub_be_to_cpu64 (grub_get_unaligned64 (reg + 1)) != 32768)
        grub_fatal ("invalid MMIX loader stack size");
      grub_mmix_loader_stack = grub_be_to_cpu64 (grub_get_unaligned64 (reg));
      break;
    }
  if (!grub_mmix_loader_stack || (grub_mmix_loader_stack & 8191) ||
      grub_mmix_loader_stack > ram_size || ram_size - grub_mmix_loader_stack < 32768)
    grub_fatal ("invalid MMIX loader stack address");
  grub_mmix_virtio_init ();
  grub_ext2_init ();
  grub_part_gpt_init ();
}

void
grub_machine_fini (int flags __attribute__ ((unused)))
{
  grub_mmix_virtio_fini ();
}

void
grub_exit (void)
{
  *(volatile grub_uint32_t *) GRUB_MMIX_POWER_COMMAND = GRUB_MMIX_POWER_HALT;
  for (;;)
    __asm__ volatile ("SYNC 4");
}

grub_err_t
grub_machine_mmap_iterate (grub_memory_hook_t hook, void *data)
{
  hook (0, ram_size, GRUB_MEMORY_AVAILABLE, data);
  return GRUB_ERR_NONE;
}

struct boot_location
{
  char *device;
  unsigned int matches;
};

/* Only the selected disk is searched. Never choose between multiple menus.  */
static int
find_boot_config (const char *name, struct boot_location *location)
{
  char *filename = grub_xasprintf ("(%s)/boot/grub/grub.cfg", name);
  grub_file_t file;

  if (!filename)
    return 1;
  file = grub_file_open (filename, GRUB_FILE_TYPE_CONFIG);
  grub_free (filename);
  if (!file)
    {
      if (grub_errno == GRUB_ERR_UNKNOWN_FS || grub_errno == GRUB_ERR_FILE_NOT_FOUND)
        grub_errno = GRUB_ERR_NONE;
      return grub_errno != GRUB_ERR_NONE;
    }
  if (grub_file_size (file) == 0)
    {
      grub_file_close (file);
      grub_error (GRUB_ERR_BAD_FILE_TYPE, "empty boot configuration on %s", name);
      return 1;
    }
  grub_file_close (file);
  if (++location->matches > 1)
    {
      grub_error (GRUB_ERR_BAD_DEVICE, "multiple boot configurations on the boot disk");
      return 1;
    }
  location->device = grub_strdup (name);
  return location->device == NULL;
}

static int
find_boot_partition (grub_disk_t disk, const grub_partition_t partition, void *data)
{
  char *part = grub_partition_get_name (partition);
  char *name;
  int stop;

  if (!part)
    return 1;
  name = grub_xasprintf ("%s,%s", disk->name, part);
  grub_free (part);
  if (!name)
    return 1;
  stop = find_boot_config (name, data);
  grub_free (name);
  return stop;
}

void
grub_machine_get_bootlocation (char **device, char **path)
{
  char *disk_name = grub_mmix_virtio_boot_disk ();
  grub_device_t root;
  struct grub_msdos_partition_mbr mbr;
  struct boot_location location = { 0 };
  unsigned int i;
  int partitioned = 0;

  if (!disk_name)
    grub_fatal ("cannot select boot disk: %s", grub_errmsg);
  root = grub_device_open (disk_name);
  if (!root || !root->disk ||
      grub_disk_read (root->disk, 0, 0, sizeof (mbr), &mbr))
    grub_fatal ("cannot read boot disk: %s", grub_errmsg);
  for (i = 0; i < 4; i++)
    if (mbr.entries[i].type == GRUB_PC_PARTITION_TYPE_GPT_DISK ||
        (mbr.signature == grub_cpu_to_le16_compile_time (GRUB_PC_PARTITION_SIGNATURE) &&
         mbr.entries[i].type != GRUB_PC_PARTITION_TYPE_NONE))
      partitioned = 1;

  if (partitioned)
    grub_gpt_partition_map_iterate (root->disk, find_boot_partition, &location);
  else
    find_boot_config (disk_name, &location);
  if (grub_errno)
    grub_fatal ("cannot locate boot configuration: %s", grub_errmsg);
  if (!location.device)
    grub_fatal ("no boot configuration on %s", disk_name);
  grub_device_close (root);
  grub_free (disk_name);
  *device = location.device;
  *path = grub_strdup ("/boot/grub");
  grub_printf ("MMIX GRUB: boot configuration (%s)/boot/grub/grub.cfg\n", *device);
}
