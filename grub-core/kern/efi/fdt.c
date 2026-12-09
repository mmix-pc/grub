/* fdt.c - EFI Flattened Device Tree interaction */
/*
 *  GRUB  --  GRand Unified Bootloader
 *  Copyright (C) 2006,2007  Free Software Foundation, Inc.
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

#include <grub/efi/efi.h>
#include <grub/mm.h>

static grub_guid_t fdt_guid = GRUB_EFI_DEVICE_TREE_GUID;
static void *firmware_fdt;
static void *installed_fdt;
static grub_efi_uintn_t installed_pages;

void *
grub_efi_get_firmware_fdt (void)
{
  void *tree = (installed_fdt ? firmware_fdt :
                grub_efi_find_configuration_table (&fdt_guid));

  grub_dprintf ("linux", "firmware FDT @ %p\n", tree);
  return tree;
}

/* Take ownership of the prepared tree after publishing it.  */
grub_err_t
grub_efi_fdt_install (void *tree, grub_efi_uintn_t pages)
{
  grub_efi_boot_services_t *b = grub_efi_system_table->boot_services;
  void *previous = grub_efi_find_configuration_table (&fdt_guid);
  grub_efi_status_t status;

  status = b->install_configuration_table (&fdt_guid, tree);
  if (status != GRUB_EFI_SUCCESS)
    return grub_error (GRUB_ERR_IO, N_("failed to install FDT"));

  firmware_fdt = previous;
  installed_fdt = tree;
  installed_pages = pages;

  /* The table may outlive GRUB if firmware refuses to restore it.  */
  grub_efi_forget_pages ((grub_addr_t) tree, pages);
  grub_dprintf ("fdt", "installed FDT configuration table @ %p\n", tree);
  return GRUB_ERR_NONE;
}

grub_err_t
grub_efi_fdt_restore (void)
{
  grub_efi_boot_services_t *b = grub_efi_system_table->boot_services;
  grub_efi_status_t status;

  if (!installed_fdt)
    return GRUB_ERR_NONE;

  if (grub_efi_find_configuration_table (&fdt_guid) != firmware_fdt)
    {
      status = b->install_configuration_table (&fdt_guid, firmware_fdt);
      if (status != GRUB_EFI_SUCCESS)
        return grub_error (GRUB_ERR_IO, N_("failed to restore firmware FDT"));
    }

  grub_efi_free_pages ((grub_addr_t) installed_fdt, installed_pages);
  installed_fdt = NULL;
  return GRUB_ERR_NONE;
}
