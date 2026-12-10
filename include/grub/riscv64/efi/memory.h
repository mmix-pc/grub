#ifndef GRUB_MEMORY_CPU_HEADER
#include <grub/efi/memory.h>

/* With -mcmodel=medany, modules reach kernel and other module symbols
   through PC-relative relocations (R_RISCV_CALL, R_RISCV_PCREL_HI20)
   with a signed 32-bit reach, so the image and the whole heap must fit
   in a 2GiB span.  -mcmodel=large uses absolute addresses instead.  */
#ifdef __riscv_cmodel_medany
#define GRUB_EFI_HEAP_RELOCATION_REACH 0x80000000ULL
#endif

#define GRUB_EFI_MAX_USABLE_ADDRESS 0xffffffffffffULL

#endif /* ! GRUB_MEMORY_CPU_HEADER */
