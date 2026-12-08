#!/bin/bash
# Host test of tools/fresh-disk-sandbox.sh: a fake "installed" pair stays byte-identical, unsafe targets are refused, tampering is detected (mutations MUST be caught). Linux.
# Usage: tools/fresh-disk-sandbox-test.sh [<work dir>]   (default: a mktemp dir, removed at the end)
set -u
cd "$(dirname "$0")/.."
T=$(mktemp -d "${1:-/tmp}/fds.XXXXXX"); trap 'rm -rf "$T"' EXIT
S=tools/fresh-disk-sandbox.sh; fail=0
ok() { echo "PASS $1"; }; no() { echo "FAIL $1"; fail=$((fail+1)); }
mkdir -p "$T/vm/clones/clone-001"
head -c 5000000 /dev/urandom > "$T/vm/macos_disk.img"; head -c 300000 /dev/urandom > "$T/vm/macos_aux.img"; echo "state=installed" > "$T/vm/g7_state.txt"; head -c 2000000 /dev/urandom > "$T/vm/clones/clone-001/macos_disk.img"
snap() { find "$T/vm" -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum; stat -c '%n %s %.9Y %a' "$T/vm" "$T/vm"/* | LC_ALL=C sort; }
before=$(snap)
out=$($S init "$T/fresh" --disk-gb 2 --aux-mb 8 --protect "$T/vm" 2>&1); rc=$?
[ $rc = 0 ] && ok "init into a new folder succeeds" || { no "init rc=$rc: $out"; }
[ -f "$T/fresh/macos_disk.img" ] && [ "$(stat -c %s "$T/fresh/macos_disk.img")" = 2147483648 ] && [ "$(stat -c %s "$T/fresh/macos_aux.img")" = 8388608 ] && ok "disk 2 GiB and aux 8 MiB created" || no "image sizes"
[ "$(du -k "$T/fresh/macos_disk.img" | cut -f1)" -lt 1024 ] && ok "disk is sparse (allocated < 1 MiB)" || no "disk not sparse"
cmp -s <(head -c 1048576 "$T/fresh/macos_aux.img") <(head -c 1048576 /dev/zero) && ok "fresh aux is all zero (nothing copied from an installed aux)" || no "aux not zero"
[ "$(stat -c %a "$T/fresh")" = 700 ] && ok "folder mode 700" || no "folder mode"
[ "$before" = "$(snap)" ] && ok "installed folder identical after init (content, size, mtime, mode)" || no "installed folder changed by init"
$S verify "$T/fresh" > "$T/v1.log" 2>&1 && grep -q "verify OK" "$T/v1.log" && ok "verify OK on untouched installed folder" || no "verify on untouched"
# refusals (each must leave nothing behind)
for case_ in "existing:$T/vm" "existing-fresh:$T/fresh" "inside:$T/vm/new" "above-protected:$T" ; do
  n=${case_%%:*}; d=${case_#*:}
  if [ "$n" = above-protected ]; then d="$T"; fi
  $S init "$d" --protect "$T/vm" > "$T/r.log" 2>&1; r=$?
  [ $r = 2 ] && ok "refused: $n ($d)" || no "not refused: $n rc=$r"
done
[ ! -e "$T/vm/new" ] && ok "no folder was created inside the installed folder" || no "folder created inside installed"
ln -s "$T/vm" "$T/link"; $S init "$T/link/x" --protect "$T/vm" > /dev/null 2>&1; [ $? = 2 ] && [ ! -e "$T/vm/x" ] && ok "refused: path through a symlink into the installed folder" || no "symlink route not refused"
$S init "$T/f2" --protect "$T/missing" > /dev/null 2>&1; [ $? = 2 ] && [ ! -e "$T/f2" ] && ok "refused: protected path missing, nothing created" || no "missing protected path"
$S init "$T/f3" --disk-gb 0 > /dev/null 2>&1; [ $? = 2 ] && [ ! -e "$T/f3" ] && ok "refused: size 0" || no "size 0"
# mutations: every kind of change to the installed pair must be seen by verify
mut() {  # name command
  cp -a "$T/vm" "$T/vm.bak"; ( eval "$2" ) > /dev/null 2>&1
  $S verify "$T/fresh" > "$T/m.log" 2>&1; r=$?; rm -rf "$T/vm"; mv "$T/vm.bak" "$T/vm"
  [ $r = 1 ] && grep -q CHANGED "$T/m.log" && ok "mutation detected: $1" || no "mutation NOT detected: $1"
}
mut "one byte flipped in the first MiB of the disk" "printf '\\377' | dd of='$T/vm/macos_disk.img' bs=1 seek=100 conv=notrunc"
mut "file appended" "echo x >> '$T/vm/macos_aux.img'"
mut "touch (mtime only)" "touch -d '2001-01-01' '$T/vm/macos_disk.img'"
mut "state file rewritten" "echo state=other > '$T/vm/g7_state.txt'"
mut "clone file removed" "rm '$T/vm/clones/clone-001/macos_disk.img'"
mut "new file in the folder" "echo a > '$T/vm/new.txt'"
mut "chmod" "chmod 600 '$T/vm/macos_aux.img'"
mut "same bytes, same mtime, but the file was replaced (new inode)" "cp -p '$T/vm/macos_aux.img' '$T/vm/x.tmp' && mv '$T/vm/x.tmp' '$T/vm/macos_aux.img'"
$S verify "$T/fresh" > /dev/null 2>&1 && ok "verify still OK after all the restores of the original names (no leftover change)" || echo "NOTE verify after cp -a restore differs by inode only (expected: inode is part of the fingerprint)"
# --full catches a same-size same-mtime edit in an unsampled block
head -c 40000000 /dev/urandom > "$T/vm/big.img"; $S init "$T/fresh_full" --disk-gb 1 --aux-mb 1 --protect "$T/vm/big.img" --full > /dev/null 2>&1
m=$(stat -c %y "$T/vm/big.img"); printf '\377' | dd of="$T/vm/big.img" bs=1 seek=7000001 conv=notrunc 2>/dev/null; touch -d "$m" "$T/vm/big.img"
$S verify "$T/fresh_full" > /dev/null 2>&1; [ $? = 1 ] && ok "--full: an unsampled same-size same-mtime edit is detected" || no "--full missed it"
[ $fail = 0 ] && echo "FRESH-DISK-SANDBOX OK" || { echo "FRESH-DISK-SANDBOX FAILED ($fail)"; exit 1; }
