#! /bin/sh
#
#  GRUB  --  GRand Unified Bootloader
#  Copyright (C) 2026  Free Software Foundation, Inc.
#
#  GRUB is free software: you can redistribute it and/or modify
#  it under the terms of the GNU General Public License as published by
#  the Free Software Foundation, either version 3 of the License, or
#  (at your option) any later version.
#
#  GRUB is distributed in the hope that it will be useful,
#  but WITHOUT ANY WARRANTY; without even the implied warranty of
#  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
#  GNU General Public License for more details.
#
#  You should have received a copy of the GNU General Public License
#  along with GRUB.  If not, see <http://www.gnu.org/licenses/>.

# Fails if an object file contains floating point instructions.
#
# On 32-bit PowerPC, rustc has no soft-float ABI, so Rust code is built for
# the hard-float target, while the C code is built with -msoft-float: the
# firmware may leave the FPU disabled, and GRUB does not enable it.  No
# floating point values are passed between C and Rust, so the ABI does not
# matter, but the Rust code must not use the FPU.  The build runs this check
# on the object of every Rust module.
#
# Usage: rust-check-fp.sh OBJDUMP CPU OBJECT

set -e

if [ $# -ne 3 ]; then
    echo "usage: $0 OBJDUMP CPU OBJECT" >&2
    exit 1
fi
objdump="$1"
cpu="$2"
object="$3"

case "$cpu" in
    powerpc)
	# Floating point loads and stores (lf*, stf*), arithmetic, moves and
	# conversions (all f* mnemonics) and the FPSCR accesses.
	re='^(lf|stf|f|mffs|mtfs|mcrfs)' ;;
    *)
	echo "$0: unsupported CPU $cpu" >&2
	exit 1 ;;
esac

# objdump -d prints "address:<TAB>bytes<TAB>mnemonic operands".
found=$("$objdump" -d "$object" | awk -F '\t' -v re="$re" '
    NF >= 3 { split ($3, insn, " "); if (insn[1] ~ re) print }')

if [ -n "$found" ]; then
    echo "$object: floating point instructions in Rust code:" >&2
    echo "$found" | head -n 20 >&2
    echo "The FPU may be disabled on $cpu, see conf/rust-check-fp.sh." >&2
    exit 1
fi
