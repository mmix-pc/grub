/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2013 Free Software Foundation, Inc.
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

#include <config.h>

#include <grub/util/install.h>
#include <grub/emu/hostdisk.h>
#include <grub/util/misc.h>
#include <grub/misc.h>
#include <grub/i18n.h>
#include <grub/charset.h>
#include <grub/efi/api.h>
#include <grub/gpt_partition.h>
#include <grub/i386/pc/boot.h>
#include <grub/emu/exec.h>
#include <sys/types.h>
#include <dirent.h>
#include <string.h>
#include <errno.h>
#include <grub/util/ofpath.h>
#include <stdbool.h>

#define BOOTDEV_BUFFER  1000

static char *
get_ofpathname (const char *dev)
{
  size_t alloced = 4096;
  char *ret = xmalloc (alloced);
  size_t offset = 0;
  int fd;
  pid_t pid;

  pid = grub_util_exec_pipe ((const char * []){ "ofpathname", dev, NULL }, &fd);
  if (!pid)
    goto fail;

  FILE *fp = fdopen (fd, "r");
  if (!fp)
    goto fail;

  while (!feof (fp))
    {
      size_t r;
      if (alloced == offset)
       {
         alloced *= 2;
         ret = xrealloc (ret, alloced);
       }
      r = fread (ret + offset, 1, alloced - offset, fp);
      offset += r;
    }

  if (offset > 0 && ret[offset - 1] == '\n')
    offset--;
  if (offset > 0 && ret[offset - 1] == '\r')
    offset--;
  if (alloced == offset)
    {
      alloced++;
      ret = xrealloc (ret, alloced);
    }
  ret[offset] = '\0';

  fclose (fp);

  return ret;

 fail:
  grub_util_error (_("couldn't find IEEE1275 device path for %s.\nYou will have to set `boot-device' variable manually"),
		   dev);
}

#ifdef __linux__
struct grub_install_efi_partition
{
  grub_uint32_t number;
  grub_efi_lba_t start;
  grub_efi_lba_t size;
  grub_uint8_t signature[16];
  grub_uint8_t partmap_type;
  grub_uint8_t signature_type;
};

struct grub_install_efi_registration_context
{
  const char *efifile_path;
  const struct grub_install_efi_partition *partition;
  int *registered;
};

static int
grub_install_efi_get_partition (grub_device_t efidir_grub_dev,
				struct grub_install_efi_partition *partition)
{
  grub_partition_t p = efidir_grub_dev->disk->partition;
  int ret = 0;

  if (!p || p->parent)
    return EINVAL;

  grub_memset (partition, 0, sizeof (*partition));
  partition->number = p->number + 1;
  partition->start = grub_partition_get_start (p)
    >> (efidir_grub_dev->disk->log_sector_size - GRUB_DISK_SECTOR_BITS);
  partition->size = grub_disk_native_sectors (efidir_grub_dev->disk)
    >> (efidir_grub_dev->disk->log_sector_size - GRUB_DISK_SECTOR_BITS);

  efidir_grub_dev->disk->partition = p->parent;
  if (grub_strcmp (p->partmap->name, "msdos") == 0)
    {
      partition->partmap_type = 1;
      partition->signature_type = 1;
      ret = grub_disk_read (efidir_grub_dev->disk, 0,
				     GRUB_BOOT_MACHINE_WINDOWS_NT_MAGIC,
				     4, partition->signature);
    }
  else if (grub_strcmp (p->partmap->name, "gpt") == 0)
    {
      struct grub_gpt_partentry gptdata;

      partition->partmap_type = 2;
      partition->signature_type = 2;
      ret = grub_disk_read (efidir_grub_dev->disk, p->offset, p->index,
				     sizeof (gptdata), &gptdata);
      if (!ret)
	grub_memcpy (partition->signature, &gptdata.guid, 16);
    }
  else
    ret = EINVAL;
  efidir_grub_dev->disk->partition = p;

  if (ret == EINVAL)
    return ENOTSUP;
  return ret ? EIO : 0;
}

static int
grub_install_efi_char16_equal (grub_uint16_t c1, grub_uint16_t c2)
{
  if (c1 < 0x80 && c2 < 0x80)
    return grub_tolower (c1) == grub_tolower (c2);
  return c1 == c2;
}

static int
grub_install_efi_file_path_matches (const grub_efi_file_path_device_path_t *file,
				     grub_size_t node_length,
				     const grub_uint16_t *path,
				     grub_size_t path_length)
{
  const grub_uint8_t *file_path = (const grub_uint8_t *) file->path_name;
  grub_size_t file_path_bytes = node_length - sizeof (file->header);
  grub_size_t i;

  if (file_path_bytes < (path_length + 1) * 2)
    return 0;

  for (i = 0; i < path_length; i++)
    {
      grub_uint16_t c = file_path[2 * i]
	| ((grub_uint16_t) file_path[2 * i + 1] << 8);

      if (!grub_install_efi_char16_equal (c, path[i]))
	return 0;
    }

  return file_path[2 * path_length] == 0
    && file_path[2 * path_length + 1] == 0;
}

static int
grub_install_efi_hd_matches (const grub_efi_hard_drive_device_path_t *hd,
				     const struct grub_install_efi_partition *partition)
{
  grub_size_t signature_size;

  if (grub_le_to_cpu32 (hd->partition_number) != partition->number
	  || grub_le_to_cpu64 (hd->partition_start) != partition->start
	  || grub_le_to_cpu64 (hd->partition_size) != partition->size
	  || hd->partmap_type != partition->partmap_type
	  || hd->signature_type != partition->signature_type)
    return 0;

  signature_size = partition->signature_type == 1 ? 4 : 16;
  return grub_memcmp (hd->partition_signature, partition->signature,
			      signature_size) == 0;
}

static int
grub_install_efi_load_option_matches (const void *data, grub_size_t size,
				       const char *efifile_path,
				       const struct grub_install_efi_partition *partition)
{
  /* EFI_LOAD_OPTION is followed by a UTF-16 description and a device path
     list.  Parse the variable directly so registration checks do not depend
     on efibootmgr's human-readable output.  */
  const grub_uint8_t *bytes = data;
  const grub_uint8_t *end = bytes + size;
  const grub_uint8_t *description;
  const grub_uint8_t *path_list;
  const grub_efi_device_path_t *dp;
  const grub_efi_hard_drive_device_path_t *hd = NULL;
  grub_uint16_t *path16;
  grub_size_t path16_length;
  grub_uint16_t path_list_length;
  int result = 0;

  path16 = xmalloc ((grub_strlen (efifile_path)
		     * GRUB_MAX_UTF16_PER_UTF8 + 1) * sizeof (*path16));
  path16_length = grub_utf8_to_utf16 (
    path16, grub_strlen (efifile_path) * GRUB_MAX_UTF16_PER_UTF8,
    (const grub_uint8_t *) efifile_path, grub_strlen (efifile_path), NULL);

  if (size < 6)
    goto out;

  grub_memcpy (&path_list_length, bytes + 4, sizeof (path_list_length));
  path_list_length = grub_le_to_cpu16 (path_list_length);
  description = bytes + 6;
  while (description + 1 < end
	 && (description[0] != 0 || description[1] != 0))
    description += 2;
  if (description + 2 > end)
    goto out;

  path_list = description + 2;
  if (path_list_length < sizeof (grub_efi_device_path_t)
      || path_list > end || path_list_length > (grub_size_t) (end - path_list))
    goto out;

  dp = (const grub_efi_device_path_t *) path_list;
  end = path_list + path_list_length;
  int file_seen = 0;
  while ((const grub_uint8_t *) dp + sizeof (*dp) <= end)
    {
      grub_uint16_t node_length = GRUB_EFI_DEVICE_PATH_LENGTH (dp);

      if (node_length < sizeof (*dp)
	  || (const grub_uint8_t *) dp + node_length > end)
	goto out;

      if (GRUB_EFI_DEVICE_PATH_TYPE (dp) == GRUB_EFI_MEDIA_DEVICE_PATH_TYPE
	  && GRUB_EFI_DEVICE_PATH_SUBTYPE (dp)
	     == GRUB_EFI_HARD_DRIVE_DEVICE_PATH_SUBTYPE
	  && node_length >= sizeof (grub_efi_hard_drive_device_path_t))
	hd = (const grub_efi_hard_drive_device_path_t *) dp;
      else if (GRUB_EFI_DEVICE_PATH_TYPE (dp)
	       == GRUB_EFI_MEDIA_DEVICE_PATH_TYPE
	       && GRUB_EFI_DEVICE_PATH_SUBTYPE (dp)
	       == GRUB_EFI_FILE_PATH_DEVICE_PATH_SUBTYPE)
	{
	  if (!file_seen)
	    {
	      file_seen = 1;
	      if (hd
		  && grub_install_efi_file_path_matches (
		       (const grub_efi_file_path_device_path_t *) dp,
		       node_length, path16, path16_length)
		  && grub_install_efi_hd_matches (hd, partition))
		{
		  result = 1;
		  goto out;
		}
	    }
	}

      if (GRUB_EFI_END_ENTIRE_DEVICE_PATH (dp))
	break;
      if (GRUB_EFI_DEVICE_PATH_TYPE (dp) == GRUB_EFI_END_DEVICE_PATH_TYPE
	  && GRUB_EFI_DEVICE_PATH_SUBTYPE (dp)
	     == GRUB_EFI_END_THIS_DEVICE_PATH_SUBTYPE)
	{
	  hd = NULL;
	  file_seen = 0;
	}
      dp = (const grub_efi_device_path_t *)
	((const grub_uint8_t *) dp + node_length);
    }

out:
  free (path16);
  return result;
}

static int
grub_install_efi_registration_hook (const void *data, grub_size_t size,
					    void *hook_data)
{
  struct grub_install_efi_registration_context *context = hook_data;

  if (grub_install_efi_load_option_matches (
	data, size, context->efifile_path, context->partition))
    {
      if (verbosity)
	grub_util_info (_("EFI already registered: path = `%s'"),
			context->efifile_path);
      ++*context->registered;
      return 1;
    }

  return 0;
}
#endif

static int
grub_install_efi_is_registered (grub_device_t efidir_grub_dev,
				 const char *efifile_path, int *registered)
{
#ifdef __linux__
  struct grub_install_efi_partition partition;
  int ret;

  ret = grub_install_efi_get_partition (efidir_grub_dev, &partition);
  if (ret)
    {
      grub_util_warn (_("Unable to determine the ESP identity: %s"),
		      strerror (ret));
      grub_errno = GRUB_ERR_NONE;
      return 0;
    }

  struct grub_install_efi_registration_context context = {
    efifile_path, &partition, registered
  };

  ret = grub_install_efi_for_each_variable (
	grub_install_efi_registration_hook, &context);
  if (ret)
    grub_util_warn (_("Unable to inspect EFI boot entries: %s"),
		    strerror (ret));
#else
  int fd;
  pid_t pid = grub_util_exec_pipe ((const char * []){ "efibootmgr", NULL }, &fd);
  char *line = NULL;
  size_t len = 0;

  (void) efidir_grub_dev;

  if (!pid)
    {
      grub_util_warn (_("Unable to open stream from %s: %s"),
		      "efibootmgr", strerror (errno));
      return errno;
    }

  FILE *fp = fdopen (fd, "r");
  if (!fp)
    {
      grub_util_warn (_("Unable to open stream from %s: %s"),
		      "efibootmgr", strerror (errno));
      return errno;
    }

  line = xmalloc (80);
  len = 80;
  while (getline (&line, &len, fp) != -1)
    {
      if (grub_memcmp (line, "Boot", sizeof ("Boot") - 1) == 0
	  && line[sizeof ("Boot") - 1] >= '0'
	  && line[sizeof ("Boot") - 1] <= '9'
	  && strcasestr (line, efifile_path))
	{
	  if (verbosity)
	    grub_util_info (_("EFI already registered: path = `%s'"),
			    efifile_path);
	  ++*registered;
	}
    }

  free (line);
  fclose (fp);
#endif
  return 0;
}

int
grub_install_register_efi (grub_device_t efidir_grub_dev,
			   const char *efifile_path,
			   const char *efi_distributor)
{
  const char * efidir_disk;
  int efidir_part;
  int ret;
  efidir_disk = grub_util_biosdisk_get_osdev (efidir_grub_dev->disk);
  efidir_part = efidir_grub_dev->disk->partition ? efidir_grub_dev->disk->partition->number + 1 : 1;

  if (grub_util_exec_redirect_null ((const char * []){ "efibootmgr", "--version", NULL }))
    {
      /* TRANSLATORS: This message is shown when required executable `%s'
	 isn't found.  */
      grub_util_error (_("%s: not found"), "efibootmgr");
    }

  /* On Linux, we need the efivars kernel modules.  */
#ifdef __linux__
  grub_util_exec ((const char * []){ "modprobe", "-q", "efivars", NULL });
#endif
  int registered = 0;
  ret = grub_install_efi_is_registered (efidir_grub_dev, efifile_path,
					&registered);
  if (ret)
    return ret;

  if (registered)
    {
      grub_util_warn (_("GRUB already registered with EFI at `%s', not modifying configuration.\n"
                        "Use %s to check your boot configuration"), efifile_path, "efibootmgr");
      return 0;
    }

  char *efidir_part_str = xasprintf ("%d", efidir_part);

  if (!verbosity)
    ret = grub_util_exec ((const char * []){ "efibootmgr", "-q",
	  "-c", "-d", efidir_disk,
	  "-p", efidir_part_str, "-w",
	  "-L", efi_distributor, "-l",
	  efifile_path, NULL });
  else
    ret = grub_util_exec ((const char * []){ "efibootmgr",
	  "-c", "-d", efidir_disk,
	  "-p", efidir_part_str, "-w",
	  "-L", efi_distributor, "-l",
	  efifile_path, NULL });
  free (efidir_part_str);
  return ret;
}


char *
add_multiple_nvme_bootdevices (const char *install_device)
{
  char *sysfs_path, *nvme_ns, *ptr, *non_splitter_path;
  unsigned int nsid;
  char *multipath_boot, *ofpath, *ext_dir;
  struct dirent *ep, *splitter_ep;
  DIR *dp, *splitter_dp;
  char *cntl_id, *dirR1 = NULL, *dirR2 = NULL, *splitter_info_path;
  bool is_FC = false, is_splitter = false;

  nvme_ns = grub_strstr (install_device, "nvme");
  if (nvme_ns == NULL)
    return NULL;
  nsid = of_path_get_nvme_nsid (nvme_ns);
  if (nsid == 0)
    return NULL;

  sysfs_path = nvme_get_syspath (nvme_ns);
  ofpath = get_ofpathname (nvme_ns);

  if (grub_strstr (ofpath, "fibre-channel"))
    {
      char *tmp = xasprintf ("%s/device", sysfs_path);
      free (sysfs_path);
      sysfs_path = tmp;
      is_FC = true;
    }
  else
    {
      char *tmp = xasprintf ("%s/subsystem", sysfs_path);
      free (sysfs_path);
      sysfs_path = tmp;
      is_FC = false;
    }
  free (ofpath);

  if (is_FC == false)
    {
      cntl_id = grub_strstr (nvme_ns, "e");
      dirR1 = xasprintf ("nvme%c",cntl_id[1]);

      splitter_info_path = xasprintf ("/sys/block/%s/device", nvme_ns);
      splitter_dp = opendir (splitter_info_path);
      free (splitter_info_path);
      if (!splitter_dp)
        {
	  free (sysfs_path);
          free (dirR1);
          return NULL;
        }

      while ((splitter_ep = readdir (splitter_dp)) != NULL)
        {
          if (grub_strstr (splitter_ep->d_name, "nvme"))
	    {
	      if (grub_strstr (splitter_ep->d_name, dirR1))
	        continue;

              ext_dir = grub_strchr (splitter_ep->d_name, 'e');
              if (grub_strchr (ext_dir, 'n') == NULL)
	        {
                  dirR2 = xasprintf("%s", splitter_ep->d_name);
	          is_splitter = true;
	          break;
	        }
	    }
        }
      closedir (splitter_dp);
    }
  {
    char *tmp = xrealpath (sysfs_path);
    free (sysfs_path);
    sysfs_path = tmp;
  }
  dp = opendir (sysfs_path);
  if (!dp)
    {
      free (sysfs_path);
      free (dirR1);
      free (dirR2);
      return NULL;
    }

  ptr = multipath_boot = xmalloc (BOOTDEV_BUFFER);
  *ptr = '\0';
  if (is_splitter == false && is_FC == false)
    {
      size_t len;
      char *p = get_ofpathname (dirR1);
      non_splitter_path = xasprintf ("%s/namespace@%x:1 ", p, nsid);
      free (p);
      len = strlen (non_splitter_path);
      if (len < BOOTDEV_BUFFER)
	{
	  memcpy (ptr, non_splitter_path, len);
	  ptr += len;
	  *ptr = '\0';
	}
      else
	grub_util_warn (_("Maximum size of bootlist exceeded"));
      free (non_splitter_path);
    }
  else
    {
      while ((ep = readdir (dp)) != NULL)
        {
          char *path;

          if (grub_strstr (ep->d_name, "nvme") != NULL)
            {
	      char *p;
              if (is_FC == false && grub_strstr (ep->d_name, dirR1) == NULL &&
                  grub_strstr (ep->d_name, dirR2) == NULL)
                continue;
	      p = get_ofpathname (ep->d_name);
              path = xasprintf ("%s/namespace@%x ", p, nsid);
	      free (p);
              if ((strlen (multipath_boot) + strlen (path)) >= BOOTDEV_BUFFER)
                {
                  grub_util_warn (_("Maximum five entries are allowed in the bootlist"));
                  free (path);
                  break;
                }
              memcpy (ptr, path, strlen (path));
              ptr += strlen (path);
	      *ptr = '\0';
              free (path);
            }
        }
    }

  /* Remove trailing space if present */
  if (ptr > multipath_boot && *(ptr - 1) == ' ')
    *(ptr - 1) = '\0';

  closedir (dp);
  free (sysfs_path);
  free (dirR1);
  free (dirR2);

  if (*multipath_boot == '\0')
    {
      free (multipath_boot);
      return NULL;
    }

  return multipath_boot;
}

void
grub_install_register_ieee1275 (int is_prep, const char *install_device,
				int partno, const char *relpath)
{
  char *boot_device;

  if (grub_util_exec_redirect_null ((const char * []){ "ofpathname", "--version", NULL }))
    {
      /* TRANSLATORS: This message is shown when required executable `%s'
	 isn't found.  */
      grub_util_error (_("%s: not found"), "ofpathname");
    }

  /* Get the Open Firmware device tree path translation.  */
  if (!is_prep)
    {
      char *ptr;
      char *ofpath;
      const char *iptr;

      ofpath = get_ofpathname (install_device);
      boot_device = xmalloc (strlen (ofpath) + 1
			     + sizeof ("XXXXXXXXXXXXXXXXXXXX")
			     + 1 + strlen (relpath) + 1);
      ptr = grub_stpcpy (boot_device, ofpath);
      *ptr++ = ':';
      grub_snprintf (ptr, sizeof ("XXXXXXXXXXXXXXXXXXXX"), "%d",
		     partno);
      ptr += strlen (ptr);
      *ptr++ = ',';
      for (iptr = relpath; *iptr; iptr++, ptr++)
	{
	  if (*iptr == '/')
	    *ptr = '\\';
	  else
	    *ptr = *iptr;
	}
      *ptr = '\0';
    }
  else if (grub_strstr (install_device, "nvme"))
    {
      boot_device = add_multiple_nvme_bootdevices (install_device);
      if (boot_device == NULL)
	grub_util_error (_("couldn't find IEEE1275 device path for %s.\nYou will have to set `boot-device' variable manually"),
			install_device);
    }
  else
    {
      boot_device = get_ofpathname (install_device);
      if (grub_strstr (boot_device, "nvme-of"))
        {
          free (boot_device);
          boot_device = add_multiple_nvme_bootdevices (install_device);
	  if (boot_device == NULL)
	    grub_util_error (_("couldn't find IEEE1275 device path for %s.\nYou will have to set `boot-device' variable manually"),
			    install_device);
        }
    }

  if (grub_util_exec ((const char * []){ "nvsetenv", "boot-device",
	  boot_device, NULL }))
    {
      char *cmd = xasprintf ("setenv boot-device %s", boot_device);
      grub_util_error (_("`nvsetenv' failed. \nYou will have to set `boot-device' variable manually.  At the IEEE1275 prompt, type:\n  %s\n"),
		       cmd);
      free (cmd);
    }

  free (boot_device);
}

void
grub_install_sgi_setup (const char *install_device,
			const char *imgfile, const char *destname)
{
  grub_util_exec ((const char * []){ "dvhtool", "-d",
	install_device, "--unix-to-vh",
	imgfile, destname, NULL });
  grub_util_warn ("%s", _("You will have to set `SystemPartition' and `OSLoader' manually."));
}
