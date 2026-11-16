/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2026  Free Software Foundation, Inc.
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

#include <grub/dl.h>
#include <grub/command.h>
#include <grub/misc.h>
#include <grub/i18n.h>
#include <grub/mm.h>
#include <grub/list.h>
#include <grub/crypto_cred_registry.h>
#include <grub/cryptodisk.h>
#include <grub/env.h>
#include <grub/file.h>

GRUB_MOD_LICENSE ("GPLv3+");

grub_crypto_cred_registry_entry_t *crypto_cred_registry;

static int
is_disk_unprotected (grub_disk_t disk)
{
  grub_command_t cmd;
  char *disk_str;
  grub_size_t disk_str_len;
  int res;

  if (disk->dev->id == GRUB_DISK_DEVICE_CRYPTODISK_ID)
    return 0; /* This is (crypto*) disk */

  if (disk->dev->id == GRUB_DISK_DEVICE_DISKFILTER_ID)
    {
      char opt[] = "--quiet";
      char *args[2];

      cmd = grub_command_find ("cryptocheck");
      if (!cmd) /* No diskfilter module loaded for some reason */
        return 1;

      disk_str_len = grub_strlen (disk->name) + 2 + 1;
      disk_str = grub_malloc (disk_str_len);
      if (!disk_str) /* Something is wrong, better report as unencrypted */
        return 1;

      grub_snprintf (disk_str, disk_str_len, "(%s)", disk->name);
      args[0] = opt;
      args[1] = disk_str;
      res = cmd->func (cmd, 2, args);
      grub_free (disk_str);
      return (res != GRUB_ERR_NONE); /* GRUB_ERR_NONE for encrypted */
    }
  return 1;
}

static grub_file_t
grub_cred_guard_open (grub_file_t io,
		enum grub_file_type type __attribute__ ((unused)))
{
  grub_disk_t disk;

  if (!io)
    return io;

  disk = io->device ? io->device->disk : NULL;

  if (disk &&
      (disk->dev->id == GRUB_DISK_DEVICE_MEMDISK_ID
       || disk->dev->id == GRUB_DISK_DEVICE_PROCFS_ID))
    return io;

  /* Ensure second stage files is in a protected location or grub won't hand
   * over the key and discards it */
  switch (type & GRUB_FILE_TYPE_MASK)
    {
      case GRUB_FILE_TYPE_ACPI_TABLE:
      case GRUB_FILE_TYPE_CONFIG:
      case GRUB_FILE_TYPE_DEVICE_TREE_IMAGE:
      case GRUB_FILE_TYPE_FONT:
      case GRUB_FILE_TYPE_GRUB_MODULE:
      case GRUB_FILE_TYPE_GRUB_MODULE_LIST:
      case GRUB_FILE_TYPE_LINUX_KERNEL:
      case GRUB_FILE_TYPE_LINUX_INITRD:
      case GRUB_FILE_TYPE_LOADENV:
      case GRUB_FILE_TYPE_THEME:
	if (!disk || is_disk_unprotected (disk))
	  {
	    grub_crypto_cred_registry_clear_all ();
	    grub_errno = GRUB_ERR_NONE;
	  }
	break;
      default:
	break;
    }

  return io;
}

grub_err_t
grub_crypto_cred_registry_set (const char *uuid, const char *data, grub_size_t data_len, const char * const *sources, int is_tpm_backed)
{
  grub_crypto_cred_registry_entry_t *entry = NULL;
  char *data_copy = NULL;
  char **sources_copy = NULL;
  static int registered_filter = 0;

  if (!uuid)
    return grub_error (GRUB_ERR_BAD_ARGUMENT, N_("UUID is required"));

  FOR_LIST_ELEMENTS (entry, crypto_cred_registry)
    if (entry->id && grub_uuidcasecmp (entry->id, uuid, GRUB_CRYPTODISK_MAX_UUID_LENGTH) == 0)
      break;

  if (data && data_len)
    {
      data_copy = grub_malloc (data_len);
      if (!data_copy)
	goto fail;
      grub_memcpy (data_copy, data, data_len);
    }

  if (sources && sources[0])
    {
      int i, num;

      for (num = 1; num <= 8; num++)
	if (!sources[num])
	  break;

      if (num > 8)
	{
	  grub_error (GRUB_ERR_BAD_ARGUMENT, N_("Too many sources, maximum is 8"));
	  goto fail;
	}

      sources_copy = grub_calloc (num + 1, sizeof (*sources_copy));
      if (!sources_copy)
	goto fail;

      for (i = 0; i < num; i++)
	{
	  sources_copy[i] = grub_strdup (sources[i]);
	  if (!sources_copy[i])
	    goto fail;
	}
    }

  if (!entry)
    {
      char *id_copy = grub_strdup (uuid);
      if (!id_copy)
	goto fail;
      entry = grub_zalloc (sizeof (*entry));
      if (!entry)
	{
	  grub_free (id_copy);
	  goto fail;
	}
      entry->id = id_copy;
      grub_list_push (GRUB_AS_LIST_P (&crypto_cred_registry), GRUB_AS_LIST (entry));
    }

  if (data_copy)
    {
      if (entry->data)
	grub_memset (entry->data, 0, entry->data_len);
      grub_free (entry->data);
      entry->data = data_copy;
      entry->data_len = data_len;
    }

  if (sources_copy)
    {
      if (entry->sources)
	{
	  int i;

	  for (i = 0; entry->sources[i]; i++)
	    grub_free (entry->sources[i]);
	  grub_free (entry->sources);
	}
      entry->sources = sources_copy;
    }

  /* Sticky: once a key came from the TPM, it stays TPM-backed. */
  if (is_tpm_backed >= 0)
    entry->is_tpm_backed |= is_tpm_backed;

  /*
   * The credential guard filter runs on every file open. The overhead is
   * small, but there is no reason to pay it when there is nothing to protect,
   * so register it dynamically, only once a key is actually cached in memory.
   * Entries that only record keyfile paths (no data yet) don't need it.
   */
  if (entry->data && !registered_filter)
    {
      grub_file_filter_register (GRUB_FILE_FILTER_CRED_GUARD, grub_cred_guard_open);
      registered_filter = 1;
    }

  return GRUB_ERR_NONE;

 fail:
  grub_error_push ();
  grub_free (data_copy);
  if (sources_copy)
    {
      int i;

      for (i = 0; sources_copy[i]; i++)
	grub_free (sources_copy[i]);
    }
  grub_free (sources_copy);
  grub_error_pop ();
  return grub_errno;
}

static void
crypto_cred_registry_entry_free (grub_crypto_cred_registry_entry_t *entry)
{
  if (entry->data)
    grub_memset (entry->data, 0, entry->data_len);
  grub_free (entry->data);
  grub_free (entry->id);

  if (entry->sources)
    {
      grub_size_t i;

      for (i = 0; entry->sources[i]; i++)
	grub_free (entry->sources[i]);
      grub_free (entry->sources);
    }

  grub_free (entry);
}

void
grub_crypto_cred_registry_clear_all (void)
{
  grub_crypto_cred_registry_entry_t *entry, *next;

  FOR_LIST_ELEMENTS_SAFE (entry, next, crypto_cred_registry)
    {
      grub_list_remove (GRUB_AS_LIST (entry));
      crypto_cred_registry_entry_free (entry);
    }
}

static int
crypto_cred_registry_has_tpm_entry (void)
{
  grub_crypto_cred_registry_entry_t *entry;

  FOR_LIST_ELEMENTS (entry, crypto_cred_registry)
    if (entry->is_tpm_backed)
      return 1;

  return 0;
}

void
grub_crypto_cred_registry_clear_all_if_tpm_present (void)
{
  /* Discard all keys if any of them is tpm */
  if (crypto_cred_registry_has_tpm_entry ())
    grub_crypto_cred_registry_clear_all ();
}

/*
 * initramfs_keyfile CRYPTOUUID KEYFILEPATH [KEYFILEPATH...]
 * Instructs GRUB to pass its key for the unlocked cryptodisk with the given
 * UUID to the target initramfs, which resides in that encrypted partition.
 * Up to 8 keyfile paths may be given; they are the paths in the initramfs
 * where the key is injected. Both the UUID and at least one path are
 * mandatory. The initramfs can then reuse the key to unlock the partition
 * without prompting for a password again, or achieve unattended booting
 * when a TPM key is used to attest the boot integrity.
 */
static grub_err_t
grub_cmd_initramfs_keyfile (grub_command_t c __attribute__ ((unused)),
			   int argc, char **argv)
{
  const char *path[9];
  int i;

  if (argc < 2)
    return grub_error (GRUB_ERR_BAD_ARGUMENT,
		       N_("expected CRYPTOUUID KEYFILEPATH [KEYFILEPATH...]"));

  if (argc - 1 > 8)
    return grub_error (GRUB_ERR_BAD_ARGUMENT, N_("Too many paths, maximum is 8"));

  if (!*argv[0])
    return grub_error (GRUB_ERR_BAD_ARGUMENT, N_("UUID is required"));

  if (grub_strlen (argv[0]) > GRUB_CRYPTODISK_MAX_UUID_LENGTH)
    return grub_error (GRUB_ERR_BAD_ARGUMENT, N_("UUID is too long"));

  for (i = 1; i < argc; i++)
    {
      if (!*argv[i])
	return grub_error (GRUB_ERR_BAD_ARGUMENT, N_("empty keyfile path"));
      path[i - 1] = argv[i];
    }
  path[argc - 1] = NULL;

  /* Only record the paths; the key itself is filled in when the disk is unlocked. */
  return grub_crypto_cred_registry_set (argv[0], NULL, 0, path, -1);
}

static grub_command_t cmd_keyfile;

GRUB_MOD_INIT(crypto_cred_registry)
{
  cmd_keyfile = grub_register_command ("initramfs_keyfile", grub_cmd_initramfs_keyfile,
				       N_("CRYPTOUUID KEYFILEPATH [KEYFILEPATH...]"),
				       N_("Pass the key of a cryptodisk to the initramfs at the given paths."));
  grub_dl_set_persistent (mod);
}

GRUB_MOD_FINI(crypto_cred_registry)
{
  grub_file_filter_unregister (GRUB_FILE_FILTER_CRED_GUARD);
  grub_unregister_command (cmd_keyfile);
}

