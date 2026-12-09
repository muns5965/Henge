#!/bin/sh
# Cross-builds host/kvm_probe.c (arm64 Linux) and the guest image, build-check only on an x86 host. Usage: tools/kvm-probe-build.sh [outdir]
set -e
O="${1:-/tmp/kvm-probe}"; mkdir -p "$O"; cd "$(dirname "$0")/.."
aarch64-linux-gnu-gcc -std=gnu11 -Wall -Wextra -Werror -O2 host/kvm_probe.c -o "$O/kvm_probe"
aarch64-linux-gnu-as tests/kvm-probe/guest.S -o "$O/guest.o"
aarch64-linux-gnu-ld -Ttext=0x80000000 -e _start "$O/guest.o" -o "$O/guest.elf"
aarch64-linux-gnu-objcopy -O binary "$O/guest.elf" "$O/guest.bin"
aarch64-linux-gnu-objdump -d "$O/guest.elf" > "$O/guest.dis"
gcc -std=gnu11 -Wall -Wextra -Werror host/kvm_probe.c -o "$O/kvm_probe_x86" && "$O/kvm_probe_x86" guest.bin; test $? -eq 2
ls -l "$O/kvm_probe" "$O/guest.bin"
