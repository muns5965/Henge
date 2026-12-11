# Install-path review (Agent 3), base 7cc9e7bc

Scope read: IpswDownload.java, RomPrep.java, host/ipsw_dl.c (free-space, lock, commit, resume, SHA-256, refusal paths), callers in the main and the execution screens.

## Fixed (product commit)
- **IpswDownload.cancel() before the process exists was lost** (`proc == null` → return). Both callers create the instance, publish it (`prepDl = d` / `ipswDl = d`) and then start the worker, so a Stop tap in that gap was ignored and the multi-GB download ran on. Now a pending flag is applied right after start. Below API 33 `destroy()` closes the pipe and the read failed with "실행 오류" (code -1); a cancel-caused failure now reports code 5 (interrupted). Test: tests/java/IpswDownloadTest.java (3 tests; failed 3/4 before, all pass after), wired into tools/g7-exec-launcher-test.sh with android.os/android.system stubs.
- **RomPrep.ensure() left rom_block.bin (≤ ~0.9 MB) in the cache folder** when all 3 downloads failed (only the extraction branch had `finally { block.delete(); }`). Now deleted. Fix is by inspection; no test, because the URL is a constant and the code needs real HTTP.

## Verified OK (no change)
- ipsw_dl.c: flock, `.part`+meta commit with fsync/rename, strong ETag + If-Range, SHA-256 before rename, free-space check (remaining bytes + 512 MiB reserve, caller may only lower), refusal of inconsistent `.part`/meta, truncation to committed bytes; existing tests: tests/test_ipsw_dl.py, tools/ipswdl-test.sh.

## Found, not changed (no evidence of user impact yet)
- RomPrep.ensure(): no cancel path, no timeout on the extractor process, no lock against two concurrent calls (same block/ROM files); an InterruptedException during back-off is swallowed. The extractor writes straight to the final ROM path; the size+SHA check on the next call heals a partial file.
- ConstFinder, G7NetState (Android classes), G7LiveView, G7ShmFrame, G7ClonePicker: not reviewed in this pass; still without tests.

## Follow-up review (second round): classes not read before, and the ROM preparation

Read in full: the constant finder (ConstFinder), the network state sampler, the live picture view, the shared picture reader and the clone picker. No confirmed defect in any of them; notes only.

| Class | Result |
|---|---|
| ConstFinder | Diagnostic only (not on the install path). Size checked before allocating, hash over the same buffer, shapes documented. No defect. |
| Network state sampler | Stop interrupts the loop and unregisters the callback; a lookup that times out is cancelled and the pool is shut down (the resolver call itself cannot be interrupted, so up to ~30 lookup threads can linger as daemons until the process ends). Round 3: lookups run one after another and the sampler runs at most 10 rounds x 3 lookups, each waited for at most 10 s, so the bound is 30 threads and only if every lookup hangs for the whole probe; the pool is shut down in a finally block. Not a defect worth a change. |
| Live picture view | Every gesture path ends in a state reset; a long-press callback is removed on up, cancel, second finger and detach. No defect found by reading; no pointer-gesture test exists (needs Android MotionEvent). |
| Shared picture reader | One-thread use is stated in its comment; `open()` on an already open handle ignores a different path (callers open once). Round 3: the only caller creates its own reader per thread and always passes the same file path, so a different path on an open handle is not reachable. No change. |
| Clone picker | `build()` assumes the preselected index is below the row count; round 3 traced all three callers: each builds the rows from the same list its index comes from (an empty list returns before the call in two of them; the third passes -1 for no choice, which the painter handles), so an out-of-range index is not reachable. No change. |

Confirmed and fixed in the ROM preparation (see the product commit): (1) the extractor's output was read to its end before waiting, so a hung extractor blocked the worker thread forever; (2) the extractor wrote straight to the final ROM name, so a killed or wrong run could leave a partial file there; (3) two overlapping calls shared the same cache block and ROM files; (4) the retry pause swallowed an interrupt; (5) no way to cancel. Now: output read on its own thread, 60 s limit, write to a temporary name and rename after the size and hash check, one preparation at a time, interrupt kept, cancel through an overload. Not done: the two screens that call it do not pass a cancel flag yet (their stop button is hidden during the ROM step), and the HTTP download itself has no mid-stream cancel. Unverified: Android compile (CI only); the real extractor's behaviour with a temporary output name was not run (it takes the output path as an argument).

Round 3 (cancel wiring, product commit): both screens that prepare the ROM now pass a cancel flag to the preparation and enable their stop button while it runs; the HTTP download checks the flag between 64 KiB chunks (a stalled read still ends at its 30 s read timeout) and the cancel leaves no cache block. New host tests use a local HTTP server (exact length, short body, HTTP 200, cancel mid-stream, cancel already set). Android compile of the two screens is verified only by CI.
