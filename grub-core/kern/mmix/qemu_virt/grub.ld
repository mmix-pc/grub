/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Prototype firmware-loaded ELF. Keep Linux's low-memory load area free. */
ENTRY(start)
PHDRS { text PT_LOAD FLAGS(5); data PT_LOAD FLAGS(6); }
SECTIONS
{
  . = 0x8000000010000000;
  .text : AT(ADDR(.text) - 0x8000000000000000) {
    KEEP(*(.text.entry)) *(.text .text.*)
  } :text
  .rodata : AT(ADDR(.rodata) - 0x8000000000000000) {
    *(.rodata .rodata.*)
  } :text
  . = ALIGN(8192);
  .data : AT(ADDR(.data) - 0x8000000000000000) {
    *(.data .data.*)
  } :data
  .bss : AT(ADDR(.bss) - 0x8000000000000000) {
    *(.bss .bss.*) *(COMMON)
  } :data
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
