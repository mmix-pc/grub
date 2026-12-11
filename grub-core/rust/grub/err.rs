// SPDX-License-Identifier: GPL-3.0-or-later
//
//  GRUB  --  GRand Unified Bootloader
//  Copyright (C) 2026  Free Software Foundation, Inc.

//! Error handling.
//!
//! GRUB reports errors through the global `grub_errno` and an error message,
//! both set by `grub_error()`.  [`Error::new`] does the same and additionally
//! returns a value which can be propagated with `?`.  When the error reaches C
//! code (e.g. as the return value of a command), the global state is already
//! set up exactly as if the error had been raised in C.

use alloc::collections::TryReserveError;
use core::fmt;
use core::panic::Location;

use crate::cstr::CBuf;
use crate::ffi::{self, err::*, grub_err_t};

/// A GRUB error code (`grub_err_t`).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(transparent)]
pub struct ErrorCode(pub grub_err_t);

#[allow(missing_docs)]
impl ErrorCode {
    pub const NONE: Self = Self(GRUB_ERR_NONE);
    pub const TEST_FAILURE: Self = Self(GRUB_ERR_TEST_FAILURE);
    pub const BAD_MODULE: Self = Self(GRUB_ERR_BAD_MODULE);
    pub const OUT_OF_MEMORY: Self = Self(GRUB_ERR_OUT_OF_MEMORY);
    pub const BAD_FILE_TYPE: Self = Self(GRUB_ERR_BAD_FILE_TYPE);
    pub const FILE_NOT_FOUND: Self = Self(GRUB_ERR_FILE_NOT_FOUND);
    pub const FILE_READ_ERROR: Self = Self(GRUB_ERR_FILE_READ_ERROR);
    pub const BAD_FILENAME: Self = Self(GRUB_ERR_BAD_FILENAME);
    pub const UNKNOWN_FS: Self = Self(GRUB_ERR_UNKNOWN_FS);
    pub const BAD_FS: Self = Self(GRUB_ERR_BAD_FS);
    pub const BAD_NUMBER: Self = Self(GRUB_ERR_BAD_NUMBER);
    pub const OUT_OF_RANGE: Self = Self(GRUB_ERR_OUT_OF_RANGE);
    pub const UNKNOWN_DEVICE: Self = Self(GRUB_ERR_UNKNOWN_DEVICE);
    pub const BAD_DEVICE: Self = Self(GRUB_ERR_BAD_DEVICE);
    pub const READ_ERROR: Self = Self(GRUB_ERR_READ_ERROR);
    pub const WRITE_ERROR: Self = Self(GRUB_ERR_WRITE_ERROR);
    pub const UNKNOWN_COMMAND: Self = Self(GRUB_ERR_UNKNOWN_COMMAND);
    pub const INVALID_COMMAND: Self = Self(GRUB_ERR_INVALID_COMMAND);
    pub const BAD_ARGUMENT: Self = Self(GRUB_ERR_BAD_ARGUMENT);
    pub const NOT_IMPLEMENTED_YET: Self = Self(GRUB_ERR_NOT_IMPLEMENTED_YET);
    pub const SYMLINK_LOOP: Self = Self(GRUB_ERR_SYMLINK_LOOP);
    pub const BAD_COMPRESSED_DATA: Self = Self(GRUB_ERR_BAD_COMPRESSED_DATA);
    pub const IO: Self = Self(GRUB_ERR_IO);
    pub const ACCESS_DENIED: Self = Self(GRUB_ERR_ACCESS_DENIED);
    pub const EOF: Self = Self(GRUB_ERR_EOF);
    pub const BUG: Self = Self(GRUB_ERR_BUG);
    pub const RECURSION_DEPTH: Self = Self(GRUB_ERR_RECURSION_DEPTH);
    pub const EXISTS: Self = Self(GRUB_ERR_EXISTS);
}

/// An error which has been reported to GRUB.
///
/// Constructing an `Error` sets `grub_errno` and the error message, so an
/// `Error` always corresponds to the current GRUB error state.
#[derive(Debug)]
#[must_use]
pub struct Error {
    code: ErrorCode,
}

/// Result type used throughout the GRUB Rust code.
pub type Result<T, E = Error> = core::result::Result<T, E>;

impl Error {
    /// Raises an error, like `grub_error (code, "%s", msg)` in C.
    ///
    /// Messages longer than the space available are truncated, between
    /// characters.  For a formatted message, use [`error!`](crate::error).
    #[track_caller]
    #[cold]
    pub fn new(code: ErrorCode, msg: &str) -> Self {
        let mut text = CBuf::new();
        text.push_str(msg);
        Self::raise(code, text, Location::caller())
    }

    /// Raises an error with a formatted message.  Used by
    /// [`error!`](crate::error).
    ///
    /// The message is formatted into a fixed buffer, without allocating;
    /// messages longer than the space available are truncated, between
    /// characters.
    #[track_caller]
    #[cold]
    pub fn from_args(code: ErrorCode, args: fmt::Arguments<'_>) -> Self {
        let mut text = CBuf::new();
        // CBuf never fails, it truncates.
        let _ = fmt::write(&mut text, args);
        Self::raise(code, text, Location::caller())
    }

    fn raise(code: ErrorCode, mut text: CBuf<GRUB_MAX_ERRMSG>, location: &Location<'_>) -> Self {
        let mut file = CBuf::<64>::new();
        file.push_str(location.file());
        let line = location.line();
        // grub_error() writes "FILE:FUNCTION:LINE:" into grub_errmsg first and
        // then truncates the message byte by byte to the space left.  Leave
        // the message short enough not to be cut in the middle of a
        // character.
        let prefix = file.len() + ":rust:".len() + decimal_digits(line) + ":".len();
        text.truncate(GRUB_MAX_ERRMSG.saturating_sub(prefix + 1));
        // SAFETY: all strings are NUL terminated and the format consumes
        // exactly one string argument.
        unsafe {
            ffi::grub_error(
                code.0,
                file.as_ptr(),
                c"rust".as_ptr(),
                line as core::ffi::c_int,
                c"%s".as_ptr(),
                text.as_ptr(),
            );
        }
        Error { code }
    }

    /// Takes the error raised by a C function which has just failed.
    ///
    /// If `grub_errno` is not set, the C function failed without reporting
    /// why.  This is reported as [`ErrorCode::BUG`].
    #[track_caller]
    pub fn from_errno() -> Self {
        // SAFETY: GRUB is single threaded.
        let errno = unsafe { (&raw const ffi::grub_errno).read() };
        if errno == GRUB_ERR_NONE {
            return Self::new(
                ErrorCode::BUG,
                "C function failed without setting grub_errno",
            );
        }
        Error {
            code: ErrorCode(errno),
        }
    }

    /// The error code.
    pub fn code(&self) -> ErrorCode {
        self.code
    }
}

impl From<TryReserveError> for Error {
    #[track_caller]
    fn from(_: TryReserveError) -> Self {
        Self::new(ErrorCode::OUT_OF_MEMORY, "out of memory")
    }
}

/// Number of digits of `n` in decimal.
fn decimal_digits(mut n: u32) -> usize {
    let mut digits = 1;
    while n >= 10 {
        n /= 10;
        digits += 1;
    }
    digits
}

/// Converts a result into the return value of a C callback.
pub fn to_grub_err(result: Result<()>) -> grub_err_t {
    match result {
        Ok(()) => GRUB_ERR_NONE,
        Err(e) => e.code.0,
    }
}

/// Raises an error with a formatted message, like `grub_error (code, fmt,
/// ...)` in C:
///
/// ```ignore
/// return Err(grub::error!(ErrorCode::BAD_FS, "invalid block size {}", size));
/// ```
///
/// The message is formatted without allocating, see [`Error::from_args`].
#[macro_export]
macro_rules! error {
    ($code:expr, $($arg:tt)*) => {
        $crate::Error::from_args($code, ::core::format_args!($($arg)*))
    };
}
