/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2022  Free Software Foundation, Inc.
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

#include <grub/loader.h>
#include <grub/dl.h>
#include <grub/command.h>
#include <grub/time.h>
#include <grub/file.h>

#include <grub/emu/exec.h>
#include <grub/emu/hostfile.h>
#include <grub/emu/misc.h>

GRUB_MOD_LICENSE ("GPLv3+");

static grub_dl_t my_mod;

static char *boot_cmdline;

/*
 * A kernel or initrd resolved to a host path for kexec(8); PATH is
 * owned by us, SPOOLED marks it as a temp file to unlink as well.
 */
struct host_file
{
  char *path;
  int spooled;
};

static struct host_file kernel_file;
static struct host_file initrd_file;

static void
host_file_free (struct host_file *hf)
{
  if (!hf->path)
    return;

  if (hf->spooled)
    grub_util_spool_unlink (hf->path);
  grub_free (hf->path);
  hf->path = NULL;
  hf->spooled = 0;
}

/*
 * Resolve GRUB_PATH into HF as a host path that kexec(8) can consume,
 * using the file in place whenever possible:
 *
 * - if it already names a regular file in the host namespace, use it
 *   as-is (previous behaviour: configs written for grub-emu may use
 *   host paths);
 * - if it can be opened through GRUB's file machinery:
 *   - hostfs files are host files already, use them in place;
 *   - if the underlying device is mounted on the host (e.g. the boot
 *     partition at /boot), use the file in that mount in place;
 *   - otherwise (memdisk, unmounted images, cryptodisks, ...) spool
 *     the contents to a temporary host file.
 *
 * Opening through GRUB makes $root-relative paths and explicit device
 * syntax like (hd0,msdos1)/vmlinuz resolve the same way as on real
 * platforms, and lets verifiers see the file.  GRUB_FILE_TYPE_NO_DECOMPRESS
 * keeps filters from transparently decompressing the image.  HF->PATH
 * is always a single allocation owned by the caller; on error HF is
 * left empty.
 */
static grub_err_t
resolve_host_path (const char *grub_path, enum grub_file_type type,
		   struct host_file *hf)
{
  grub_file_t file = NULL;
  char *host;

  hf->path = NULL;
  hf->spooled = 0;

  grub_errno = GRUB_ERR_NONE;

  if (grub_util_is_regular (grub_path))
    {
      grub_dprintf ("linux", "kexec: %s: using host file in place\n",
		    grub_path);
      hf->path = grub_xasprintf ("%s", grub_path);
    }
  else
    {
      file = grub_file_open (grub_path, type | GRUB_FILE_TYPE_NO_DECOMPRESS);
      if (!file)
	return grub_errno;

      host = (char *) grub_util_hostfs_path (file);
      if (host)
	{
	  grub_dprintf ("linux", "kexec: %s: using hostfs file %s in place\n",
			grub_path, host);
	  hf->path = grub_xasprintf ("%s", host);
	}
      else
	{
	  host = grub_util_mounted_path (file, grub_path);
	  if (host)
	    {
	      grub_dprintf ("linux",
			    "kexec: %s: using mounted file %s in place\n",
			    grub_path, host);
	      hf->path = host;
	    }
	  else
	    {
	      host = grub_util_spool_file (file);
	      if (host)
		{
		  grub_dprintf ("linux", "kexec: %s: spooled to %s\n",
				grub_path, host);
		  hf->path = host;
		  hf->spooled = 1;
		}
	    }
	}

      grub_file_close (file);
    }

  if (!hf->path)
    {
      if (grub_errno == GRUB_ERR_NONE)
	grub_error (GRUB_ERR_FILE_NOT_FOUND,
		    N_("cannot find file `%s'"), grub_path);
      return grub_errno;
    }

  return GRUB_ERR_NONE;
}



static grub_err_t
grub_linux_boot (void)
{
  grub_err_t rc = GRUB_ERR_NONE;
  char *initrd_param;
  const char *kexec[] = {"kexec", "-la", kernel_file.path, boot_cmdline, NULL, NULL};
  const char *systemctl[] = {"systemctl", "kexec", NULL};
  int kexecute = grub_util_get_kexecute ();

  if (!kernel_file.path)
    return grub_error (GRUB_ERR_BAD_ARGUMENT, N_("no kernel loaded"));

  if (initrd_file.path)
    {
      initrd_param = grub_xasprintf ("--initrd=%s", initrd_file.path);
      kexec[3] = initrd_param;
      kexec[4] = boot_cmdline;
    }
  else
    initrd_param = grub_xasprintf ("%s", "");

  grub_dprintf ("linux", "%serforming 'kexec -la %s %s %s'\n",
                (kexecute) ? "P" : "Not p",
                kernel_file.path, initrd_param, boot_cmdline);

  if (kexecute)
    rc = grub_util_exec (kexec);

  /*
   * 'kexec -la' has consumed the spooled copy, if any, and the paths
   * are not used past this point.
   */
  host_file_free (&kernel_file);
  host_file_free (&initrd_file);

  grub_free (initrd_param);

  if (rc != GRUB_ERR_NONE)
    {
      grub_error (rc, N_("error trying to perform kexec load operation"));
      grub_sleep (3);
      return rc;
    }

  if (kexecute < 1)
    grub_fatal (N_("use '%s %s' to force a system restart"), program_name, "--kexec");

  grub_dprintf ("linux", "Performing 'systemctl kexec' (%s) ",
		(kexecute==1) ? "do-or-die" : "just-in-case");
  rc = grub_util_exec (systemctl);

  /* `systemctl kexec` is "asynchronous" and will return even on success. */
  if (rc == 0)
    grub_sleep (10);

  if (kexecute == 1)
    grub_fatal (N_("error trying to perform 'systemctl kexec': %d"), rc);

  /*
   * WARNING: forcible reset should only be used in read-only environments.
   * grub-emu cannot check for these - users beware.
   */
  grub_dprintf ("linux", "Performing 'kexec -ex'");
  kexec[1] = "-ex";
  kexec[2] = NULL;
  rc = grub_util_exec (kexec);
  if (rc != GRUB_ERR_NONE)
    grub_fatal (N_("error trying to directly perform 'kexec -ex': %d"), rc);

  return rc;
}

static grub_err_t
grub_linux_unload (void)
{
  /* Unloading: we're no longer in use. */
  grub_dl_unref (my_mod);
  grub_free (boot_cmdline);
  boot_cmdline = NULL;
  host_file_free (&kernel_file);
  host_file_free (&initrd_file);
  return GRUB_ERR_NONE;
}

static grub_err_t
grub_cmd_linux (grub_command_t cmd __attribute__ ((unused)), int argc,
		char *argv[])
{
  grub_err_t err;
  int i;
  char *tempstr;

  if (argc == 0)
    return grub_error (GRUB_ERR_BAD_ARGUMENT, N_("filename expected"));

  host_file_free (&kernel_file);
  err = resolve_host_path (argv[0], GRUB_FILE_TYPE_LINUX_KERNEL, &kernel_file);
  if (err != GRUB_ERR_NONE)
    return err;

  /* Mark ourselves as in-use: a kernel is loaded through us now. */
  grub_dl_ref (my_mod);

  grub_free (boot_cmdline);
  boot_cmdline = NULL;

  if (argc > 1)
    {
      boot_cmdline = grub_xasprintf ("--command-line=%s", argv[1]);
      for (i = 2; i < argc; i++)
        {
          tempstr = grub_xasprintf ("%s %s", boot_cmdline, argv[i]);
          grub_free (boot_cmdline);
          boot_cmdline = tempstr;
        }
    }

  grub_loader_set (grub_linux_boot, grub_linux_unload, 0);

  return GRUB_ERR_NONE;
}

static grub_err_t
grub_cmd_initrd (grub_command_t cmd __attribute__ ((unused)), int argc,
		 char *argv[])
{
  grub_err_t err;

  if (argc == 0)
    return grub_error (GRUB_ERR_BAD_ARGUMENT, N_("filename expected"));

  host_file_free (&initrd_file);
  err = resolve_host_path (argv[0], GRUB_FILE_TYPE_LINUX_INITRD, &initrd_file);
  if (err != GRUB_ERR_NONE)
    return err;

  /* We are done - mark ourselves as on longer in use. */
  grub_dl_unref (my_mod);

  return GRUB_ERR_NONE;
}

static grub_command_t cmd_linux, cmd_initrd;

GRUB_MOD_INIT (linux)
{
  cmd_linux = grub_register_command ("linux", grub_cmd_linux, 0,
				     N_("Load Linux."));
  cmd_initrd = grub_register_command ("initrd", grub_cmd_initrd, 0,
				      N_("Load initrd."));
  my_mod = mod;
}

GRUB_MOD_FINI (linux)
{
  grub_unregister_command (cmd_linux);
  grub_unregister_command (cmd_initrd);
}
