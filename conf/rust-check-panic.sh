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

# Fails if a panic is reachable in the object of a Rust module.
#
# Rust modules must not be able to panic (see grub-core/rust/grub/panic.rs).
# Modules are built with LTO and linked with --gc-sections, so the panic
# handler, which calls grub_fatal (), is only in the object if a panic is
# reachable.  In that case, the call graph is recovered from the relocations
# (in a relocatable object, every call to another function has one, since
# rustc puts each function in its own section, either in the code or in a
# constant pool the code loads the address from), and every function calling
# the panic machinery of core (core::panicking::*, unwrap_failed, the slice
# index failures, ...) must be part of that machinery itself or one of the
# exceptions below.  Anything else, i.e. code of the module or of the grub
# crate which can panic, fails the build.
#
# The only exceptions are the integer formatting functions of core.  Their
# bounds checks cannot fail (digits are written into a buffer sized for the
# largest number), but depending on the version of rustc and of the LLVM it
# is built with, the optimizer does not always remove them.
#
# If the panic handler is present but no call into the panic machinery is
# found, the analysis failed (e.g. names which objdump does not demangle), and
# the check fails as well.
#
# Usage: rust-check-panic.sh NM OBJDUMP OBJECT

set -e

if [ $# -ne 3 ]; then
    echo "usage: $0 NM OBJDUMP OBJECT" >&2
    exit 1
fi
nm="$1"
objdump="$2"
object="$3"

# No panic handler, no reachable panic.
if ! "$nm" -u "$object" | grep -q 'grub_fatal$'; then
    exit 0
fi

# The panic machinery of core and alloc, and the panic handler.
machinery='^(core|alloc)::.*(panic|_fail)|rust_begin_unwind$'
# Functions whose panics are known to be unreachable.
exceptions='^<[iu](8|16|32|64|128|size) as core::fmt::[A-Za-z]+>::fmt$|^core::fmt::num::'

# The input of awk is made of three parts:
#
# - The symbol table (objdump -t), "VALUE FLAGS SECTION<TAB>SIZE NAME".
#   --special-syms is needed for the local labels of RISC-V (.L*).
# - The relocations of the sections which are not code (objdump -r), after
#   "RELOCATION RECORDS FOR [SECTION]:", as "OFFSET R_TYPE TARGET".
# - The disassembly (objdump -dr): "Disassembly of section NAME:", then
#   "ADDRESS <FUNCTION>:" for each function, and the relocations as
#   "OFFSET: R_TYPE<TAB>TARGET[+-ADDEND]".
#
# A call is usually a relocation in the code against the callee, or against
# the section symbol of the callee, which is mapped to the (demangled) name of
# the function in that section.  But code may also load the address of the
# callee from a constant pool in a data section (e.g. with the large code
# model on RISC-V, where the code references a .LCPI* label, or SECTION+OFFSET,
# in .data.rel.ro).  So a target which is in a data section at an offset with
# a relocation stands for the target of that relocation.
result=$({
    echo "@symbols"; "$objdump" -t --special-syms -C "$object"
    echo "@relocations"; "$objdump" -r -C "$object"
    echo "@code"; "$objdump" -dr -C "$object"
} | awk -v machinery="$machinery" -v exceptions="$exceptions" '
    # Normalizes a hexadecimal number, with or without 0x or a sign.
    function hex(x) {
	x = tolower(x); sub (/^[+-]/, "", x); sub (/^0x/, "", x)
	sub (/^0+/, "", x)
	return x == "" ? "0" : x
    }
    function strip_addend(x) {
	sub (/[+-]0x[0-9a-fA-F]+$/, "", x)
	return x
    }
    # Maps the section symbol of a function to its name.
    function function_of(x) {
	return (x in section_fn) ? section_fn[x] : x
    }
    # Returns the functions a relocation target stands for, separated by
    # newlines.
    function resolve(target,    base, addend, list, i, location) {
	base = strip_addend(target)
	addend = substr(target, length(base) + 1)
	if (addend ~ /^-/)
	    return function_of(base)
	location = base " " hex(addend)
	if (location in data)
	    return function_of(strip_addend(data[location]))
	if (addend != "")
	    return function_of(base)
	# Local labels may have the same name in different sections.
	list = ""
	for (i = 1; i <= nsym[base]; i++) {
	    location = sym[base, i]
	    if (location in data)
		list = list "\n" function_of(strip_addend(data[location]))
	}
	return list != "" ? substr(list, 2) : function_of(base)
    }
    /^@symbols$/ { part = "symbols"; next }
    /^@relocations$/ { part = "relocations"; next }
    /^@code$/ { part = "code"; next }
    part == "symbols" {
	if ($0 !~ /^[0-9a-fA-F]+ .*\t[0-9a-fA-F]+ /)
	    next
	name = $0; sub (/^[^\t]*\t[0-9a-fA-F]+ /, "", name)
	head = $0; sub (/\t.*/, "", head)
	n = split (head, field, " ")
	sym[name, ++nsym[name]] = field[n] " " hex(field[1])
	next
    }
    part == "relocations" {
	if ($0 ~ /^RELOCATION RECORDS FOR \[/) {
	    section = $0
	    sub (/^RELOCATION RECORDS FOR \[/, "", section); sub (/\]:$/, "", section)
	    # Code is handled with the disassembly.
	    data_section = (section !~ /^\.(text|debug|rela?\.|eh_frame)/)
	    next
	}
	if (data_section && $0 ~ /^[0-9a-fA-F]+[ \t]+R_[A-Za-z0-9_]+[ \t]/) {
	    target = $0; sub (/^[0-9a-fA-F]+[ \t]+R_[A-Za-z0-9_]+[ \t]+/, "", target)
	    data[section " " hex($1)] = target
	}
	next
    }
    part != "code" { next }
    /^Disassembly of section / {
	section = $0
	sub (/^Disassembly of section /, "", section); sub (/:$/, "", section)
	first = 1; next
    }
    # Local labels like .Lpcrel_hi0 (RISC-V) are not functions.
    /^[0-9a-fA-F]+ <\.L.*>:$/ { next }
    /^[0-9a-fA-F]+ <.*>:$/ {
	fn = $0; sub (/^[0-9a-fA-F]+ </, "", fn); sub (/>:$/, "", fn)
	if (first) { section_fn[section] = fn; first = 0 }
	next
    }
    /^[ \t]*[0-9a-fA-F]+: R_[A-Za-z0-9_]+\t/ && fn != "" {
	n = split ($0, field, "\t")
	calls[++ncalls] = fn; callees[ncalls] = field[n]
    }
    END {
	for (i = 1; i <= ncalls; i++) {
	    n = split (resolve(callees[i]), list, "\n")
	    for (j = 1; j <= n; j++) {
		callee = list[j]
		if (callee !~ machinery)
		    continue
		found = 1
		caller = calls[i]
		if (caller ~ machinery || caller ~ exceptions)
		    continue
		if (!(caller in bad))
		    bad[caller] = callee
	    }
	}
	if (!found)
	    print "?"
	for (caller in bad)
	    print "  " caller " (calls " bad[caller] ")"
    }' | sort)

if [ -z "$result" ]; then
    exit 0
fi

echo "$object: error: a panic is reachable in this Rust module." >&2
echo "Rust modules must not be able to panic, see \"Rust Panics\" in the" >&2
echo "GRUB developer manual." >&2
if [ "$result" = "?" ]; then
    echo "The panic handler is linked in, but no call into the panic machinery" >&2
    echo "of core was found in the output of $objdump." >&2
else
    echo "Functions which can panic:" >&2
    echo "$result" | head -n 20 >&2
fi
echo "Configure with --enable-rust-panic to build anyway (development only)." >&2
exit 1
