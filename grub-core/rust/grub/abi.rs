// SPDX-License-Identifier: GPL-3.0-or-later
//
//  GRUB  --  GRand Unified Bootloader
//  Copyright (C) 2026  Free Software Foundation, Inc.

//! Calling convention of the C code.
//!
//! On most targets GRUB uses the standard C calling convention.  The exception
//! is i386 (except EFI and builds with clang) where the C code is compiled
//! with `-mregparm=3 -mrtd`:
//!
//! * the first three integer arguments are passed in `%eax`, `%edx` and
//!   `%ecx`.  rustc is invoked with `-Zregparm=3` which does the same for
//!   `extern "C"` and `extern "stdcall"` functions, and also for the calls to
//!   `memcpy()` & co. emitted by LLVM,
//! * the callee pops the arguments from the stack, which is `extern "stdcall"`
//!   in Rust.  configure passes `--cfg grub_abi_rtd` in that case.
//!
//! Variadic functions always use the plain C calling convention (all arguments
//! on the stack, popped by the caller), with and without these options.
//!
//! The macros below select the right ABI.  They are needed for every function
//! called from C or calling into C, except variadic ones.

/// Declares C functions of GRUB with the calling convention of the C code.
///
/// Variadic functions must be declared in a plain `unsafe extern "C"` block.
#[macro_export]
macro_rules! grub_extern {
    ($($item:tt)*) => {
        #[cfg(grub_abi_rtd)]
        unsafe extern "stdcall" { $($item)* }
        #[cfg(not(grub_abi_rtd))]
        unsafe extern "C" { $($item)* }
    };
}

/// Defines a function callable from C, with the calling convention of the C
/// code.  Generic parameters go into square brackets:
///
/// ```ignore
/// grub::grub_abi_fn! {
///     unsafe fn callback[T: Trait](arg: *mut c_void) -> c_int { ... }
/// }
/// ```
#[macro_export]
macro_rules! grub_abi_fn {
    (
        $(#[$attr:meta])*
        $vis:vis unsafe fn $name:ident [$($gen:tt)*] ( $($arg:ident : $ty:ty),* $(,)? ) -> $ret:ty
        $body:block
    ) => {
        #[cfg(grub_abi_rtd)]
        $(#[$attr])*
        $vis unsafe extern "stdcall" fn $name<$($gen)*>( $($arg : $ty),* ) -> $ret $body

        #[cfg(not(grub_abi_rtd))]
        $(#[$attr])*
        $vis unsafe extern "C" fn $name<$($gen)*>( $($arg : $ty),* ) -> $ret $body
    };
}

/// Type of a pointer to a function with the calling convention of the C code.
#[macro_export]
macro_rules! grub_fn_type {
    ( fn ( $($ty:ty),* $(,)? ) -> $ret:ty ) => {
        $crate::__grub_fn_type!(($($ty),*) -> $ret)
    };
}

#[cfg(grub_abi_rtd)]
#[doc(hidden)]
#[macro_export]
macro_rules! __grub_fn_type {
    (($($ty:ty),*) -> $ret:ty) => { unsafe extern "stdcall" fn($($ty),*) -> $ret };
}

#[cfg(not(grub_abi_rtd))]
#[doc(hidden)]
#[macro_export]
macro_rules! __grub_fn_type {
    (($($ty:ty),*) -> $ret:ty) => { unsafe extern "C" fn($($ty),*) -> $ret };
}
