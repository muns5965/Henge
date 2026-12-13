# Fresh restore -> automatic restart -> first normal boot: device test procedure and pass criteria (2026-12-13)

Purpose: the top goal is a finished macOS install, a normal reboot and the desktop. The restart fix for the direct boot of the restored original pair (ledger 475) has host test coverage only. Repeating Recovery clone runs does NOT verify it. This is the single device run that does. No new diagnostics are added; it uses what the latest APK already writes.

Scope: one new IPSW restore, then first boots. Needs the newest APK (CI run 49055059947 or later). The already downloaded and integrity-checked IPSW file may be reused (no new download needed). Create a NEW install disk and AUX (new restore pair); keep the existing install pairs and clones, do not delete them.

## Procedure
1. Free space for a new disk image (plus the IPSW only if it must be downloaded again); Android battery saver off; screen kept on; app allowed to run in the background. Settings: the install preset (internet ON, no time limit, capture/history/replay/dump OFF). Do not change RAM, resolution or window settings.
2. Start a NEW restore (existing IPSW file, new pair). Note the start time. Wait for the restore runner to exit.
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
| R2a normal-boot request delivered | normal mode chosen, no Recovery boot mode or recovery NVRAM keys at start (this alone does not show the guest booted normally) | boot-step lines and the read-only NVRAM record before the run |
| R2b guest really boots | the guest boots an installed or installer system (not only a request that was sent) | guest boot-stage lines, screen |
| R2c no fall-back | the run does not return to Recovery and proceeds to the next stage | boot-step lines, screen |
| R3 guest reset handled | if the guest resets, the controller starts the same pair again within its policy (3 per 10 minutes) | restart lines in file B |
| R4 installer passes its first reboot | a start after the reset reaches the installer/system volume stage | boot-step lines after the reset (previously unproven) |
| R5 Setup Assistant | a Setup Assistant screen appears | screen observation plus display log |
| R6 desktop | desktop appears after Setup | screen observation |

## Failure classes (symptoms only; causes are NOT decided by the class)
- F1 the restore ends with a non-zero exit or `state` other than done. Cause open.
- F2 normal boot was requested but the guest actually entered Recovery. Cause unconfirmed; candidates (none checked): NVRAM boot variables, incomplete system volume from the restore, Preboot configuration, LocalPolicy verification, a failed normal boot that falls back to Recovery.
- F3 the guest reset but the same pair was not started again. Check which restart gate refused.
- F4 after a (re)start the run stalls or stops advancing. Observed symptom only; do not infer a system-volume defect.
- F5 the screen stalls or is black while the run continues. Observed symptom only; do not infer a GPU defect; the existing black-frame and language-list records stay separate.
- F6 the app process dies (native crash export; build id must match this run's APK).

## Not claimed
No stage here is known to pass. R3 (whether the first boot resets at all) and R4 are unproven.
