#!/bin/bash

set -xeu -o pipefail

# Set the number of parallel jobs for make, defaulting to 1 if it cannot be determined
CPU_COUNT=1

if command -v nproc >/dev/null 2>&1
then
    CPU_COUNT=$(nproc 2>/dev/null)
fi

PATH="$CROSS_C/ia64-linux/bin:$CROSS_C/loongarch64-linux/bin:$CROSS_C/riscv32-linux/bin:$PATH"
i="${TARGET}"
j="${PLATFORM}"

# Rust modules on the platforms supporting them, see grub-core/rust/README.
# --enable-rust makes configure fail instead of silently disabling Rust.
case "$i-$j" in
  aarch64-linux-gnu-efi|arm-linux-gnueabihf-*|i386-*|loongarch64-linux-efi|\
  powerpc64-linux-gnu-ieee1275|powerpc64le-linux-gnu-ieee1275|\
  riscv32-linux-efi|riscv64-linux-gnu-efi|x86_64-efi|x86_64-emu|x86_64-xen)
    rust_opts=(--enable-rust) ;;
  *)
    rust_opts=() ;;
esac

if [ "$j" = efi ] && [ "$i" != ia64-linux ] && [ "$i" != loongarch64-linux ] && [ "$i" != riscv64-linux-gnu ]; then
  ./configure --target="$i" --with-platform="$j" --enable-stack-protector --enable-grub-mkfont "${rust_opts[@]}" --prefix="$(pwd)/grub-dist"
else
  ./configure --target="$i" --with-platform="$j" --enable-grub-mkfont "${rust_opts[@]}" --prefix="$(pwd)/grub-dist"
fi

if [ -n "${COVERITY_SCAN:-}" ]; then
    cov-build --dir "${COVERITY_DIR}" make --quiet -j"${CPU_COUNT}"
else
    make --quiet -j"${CPU_COUNT}" install
    make --quiet html
    make --quiet pdf
fi
