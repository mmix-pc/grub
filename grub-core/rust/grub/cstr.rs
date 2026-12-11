// SPDX-License-Identifier: GPL-3.0-or-later
//
//  GRUB  --  GRand Unified Bootloader
//  Copyright (C) 2026  Free Software Foundation, Inc.

//! C string helpers.

use core::ffi::{CStr, c_char};
use core::fmt;

use crate::text::{self, Lossy};

/// A fixed size, always NUL terminated buffer for passing text to C.
///
/// Text which does not fit is truncated: once something has been cut off,
/// nothing more is appended, so the contents are always a prefix of what was
/// written.  [`push_str`](Self::push_str) truncates between characters, so
/// the contents stay valid UTF-8.  NUL bytes are dropped (but count towards the
/// space used by `push_str`, so text containing them may not fill the buffer
/// completely).  Nothing in here can panic.
pub struct CBuf<const N: usize> {
    buf: [u8; N],
    len: usize,
    truncated: bool,
}

impl<const N: usize> CBuf<N> {
    /// Creates an empty buffer.
    pub const fn new() -> Self {
        CBuf {
            buf: [0; N],
            len: 0,
            truncated: false,
        }
    }

    /// Appends bytes, truncating if the buffer is full.  This may cut a UTF-8
    /// character in two, use [`push_str`](Self::push_str) for text.
    pub fn push_bytes(&mut self, bytes: &[u8]) {
        for &b in bytes {
            if b == 0 {
                continue;
            }
            // Keep space for the NUL terminator.
            if self.truncated || self.len + 1 >= N {
                self.truncated = true;
                break;
            }
            if let Some(slot) = self.buf.get_mut(self.len) {
                *slot = b;
                self.len += 1;
            }
        }
        if let Some(slot) = self.buf.get_mut(self.len) {
            *slot = 0;
        }
    }

    /// Appends as much of `s` as fits without cutting a character in two, and
    /// returns the rest of `s`, which is empty unless the buffer is full.
    pub fn push_str<'a>(&mut self, s: &'a str) -> &'a str {
        if self.truncated {
            return s;
        }
        let mut cut = s.len().min(self.remaining());
        // Back up to the start of a character (at most 3 bytes).
        while !s.is_char_boundary(cut) {
            cut -= 1;
        }
        let (head, tail) = s.split_at_checked(cut).unwrap_or((s, ""));
        self.push_bytes(head.as_bytes());
        if !tail.is_empty() {
            self.truncated = true;
        }
        tail
    }

    /// Appends a number in decimal.
    pub fn push_u32(&mut self, mut n: u32) {
        let mut digits = [0u8; 10];
        let mut i = digits.len();
        loop {
            i -= 1;
            if let Some(d) = digits.get_mut(i) {
                *d = b'0' + (n % 10) as u8;
            }
            n /= 10;
            if n == 0 || i == 0 {
                break;
            }
        }
        if let Some(d) = digits.get(i..) {
            self.push_bytes(d);
        }
    }

    /// Returns true if nothing has been written.
    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    /// Number of bytes which can still be appended.
    pub fn remaining(&self) -> usize {
        if self.truncated {
            return 0;
        }
        // Keep space for the NUL terminator.
        N.saturating_sub(self.len + 1)
    }

    /// Number of bytes written, without the NUL terminator.
    pub fn len(&self) -> usize {
        self.len
    }

    /// Shortens the contents to at most `len` bytes, without cutting a UTF-8
    /// character in two.  Nothing more is appended afterwards if this removed
    /// anything.
    pub fn truncate(&mut self, len: usize) {
        if len >= self.len {
            return;
        }
        let mut len = len;
        // Back up to the start of a character: UTF-8 continuation bytes are
        // 0b10xxxxxx.
        while len > 0 && self.buf.get(len).is_some_and(|&b| b & 0xc0 == 0x80) {
            len -= 1;
        }
        self.len = len;
        self.truncated = true;
        if let Some(slot) = self.buf.get_mut(len) {
            *slot = 0;
        }
    }

    /// Empties the buffer.
    pub fn clear(&mut self) {
        self.len = 0;
        self.truncated = false;
        if let Some(slot) = self.buf.get_mut(0) {
            *slot = 0;
        }
    }

    /// Pointer to the NUL terminated contents.  `N` must not be 0.
    pub fn as_ptr(&self) -> *const c_char {
        self.buf.as_ptr().cast()
    }
}

impl<const N: usize> Default for CBuf<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> fmt::Write for CBuf<N> {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        // Truncation is not an error, so that formatting carries on.
        self.push_str(s);
        Ok(())
    }
}

/// Returns an object displaying a C string with [`fmt::Display`], replacing
/// invalid UTF-8 with U+FFFD, see [`text::lossy()`].
///
/// (`CStr::display()` exists in the standard library, but is unstable.)
pub fn display(s: &CStr) -> Lossy<'_> {
    text::lossy(s.to_bytes())
}
