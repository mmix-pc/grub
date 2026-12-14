/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Entry ABI supplied by the MMIX virt firmware: r0=CPU, r1=physical FDT.
   rO/rS are read-only; CPU 0 uses UNSAVE to switch register stacks. */
.section .text.entry,"ax",@progbits
.global start
.type start,@function
start:
        PUT rK,0
        BNZ r0,.Lsecondary
        GETA r255,%geta(grub_mmix_fdt)
        SETH r240,0x8000
        OR r241,r1,r240
        STOU r241,r255,0
        GETA r255,%geta(grub_mmix_register_stack)
        SETH r254,0xe700
        SETL r253,304
        STOU r254,r255,r253
        ADDU r255,r255,r253
        UNSAVE r255
        GETA r254,%geta(grub_mmix_stack_end)
        OR r253,r254,0
        PUSHJ r31,grub_main
.Lpark:
        SYNC 4
        JMPB .Lpark
/* Firmware gives each CPU its own register stack. Do not call C, use the
   primary's stack, or change r0 until Linux takes ownership of this CPU. */
.Lsecondary:
        GETA r240,%geta(linux_handoff)
.Lwait_linux:
        LDOU r241,r240,16
        BZB r241,.Lwait_linux
        SYNC 3
        LDOU r1,r240,0
        LDOU r248,r240,8
        PUT rL,2
        GO r255,r248,0
.size start,.-start

.text
.global grub_mmix_enter_linux
.type grub_mmix_enter_linux,@function
grub_mmix_enter_linux:
        GETA r255,%geta(linux_handoff)
        STOU r231,r255,0
        STOU r232,r255,8
        /* Publish the final FDT and entry only after the kernel is loaded and
           GRUB has finished device teardown. Release all secondary CPUs. */
        SYNC 3
        SETL r240,1
        STOU r240,r255,16
        SYNC 3
        GETA r255,%geta(grub_mmix_loader_stack)
        LDOU r255,r255,0
        SETL r250,0
        SETL r251,0
.Lclear_seed:
        STOU r250,r255,r251
        ADDU r251,r251,8
        SETL r252,304
        CMPU r252,r251,r252
        BNB r252,.Lclear_seed
        SETH r254,0xe700
        STOU r254,r255,r251
        ADDU r255,r255,r251
        UNSAVE r255
        GETA r255,%geta(linux_handoff)
        LDOU r1,r255,0
        LDOU r248,r255,8
        SETL r0,0
        PUT rK,0
        GO r255,r248,0
.size grub_mmix_enter_linux,.-grub_mmix_enter_linux

.section .bss,"aw",@nobits
.balign 8
linux_handoff:
        .skip 24
.global grub_mmix_loader_stack
grub_mmix_loader_stack:
        .skip 8
.balign 8192
grub_mmix_register_stack:
        .skip 0x100000
.balign 16
        .skip 0x10000
grub_mmix_stack_end:
.section .note.GNU-stack,"",@progbits
