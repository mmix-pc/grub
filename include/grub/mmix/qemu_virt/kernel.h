/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef GRUB_KERNEL_MACHINE_HEADER
#define GRUB_KERNEL_MACHINE_HEADER 1

/* QEMU MMIX virt privileged direct-mapped platform addresses. */
#define GRUB_MMIX_UART_BASE 0x8001000010000000ULL
#define GRUB_MMIX_POWER_COMMAND 0x8001000010040004ULL
#define GRUB_MMIX_POWER_RESET 1
#define GRUB_MMIX_POWER_HALT 2
#define GRUB_MMIX_FW_CFG_BASE 0x8001000014000000ULL
#define GRUB_MMIX_VIRTIO_BASE 0x8001000040000000ULL
#define GRUB_MMIX_VIRTIO_STRIDE 0x10000ULL
#define GRUB_MMIX_VIRTIO_COUNT 32
#define GRUB_KERNEL_MACHINE_STACK_SIZE 0x8000

#ifndef ASM_FILE
#include <grub/types.h>
#include <grub/symbol.h>
extern void *EXPORT_VAR(grub_mmix_fdt);
char *grub_mmix_virtio_boot_disk (void);
void EXPORT_FUNC(grub_mmix_enter_linux) (grub_addr_t fdt, grub_addr_t entry)
  __attribute__ ((noreturn));
#endif

#endif
