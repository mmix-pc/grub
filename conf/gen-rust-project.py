#!/usr/bin/env python3
#
#  GRUB  --  GRand Unified Bootloader
#  Copyright (C) 2026  Free Software Foundation, Inc.
#
#  GRUB is free software: you can redistribute it and/or modify
#  it under the terms of the GNU General Public License as published by
#  the Free Software Foundation, either version 3 of the License, or
#  (at your option) any later version.
#
#  GRUB is distributed in the hope that it will be useful,
#  but WITHOUT ANY WARRANTY; without even the implied warranty of
#  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
#  GNU General Public License for more details.
#
#  You should have received a copy of the GNU General Public License
#  along with GRUB.  If not, see <http://www.gnu.org/licenses/>.

# Generate rust-project.json, which describes the Rust crates of GRUB to
# rust-analyzer, since there is no Cargo.toml.  See grub-core/rust/README and
# "make rust-analyzer".
#
# The crate graph mirrors conf/Makefile.rust.  core comes from the sysroot
# (rust-src): rust-analyzer only knows the inherent methods of primitive types
# (slice::len(), <*mut T>::cast(), ...) for the core crate of a sysroot.  alloc
# is listed explicitly to build it with no_global_oom_handling like GRUB does,
# so that e.g. Vec::push() is reported as missing.  The modules depend on the
# grub crate.

import argparse
import json
import os
import sys

EDITION = "2024"


def read_cfg(path):
    # Output of "rustc --print cfg" with the flags of the build: one "key" or
    # key="value" per line, which is also the format of rust-project.json.
    with open(path) as f:
        return [line.strip() for line in f if line.strip()]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--srcdir", required=True,
                        help="absolute top source directory")
    parser.add_argument("--rust-src", required=True,
                        help="the library directory of rust-src")
    parser.add_argument("--target", required=True, help="Rust target")
    parser.add_argument("--cfg-file", required=True,
                        help="output of rustc --print cfg")
    parser.add_argument("crates", nargs="*", metavar="NAME=ROOT",
                        help="module crates, ROOT relative to grub-core")
    args = parser.parse_args()

    cfg = read_cfg(args.cfg_file)
    crates = []

    def add(name, root, deps, extra_cfg=(), member=True):
        crate = {
            "display_name": name,
            "root_module": root,
            "edition": EDITION,
            "deps": [{"crate": index[d], "name": d} for d in deps],
            "cfg": cfg + list(extra_cfg),
            "target": args.target,
            "env": {},
            "is_workspace_member": member,
            "is_proc_macro": False,
        }
        index[name] = len(crates)
        crates.append(crate)

    index = {}
    lib = os.path.abspath(args.rust_src)
    # core is added to every crate by rust-analyzer, from the sysroot.
    add("alloc", os.path.join(lib, "alloc", "src", "lib.rs"), [],
        extra_cfg=["no_global_oom_handling"], member=False)
    add("grub", os.path.join(args.srcdir, "grub-core", "rust", "grub", "lib.rs"),
        ["alloc"])

    for spec in args.crates:
        name, sep, root = spec.partition("=")
        if not sep:
            parser.error("crate must be NAME=ROOT: " + spec)
        add(name, os.path.join(args.srcdir, "grub-core", root),
            ["alloc", "grub"])

    json.dump({"sysroot_src": lib, "crates": crates}, sys.stdout, indent=2)
    sys.stdout.write("\n")


if __name__ == "__main__":
    main()
