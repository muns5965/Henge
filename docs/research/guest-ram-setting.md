# Guest RAM setting (2048 / 3072 / 4096 MiB)

Status: code and host/JVM tests only. No device run of 3072 or 4096 exists.

## What it is
The boot dialog has a "게스트 RAM" choice (2048 default, 3072, 4096). It is stored per clone in `guest_ram_mb.txt` next to `vm_ecid.txt` (lines `name=MiB`; the direct boot of the original pair uses the key `@original`; no entry means 2048). The start reads it again every time, so a restart after a stop or crash passes the same value. Code: `G7GuestRam`, used by `G7CloneBoot` (command line) and the boot dialog.

## Which stage applies it
| Stage | Reads the value? |
| --- | --- |
| Normal boot of a clone (also the in-guest macOS installer, which is a boot) | Yes: `--ram-mb N` of the clone runner |
| Recovery boot / Recovery reinstall (a boot of the same clone) | Yes, same path and same stored value |
| Direct boot of the original pair | Yes, key `@original` (no dialog choice yet, so 2048) |
| Restore (DFU / idevicerestore, G4 runner and the main activity's config.txt) | No: stays at its own default (2048) |
Changing the value changes no disk, AUX, NVRAM or clone file and recreates nothing.

## Refusal rules (heuristics, not measured)
2048 is never checked. For 3072 / 4096 the start is refused, before any VM log or process exists, when: device total memory (ActivityManager totalMem) is below 7000 / 10500 MiB; available memory is below RAM + JIT + 1024 MiB (+256 with a Turnip driver); or memory cannot be read. 4096 is never a default.

## Where 2048 or a RAM size is assumed (read from the code)
- Layout: guest RAM starts at `VMAPPLE_MEM` 0x70000000 (`devices/vmapple.h`); the highest device window ends at 0x6fff0000 (PCIe MMIO). 4096 MiB ends at 0x170000000, so it crosses 4 GiB. Nothing sits above 0x70000000. `core/mmu.c` uses a 48-bit output address; the PVG page numbers are 16 KiB page numbers (31 bits) shifted by 14, so addresses above 4 GiB are fine. `hv_machine_add_ram` and the IC IVAU fast path size the page tables from the region size (power of two). No code was found that fits a RAM address into 32 bits.
- RAM-size dependent values are derived from the size: config device `ram_size` (`devices/cfg.c`), avp-ctrr end (`VMAPPLE_MEM + ram_size`), boot_args checks in `host/vm.c`, SMC page count in `host/main.c`.
- Runner limits: `host/runner_vm_core.c` and `host/ui_runner_vm_clone.c` accept 64..4096 MiB. `host/g7_preflight.c` accepts 2048..4096 (G7 probe path, not the clone runner).
- Defaults of 2048 only in other entry points: `host/g7_runner.c`, `host/g7_probe.c`, `host/ui_runner_vm_g4.c` (restore), `host/vmrun.c`, `host/vm.c` (when ram_mb is 0). They are unchanged on purpose. `host/ui_runner_vm.c` / `_installed.c` default to 256.
- Host memory: the runner maps guest RAM as one anonymous mapping (`devices/vmapple.c`); the no-footprint path is Apple-only. Pages are touched lazily, so the cost appears as the guest uses memory.
- Nothing was found that places the ring, stamp or shared frame memory relative to RAM size; they are separate mappings.
- Logs and tools that quote `ram_mb=2048` (`tools/g7-log-tools-test.sh`, `tools/g7-mem-table.py`) read the value from the log, so they follow the real value.

## Unproven (needs a device run)
- Whether the guest boots and installs macOS with 3072 or 4096 MiB (no host test boots more than 2048).
- Whether Android keeps the process alive at 3072 / 4096 together with the JIT region and Vulkan buffers. The refusal limits are guesses until a Tab S8 and an S26 Ultra run is measured.
- Whether an install started at one RAM size continues correctly after the size is changed (macOS should accept it as a hardware change; not tested).
- The 4096 install result is device-only.
