#!/bin/bash
# Static check of the COW clone tool (host/cow_tool.c, shipped as libg7cowtool.so). It may create/rename/remove files of its own kind (that is its job, which is why the clone-boot runner is a separate binary),
# but it must not be able to reach a network, start a process, load code, boot a machine or take an ECID/path option. Usage: tools/check-cow-tool-safe.sh BINARY   (NM, READELF, EXPECT_ARCH optional)
cd "$(dirname "$0")/.." || exit 1
B=${1:?tool binary}; [ -f "$B" ] || { echo "FAIL no such file: $B"; exit 1; }
fail=0; NM=${NM:-nm}; READELF=${READELF:-readelf}; bad() { echo "FAIL $*"; fail=1; }
SYMS=$($NM -D "$B" 2>/dev/null; $NM "$B" 2>/dev/null); [ -n "$SYMS" ] || { echo "FAIL no symbols could be read from $B with $NM"; exit 1; }
x=$(echo "$SYMS" | grep -E ' [UuTtWwVv] (socket|connect|bind|listen|accept|accept4|send|sendto|sendmsg|recv|recvfrom|recvmsg|getaddrinfo|gethostbyname|getnameinfo|dlopen|execv|execve|execvp|execl|execlp|fork|vfork|system|popen|posix_spawn|socketpair)(@.*)?$')
[ -z "$x" ] || { bad "network / process-start symbols:"; echo "$x"; }
x=$(echo "$SYMS" | grep -Ei -e ' [A-Za-z] [A-Za-z_0-9]*(tss_|irecv|idevice|libusb|hv_install|hv_g0|hv_g1|curl_|mbedtls|slirp|hv_vm_|hv_runner_|hv_shm_)' )
[ -z "$x" ] || { bad "machine / restore / network code in the symbol table:"; echo "$x" | head; }
if strings "$B" | grep -Eq -- '--(ecid|seed|disk|aux|rom|shm)($|[^-a-z])'; then bad "the tool names an ecid/path/boot option it must not have"; fi
opts=$(strings "$B" | grep -oE -- '(^|[^a-z-])--[a-z][a-z-]+' | sed 's/^[^-]*//' | sort -u | tr '\n' ' ')
for o in --make --base --reset --ecid-dir; do case " $opts " in *" $o "*) ;; *) bad "the tool does not name $o";; esac; done
if command -v "$READELF" >/dev/null 2>&1; then
  for l in $($READELF -d "$B" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'); do case $l in libc.so|libc.so.6|libm.so|libm.so.6|libpthread.so.0|libdl.so|libdl.so.2|ld-linux-aarch64.so.1|ld-linux-x86-64.so.2|liblog.so) ;; *) bad "unexpected shared library: $l";; esac; done
  if [ -n "${EXPECT_ARCH:-}" ]; then m=$($READELF -h "$B" 2>/dev/null | sed -n 's/^ *Machine: *//p'); case "$m" in *"$EXPECT_ARCH"*) ;; *) bad "ELF machine is '$m', expected $EXPECT_ARCH";; esac; fi
fi
[ $fail = 0 ] && echo "OK  cow_tool static check ($B)" || exit 1
