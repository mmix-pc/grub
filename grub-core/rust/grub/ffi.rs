// SPDX-License-Identifier: GPL-3.0-or-later
//
//  GRUB  --  GRand Unified Bootloader
//  Copyright (C) 2026  Free Software Foundation, Inc.

//! Raw declarations of the C interfaces of GRUB.
//!
//! These are written by hand for now and must be kept in sync with the C
//! headers.  Only what is needed by the safe wrappers in this crate is
//! declared.  Generating them with bindgen is a possible future improvement,
//! but it would add a build dependency on libclang.

#![allow(non_camel_case_types, non_upper_case_globals, missing_docs)]

use core::ffi::{c_char, c_int, c_void};

/// `grub_err_t` (include/grub/err.h).  C enums are `int` sized.
pub type grub_err_t = c_int;
/// `grub_size_t` (include/grub/types.h).
pub type grub_size_t = usize;

/// `struct grub_dl` (include/grub/dl.h), opaque.
#[repr(C)]
pub struct grub_dl {
    _opaque: [u8; 0],
}
pub type grub_dl_t = *mut grub_dl;

/// `grub_command_func_t` (include/grub/command.h).
pub type grub_command_func_t =
    grub_fn_type!(fn(*mut grub_command, c_int, *mut *mut c_char) -> grub_err_t);

/// `struct grub_command` (include/grub/command.h).
#[repr(C)]
pub struct grub_command {
    pub next: *mut grub_command,
    pub prev: *mut *mut grub_command,
    pub name: *const c_char,
    pub prio: c_int,
    pub func: Option<grub_command_func_t>,
    pub flags: c_int,
    pub summary: *const c_char,
    pub description: *const c_char,
    pub data: *mut c_void,
}
pub type grub_command_t = *mut grub_command;

/// Type of `grub_xputs` (include/grub/misc.h).
pub type grub_xputs_t = grub_fn_type!(fn(*const c_char) -> ());

grub_extern! {
    // include/grub/mm.h
    pub fn grub_malloc(size: grub_size_t) -> *mut c_void;
    pub fn grub_realloc(ptr: *mut c_void, size: grub_size_t) -> *mut c_void;
    pub fn grub_memalign(align: grub_size_t, size: grub_size_t) -> *mut c_void;
    pub fn grub_free(ptr: *mut c_void);

    // include/grub/command.h
    pub fn grub_register_command_prio(
        name: *const c_char,
        func: grub_command_func_t,
        summary: *const c_char,
        description: *const c_char,
        prio: c_int,
    ) -> grub_command_t;
    pub fn grub_register_command_lockdown(
        name: *const c_char,
        func: grub_command_func_t,
        summary: *const c_char,
        description: *const c_char,
    ) -> grub_command_t;
    pub fn grub_unregister_command(cmd: grub_command_t);

    // include/grub/misc.h
    pub fn grub_strlen(s: *const c_char) -> grub_size_t;
    pub fn grub_debug_enabled(condition: *const c_char) -> c_int;
}

// Variadic functions and variables.  The ABI only matters for functions, and
// variadic functions always use the plain C calling convention.
unsafe extern "C" {
    // include/grub/err.h
    pub static mut grub_errno: grub_err_t;
    pub fn grub_error(
        n: grub_err_t,
        file: *const c_char,
        function: *const c_char,
        line: c_int,
        fmt: *const c_char,
        ...
    ) -> grub_err_t;
    pub fn grub_fatal(fmt: *const c_char, ...) -> !;

    // include/grub/misc.h
    pub static mut grub_xputs: Option<grub_xputs_t>;
    pub fn grub_real_dprintf(
        file: *const c_char,
        function: *const c_char,
        line: c_int,
        condition: *const c_char,
        fmt: *const c_char,
        ...
    );
}

/// Values of `grub_err_t` (include/grub/err.h).
pub mod err {
    use super::grub_err_t;

    pub const GRUB_ERR_NONE: grub_err_t = 0;
    pub const GRUB_ERR_TEST_FAILURE: grub_err_t = 1;
    pub const GRUB_ERR_BAD_MODULE: grub_err_t = 2;
    pub const GRUB_ERR_OUT_OF_MEMORY: grub_err_t = 3;
    pub const GRUB_ERR_BAD_FILE_TYPE: grub_err_t = 4;
    pub const GRUB_ERR_FILE_NOT_FOUND: grub_err_t = 5;
    pub const GRUB_ERR_FILE_READ_ERROR: grub_err_t = 6;
    pub const GRUB_ERR_BAD_FILENAME: grub_err_t = 7;
    pub const GRUB_ERR_UNKNOWN_FS: grub_err_t = 8;
    pub const GRUB_ERR_BAD_FS: grub_err_t = 9;
    pub const GRUB_ERR_BAD_NUMBER: grub_err_t = 10;
    pub const GRUB_ERR_OUT_OF_RANGE: grub_err_t = 11;
    pub const GRUB_ERR_UNKNOWN_DEVICE: grub_err_t = 12;
    pub const GRUB_ERR_BAD_DEVICE: grub_err_t = 13;
    pub const GRUB_ERR_READ_ERROR: grub_err_t = 14;
    pub const GRUB_ERR_WRITE_ERROR: grub_err_t = 15;
    pub const GRUB_ERR_UNKNOWN_COMMAND: grub_err_t = 16;
    pub const GRUB_ERR_INVALID_COMMAND: grub_err_t = 17;
    pub const GRUB_ERR_BAD_ARGUMENT: grub_err_t = 18;
    pub const GRUB_ERR_BAD_PART_TABLE: grub_err_t = 19;
    pub const GRUB_ERR_UNKNOWN_OS: grub_err_t = 20;
    pub const GRUB_ERR_BAD_OS: grub_err_t = 21;
    pub const GRUB_ERR_NO_KERNEL: grub_err_t = 22;
    pub const GRUB_ERR_BAD_FONT: grub_err_t = 23;
    pub const GRUB_ERR_NOT_IMPLEMENTED_YET: grub_err_t = 24;
    pub const GRUB_ERR_SYMLINK_LOOP: grub_err_t = 25;
    pub const GRUB_ERR_BAD_COMPRESSED_DATA: grub_err_t = 26;
    pub const GRUB_ERR_MENU: grub_err_t = 27;
    pub const GRUB_ERR_TIMEOUT: grub_err_t = 28;
    pub const GRUB_ERR_IO: grub_err_t = 29;
    pub const GRUB_ERR_ACCESS_DENIED: grub_err_t = 30;
    pub const GRUB_ERR_EXTRACTOR: grub_err_t = 31;
    pub const GRUB_ERR_NET_BAD_ADDRESS: grub_err_t = 32;
    pub const GRUB_ERR_NET_ROUTE_LOOP: grub_err_t = 33;
    pub const GRUB_ERR_NET_NO_ROUTE: grub_err_t = 34;
    pub const GRUB_ERR_NET_NO_ANSWER: grub_err_t = 35;
    pub const GRUB_ERR_NET_NO_CARD: grub_err_t = 36;
    pub const GRUB_ERR_WAIT: grub_err_t = 37;
    pub const GRUB_ERR_BUG: grub_err_t = 38;
    pub const GRUB_ERR_NET_PORT_CLOSED: grub_err_t = 39;
    pub const GRUB_ERR_NET_INVALID_RESPONSE: grub_err_t = 40;
    pub const GRUB_ERR_NET_UNKNOWN_ERROR: grub_err_t = 41;
    pub const GRUB_ERR_NET_PACKET_TOO_BIG: grub_err_t = 42;
    pub const GRUB_ERR_NET_NO_DOMAIN: grub_err_t = 43;
    pub const GRUB_ERR_EOF: grub_err_t = 44;
    pub const GRUB_ERR_BAD_SIGNATURE: grub_err_t = 45;
    pub const GRUB_ERR_BAD_FIRMWARE: grub_err_t = 46;
    pub const GRUB_ERR_STILL_REFERENCED: grub_err_t = 47;
    pub const GRUB_ERR_RECURSION_DEPTH: grub_err_t = 48;
    pub const GRUB_ERR_EXISTS: grub_err_t = 49;

    /// Size of `grub_errmsg`, including the NUL terminator.
    pub const GRUB_MAX_ERRMSG: usize = 256;
}
