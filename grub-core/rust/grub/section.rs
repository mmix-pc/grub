// SPDX-License-Identifier: GPL-3.0-or-later
//
//  GRUB  --  GRand Unified Bootloader
//  Copyright (C) 2026  Free Software Foundation, Inc.

//! Data placed into sections of a module, for the module loader and the build
//! system:
//!
//! * `.module_license`: the license of the module, see [`module!`],
//! * `.grub_markers`: the lines for command.lst and the other lists generated
//!   at build time, see [`command!`].  The build system extracts this section
//!   and removes it from the module.  The names in these lines end up in
//!   assembler strings, so they are checked with [`check_marker_name`].
//!
//! These functions are used by the macros of this crate.  They are only
//! evaluated at compile time: errors are reported by the compiler, and no code
//! ends up in the module.
//!
//! [`module!`]: crate::module
//! [`command!`]: crate::command

use core::ffi::CStr;

/// Copies `s` into an array of exactly its length.
pub const fn to_array<const N: usize>(s: &str) -> [u8; N] {
    let bytes = s.as_bytes();
    assert!(bytes.len() == N, "length mismatch");
    let mut array = [0u8; N];
    let mut i = 0;
    while i < N {
        array[i] = bytes[i];
        i += 1;
    }
    array
}

/// Converts a NUL terminated string into a `CStr`.
pub const fn cstr(s: &'static str) -> &'static CStr {
    match CStr::from_bytes_with_nul(s.as_bytes()) {
        Ok(s) => s,
        Err(_) => panic!("strings passed to C must not contain NUL"),
    }
}

/// Checks a name used in a marker line, e.g. a command name.
pub const fn check_marker_name(name: &str) {
    let bytes = name.as_bytes();
    assert!(!bytes.is_empty(), "empty name");
    let mut i = 0;
    while i < bytes.len() {
        let c = bytes[i];
        assert!(
            c > b' ' && c < 0x7f && c != b'"' && c != b'\\' && c != b'{' && c != b'}',
            "names may only contain printable ASCII characters other than \
             space, '\"', '\\', '{{' and '}}'"
        );
        i += 1;
    }
}

/// Checks that a license is accepted by the module verifier.
pub const fn check_license(license: &str) {
    assert!(
        str_eq(license, "GPLv3+") || str_eq(license, "GPLv3") || str_eq(license, "GPLv2+"),
        "the license must be \"GPLv3+\", \"GPLv3\" or \"GPLv2+\""
    );
}

const fn str_eq(a: &str, b: &str) -> bool {
    let (a, b) = (a.as_bytes(), b.as_bytes());
    if a.len() != b.len() {
        return false;
    }
    let mut i = 0;
    while i < a.len() {
        if a[i] != b[i] {
            return false;
        }
        i += 1;
    }
    true
}
