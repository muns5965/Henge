# Fresh restore -> automatic restart -> first normal boot: device test procedure and pass criteria (2026-12-13)

Purpose: the top goal is a finished macOS install, a normal reboot and the desktop. The restart fix for the direct boot of the restored original pair (ledger 475) has host test coverage only. Repeating Recovery clone runs does NOT verify it. This is the single device run that does. No new diagnostics are added; it uses what the latest APK already writes.

Scope: one new IPSW restore, then first boots. Needs the newest APK (CI run 49055059947 or later). Do not reuse an old install disk for this run.

## Procedure
1. Free space at least the size of the IPSW plus a disk image; Android battery saver off; screen kept on; app allowed to run in the background. Settings: the install preset (internet ON, no time limit, capture/history/replay/dump OFF). Do not change RAM, resolution or window settings.
2. Start a NEW restore (new IPSW prepare, new pair). Note the start time. Wait for the restore runner to exit.
3. Record the restore result exactly as shown: exit status, `state=` of the pair, and the stage reached. Do not press any boot button yet. Export the log (share-log) now: this is file A.
4. Choose ONE first-boot route per run (do not mix):
   - Route D (the route the fix covers): "run original directly" with the normal boot mode. 
   - Route C: create a clone, then "run clone" with the normal boot mode.
5. Let the first boot run without touching Recovery options. If the guest resets by itself, do nothing and only watch whether the same run continues in a new start. Export the log after the screen stops changing or after 20 minutes without change: file B, plus the crash export if the app closed.
6. Report: route used, time of each screen (installer progress, any reboot, language list, Setup Assistant), whether a restart happened by itself.

## Pass criteria (each separately; none implies the next)
| Stage | Pass means | Evidence in the logs |
|---|---|---|
| R1 restore ends | runner exit 0 and `state=done` | file A |
| R2 first start is a normal boot | no Recovery boot mode and no recovery NVRAM keys at start | boot-step lines and the read-only NVRAM record before the run |
| R3 guest reset handled | if the guest resets, the controller starts the same pair again within its policy (3 per 10 minutes) | restart lines in file B |
| R4 installer passes its first reboot | a start after the reset reaches the installer/system volume stage | boot-step lines after the reset (previously unproven) |
| R5 Setup Assistant | a Setup Assistant screen appears | screen observation plus display log |
| R6 desktop | desktop appears after Setup | screen observation |

## Failure classes (report which one; do not merge them)
- F1 restore fails or exits non-zero: restore defect (separate from boot).
- F2 first start enters Recovery although normal was chosen: NVRAM/boot-mode defect.
- F3 guest resets but no restart: restart controller path (check which gate refused).
- F4 restart happens but the guest returns to Recovery or stalls: installer/boot-volume state defect.
- F5 boot runs but the screen is stalled/black: display path (existing separate items; the black-frame and language-list stall records stay separate).
- F6 app process dies: native crash (use the crash export; build id must match the APK of this run).

## Not claimed
No stage here is known to pass. R3 (whether the first boot resets at all) and R4 are unproven.
