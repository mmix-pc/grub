// SPDX-License-Identifier: GPL-3.0-or-later
//
//  GRUB  --  GRand Unified Bootloader
//  Copyright (C) 2026  Free Software Foundation, Inc.

//! Example module written in Rust.
//!
//! `rust_hello [NAME...]` greets the given names, e.g. "Hello, Alice, Bob and
//! Carol!".  It demonstrates command registration, argument handling, fallible
//! heap allocation, error reporting and debug output.  The module is written
//! entirely in Rust: [`grub::module!`] declares the license and the entry
//! points, and [`grub::command!`] adds the command to command.lst.

#![no_std]

extern crate alloc;

use alloc::vec::Vec;

use grub::command::{Args, Command, CommandSpec};
use grub::dl::Dl;
use grub::{ErrorCode, Result, dprintln, error, mm, println, text};

/// Longest name accepted, to show error reporting.
const MAX_NAME_LEN: usize = 32;

static HELLO: CommandSpec = grub::command!("rust_hello", "[NAME...]", "Say hello from Rust.");

struct HelloRust {
    _cmd: Command,
}

impl grub::Module for HelloRust {
    fn init(_dl: Dl) -> Result<Self> {
        let cmd = Command::register(&HELLO, hello)?;
        Ok(HelloRust { _cmd: cmd })
    }
}

grub::module!(HelloRust, license = "GPLv3+");

fn hello(args: &Args<'_>) -> Result<()> {
    if args.is_empty() {
        println!("Hello from Rust!");
        return Ok(());
    }

    // Build "Alice, Bob and Carol" on the heap.
    let mut names: Vec<u8> = Vec::new();
    let count = args.len();
    dprintln!("rust_hello", "{} names", count);
    for (i, name) in args.iter().enumerate() {
        let name = name.to_bytes();
        if name.len() > MAX_NAME_LEN {
            return Err(error!(
                ErrorCode::BAD_ARGUMENT,
                "name too long: {} bytes, at most {}",
                name.len(),
                MAX_NAME_LEN
            ));
        }
        if i > 0 {
            let separator: &[u8] = if i + 1 == count { b" and " } else { b", " };
            mm::extend_from_slice(&mut names, separator)?;
        }
        mm::extend_from_slice(&mut names, name)?;
    }

    // Names are not necessarily valid UTF-8.
    println!("Hello, {}!", text::lossy(&names));
    Ok(())
}
