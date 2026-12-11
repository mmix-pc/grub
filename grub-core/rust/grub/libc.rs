// SPDX-License-Identifier: GPL-3.0-or-later
//
//  GRUB  --  GRand Unified Bootloader
//  Copyright (C) 2026  Free Software Foundation, Inc.

//! C library functions expected by `core` or LLVM which the GRUB kernel does
//! not export under their standard names.
//!
//! `memcpy()`, `memmove()`, `memset()` and `memcmp()` are exported by the
//! kernel and used directly.  The functions here are linked into each module
//! which needs them and made local to the module by the build system, so they
//! never conflict with anything else.
//!
//! The host tools use the C library, which has all of them.

use core::ffi::{c_char, c_int, c_void};

use crate::ffi;

// rustc insists on "C" for the functions it uses itself.  memcmp() has three
// arguments: with -mregparm=3 they are all passed in registers, so "C" and
// "stdcall" (-mrtd) are the same.  This is also why LLVM's own calls to the
// memory functions of the kernel work on i386-pc.
unsafe extern "C" {
    fn memcmp(s1: *const c_void, s2: *const c_void, n: usize) -> c_int;
}

/// Used by `CStr::from_ptr()`.
///
/// # Safety
/// `s` must point to a NUL terminated string.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn strlen(s: *const c_char) -> usize {
    // SAFETY: forwarded as is.
    unsafe { ffi::grub_strlen(s) }
}

/// Emitted by LLVM for equality comparisons on some targets.
///
/// # Safety
/// `s1` and `s2` must be valid for reads of `n` bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn bcmp(s1: *const c_void, s2: *const c_void, n: usize) -> c_int {
    // SAFETY: forwarded as is.
    unsafe { memcmp(s1, s2, n) }
}
