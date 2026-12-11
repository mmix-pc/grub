// SPDX-License-Identifier: GPL-3.0-or-later
//
//  GRUB  --  GRand Unified Bootloader
//  Copyright (C) 2026  Free Software Foundation, Inc.

//! Memory allocation.
//!
//! The `alloc` crate is built with `no_global_oom_handling`: only fallible
//! allocation APIs (`Vec::try_reserve()` and similar) exist.  Like in the C
//! code, an allocation failure is an error which has to be handled, never an
//! abort.
//!
//! This module provides the global allocator, backed by `grub_malloc()`, and
//! fallible helpers for the common operations whose infallible versions are
//! not available.  They raise `GRUB_ERR_OUT_OF_MEMORY` on failure:
//!
//! ```ignore
//! let mut v = mm::vec_with_capacity(16)?;
//! mm::push(&mut v, 42)?;
//! let b = mm::try_box(Header::default())?;
//! ```

use alloc::boxed::Box;
use alloc::vec::Vec;
use core::alloc::{GlobalAlloc, Layout};
use core::ffi::c_void;

use crate::err::{Error, ErrorCode, Result};
use crate::ffi;

/// Alignment guaranteed by `grub_malloc()` (GRUB_MM_ALIGN is at least 16).
const MALLOC_ALIGN: usize = 16;

struct GrubAllocator;

// SAFETY: grub_malloc() & co. return memory with at least MALLOC_ALIGN
// alignment, grub_memalign() with the requested alignment.
unsafe impl GlobalAlloc for GrubAllocator {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        // SAFETY: plain calls to the allocator of GRUB.
        unsafe {
            if layout.align() <= MALLOC_ALIGN {
                ffi::grub_malloc(layout.size()).cast()
            } else {
                ffi::grub_memalign(layout.align(), layout.size()).cast()
            }
        }
    }

    unsafe fn dealloc(&self, ptr: *mut u8, _layout: Layout) {
        // SAFETY: ptr was allocated by alloc() above.
        unsafe { ffi::grub_free(ptr.cast::<c_void>()) }
    }

    unsafe fn realloc(&self, ptr: *mut u8, layout: Layout, new_size: usize) -> *mut u8 {
        if layout.align() <= MALLOC_ALIGN {
            // SAFETY: ptr was allocated by grub_malloc() or grub_realloc().
            unsafe { ffi::grub_realloc(ptr.cast(), new_size).cast() }
        } else {
            // SAFETY: as required by GlobalAlloc::realloc().
            unsafe {
                let new_layout = Layout::from_size_align_unchecked(new_size, layout.align());
                let new = self.alloc(new_layout);
                if !new.is_null() {
                    core::ptr::copy_nonoverlapping(ptr, new, layout.size().min(new_size));
                    self.dealloc(ptr, layout);
                }
                new
            }
        }
    }
}

#[global_allocator]
static ALLOCATOR: GrubAllocator = GrubAllocator;

/// Allocates a `Box`.
///
/// (`Box::try_new()` is not stable yet.)
#[track_caller]
pub fn try_box<T>(value: T) -> Result<Box<T>> {
    let layout = Layout::new::<T>();
    if layout.size() == 0 {
        // Zero sized types are never allocated.
        // SAFETY: a dangling, aligned pointer is a valid Box of a ZST.
        return Ok(unsafe { Box::from_raw(core::ptr::NonNull::<T>::dangling().as_ptr()) });
    }
    // SAFETY: the layout has a non-zero size.
    let ptr = unsafe { alloc::alloc::alloc(layout) }.cast::<T>();
    if ptr.is_null() {
        return Err(Error::new(ErrorCode::OUT_OF_MEMORY, "out of memory"));
    }
    // SAFETY: ptr is a fresh allocation with the layout of T, as Box requires
    // when using the global allocator.
    unsafe {
        ptr.write(value);
        Ok(Box::from_raw(ptr))
    }
}

/// Creates a vector with space for at least `capacity` elements.
#[track_caller]
pub fn vec_with_capacity<T>(capacity: usize) -> Result<Vec<T>> {
    let mut v = Vec::new();
    v.try_reserve(capacity)?;
    Ok(v)
}

/// Appends an element to a vector.
#[track_caller]
pub fn push<T>(v: &mut Vec<T>, value: T) -> Result<()> {
    v.try_reserve(1)?;
    let len = v.len();
    // SAFETY: try_reserve(1) guarantees capacity for one more element.
    unsafe {
        v.as_mut_ptr().add(len).write(value);
        v.set_len(len + 1);
    }
    Ok(())
}

/// Appends the elements of a slice to a vector.
#[track_caller]
pub fn extend_from_slice<T: Clone>(v: &mut Vec<T>, other: &[T]) -> Result<()> {
    v.try_reserve(other.len())?;
    for item in other {
        let len = v.len();
        // SAFETY: capacity for other.len() more elements was reserved.
        unsafe {
            v.as_mut_ptr().add(len).write(item.clone());
            v.set_len(len + 1);
        }
    }
    Ok(())
}
