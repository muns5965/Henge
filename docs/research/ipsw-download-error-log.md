# IPSW download error log

Why: a tablet (ALLDOCUBE iPlay 70 mini Pro, MediaTek) reported that the IPSW download failed. Nothing the app kept could say why: the result screen showed one exit code and one
sentence, and no file survived the screen. This document says what existed before, what the per-run log adds, what every line contains, how to read a log, and what the log
cannot tell. It does not say why that tablet failed: that is not known.

## 1. What existed before (audit)

| Item | State before |
|---|---|
| Downloader output | `host/ipsw_dl.c` prints `dl: ` lines on stdout: `STATE`, `REQUEST`, `REPLY` (accepted Content-Range), `PROGRESS` and `SPEED` once a second, `THROTTLE`, `PARALLEL`, `RECONNECT n (...): <reason>`, `SHA256 computed/expected`, `TIME`, and the last line `RESULT <code> <text>`. `--status` prints one `dl: STATUS ...` line (final, part, committed, lock, meta_age, meta). |
| What the lines say about a failure | The reason text of the last failure only, in prose. No libcurl code, no errno, no step (DNS / TCP / TLS), no failing file operation, no count of attempts or HTTP statuses of the requests that failed. A connect timeout, a refused connection and a DNS error all read "transfer interrupted ...: could not connect / resolve ...". |
| Java side | `IpswDownload.exec()` starts the program with stdout and stderr merged, reads line by line, calls `Listener.onProgress/onLine`, and keeps `code` (from `RESULT`, else the process exit value) and `text`. Exit codes: 0 done, 2 refused, 3 state, 4 server, 5 interrupted, 6 hash mismatch, 7 paused, 8 stopped. |
| Retained logs | None for downloads. The developer screen appended non-progress lines to an in-memory buffer shown on screen; the install screen showed `✖ 코드 N: <text>`. After the screen or the app was gone, nothing was left. A program that died by a signal left only "ended without a result line (exit code 139)" on the screen. |
| Existing export mechanism | The install screen already exports run logs (`g7_run_*`, `g7_cboot_*`, `g7_lagfx_*`) through the system save window (`ACTION_CREATE_DOCUMENT`, TXT or ZIP, `G7LogExport`) and through a read-only content provider with a file-name whitelist (share sheet), and builds a crash export ZIP (`g7_crash_export_*`: Java crash record, boot steps, process-exit records, tombstones, newest VM logs). None of them included anything about IPSW downloads. |

Not duplicated: the new log reuses the existing save window, ZIP/TXT writer (`G7LogExport`), share provider (one whitelist pattern added) and the app's files directory.

## 2. What was added

* `host/ipsw_dl.c`: five line kinds written on stdout as `dl: g7-ipsw-<kind>: key=value ...` (section 3). The engine is unchanged: progress, speed, resume, Range / ETag / If-Range,
  free-space check, lock, disk-write messages, libcurl message text, SHA-256 check, cancel and exit codes behave as before (the 108 checks of `tools/ipswdl-test.sh` pass unchanged).
  Only bookkeeping was added: which step failed, the errno and file operation of a failed write or metadata update, counters.
* `IpswRunLog.java` (plain Java, no Android classes): one file `g7_ipsw_dl_<13-digit ms>.txt` per run in the app's files directory, next to the other `g7_*` logs.
  Product default-on: `IpswDownload.setLog(dir, context)` is called by both download paths of the install screen and by the developer screen's download.
  * Kept after success, network failure, no space, user stop and native death; the newest 5 files are kept (older ones are deleted when a run starts; other files are never touched).
  * At most 256 KiB per file, plus 64 KiB that only start / error / end / java-end / stderr lines may use; dropped lines are counted (`lines_dropped`).
  * Stores the program's `g7-ipsw-*` lines and the other `dl: ` lines; drops the once-a-second `PROGRESS` and `SPEED` lines but remembers the last of each.
  * Writes `g7-ipsw-launch` (first line, with the device context) and `g7-ipsw-java-end` (last line). If the program dies by a signal or ends without its own end line, that last line
    carries the exit status, the signal name, `native_end_line=MISSING` and the last progress / speed seen.
  * Removes URL userinfo, query and fragment from every stored line.
* Install screen: after a failed download a box shows the cause (Korean text per stage), exit code, curl code and name, HTTP status, errno and file operation, and whether resuming is possible, with the buttons
  "오류 로그 보기" (scrollable viewer; head and tail of a long file) and "오류 로그 내보내기" (save window as ZIP or TXT through the existing exporter, or share sheet for the newest log; with several kept logs
  the save writes all of them as one ZIP). The box is rebuilt from the newest log file on every screen resume, so it works after an app restart. A user stop and a planned pause are not shown as failures; a log that
  simply ends (app killed mid-run, or a download still running elsewhere) is shown as "program ended without a closing record".
* Tests: `tests/test_ipsw_dl_log.py` via `tools/ipswdl-log-test.sh` (new CI step in `android-engine.yml`), `tests/java/IpswRunLogTest.java` and `tests/java/IpswDownloadLogTest.java` (run by
  `tools/g7-exec-launcher-test.sh` and `tools/ipswdl-log-test.sh`).

## 3. The lines

All values are on one line; text values are in double quotes with quotes and control characters replaced. `ts_ms` is Unix time in milliseconds.

`g7-ipsw-launch:` (Java, first line) `v ts_ms mode=full|stop_after parallel program ctx="<device context>"`.
The device context is one line made by the app: manufacturer and model, device, board, hardware, SoC (Android 12+), SDK level, ABI list, app build kind / version, henge commit. It is also given to the program in the
environment variable `HENGE_IPSW_CTX`.

`g7-ipsw-start:` (program, first line of its output) `v ts_ms pid build_id abi tls url size mode parallel connect_timeout_s max_retries max_total ctx`.
`build_id` is the GNU build id read from the program's own ELF note at run time (`none` if the link had none), so the log identifies the exact file of the build artifact. `tls` is the mbedTLS version the
program was built with. `url` is scheme + host + path only. `abi` is the compile-time ABI of the program.

`g7-ipsw-storage:` `required remaining reserve available avail_cap part_bytes committed`. Bytes. `required` = remaining bytes + reserve (what the free-space check compares), `available` = free space of the
directory (lowered by `avail_cap` if set), `part_bytes` = size of the `.part` file now (-1 = none), `committed` = bytes the metadata says are durable.

`g7-ipsw-http:` one per request for the first 6 requests of a run, then only requests that went wrong:
`attempt tag status range_start range_end if_range=sent|no etag_match=new|yes|no|missing|weak|none|no_reply redirects curl_code body_bytes ms dns_ms tcp_ms tls_ms`.
`status` = last HTTP status line (0 = none), `redirects` = status lines seen minus one, `tag` = worker and segment in the parallel mode, `etag_match` compares the reply's strong ETag with the stored one
(`new` = first request, ETag taken). The three timings are the client's record of the last connection attempt of that request (0 = step not reached).

`g7-ipsw-error:` one per failed request or failed step, so a run that recovered still shows what went wrong on the way (`retry=yes` means the caller will try again; the end line has the final word):
`stage curl_code curl_name curl_msg errno errno_msg op http retry committed attempt [gai_rc conn_errno tls_rc verify_flags dns_ms tcp_ms tls_ms connected tls_done request_sent] detail`.

| stage | meaning | typical codes |
|---|---|---|
| `dns` | name lookup failed | curl 6 (5 = proxy name); `gai_rc` = getaddrinfo code |
| `tcp_connect` | no TCP connection | curl 7; `conn_errno` 111 = refused, -1 = timed out or stopped; curl 28 before any connection |
| `tls_connect` | connected, TLS did not complete | curl 35 handshake, 60 certificate not trusted / name mismatch (`verify_flags`: 0x8 issuer not trusted, 0x4 name, 0x1 expired), 77 no usable CA store |
| `http` | the server answered with a status we do not accept | `http` = 403, 404, 416, 429, 5xx, ... |
| `transfer` | connection lost or closed early after the request was sent | curl 56 / 28 / 52, or a short body with curl 0 |
| `disk_write` | a write, `fsync`, metadata update, `lseek`, rename or read-back failed | `errno` + `op` (`write_part`, `pwrite_part`, `fsync_part`, `meta_open`, `meta_write`, `meta_fsync`, `meta_rename`, `create_part`, `truncate_part`, `fsync_final`, `rename_final`, `read_back`) |
| `range_etag` | reply does not fit the resume rules | `http` 200 (Range ignored or If-Range failed: the program cannot tell these apart), 206 with another ETag / size / range, no strong ETag |
| `sha256` | whole file received, hash differs | `detail` has computed and expected values |
| `storage` | not enough free space, or free space unreadable | `errno` 28, `detail` has needed and available bytes |
| `cancel` | stopped on request | written once at the end |
| `state` | `.part` / metadata / final file do not fit each other, or cannot be read | `op` = `meta_read`, `open_part`, `read_back`, ... |
| `lock`, `args`, `internal` | another downloader runs / bad argument / client could not be created | |

`g7-ipsw-end:` (program, last line) `exit code elapsed_ms downloaded_bytes committed_bytes expected_bytes retries attempts stage final_reason partial_preserved part_bytes meta sha256 resume`.
`downloaded_bytes` = body bytes that arrived in this run on all requests (a refused 200 body and the one-byte probe count; it is not "committed"). `committed_bytes` = durable contiguous prefix.
`retries` = reconnects. `sha256` = `not_run|match|mismatch`. `resume` = `yes` (partial and metadata on disk), `from_start` (nothing to resume), `no_server_answer_untrusted`, `no_hash_mismatch`,
`no_state_mismatch`, `n/a` (done).

`g7-ipsw-java-end:` (Java, last line) `exit exit_desc native_end_line=seen|MISSING cancel_requested elapsed_ms last_progress=<done>/<total> age_ms last_speed lines_dropped result`.
`exit` is what the process gave back (128 + n means killed by signal n). `g7-ipsw-java-error:` replaces it when the program could not be started or its output could not be read.

## 4. How to read a log

1. Last lines first: `g7-ipsw-java-end` then `g7-ipsw-end`. `native_end_line=MISSING` and `exit` above 128 = the program died; the signal is named; `last_progress` says how far it was. No java-end line at all = the app process itself ended during the run.
2. `g7-ipsw-end: stage=` and the last `g7-ipsw-error:` line give the step. `curl_code`, `errno`, `op`, `http` and, for network stages, `gai_rc`, `conn_errno`, `tls_rc`, `verify_flags` give the number behind it.
3. `resume=` says whether the next tap continues (`yes`) and `committed_bytes` / `part_bytes` how much is kept. The partial file is never deleted by a failure.
4. Earlier `g7-ipsw-error` lines with `retry=yes` show what was retried; `g7-ipsw-http` lines show the answers (status, `range_start`, `etag_match`).
5. `g7-ipsw-start:` identifies the program (`build_id`) and, with the launch line, the device.

Examples of what differs: connection refused `stage=tcp_connect curl_code=7 conn_errno=111`; connect timeout `stage=tcp_connect curl_code=7 conn_errno=-1`; DNS `stage=dns curl_code=6`;
untrusted certificate `stage=tls_connect curl_code=60 verify_flags=0x8`; plain-HTTP server on an https URL `stage=tls_connect curl_code=35`; HTTP 429 `stage=http http=429 retry=yes`; disk limit
`stage=disk_write errno=27 op=write_part`; no space `stage=storage errno=28`.

## 5. Limits

* The HTTP client is the repository's own stand-in (`host/curl_mbedtls.c`), not libcurl: the codes follow libcurl's numbers but only the codes the stand-in returns appear; there is no effective-URL, redirect-target or peer-address record, so a redirect is counted but its target is not logged.
* A curl timeout (28) before any connection is classified `tcp_connect`; the stand-in's connect timeout returns code 7 with `conn_errno=-1`. The phase inside a stalled TLS handshake is told by `tls_done=0`.
* "Range ignored" and "If-Range failed" are the same answer (200 to a ranged request); the log cannot separate them.
* Per request lines in the parallel mode are limited to the first 6 requests and failures. `downloaded_bytes` can exceed `committed_bytes` (segments ahead of the contiguous prefix, probes).
* The log of a run needs the app process to write its Java lines; the program's own lines are written by the Java reader, so if the app is killed mid-run the file stops where the app stopped (the program may still run on and finish; a later run's log shows `lock`).
* `--status` and `--delete-partial` calls write no log. A verification-only run (finished file) also writes a log, so five quick verifications can push an older failure log out of the newest 5.
* 5 files x up to 320 KiB is the most the log can occupy; the oldest are deleted without asking.
* SoC name needs Android 12 (SDK 31); older systems log `-`. The device context is whatever the app passes; the program does not read the device.
* Verified on the host with local servers and on a plain JVM. The activity code (box, buttons, dialogs) was only syntax-checked; it has not been compiled with the Android SDK, run on a device, or looked at on a screen. The log does not identify the cause of the iPlay 70 mini Pro failure; it exists so the next report does.
