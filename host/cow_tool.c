/* cow_tool: creates and resets copy-on-write clone folders (vm/clones/clone-NNN with macos_aux.img, macos_disk.cow, macos_disk.cow.lock and cow_state.txt) from a finished base clone. Its own small program
   (shipped as libg7cowtool.so) so the clone-boot runner stays a binary that never creates, renames or removes a file. No machine, no ROM, no network, no shared memory.
     cow_tool --make clone-NNN --base clone-MMM --ecid-dir <vm folder>
     cow_tool --reset clone-NNN --ecid-dir <vm folder>
   The ECID is read from <ecid-dir>/vm_ecid.txt and is never an option. The base is opened by hv_clone_open (verified, folder locked: a running base is refused) and only read. Output: one 'cow_tool COW-MAKE|COW-RESET'
   line and a final 'cow_tool RESULT: OK|FAILED' line; exit 0 only on success. See host/cow_make.h for the order of the steps and what a failure leaves behind. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <limits.h>
#include <dirent.h>
#include <ctype.h>
#include <sys/file.h>
#include <sys/stat.h>
#include "cow_make.h"

int hv_knob[8];   /* referenced by host/disk.c (test knobs); all zero here */

int main(int argc, char **argv) {
    const char *make = NULL, *base = NULL, *reset = NULL, *ecid_dir = NULL;
    for (int i = 1; i < argc; i++) {
        int more = i + 1 < argc;
        if (!strcmp(argv[i], "--make") && more) make = argv[++i];
        else if (!strcmp(argv[i], "--base") && more) base = argv[++i];
        else if (!strcmp(argv[i], "--reset") && more) reset = argv[++i];
        else if (!strcmp(argv[i], "--ecid-dir") && more) ecid_dir = argv[++i];
        else { fprintf(stderr, "cow_tool: unknown or incomplete argument '%s' (accepted: --make --base --reset --ecid-dir)\n", argv[i]); printf("cow_tool RESULT: FAILED, bad argument; nothing changed\n"); return 2; }
    }
    if ((make && reset) || (!make && !reset) || (make && !base) || (!make && base) || !ecid_dir) {
        fprintf(stderr, "cow_tool: --make NAME --base BASE | --reset NAME, with --ecid-dir\n");
        printf("cow_tool RESULT: FAILED, bad combination of arguments; nothing changed\n");
        return 2;
    }
    char why[300] = "";
    uint64_t ecid = hv_clone_read_ecid(ecid_dir);
    int r = hv_cowclone_make(ecid_dir, ecid, make ? make : reset, base, reset != NULL, why, sizeof why);
    printf("cow_tool COW-%s: %s %s%s%s\n", make ? "MAKE" : "RESET", r == 0 ? "OK" : "FAILED", make ? make : reset, r == 0 ? "" : ": ", r == 0 ? "" : why);
    printf("cow_tool RESULT: %s\n", r == 0 ? "OK, cow clone ready" : "FAILED, see COW line; nothing half-made is left");
    return r == 0 ? 0 : 1;
}
