/* hostdisk.c - emulate biosdisk */
/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 1999,2000,2001,2002,2003,2004,2006,2007,2008,2009,2010,2011,2012,2013  Free Software Foundation, Inc.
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

#include <config-util.h>

#include <grub/disk.h>
#include <grub/partition.h>
#include <grub/msdos_partition.h>
#include <grub/types.h>
#include <grub/err.h>
#include <grub/emu/misc.h>
#include <grub/emu/hostdisk.h>
#include <grub/emu/getroot.h>
#include <grub/file.h>
#include <grub/misc.h>
#include <grub/i18n.h>
#include <grub/list.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <assert.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <errno.h>
#include <limits.h>

#if !defined (__CYGWIN__) && !defined (__MINGW32__) && !defined (__AROS__)

#ifdef __linux__
# include <sys/ioctl.h>         /* ioctl */
# include <sys/mount.h>
#endif /* __linux__ */

grub_uint64_t
grub_util_get_fd_size (grub_util_fd_t fd, const char *name, unsigned *log_secsize)
{
  struct stat st;
  grub_int64_t ret = -1;

  if (fstat (fd, &st) < 0)
    /* TRANSLATORS: "stat" comes from the name of POSIX function.  */
    grub_util_error (_("cannot stat `%s': %s"), name, strerror (errno));
#if GRUB_DISK_DEVS_ARE_CHAR
  if (S_ISCHR (st.st_mode))
#else
  if (S_ISBLK (st.st_mode))
#endif
    ret = grub_util_get_fd_size_os (fd, name, log_secsize);
  if (ret != -1LL)
    return ret;

  if (log_secsize)
    *log_secsize = 9;

  return st.st_size;
}

int
grub_util_fd_seek (grub_util_fd_t fd, grub_uint64_t off)
{
#if SIZEOF_OFF_T == 8
  off_t offset = (off_t) off;

  if (lseek (fd, offset, SEEK_SET) != offset)
    return -1;
#elif SIZEOF_OFF64_T == 8
  off64_t offset = (off64_t) off;

  if (lseek64 (fd, offset, SEEK_SET) != offset)
    return -1;
#else
#error "No large file support"
#endif
  return 0;
}


/* Read LEN bytes from FD in BUF. Return less than or equal to zero if an
   error occurs, otherwise return LEN.  */
ssize_t
grub_util_fd_read (grub_util_fd_t fd, char *buf, size_t len)
{
  ssize_t size = 0;

  if (len > SSIZE_MAX)
    return -1;

  while (len)
    {
      ssize_t ret = read (fd, buf, len);

      if (ret == 0)
	break;

      if (ret < 0)
        {
          if (errno == EINTR)
            continue;
          else
            return ret;
        }

      len -= ret;
      buf += ret;
      size += ret;
    }

  return size;
}

/* Write LEN bytes from BUF to FD. Return less than or equal to zero if an
   error occurs, otherwise return LEN.  */
ssize_t
grub_util_fd_write (grub_util_fd_t fd, const char *buf, size_t len)
{
  ssize_t size = 0;

  if (len > SSIZE_MAX)
    return -1;

  while (len)
    {
      ssize_t ret = write (fd, buf, len);

      if (ret == 0)
	break;

      if (ret < 0)
        {
          if (errno == EINTR)
            continue;
          else
            return ret;
        }

      len -= ret;
      buf += ret;
      size += ret;
    }

  return size;
}

#if !defined (__NetBSD__) && !defined (__APPLE__) && !defined (__FreeBSD__) && !defined(__FreeBSD_kernel__)
grub_util_fd_t
grub_util_fd_open (const char *os_dev, int flags)
{
#ifdef O_LARGEFILE
  flags |= O_LARGEFILE;
#endif
#ifdef O_BINARY
  flags |= O_BINARY;
#endif
#ifdef O_CLOEXEC
  flags |= O_CLOEXEC;
#endif

  return open (os_dev, flags, S_IROTH | S_IRGRP | S_IRUSR | S_IWUSR);
}
#endif

const char *
grub_util_fd_strerror (void)
{
  return strerror (errno);
}

static int allow_fd_syncs = 1;

int
grub_util_fd_sync (grub_util_fd_t fd)
{
  if (allow_fd_syncs)
    return fsync (fd);
  return 0;
}

int
grub_util_file_sync (FILE *f)
{
  if (fflush (f) != 0)
    return -1;
  if (!allow_fd_syncs)
    return 0;
  return fsync (fileno (f));
}

void
grub_util_disable_fd_syncs (void)
{
  allow_fd_syncs = 0;
}

int
grub_util_fd_close (grub_util_fd_t fd)
{
  return close (fd);
}

char *
grub_canonicalize_file_name (const char *path)
{
#if defined (PATH_MAX)
  char *ret;

  ret = xmalloc (PATH_MAX);
  if (!realpath (path, ret))
    return NULL;
  return ret;
#else
  return realpath (path, NULL);
#endif
}

FILE *
grub_util_fopen (const char *path, const char *mode)
{
  return fopen (path, mode);
}

int
grub_util_is_directory (const char *path)
{
  struct stat st;

  if (stat (path, &st) == -1)
    return 0;

  return S_ISDIR (st.st_mode);
}

int
grub_util_is_regular (const char *path)
{
  struct stat st;

  if (stat (path, &st) == -1)
    return 0;

  return S_ISREG (st.st_mode);
}

/*
 * Size of the chunks grub_util_spool_file() copies in: a multiple of
 * GRUB's disk cache unit (GRUB_DISK_SECTOR_SIZE << GRUB_DISK_CACHE_BITS).
 */
#define SPOOL_CHUNK_SIZE (64 * 1024)

/*
 * Spool FILE to a temporary host file (kexec(8) needs a host path even
 * for files only GRUB can read); caller unlinks and frees the result.
 */
char *
grub_util_spool_file (grub_file_t file)
{
  char *tmpl;
  int fd;
  char *buf = NULL;
  grub_ssize_t n;

  tmpl = grub_xasprintf ("/tmp/grub-kexec-XXXXXX");
  if (!tmpl)
    return NULL;

  fd = mkstemp (tmpl);
  if (fd < 0)
    {
      grub_free (tmpl);
      return NULL;
    }

  buf = grub_malloc (SPOOL_CHUNK_SIZE);
  if (!buf)
    goto fail;

  while ((n = grub_file_read (file, buf, SPOOL_CHUNK_SIZE)) > 0)
    {
      grub_size_t off = 0;

      while (off < (grub_size_t) n)
	{
	  ssize_t w = write (fd, buf + off, n - off);

	  if (w < 0)
	    goto fail;
	  off += w;
	}
    }

  if (n < 0)
    goto fail;

  grub_free (buf);
  close (fd);
  return tmpl;

 fail:
  if (buf)
    grub_free (buf);
  close (fd);
  unlink (tmpl);
  grub_free (tmpl);
  return NULL;
}

/* Unlink a temporary file created by grub_util_spool_file(). */
void
grub_util_spool_unlink (const char *path)
{
  if (path)
    unlink (path);
}

/* Decode the octal escapes (\040 etc.) used in /proc/self/mounts, in place. */
static void
decode_mounts_escapes (char *s)
{
  char *r = s, *w = s;

  while (*r)
    {
      if (r[0] == '\\' && r[1] == '0'
	  && r[2] >= '0' && r[2] <= '7'
	  && r[3] >= '0' && r[3] <= '7')
	{
	  *w++ = (r[2] - '0') * 8 + (r[3] - '0');
	  r += 4;
	  continue;
	}
      *w++ = *r++;
    }
  *w = '\0';
}

/*
 * If the device of FILE is mounted on the host, return the path of FILE
 * in that mount, e.g. (hd0,msdos1)/vmlinuz -> /boot/vmlinuz, else NULL.
 */
char *
grub_util_mounted_path (grub_file_t file, const char *grub_path)
{
  grub_disk_t disk;
  const char *osdev;
  const char *fs_path;
  char *partnode = NULL;
  char *ret = NULL;
  struct stat stpart, stsrc;
  FILE *fp;
  char *line = NULL;
  size_t cap = 0;
  ssize_t len;

  if (!file->device || !file->device->disk)
    return NULL;

  disk = file->device->disk;

  /*
   * Only whole-disk host devices from the device map; this excludes
   * hostfs, memdisk, cryptodisks, disk filters and loopbacks.
   */
  osdev = grub_util_biosdisk_get_osdev (disk);
  if (!osdev)
    {
      grub_dprintf ("linux", "kexec: mount check: disk %s has no osdev\n",
		    disk->name);
      return NULL;
    }

  if (disk->partition)
    {
      grub_size_t osdevlen;
      const char *sep = "";

      /*
       * Nested partition maps (e.g. BSD inside MSDOS) have no
       * straightforward host device node.
       */
      if (disk->partition->parent)
	return NULL;

      /* /dev/vda1, /dev/sda3, /dev/nvme0n1p1, ... */
      osdevlen = grub_strlen (osdev);
      if (osdevlen > 0 && grub_isdigit (osdev[osdevlen - 1]))
	sep = "p";
      partnode = grub_xasprintf ("%s%s%u", osdev, sep,
				 disk->partition->number + 1);
      if (!partnode)
	return NULL;
    }
  else
    partnode = grub_strdup (osdev);

  if (stat (partnode, &stpart) < 0 || ! S_ISBLK (stpart.st_mode))
    {
      grub_dprintf ("linux", "kexec: mount check: %s is not a block device\n",
		    partnode);
      goto out;
    }

  /* The filesystem-relative path of FILE. */
  fs_path = grub_path;
  if (fs_path[0] == '(')
    {
      fs_path = grub_strchr (fs_path, ')');
      if (!fs_path)
	goto out;
      fs_path++;
    }

  /* Find a mount point of the partition on the host. */
  fp = grub_util_fopen ("/proc/self/mounts", "r");
  if (! fp)
    {
      grub_dprintf ("linux", "kexec: mount check: cannot open /proc/self/mounts\n");
      goto out;
    }

  while ((len = getline (&line, &cap, fp)) >= 0)
    {
      char *src, *dst, *rest;
      char *candidate;
      struct stat stcand;

      (void) len;

      /* <src> <mountpoint> <type> <options> ... */
      src = line;
      dst = grub_strchr (src, ' ');
      if (!dst)
	continue;
      *dst++ = '\0';
      rest = grub_strchr (dst, ' ');
      if (!rest)
	continue;
      *rest = '\0';

      decode_mounts_escapes (dst);

      if (src[0] != '/')
	continue;
      if (stat (src, &stsrc) < 0 || ! S_ISBLK (stsrc.st_mode))
	continue;
      if (stsrc.st_rdev != stpart.st_rdev)
	continue;

      grub_dprintf ("linux", "kexec: mount check: %s mounted at %s\n",
		    partnode, dst);

      /* This mount is on our partition; check the file is there. */
      candidate = grub_xasprintf ("%s%s", dst, fs_path);
      if (!candidate)
	break;

      if (stat (candidate, &stcand) == 0 && S_ISREG (stcand.st_mode)
	  && (grub_off_t) stcand.st_size == grub_file_size (file))
	{
	  ret = candidate;
	  break;
	}

      grub_dprintf ("linux", "kexec: mount check: %s: not found in %s\n",
		    fs_path, dst);
      grub_free (candidate);
    }

  grub_free (line);
  fclose (fp);

 out:
  grub_free (partnode);
  return ret;
}



grub_uint32_t
grub_util_get_mtime (const char *path)
{
  struct stat st;

  if (stat (path, &st) == -1)
    return 0;

  return st.st_mtime;
}

#endif

#if defined (__CYGWIN__) || (!defined (__MINGW32__) && !defined (__AROS__))

int
grub_util_is_special_file (const char *path)
{
  struct stat st;

  if (lstat (path, &st) == -1)
    return 1;
  return (!S_ISREG (st.st_mode) && !S_ISDIR (st.st_mode));
}


char *
grub_util_make_temporary_file (void)
{
  const char *t = getenv ("TMPDIR");
  size_t tl;
  char *tmp;
  if (!t)
    t = "/tmp";
  tl = strlen (t);
  tmp = xmalloc (tl + sizeof ("/grub.XXXXXX"));
  memcpy (tmp, t, tl);
  memcpy (tmp + tl, "/grub.XXXXXX",
	  sizeof ("/grub.XXXXXX"));
  if (mkstemp (tmp) == -1)
    grub_util_error (_("cannot make temporary file: %s"), strerror (errno));
  return tmp;
}

char *
grub_util_make_temporary_dir (void)
{
  const char *t = getenv ("TMPDIR");
  size_t tl;
  char *tmp;
  if (!t)
    t = "/tmp";
  tl = strlen (t);
  tmp = xmalloc (tl + sizeof ("/grub.XXXXXX"));
  memcpy (tmp, t, tl);
  memcpy (tmp + tl, "/grub.XXXXXX",
	  sizeof ("/grub.XXXXXX"));
  if (!mkdtemp (tmp))
    grub_util_error (_("cannot make temporary directory: %s"),
		     strerror (errno));
  return tmp;
}

#endif
