// SPDX-License-Identifier: GPL-3.0-or-later
//
//  GRUB  --  GRand Unified Bootloader
//  Copyright (C) 2026  Free Software Foundation, Inc.

//! Rust bindings for the GRUB kernel.
//!
//! This crate is linked into every GRUB module written in Rust.  It provides:
//!
//! * [`ffi`]: raw declarations of the C interfaces used by Rust code, with the
//!   calling convention of the C code of the target (see [`grub_extern!`]),
//! * safe wrappers: [`command`], [`console`] (including [`dprintln!`] for
//!   debug output), [`err`] (including [`error!`] for formatted error
//!   messages), [`mm`],
//! * helpers: [`cstr`] for C strings, [`text`] for displaying text which may
//!   not be valid UTF-8,
//! * the glue a module needs: the [`module!`] and [`command!`] macros, a global
//!   allocator backed by `grub_malloc()` and a panic handler.
//!
//! A module is written entirely in Rust: [`module!`] provides the license and
//! the entry points, [`command!`] the entries of command.lst.
//!
//! The crate is intentionally free of panics: modules must not be able to
//! panic, and the build fails if one can (see conf/rust-check-panic.sh).

#![no_std]
// Only stable language and library features are used, so that the code keeps
// building with new compiler releases.  RUSTC_BOOTSTRAP=1 is only needed to
// build the core and alloc crates, for -Zregparm on i386, and on mips and
// sparc64 for inline assembly and a target specification (see the README).
#![deny(unsafe_op_in_unsafe_fn)]
#![deny(missing_docs)]

extern crate alloc;

#[macro_use]
mod abi;

pub mod command;
pub mod console;
pub mod cstr;
pub mod dl;
pub mod err;
pub mod ffi;
#[cfg(not(grub_util))]
mod libc;
pub mod mm;
mod panic;
mod section;
pub mod text;

pub use dl::Module;
pub use err::{Error, ErrorCode, Result};

/// Re-exports for the macros of this crate.  Not part of the API.
#[doc(hidden)]
pub mod __private {
    pub use crate::dl::State;
    pub use crate::section::{check_license, check_marker_name, cstr, to_array};
}
