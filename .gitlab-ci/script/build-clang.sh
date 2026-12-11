#!/bin/bash

set -xeu -o pipefail

T="${TARGET}"
P="${PLATFORM}"

# Rust modules on the platforms supporting them, see grub-core/rust/README.
case "$T-$P" in
    x86_64-efi|x86_64-emu|x86_64-xen)
        rust_opts=(--enable-rust) ;;
    *)
        rust_opts=() ;;
esac

if [ "$P" = efi ]; then
    CC=clang BUILD_CC=clang TARGET_CC=clang HOST_CC=clang \
             ./configure --target="$T" --with-platform="$P" \
             --enable-stack-protector --enable-grub-mkfont "${rust_opts[@]}" \
             --prefix="$(pwd)/grub-dist"
else
    CC=clang BUILD_CC=clang TARGET_CC=clang HOST_CC=clang \
             ./configure --target="$T" --with-platform="$P" \
             --enable-grub-mkfont "${rust_opts[@]}" --prefix="$(pwd)/grub-dist"
fi

make --quiet install
