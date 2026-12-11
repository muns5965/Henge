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
