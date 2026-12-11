/* SPDX-License-Identifier: (Apache-2.0 WITH LLVM-exception) AND GPL-3.0-or-later */
/* Adapted from LLVM libc src/setjmp/mmix/{setjmp,longjmp}.cpp at
   f3a468c084b8e86df6efc5bd570ace38f9e0ef8b.
   Original code is part of the LLVM Project, under the Apache License v2.0
   with LLVM Exceptions; see LICENSE.llvm. GRUB-specific changes are GPLv3+. */
/* MMIX LLVM ABI: r231/r232 arguments, r253 frame and r254 stack pointer.
   Save the caller's register-stack position after removing our own window. */
#include <grub/symbol.h>
#include <grub/dl.h>

GRUB_MOD_LICENSE "GPLv3+"

.text
FUNCTION(grub_setjmp)
        OR r251,r231,0
        STOU r253,r251,0
        GET r252,rJ
        STOU r252,r251,8
        STOU r254,r251,16
        SETL r231,0
        GETA r255,.Lsaved
        PUT rJ,r255
        POP 0,0
.Lsaved:
        GET r255,rO
        STOU r255,r251,24
        GO r255,r252,0
.size grub_setjmp,.-grub_setjmp

FUNCTION(grub_longjmp)
        OR r251,r231,0
        CSZ r232,r232,1
        STOU r232,r251,32
        GETA r255,.Lunwind
        PUT rJ,r255
.Lunwind:
        GET r252,rO
        LDOU r255,r251,24
        CMPU r252,r252,r255
        BNP r252,.Lrestore
        LDOU r231,r251,32
        POP 0,0
.Lrestore:
        LDOU r253,r251,0
        LDOU r255,r251,8
        LDOU r254,r251,16
        GO r255,r255,0
.size grub_longjmp,.-grub_longjmp
.section .note.GNU-stack,"",@progbits
