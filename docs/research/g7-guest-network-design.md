# Android G7: guest network (virtio-net + libslirp) — verified state and plan

Trigger: S23 photo of the macOS Recovery installer reporting that installing needs an internet connection (GPT review, 2026-12-06). Everything below was read from the source in this repository; nothing here has run on a device.

## 1. What the source says (verified)

| Fact | Where |
|---|---|
| The clone runner refuses to start unless `no_net` is set | `host/ui_runner_vm_clone.c` `clone_boot_config_ok`: `if (!c->no_net) BAD("the guest network is not off")`; the same line is in `host/ui_runner_vm_installed.c`, `host/ui_runner_vm_g4.c`, `host/runner_vm_core.c` (`hv_runner_make_config` sets `no_net = 1`) |
| The no-network rule is also a build-time contract | `tools/check-runner-vm-clone-safe.sh` fails the build if the binary has socket/connect/slirp/curl symbols, names `--net`, or links anything beyond libc/libm/libdl/liblog; `tools/ui-runner-vm-clone-build.sh` links no `net_slirp.c` / `dns_proxy.c` and uses `host/stubs_portable.c`, whose `hv_net_attach` fails on purpose ("the guest stays without a network") |
| The engine side already works | `devices/virtio_net.c` (the NIC), `host/vm.c`: `if (board.net && !c->no_net) hv_net_attach(...)`; `host/net_slirp.c` (libslirp user-mode NAT, 318 lines, POSIX `poll`, no Apple API) |
| libslirp is only built for iOS/macOS | `ios/scripts/fetch_deps.sh`, `ci/build-bitrise.sh`, `Makefile` (brew). No Android build of libslirp or glib exists in `.github/workflows/android-g7lagfx.yml` (NDK r27c is installed there) |
| **The DNS proxy is Apple-only** | `host/dns_proxy.c` included `<dns_sd.h>` (DNSServiceQueryRecord). Without it libslirp answers 10.0.2.3 from `/etc/resolv.conf`, which Android does not have, so DNS would fail even with a working NAT. (Not in GPT's list.) |
| App permission | `android/app/src/main/AndroidManifest.xml` has `INTERNET`; the runner is a child of the app process, so it inherits it (not yet confirmed for the g7exec flavor's merged manifest) |

GPT's reading is confirmed: the guest has no network because the G7 runners deliberately forbid it, not because of the phone's Wi-Fi. It is more than one line, though: the runner binary does not contain the network code and a static check forbids it.

## 2. Plan (nothing below is done unless marked)

1. **DNS backend that is not Apple's** — DONE (host-tested, see 3). `HV_DNS_GAI` selects getaddrinfo (bionic's goes through netd, so it follows Wi-Fi or mobile data and a VPN).
2. libslirp + glib (+ libffi, pcre2, intl/zlib as needed) cross-built with the NDK as static arm64 libraries, as a CI step with a pinned source and hashes. NOT DONE. Risk: glib's meson cross build is the largest piece of work here.
3. A separate runner binary (or a build variant) that links `net_slirp.c`, `dns_proxy.c` (HV_DNS_GAI) and libslirp, and a separate `*_config_ok` that accepts `no_net == 0` only for that binary. Everything else in the check stays: writable storage only for a verified clone, no installer, no host JIT memory, ECID, ranges. The static-safety script gets a network-variant counterpart that allows exactly the socket symbols / libraries this variant needs and nothing else (no curl, TLS, TSS, libusb, fork/exec). NOT DONE. This deliberately relaxes a safety contract the project set itself, so it should be a separate binary selected by an explicit user setting, not a loosened shared check.
4. Settings: "Guest internet" ON/OFF in the G7 launcher, default OFF, passed as a flag the network binary reads. NOT DONE.
5. Verification order on a device: guest sees a virtio-net device → DHCP lease (10.0.2.15) → DNS (10.0.2.3) → TCP/HTTPS to an Apple host → Recovery installer proceeds. The first device log will say which step fails. NOT DONE.

## 3. What was implemented and tested now (host only)

- `host/dns_proxy.c`: `-DHV_DNS_GAI` backend. A and AAAA through getaddrinfo (deduplicated, TTL 60); a non-existent name gives NXDOMAIN; a resolver failure gives SERVFAIL; every other record type (HTTPS, SRV, TXT...) gives an empty NOERROR so a client falls back to A/AAAA (the Apple backend answers those types; this is a reduction, not equivalence). Without the flag the file is the same as before.
- `tests/test_dns_gai.c` + `tools/dns-gai-test.sh`: a real guest frame (Ethernet/IPv4/UDP to 10.0.2.3:53) goes in, the reply frame is checked: addresses, IP checksum, UDP ports, query id, QR/RA flags, `localhost` A = 127.0.0.1, AAAA, NXDOMAIN for `example.invalid`, empty NOERROR for TXT, counters. Result: gcc plain and ASan+UBSan, clang plain: `DNS_GAI OK`.
- Not tested: libslirp itself, the whole NAT path, anything on Android, getaddrinfo behaviour when the phone has no network.

## 4. Open questions

- Does libslirp need glib at runtime on Android in a way that conflicts with the runner's allow-listed libraries (static linking avoids NEEDED entries, as for the iOS build)?
- DHCP: libslirp serves it; the guest's behaviour in Recovery is unknown until a log exists.
- Apple's installer servers use HTTPS (TLS in the guest, not the host): the NAT only needs TCP. Certificate/time problems in the guest would be a separate cause.
- Power and data: a user setting must say that the guest uses the phone's connection.
