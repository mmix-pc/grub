// SPDX-License-Identifier: GPL-3.0-or-later
//
//  GRUB  --  GRand Unified Bootloader
//  Copyright (C) 2026  Free Software Foundation, Inc.

//! Text helpers.
//!
//! Text from disks, the firmware or the user (file names, labels, arguments)
//! is not guaranteed to be valid UTF-8.  [`lossy()`] displays such bytes
//! without allocating, so they can be used in messages directly:
//!
//! ```ignore
//! println!("label: {}", grub::text::lossy(label));
//! ```

use core::fmt;

/// Displays bytes as text, replacing invalid UTF-8 with U+FFFD.
///
/// Each maximal invalid sequence is replaced by one U+FFFD, like
/// `String::from_utf8_lossy()` does.  Width, alignment and other formatting
/// options are ignored.
pub struct Lossy<'a>(pub &'a [u8]);

impl fmt::Display for Lossy<'_> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        for chunk in self.0.utf8_chunks() {
            f.write_str(chunk.valid())?;
            if !chunk.invalid().is_empty() {
                f.write_str("\u{FFFD}")?;
            }
        }
        Ok(())
    }
}

/// Returns an object displaying bytes with [`fmt::Display`], replacing
/// invalid UTF-8 with U+FFFD.
pub fn lossy(bytes: &[u8]) -> Lossy<'_> {
    Lossy(bytes)
}
