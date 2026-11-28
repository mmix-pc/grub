#include <grub/types.h>
#include <grub/err.h>
#include <grub/linux.h>
#include <grub/misc.h>
#include <grub/file.h>
#include <grub/mm.h>
#include <grub/safemath.h>
#include <grub/verify.h>

struct newc_head
{
  char magic[6];
  char ino[8];
  char mode[8];
  char uid[8];
  char gid[8];
  char nlink[8];
  char mtime[8];
  char filesize[8];
  char devmajor[8];
  char devminor[8];
  char rdevmajor[8];
  char rdevminor[8];
  char namesize[8];
  char check[8];
} GRUB_PACKED;

struct grub_linux_initrd_component
{
  grub_file_t file;
  char *newc_name;
  grub_size_t *dirs;
  grub_size_t ndirs;
  grub_off_t size;
};

struct dir
{
  const char *name;
  grub_size_t len;
  struct dir *next;
  struct dir *child;
};

static char
hex (grub_uint8_t val)
{
  if (val < 10)
    return '0' + val;
  return 'a' + val - 10;
}

static void
set_field (char *var, grub_uint32_t val)
{
  int i;
  char *ptr = var;
  for (i = 28; i >= 0; i -= 4)
    *ptr++ = hex((val >> i) & 0xf);
}

/* NAME_LEN excludes the terminating NUL.  */
static grub_err_t
newc_header_size (grub_size_t name_len, grub_size_t *size)
{
  grub_size_t namesize, total;

  if (grub_add (name_len, 1, &namesize) || namesize > GRUB_UINT_MAX
      || grub_add (sizeof (struct newc_head), namesize, &total)
      || ALIGN_UP_OVF (total, 4, size))
    {
      grub_error (GRUB_ERR_OUT_OF_RANGE, N_("the initrd is too big"));
      return GRUB_ERR_OUT_OF_RANGE;
    }

  return GRUB_ERR_NONE;
}

static grub_uint8_t *
make_header (grub_uint8_t *ptr,
	     const char *name, grub_size_t len,
	     grub_uint32_t mode,
	     grub_off_t fsize)
{
  struct newc_head *head = (struct newc_head *) ptr;
  grub_size_t oh = 0;

  grub_memcpy (head->magic, "070701", 6);
  set_field (head->ino, 0);
  set_field (head->mode, mode);
  set_field (head->uid, 0);
  set_field (head->gid, 0);
  set_field (head->nlink, 1);
  set_field (head->mtime, 0);
  set_field (head->filesize, fsize);
  set_field (head->devmajor, 0);
  set_field (head->devminor, 0);
  set_field (head->rdevmajor, 0);
  set_field (head->rdevminor, 0);
  set_field (head->namesize, len);
  set_field (head->check, 0);
  ptr += sizeof (struct newc_head);
  grub_memcpy (ptr, name, len - 1);
  ptr[len - 1] = '\0';
  grub_dprintf ("linux", "newc: Creating path '%s', mode=%s%o, size=%" PRIuGRUB_OFFSET "\n",
		(const char *) ptr, (mode == 0) ? "" : "0", mode, fsize);
  ptr += len;
  oh = ALIGN_UP_OVERHEAD (sizeof (struct newc_head) + len, 4);
  grub_memset (ptr, 0, oh);
  ptr += oh;
  return ptr;
}

static void
free_dir (struct dir *root)
{
  if (!root)
    return;
  free_dir (root->next);
  free_dir (root->child);
  grub_free (root);
}

static grub_err_t
prepare_dirs (struct grub_linux_initrd_component *component, struct dir **root,
	      grub_size_t *size)
{
  const char *name = component->newc_name;
  const char *cb, *ce = name;
  const char *p;
  grub_size_t capacity = 0;
  struct dir *cur;

  *size = 0;
  for (p = name; *p; p++)
    if (*p == '/')
      capacity++;
  if (capacity)
    {
      component->dirs = grub_calloc (capacity, sizeof (*component->dirs));
      if (!component->dirs)
	return grub_errno;
    }

  while (1)
    {
      for (cb = ce; *cb == '/'; cb++);
      for (ce = cb; *ce && *ce != '/'; ce++);
      if (!*ce)
	break;

      for (cur = *root; cur; cur = cur->next)
	if (cur->len == (grub_size_t) (ce - cb)
	    && grub_memcmp (cur->name, cb, ce - cb) == 0)
	  break;
      if (!cur)
	{
	  struct dir *n;
	  grub_size_t header_size;

	  if (newc_header_size (ce - name, &header_size))
	    return grub_errno;
	  if (grub_add (*size, header_size, size))
	    return grub_error (GRUB_ERR_OUT_OF_RANGE, N_("the initrd is too big"));

	  n = grub_zalloc (sizeof (*n));
	  if (!n)
	    return grub_errno;
	  n->name = cb;
	  n->len = ce - cb;
	  n->next = *root;
	  *root = n;
	  component->dirs[component->ndirs++] = ce - name;
	  cur = n;
	}
      root = &cur->child;
    }
  return GRUB_ERR_NONE;
}

grub_err_t
grub_initrd_init (int argc, char *argv[],
		  struct grub_linux_initrd_context *initrd_ctx)
{
  int i;
  int newc = 0;
  struct dir *root = 0;

  initrd_ctx->nfiles = 0;
  initrd_ctx->size = 0;
  initrd_ctx->components = grub_calloc (argc, sizeof (initrd_ctx->components[0]));
  if (!initrd_ctx->components)
    return grub_errno;

  for (i = 0; i < argc; i++)
    {
      struct grub_linux_initrd_component *component = &initrd_ctx->components[i];
      const char *fname = argv[i];

      initrd_ctx->nfiles++;
      if (ALIGN_UP_OVF (initrd_ctx->size, 4, &initrd_ctx->size))
	goto overflow;

      if (grub_strncmp (fname, "newc:", 5) == 0)
	{
	  const char *ptr = fname + 5;
	  const char *eptr;

	  while (*ptr == '/')
	    ptr++;
	  eptr = grub_strchr (ptr, ':');
	  if (eptr)
	    {
	      grub_size_t dir_size, header_size;

	      if (newc_header_size (eptr - ptr, &header_size))
		goto fail;
	      component->newc_name = grub_strndup (ptr, eptr - ptr);
	      if (!component->newc_name
		  || prepare_dirs (component, &root, &dir_size))
		goto fail;
	      if (grub_add (initrd_ctx->size, header_size, &initrd_ctx->size)
		  || grub_add (initrd_ctx->size, dir_size, &initrd_ctx->size))
		goto overflow;
	      fname = eptr + 1;
	    }
	}
      if (component->newc_name)
	newc = 1;
      else if (newc)
	{
	  if (grub_add (initrd_ctx->size,
			ALIGN_UP (sizeof (struct newc_head)
				  + sizeof ("TRAILER!!!"), 4),
			&initrd_ctx->size))
	    goto overflow;
	  free_dir (root);
	  root = 0;
	  newc = 0;
	}
      component->file = grub_file_open (fname, GRUB_FILE_TYPE_LINUX_INITRD
					     | GRUB_FILE_TYPE_NO_DECOMPRESS
					     | GRUB_FILE_TYPE_VERIFY_IN_PLACE);
      if (!component->file)
	goto fail;

      component->size = grub_file_size (component->file);
      if (component->size > GRUB_SSIZE_MAX
	  || (component->newc_name && component->size > GRUB_UINT_MAX)
	  || grub_add (initrd_ctx->size, component->size, &initrd_ctx->size))
	goto overflow;
    }

  if (newc)
    {
      if (ALIGN_UP_OVF (initrd_ctx->size, 4, &initrd_ctx->size)
	  || grub_add (initrd_ctx->size,
		       ALIGN_UP (sizeof (struct newc_head)
				 + sizeof ("TRAILER!!!"), 4),
		       &initrd_ctx->size))
	goto overflow;
    }
  free_dir (root);
  return GRUB_ERR_NONE;

 overflow:
  grub_error (GRUB_ERR_OUT_OF_RANGE, N_("the initrd is too big"));
 fail:
  free_dir (root);
  return grub_initrd_close (initrd_ctx);
}

grub_size_t
grub_get_initrd_size (struct grub_linux_initrd_context *initrd_ctx)
{
  return initrd_ctx->size;
}

grub_err_t
grub_initrd_close (struct grub_linux_initrd_context *initrd_ctx)
{
  struct grub_error_saved error;
  int i;

  if (!initrd_ctx->components)
    return grub_errno;

  grub_error_save (&error);
  for (i = 0; i < initrd_ctx->nfiles; i++)
    {
      grub_free (initrd_ctx->components[i].newc_name);
      grub_free (initrd_ctx->components[i].dirs);
      if (initrd_ctx->components[i].file
	  && grub_file_close (initrd_ctx->components[i].file) != GRUB_ERR_NONE
	  && error.grub_errno == GRUB_ERR_NONE)
	grub_error_save (&error);
      grub_errno = GRUB_ERR_NONE;
    }
  grub_free (initrd_ctx->components);
  initrd_ctx->components = NULL;
  grub_error_load (&error);
  return grub_errno;
}

grub_err_t
grub_initrd_load (struct grub_linux_initrd_context *initrd_ctx,
		  void *target)
{
  grub_uint8_t *ptr = target;
  int i;
  int newc = 0;
  grub_ssize_t cursize = 0;
  grub_err_t status;

  for (i = 0; i < initrd_ctx->nfiles; i++)
    {
      const struct grub_linux_initrd_component *component = &initrd_ctx->components[i];

      grub_memset (ptr, 0, ALIGN_UP_OVERHEAD (cursize, 4));
      ptr += ALIGN_UP_OVERHEAD (cursize, 4);

      if (component->newc_name)
	{
	  grub_size_t j;

	  for (j = 0; j < component->ndirs; j++)
	    ptr = make_header (ptr, component->newc_name,
			       component->dirs[j] + 1, 040777, 0);
	  ptr = make_header (ptr, component->newc_name,
			     grub_strlen (component->newc_name) + 1,
			     0100777, component->size);
	  newc = 1;
	}
      else if (newc)
	{
	  ptr = make_header (ptr, "TRAILER!!!", sizeof ("TRAILER!!!"),
			     0, 0);
	  newc = 0;
	}

      cursize = component->size;
      if (grub_file_read (component->file, ptr, cursize)
	  != cursize)
	{
	  if (!grub_errno)
	    grub_error (GRUB_ERR_FILE_READ_ERROR, N_("premature end of file %s"),
			component->file->name);
	  status = grub_errno;
	  goto fail;
	}

      /*
       * Measure the buffer the kernel is actually going to consume. The
       * verifiers which authenticate the file already ran when it was opened
       * by grub_initrd_init(), which matters because on the EFI LoadFile2
       * path we are called from the Linux EFI stub, i.e. after the kernel has
       * been started.
       */
      status = grub_verify_in_place (component->file, ptr, cursize);
      if (status != GRUB_ERR_NONE)
	{
	  if (grub_errno == GRUB_ERR_NONE)
	    grub_error (status, N_("in-place verification failed: %s"),
			component->file->name);
	  goto fail;
	}

      ptr += cursize;
    }
  if (newc)
    {
      grub_memset (ptr, 0, ALIGN_UP_OVERHEAD (cursize, 4));
      ptr += ALIGN_UP_OVERHEAD (cursize, 4);
      ptr = make_header (ptr, "TRAILER!!!", sizeof ("TRAILER!!!"), 0, 0);
    }
  return GRUB_ERR_NONE;

 fail:
  /*
   * The target is the memory the kernel is going to consume: EFI loader pages
   * or, on the LoadFile2 path, a buffer owned by the Linux EFI stub. Anything
   * copied there so far is unverified - either it was never measured or, if
   * grub_verify_in_place() is what failed, it was measured and rejected - so
   * do not leave it behind for whoever gets these pages next. Wipe the whole
   * region, not just the last component, since earlier components are just as
   * stale once the load is abandoned.
   */
  grub_memset (target, 0, initrd_ctx->size);
  grub_initrd_close (initrd_ctx);
  return status;
}
