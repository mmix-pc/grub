// SPDX-License-Identifier: GPL-3.0-or-later
//
//  GRUB  --  GRand Unified Bootloader
//  Copyright (C) 2026  Free Software Foundation, Inc.

//! Commands (`grub_register_command()`).
//!
//! ```ignore
//! static HELLO: CommandSpec = grub::command!("hello", "[NAME]", "Say hello.");
//!
//! fn hello(args: &Args<'_>) -> Result<()> { ... }
//!
//! let cmd = Command::register(&HELLO, hello)?;
//! ```
//!
//! [`command!`](crate::command) also adds the command to command.lst, so that
//! the module is loaded automatically when the command is used.  It is the
//! only way to create a [`CommandSpec`], so every command registered by a
//! module is in command.lst.
//!
//! Commands which must not be available when GRUB is locked down (UEFI
//! Secure Boot), e.g. because they read or write arbitrary memory or devices,
//! are defined with `lockdown = true`, like `grub_register_command_lockdown()`
//! in C:
//!
//! ```ignore
//! static PEEK: CommandSpec = grub::command!("peek", "ADDR", "Read memory.", lockdown = true);
//! ```
//!
//! The command is unregistered when the returned [`Command`] is dropped,
//! typically when the module is unloaded.

use core::ffi::{CStr, c_char, c_int, c_void};
use core::ptr::NonNull;

use crate::err::{Error, Result, to_grub_err};
use crate::ffi::{self, grub_command, grub_err_t};

/// Handler of a command.
pub type Handler = fn(&Args<'_>) -> Result<()>;

/// Arguments passed to a command.
pub struct Args<'a> {
    argv: &'a [*mut c_char],
}

impl<'a> Args<'a> {
    /// Number of arguments.
    pub fn len(&self) -> usize {
        self.argv.len()
    }

    /// Returns true if there are no arguments.
    pub fn is_empty(&self) -> bool {
        self.argv.is_empty()
    }

    /// Returns the argument at position `index`.
    pub fn get(&self, index: usize) -> Option<&'a CStr> {
        let ptr = *self.argv.get(index)?;
        if ptr.is_null() {
            return None;
        }
        // SAFETY: GRUB passes NUL terminated strings which stay valid for the
        // duration of the command.
        Some(unsafe { CStr::from_ptr(ptr) })
    }

    /// Iterates over the arguments.
    pub fn iter(&self) -> impl Iterator<Item = &'a CStr> + '_ {
        (0..self.len()).filter_map(move |i| self.get(i))
    }
}

/// A command defined with [`command!`](crate::command): its name, summary,
/// description and whether it is disabled under lockdown.
pub struct CommandSpec {
    name: &'static CStr,
    summary: &'static CStr,
    description: &'static CStr,
    lockdown: bool,
}

impl CommandSpec {
    /// Used by [`command!`](crate::command).  Not part of the API.
    #[doc(hidden)]
    pub const fn __new(
        name: &'static CStr,
        summary: &'static CStr,
        description: &'static CStr,
        lockdown: bool,
    ) -> Self {
        CommandSpec {
            name,
            summary,
            description,
            lockdown,
        }
    }

    /// The name of the command.
    pub fn name(&self) -> &'static CStr {
        self.name
    }

    /// Returns true if the command is disabled when GRUB is locked down.
    pub fn lockdown(&self) -> bool {
        self.lockdown
    }
}

/// Defines a command: its name, a summary of its arguments and a description,
/// as for `grub_register_command()`.
///
/// ```ignore
/// static HELLO: CommandSpec = grub::command!("hello", "[NAME]", "Say hello.");
/// ```
///
/// With `lockdown = true`, the command is disabled when GRUB is locked down,
/// as for `grub_register_command_lockdown()`.
///
/// This also adds the command to command.lst: the macro emits a marker into the
/// `.grub_markers` section, which the build system extracts and then removes
/// from the module.  The marker is emitted with `global_asm!` rather than as a
/// static, so that the section is not loaded and has no debug information
/// referring to it.  Names are checked at compile time.
#[macro_export]
macro_rules! command {
    ($name:literal, $summary:literal, $description:literal $(,)?) => {
        $crate::command!(@spec "COMMAND_LIST_MARKER", false, $name, $summary, $description)
    };
    ($name:literal, $summary:literal, $description:literal, lockdown = false $(,)?) => {
        $crate::command!(@spec "COMMAND_LIST_MARKER", false, $name, $summary, $description)
    };
    ($name:literal, $summary:literal, $description:literal, lockdown = true $(,)?) => {
        $crate::command!(
            @spec "COMMAND_LOCKDOWN_LIST_MARKER", true, $name, $summary, $description
        )
    };
    (@spec $marker:literal, $lockdown:literal, $name:literal, $summary:literal,
     $description:literal) => {{
        const _: () = $crate::__private::check_marker_name($name);
        mod __grub_command_marker {
            ::core::arch::global_asm!(concat!(
                ".pushsection .grub_markers,\"\",%progbits\n",
                ".ascii \"",
                $marker,
                "(\\\"",
                $name,
                "\\\")\\n\"\n",
                ".popsection"
            ));
        }
        $crate::command::CommandSpec::__new(
            $crate::__private::cstr(concat!($name, "\0")),
            $crate::__private::cstr(concat!($summary, "\0")),
            $crate::__private::cstr(concat!($description, "\0")),
            $lockdown,
        )
    }};
}

/// A registered command.  Dropping it unregisters the command.
pub struct Command {
    cmd: NonNull<grub_command>,
}

grub_abi_fn! {
    unsafe fn trampoline[](
        cmd: *mut grub_command,
        argc: c_int,
        argv: *mut *mut c_char,
    ) -> grub_err_t {
        // SAFETY: cmd is the command registered by Command::register(), whose
        // data field holds the handler.  argv has argc entries.
        unsafe {
            let data = (*cmd).data;
            let handler = core::mem::transmute::<*mut c_void, Handler>(data);
            let argv: &[*mut c_char] = if argc <= 0 || argv.is_null() {
                &[]
            } else {
                core::slice::from_raw_parts(argv, argc as usize)
            };
            to_grub_err(handler(&Args { argv }))
        }
    }
}

impl Command {
    /// Registers a command defined with [`command!`](crate::command).
    ///
    /// If the command is defined with `lockdown = true` and GRUB is locked
    /// down, GRUB registers a stub which fails instead, and `handler` is
    /// never called.
    #[track_caller]
    pub fn register(spec: &'static CommandSpec, handler: Handler) -> Result<Command> {
        // SAFETY: the strings are 'static (GRUB does not copy them) and NUL
        // terminated, trampoline has the signature of grub_command_func_t.
        let cmd = unsafe {
            if spec.lockdown {
                ffi::grub_register_command_lockdown(
                    spec.name.as_ptr(),
                    trampoline,
                    spec.summary.as_ptr(),
                    spec.description.as_ptr(),
                )
            } else {
                ffi::grub_register_command_prio(
                    spec.name.as_ptr(),
                    trampoline,
                    spec.summary.as_ptr(),
                    spec.description.as_ptr(),
                    0,
                )
            }
        };
        let cmd = NonNull::new(cmd).ok_or_else(Error::from_errno)?;
        // SAFETY: cmd was just allocated by GRUB and is valid.
        unsafe { (*cmd.as_ptr()).data = handler as *mut c_void };
        Ok(Command { cmd })
    }
}

impl Drop for Command {
    fn drop(&mut self) {
        // SAFETY: cmd was registered by register() and is still registered.
        unsafe { ffi::grub_unregister_command(self.cmd.as_ptr()) }
    }
}
