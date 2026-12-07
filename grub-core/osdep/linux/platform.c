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
#include <grub/emu/exec.h>
#include <grub/emu/misc.h>
#include <grub/util/misc.h>
#include <grub/i18n.h>
#include <sys/types.h>
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <sys/utsname.h>

static int
is_not_empty_directory (const char *dir)
{
  DIR *d;
  struct dirent *de;

  d = opendir (dir);
  if (!d)
    return 0;
  while ((de = readdir (d)))
    {
      if (strcmp (de->d_name, ".") == 0
	  || strcmp (de->d_name, "..") == 0)
	continue;
      closedir (d);
      return 1;
    }

  closedir (d);
  return 0;
}

static int
read_efi_variable (const char *path, void **data, grub_size_t *size)
{
  FILE *fp;
  grub_uint8_t *buffer;
  grub_size_t allocated = 4096;
  grub_size_t used = 0;

  fp = grub_util_fopen (path, "rb");
  if (!fp)
    return errno ? errno : EIO;

  buffer = xmalloc (allocated);
  while (!feof (fp))
    {
      size_t n;

      if (used == allocated)
	{
	  allocated *= 2;
	  buffer = xrealloc (buffer, allocated);
	}
      n = fread (buffer + used, 1, allocated - used, fp);
      used += n;
      if (ferror (fp))
	{
	  int ret = errno ? errno : EIO;
	  free (buffer);
	  fclose (fp);
	  return ret;
	}
    }
  fclose (fp);

  *data = buffer;
  *size = used;
  return 0;
}

int
grub_install_efi_for_each_variable (grub_install_efi_variable_hook_t hook,
					     void *hook_data)
{
  const char *efivars = "/sys/firmware/efi/efivars";
  const char *global_guid = "8be4df61-93ca-11d2-aa0d-00e098032b8c";
  DIR *dir;
  struct dirent *entry;
  int ret = 0;
  int dir_error = 0;

  dir = opendir (efivars);
  if (!dir)
    return errno;

  while (1)
    {
      char *path;
      void *data;
      grub_size_t size;
      int read_error;
      int i;

      errno = 0;
      entry = readdir (dir);
      if (!entry)
	{
	  dir_error = errno;
	  break;
	}

      if (grub_strlen (entry->d_name) != 45
	  || grub_strncmp (entry->d_name, "Boot", 4) != 0
	  || entry->d_name[8] != '-'
	  || grub_strcmp (entry->d_name + 9, global_guid) != 0)
	continue;
      for (i = 4; i < 8; i++)
	if (!((entry->d_name[i] >= '0' && entry->d_name[i] <= '9')
	      || (entry->d_name[i] >= 'a' && entry->d_name[i] <= 'f')
	      || (entry->d_name[i] >= 'A' && entry->d_name[i] <= 'F')))
	  break;
      if (i != 8)
	continue;

      path = xasprintf ("%s/%s", efivars, entry->d_name);
      read_error = read_efi_variable (path, &data, &size);
      free (path);
      if (read_error)
	{
	  grub_util_warn (_("Unable to read EFI variable `%s': %s"),
			  entry->d_name, strerror (read_error));
	  continue;
	}
      if (size < sizeof (grub_uint32_t))
	{
	  grub_util_warn (_("Unable to read EFI variable `%s': %s"),
			  entry->d_name, strerror (EIO));
	  free (data);
	  continue;
	}

      /* efivarfs prepends the EFI variable attributes to the payload. */
      ret = hook ((grub_uint8_t *) data + sizeof (grub_uint32_t),
		  size - sizeof (grub_uint32_t), hook_data);
      free (data);
      if (ret < 0)
	{
	  ret = -ret;
	  break;
	}
      if (ret > 0)
	{
	  ret = 0;
	  break;
	}
    }
  if (!ret && dir_error)
    ret = dir_error;
  closedir (dir);
  return ret;
}

static int
is_64_kernel (void)
{
  struct utsname un;

  if (uname (&un) < 0)
    return 0;

  return strcmp (un.machine, "x86_64") == 0;
}

static int
read_platform_size (void)
{
  FILE *fp;
  char *buf = NULL;
  size_t len = 0;
  int ret = 0;

  /* Newer kernels can tell us directly about the size of the
   * underlying firmware - let's see if that interface is there. */
  fp = grub_util_fopen ("/sys/firmware/efi/fw_platform_size", "r");
  if (fp != NULL)
  {
    if (getline (&buf, &len, fp) >= 3) /* 2 digits plus newline */
      {
	if (strncmp (buf, "32", 2) == 0)
	  ret = 32;
	else if (strncmp (buf, "64", 2) == 0)
	  ret = 64;
      }
    free (buf);
    fclose (fp);
  }

  if (ret == 0)
    {
      /* Unrecognised - fall back to matching the kernel size
       * instead */
      if (is_64_kernel ())
	ret = 64;
      else
	ret = 32;
    }

  return ret;
}

/* Are we running on an EFI-based system? */
static int
is_efi_system (void)
{
  /*
   * Linux uses efivarfs (mounted on /sys/firmware/efi/efivars) to access the
   * EFI variable store. Some legacy systems may still use the deprecated
   * efivars interface (accessed through /sys/firmware/efi/vars). Where both
   * are present, libefivar will use the former in preference, so attempting
   * to load efivars will not interfere with later operations.
   */
  grub_util_exec_redirect_all ((const char * []){ "modprobe", "efivars", NULL },
			       NULL, NULL, "/dev/null");

  grub_util_info ("Looking for /sys/firmware/efi ..");
  if (is_not_empty_directory ("/sys/firmware/efi"))
    {
      grub_util_info ("...found");
      return 1;
    }
  else
    {
      grub_util_info ("... not found");
      return 0;
    }
}

const char *
grub_install_get_default_arm_platform (void)
{
  if (is_efi_system())
    return "arm-efi";
  else
    return "arm-uboot";
}

const char *
grub_install_get_default_x86_platform (void)
{
  if (is_efi_system())
    {
      if (read_platform_size() == 64)
	return "x86_64-efi";
      else
	return "i386-efi";
    }

  grub_util_info ("Looking for /proc/device-tree ..");
  if (is_not_empty_directory ("/proc/device-tree"))
    {
      grub_util_info ("...found");
      return "i386-ieee1275";
    }

  grub_util_info ("... not found");
  return "i386-pc";
}
