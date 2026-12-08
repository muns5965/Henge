#!/bin/sh
# clang as an aarch64 Linux (glibc) cross compiler on an x86-64 Ubuntu host (apt: gcc-aarch64-linux-gnu libc6-dev-arm64-cross). NOT bionic / NOT the Android NDK.
exec clang --target=aarch64-linux-gnu -isystem /usr/aarch64-linux-gnu/include --gcc-install-dir=/usr/lib/gcc-cross/aarch64-linux-gnu/13 -fuse-ld=bfd -L/usr/aarch64-linux-gnu/lib -Wno-unknown-warning-option -Qunused-arguments "$@"
