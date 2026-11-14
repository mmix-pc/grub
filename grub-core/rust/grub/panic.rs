// SPDX-License-Identifier: GPL-3.0-or-later
//
//  GRUB  --  GRand Unified Bootloader
//  Copyright (C) 2026  Free Software Foundation, Inc.

//! Panic handler.
//!
//! Rust code is built with `-C panic=abort`: there is no unwinding, so a panic
//! cannot be turned into an error returned to C.  A panic means a bug in the
//! Rust code (e.g. an out of bounds index which the code was supposed to
//! check), and is treated like a failed assertion in C: grub_fatal().
//!
//! Code processing untrusted data, like file system drivers, should be written
//! so that it cannot panic: use `get()` instead of indexing, `checked_*()`
//! arithmetic, `?` instead of `unwrap()`.  With LTO, if no panic is reachable,
//! this handler is not even linked into the module.
//!
//! The message is printed without `core::fmt` to keep modules small: only
//! the location and static messages (`panic!("literal")`) are shown.

use core::panic::PanicInfo;

use crate::cstr::CBuf;
use crate::ffi;

#[panic_handler]
fn panic(info: &PanicInfo<'_>) -> ! {
    let mut msg = CBuf::<256>::new();
    msg.push_str("Rust panic");
    if let Some(location) = info.location() {
        msg.push_str(" at ");
        msg.push_str(location.file());
        msg.push_str(":");
        msg.push_u32(location.line());
    }
    if let Some(text) = info.message().as_str() {
        msg.push_str(": ");
        msg.push_str(text);
    }
    msg.push_str("\n");
    // SAFETY: msg is NUL terminated, the format consumes one string.
    unsafe { ffi::grub_fatal(c"%s".as_ptr(), msg.as_ptr()) }
}
