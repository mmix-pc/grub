// SPDX-License-Identifier: GPL-3.0-or-later
//
//  GRUB  --  GRand Unified Bootloader
//  Copyright (C) 2026  Free Software Foundation, Inc.

//! Module life cycle.
//!
//! A Rust module defines a type holding its state (registered commands, file
//! systems, ...) and implements [`Module`] for it:
//!
//! ```ignore
//! struct Hello {
//!     _cmd: grub::command::Command,
//! }
//!
//! impl grub::Module for Hello {
//!     fn init(_dl: grub::dl::Dl) -> grub::Result<Self> {
//!         Ok(Hello { _cmd: Command::register(&HELLO, hello)? })
//!     }
//! }
//!
//! grub::module!(Hello, license = "GPLv3+");
//! ```
//!
//! The value returned by `init` is kept until the module is unloaded, when it
//! is dropped.  Registrations are undone by their `Drop` implementations, so
//! there is no fini function to write.

use core::cell::UnsafeCell;

use crate::err::Result;
use crate::ffi;

/// Handle of the module being loaded (`grub_dl_t`).
#[derive(Clone, Copy)]
pub struct Dl(ffi::grub_dl_t);

impl Dl {
    /// The raw `grub_dl_t`.
    pub fn as_raw(&self) -> ffi::grub_dl_t {
        self.0
    }
}

/// A GRUB module written in Rust.
pub trait Module: Sized + 'static {
    /// Called when the module is loaded.
    ///
    /// GRUB_MOD_INIT cannot fail, so if this returns an error, the error is
    /// left in `grub_errno` and the module stays loaded without doing anything.
    fn init(dl: Dl) -> Result<Self>;
}

/// Storage for the state of a module.  Used by [`module!`](crate::module).
#[doc(hidden)]
pub struct State<T>(UnsafeCell<Option<T>>);

// SAFETY: GRUB is single threaded and does not run module code from
// interrupt handlers.  The state is only accessed from the init and fini
// functions of the module, which GRUB never runs concurrently.
unsafe impl<T> Sync for State<T> {}

impl<T: Module> State<T> {
    #[doc(hidden)]
    pub const fn new() -> Self {
        State(UnsafeCell::new(None))
    }

    #[doc(hidden)]
    /// # Safety
    /// Must only be called from the init function of the module.
    pub unsafe fn init(&self, dl: ffi::grub_dl_t) {
        let state = T::init(Dl(dl)).ok();
        // SAFETY: see the Sync implementation.
        unsafe { *self.0.get() = state };
    }

    #[doc(hidden)]
    /// # Safety
    /// Must only be called from the fini function of the module.
    pub unsafe fn fini(&self) {
        // SAFETY: see the Sync implementation.
        unsafe { *self.0.get() = None };
    }
}

/// Defines a Rust module: its license and its entry points.  See [`Module`].
///
/// ```ignore
/// grub::module!(Hello, license = "GPLv3+");
/// ```
///
/// This is the equivalent of `GRUB_MOD_LICENSE`, `GRUB_MOD_INIT` and
/// `GRUB_MOD_FINI` in C:
///
/// * The license is placed into the `.module_license` section.  It must be
///   accepted by the module verifier, which is checked at compile time.
/// * `grub_rust_module_init` and `grub_rust_module_fini` are renamed to
///   `grub_mod_init` and `grub_mod_fini` by the build system, which the module
///   loader calls.
/// * `grub_rust_module_init_builtin` and `grub_rust_module_fini_builtin` are
///   renamed to `grub_<module>_init` and `grub_<module>_fini`, which are called
///   when the module is built into an executable: grub-emu and the host tools.
///   They are only defined there.
#[macro_export]
macro_rules! module {
    ($module:ty, license = $license:literal $(,)?) => {
        static __GRUB_RUST_MODULE_STATE: $crate::__private::State<$module> =
            $crate::__private::State::new();

        const _: () = $crate::__private::check_license($license);
        const __GRUB_RUST_MODULE_LICENSE: &str = concat!("LICENSE=", $license, "\0");
        #[used]
        #[unsafe(link_section = ".module_license")]
        static __GRUB_RUST_MODULE_LICENSE_BYTES: [u8; __GRUB_RUST_MODULE_LICENSE.len()] =
            $crate::__private::to_array::<{ __GRUB_RUST_MODULE_LICENSE.len() }>(
                __GRUB_RUST_MODULE_LICENSE,
            );

        $crate::grub_abi_fn! {
            #[unsafe(no_mangle)]
            #[doc(hidden)]
            pub unsafe fn grub_rust_module_init[](dl: $crate::ffi::grub_dl_t) -> () {
                // SAFETY: called once by the module loader.
                unsafe { __GRUB_RUST_MODULE_STATE.init(dl) }
            }
        }

        $crate::grub_abi_fn! {
            #[unsafe(no_mangle)]
            #[doc(hidden)]
            pub unsafe fn grub_rust_module_fini[]() -> () {
                // SAFETY: called once by the module loader.
                unsafe { __GRUB_RUST_MODULE_STATE.fini() }
            }
        }

        $crate::grub_abi_fn! {
            #[cfg(any(grub_util, grub_platform = "emu"))]
            #[unsafe(no_mangle)]
            #[doc(hidden)]
            pub unsafe fn grub_rust_module_init_builtin[]() -> () {
                // SAFETY: called once at startup.  Built in modules have no
                // grub_dl_t, like GRUB_MOD_INIT passes 0 for them in C.
                unsafe { __GRUB_RUST_MODULE_STATE.init(core::ptr::null_mut()) }
            }
        }

        $crate::grub_abi_fn! {
            #[cfg(any(grub_util, grub_platform = "emu"))]
            #[unsafe(no_mangle)]
            #[doc(hidden)]
            pub unsafe fn grub_rust_module_fini_builtin[]() -> () {
                // SAFETY: called once at exit.
                unsafe { __GRUB_RUST_MODULE_STATE.fini() }
            }
        }
    };
}
