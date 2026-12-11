// SPDX-License-Identifier: GPL-3.0-or-later
//
//  GRUB  --  GRand Unified Bootloader
//  Copyright (C) 2026  Free Software Foundation, Inc.

//! Console output.
//!
//! [`print!`](crate::print) and [`println!`](crate::println) use Rust
//! formatting (`core::fmt`) instead of the variadic `grub_printf()`, so
//! format strings are type checked at compile time.

use core::ffi::{CStr, c_int};
use core::fmt;

use crate::cstr::CBuf;
use crate::ffi;

/// Writes a C string to the console, like `grub_xputs()`.
pub fn puts(s: &CStr) {
    // SAFETY: grub_xputs is set up by the kernel before any module is loaded,
    // and s is NUL terminated.
    unsafe {
        if let Some(xputs) = (&raw const ffi::grub_xputs).read() {
            xputs(s.as_ptr());
        }
    }
}

/// Buffers output and passes it to `grub_xputs()` in chunks.
///
/// The console decodes each chunk separately, so a chunk must not end in the
/// middle of a UTF-8 character: it would be shown as two replacement
/// characters.
struct Writer {
    buf: CBuf<128>,
}

impl Writer {
    fn flush(&mut self) {
        if !self.buf.is_empty() {
            // SAFETY: see puts().  The buffer is always NUL terminated.
            unsafe {
                if let Some(xputs) = (&raw const ffi::grub_xputs).read() {
                    xputs(self.buf.as_ptr());
                }
            }
            self.buf.clear();
        }
    }
}

impl fmt::Write for Writer {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        let mut s = s;
        loop {
            // push_str() stops before a character which does not fit.
            s = self.buf.push_str(s);
            if s.is_empty() || self.buf.is_empty() {
                // Done, or a character larger than the buffer (not possible
                // with 128 bytes).
                return Ok(());
            }
            self.flush();
        }
    }
}

#[doc(hidden)]
pub fn _print(args: fmt::Arguments<'_>) {
    let mut w = Writer { buf: CBuf::new() };
    // Writer never fails.
    let _ = fmt::write(&mut w, args);
    w.flush();
}

/// Prints to the GRUB console.
#[macro_export]
macro_rules! print {
    ($($arg:tt)*) => {
        $crate::console::_print(::core::format_args!($($arg)*))
    };
}

/// Prints to the GRUB console, with a newline.
#[macro_export]
macro_rules! println {
    () => {
        $crate::console::puts(c"\n")
    };
    ($($arg:tt)*) => {
        $crate::console::_print(::core::format_args!("{}\n", ::core::format_args!($($arg)*)))
    };
}

#[doc(hidden)]
pub fn _dprint(condition: &CStr, file: &CStr, module: &CStr, line: u32, args: fmt::Arguments<'_>) {
    // SAFETY: condition is NUL terminated.
    if unsafe { ffi::grub_debug_enabled(condition.as_ptr()) } == 0 {
        return;
    }
    let mut text = CBuf::<256>::new();
    // CBuf never fails, it truncates between characters.
    let _ = fmt::write(&mut text, args);
    // SAFETY: all strings are NUL terminated and the format consumes exactly
    // one string argument.
    unsafe {
        ffi::grub_real_dprintf(
            file.as_ptr(),
            module.as_ptr(),
            line as c_int,
            condition.as_ptr(),
            c"%s".as_ptr(),
            text.as_ptr(),
        );
    }
}

/// Prints a debug message, with a newline, if `condition` is enabled in the
/// `debug` environment variable, like `grub_dprintf (condition, fmt, ...)`
/// in C:
///
/// ```ignore
/// grub::dprintln!("xfs", "reading inode {}", ino);
/// ```
///
/// The message is only formatted if the condition is enabled, into a fixed
/// buffer: messages longer than 255 bytes are truncated.
#[macro_export]
macro_rules! dprintln {
    ($condition:literal, $($arg:tt)*) => {{
        const CONDITION: &::core::ffi::CStr =
            $crate::__private::cstr(::core::concat!($condition, "\0"));
        const FILE: &::core::ffi::CStr =
            $crate::__private::cstr(::core::concat!(::core::file!(), "\0"));
        const MODULE: &::core::ffi::CStr =
            $crate::__private::cstr(::core::concat!(::core::module_path!(), "\0"));
        $crate::console::_dprint(
            CONDITION,
            FILE,
            MODULE,
            ::core::line!(),
            ::core::format_args!("{}\n", ::core::format_args!($($arg)*)),
        )
    }};
}
