/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2025  Free Software Foundation, Inc.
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

#ifndef GRUB_CRYPTO_CRED_REGISTRY_HEADER
#define GRUB_CRYPTO_CRED_REGISTRY_HEADER 1

#include <grub/types.h>
#include <grub/err.h>

typedef struct grub_crypto_cred_registry_entry
{
  struct grub_crypto_cred_registry_entry *next;
  struct grub_crypto_cred_registry_entry **prev;
  char *id; /* UUID */
  char **sources;
  char *data;
  grub_size_t data_len;
  int is_tpm_backed;
} grub_crypto_cred_registry_entry_t;

extern grub_crypto_cred_registry_entry_t *EXPORT_VAR (crypto_cred_registry);

grub_err_t
grub_crypto_cred_registry_set (const char *uuid, const char *data, grub_size_t data_len, const char * const *sources, int is_tpm_backed);

void
grub_crypto_cred_registry_clear_all (void);

void
grub_crypto_cred_registry_clear_all_if_tpm_present (void);
#endif /* ! GRUB_CRYPTO_CRED_REGISTRY_HEADER */
