// SPDX-License-Identifier: GPL-3.0-or-later
//
//  GRUB  --  GRand Unified Bootloader
//  Copyright (C) 2026  Free Software Foundation, Inc.

//! Panic handler.
//!
//! Rust code is built with `-C panic=abort`: there is no unwinding, so a panic
//! cannot be turned into an error returned to C.  Rust modules must therefore
//! not be able to panic at all, and the build enforces it: modules are built
//! with LTO and linked with `--gc-sections`, so this handler is only kept if a
//! panic is reachable, and conf/rust-check-panic.sh then fails the build
//! unless the panic is one of the few in core which are known to be
//! unreachable.  Code must be written so that the compiler can see that it
//! cannot panic: use `get()` instead of indexing, `checked_*()` arithmetic,
//! `?` instead of `unwrap()`.
//!
//! If a panic happens anyway, i.e. with `--enable-rust-panic`, in the host
//! tools (which are not checked), or because of a bug in core, it is treated
//! like a failed assertion in C: grub_fatal().  The message is printed without
//! `core::fmt` to keep the code small: only the location and static messages
//! (`panic!("literal")`) are shown.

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
