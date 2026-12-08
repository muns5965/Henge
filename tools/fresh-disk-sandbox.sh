#!/bin/bash
# A FRESH disk for an install test that can never touch an installed disk. Host tool (bash + coreutils); it creates files only inside a NEW folder and only READS (stat, dd, sha256sum) the paths
# it is told to protect, which are fingerprinted before and after so "the existing install stayed unchanged" is a checked statement and not a hope.
#   tools/fresh-disk-sandbox.sh init   <new folder> [--disk-gb N] [--aux-mb N] [--protect PATH]...
#   tools/fresh-disk-sandbox.sh verify <folder created by init>
# init : refuses (exit 2, nothing created) when the folder exists, any part of its path is a symlink, it is equal to / inside / above a protected path, or a protected path is missing.
#        Creates <folder>/macos_disk.img (sparse, default 8 GiB for a host run; the product's value is 128 GiB, host/disk_policy.h), <folder>/macos_aux.img (sparse, default 64 MiB; a fresh
#        AUX is all zero: iBoot/the installer writes the NVRAM and boot data itself), <folder>/protected.manifest and <folder>/FRESH_DISK_SANDBOX (marker). Files are made with noclobber.
# verify: re-fingerprints every protected path and compares with the manifest; exit 0 only if every one is identical (size, mtime in ns, inode, mode, sampled content hash; or a full hash
#        when init was given --full). A missing or changed path is exit 1 and is named.
# Fingerprint: size, mtime_ns, inode, mode + sha256 over 18 one-MiB samples (first, last, 16 evenly spaced). A change that keeps size AND mtime AND the sampled blocks is not detected: use --full for that.
# A directory is fingerprinted as the sorted list of its regular files, each fingerprinted that way (symlinks inside it are recorded as links, never followed).
set -u
die() { echo "fresh-disk-sandbox: $*" >&2; exit 2; }
fp_file() {  # one regular file -> one line
  local f=$1 sz mt ino mode h
  read -r sz mt ino mode < <(stat -c '%s %.9Y %i %a' -- "$f") || return 1
  h=$(sample_hash "$f" "$sz") || return 1
  echo "F $f size=$sz mtime=$mt ino=$ino mode=$mode sha=$h"
}
FULL=0
sample_hash() {
  local f=$1 sz=$2
  if [ "$FULL" = 1 ]; then sha256sum -- "$f" | cut -d' ' -f1; return; fi
  local blocks=$(( (sz + 1048575) / 1048576 )) i k
  { for k in 0 $(seq 1 16); do
      i=$(( blocks > 1 ? (k * (blocks - 1)) / 16 : 0 ))
      dd if="$f" bs=1048576 skip=$i count=1 2>/dev/null
    done; } | sha256sum | cut -d' ' -f1
}
fp_path() {  # file or directory
  local p=$1
  if [ -L "$p" ]; then echo "L $p -> $(readlink -- "$p")"
  elif [ -f "$p" ]; then fp_file "$p"
  elif [ -d "$p" ]; then
    find "$p" -mindepth 0 \( -type f -o -type l -o -type d \) -print0 | LC_ALL=C sort -z | while IFS= read -r -d '' x; do
      if [ -L "$x" ]; then echo "L $x -> $(readlink -- "$x")"; elif [ -d "$x" ]; then echo "D $x"; else fp_file "$x"; fi
    done
  else echo "MISSING $p"; return 1; fi
}
canon() { realpath -m -- "$1"; }
has_symlink() {  # any existing component of the path is a symlink
  local p=$1 acc=""
  IFS=/ read -ra parts <<< "$p"
  for c in "${parts[@]}"; do [ -z "$c" ] && continue; acc="$acc/$c"; [ -L "$acc" ] && return 0; done
  return 1
}
cmd=${1:-}; shift || true
case $cmd in
init)
  dir=${1:-}; [ -n "$dir" ] || die "usage: init <new folder> [--disk-gb N] [--aux-mb N] [--protect PATH]... [--full]"; shift
  gb=8; amb=64; prot=()
  while [ $# -gt 0 ]; do case $1 in
    --disk-gb) gb=${2:?}; shift 2;; --aux-mb) amb=${2:?}; shift 2;; --protect) prot+=("${2:?}"); shift 2;; --full) FULL=1; shift;; *) die "unknown option $1";; esac; done
  [[ $gb =~ ^[0-9]+$ && $amb =~ ^[0-9]+$ && $gb -ge 1 && $amb -ge 1 ]] || die "sizes must be positive integers"
  abs=$(canon "$dir")
  [ ! -e "$dir" ] && [ ! -L "$dir" ] || die "folder exists: $dir (a fresh disk goes in a NEW folder; nothing was changed)"
  has_symlink "$abs" && die "a component of the path is a symlink: $abs"
  [ "$abs" != "$(canon "$dir")" ] || true
  cprot=()
  for p in ${prot[@]+"${prot[@]}"}; do
    [ -e "$p" ] || [ -L "$p" ] || die "protected path does not exist: $p"
    c=$(canon "$p"); cprot+=("$c")
    case "$abs/" in "$c"/*) die "the new folder is inside a protected path ($c)";; esac
    case "$c/" in "$abs"/*) die "the new folder contains a protected path ($c)";; esac
  done
  parent=$(dirname "$abs"); [ -d "$parent" ] || die "parent folder missing: $parent"
  mkdir -m 700 -- "$abs" || die "cannot create $abs"
  ( set -C
    truncate -s "${gb}G" "$abs/macos_disk.img" && truncate -s "${amb}M" "$abs/macos_aux.img" && echo "fresh disk sandbox: no installed disk is referenced by this folder" > "$abs/FRESH_DISK_SANDBOX"
  ) || { rm -rf -- "$abs"; die "could not create the images (folder removed)"; }
  { echo "# protected.manifest v1 full=$FULL"; for c in ${cprot[@]+"${cprot[@]}"}; do echo "P $c"; fp_path "$c" || { rm -rf -- "$abs"; die "cannot fingerprint $c (folder removed)"; }; done; } > "$abs/protected.manifest"
  echo "fresh-disk-sandbox: created $abs (disk ${gb} GiB sparse, aux ${amb} MiB sparse, ${#cprot[@]} protected path(s) fingerprinted)"
  echo "fresh-disk-sandbox: RESULT OK";;
verify)
  dir=${1:-}; [ -f "$dir/protected.manifest" ] || die "no protected.manifest in $dir"
  head -1 "$dir/protected.manifest" | grep -q 'full=1' && FULL=1
  bad=0; cur=""; n=0
  mapfile -t paths < <(grep '^P ' "$dir/protected.manifest" | cut -c3-)
  for c in ${paths[@]+"${paths[@]}"}; do
    n=$((n+1))
    now=$(fp_path "$c" 2>/dev/null; true)
    want=$(awk -v p="$c" '/^P /{on=($0=="P " p); next} on' "$dir/protected.manifest")
    if [ "$now" = "$want" ]; then echo "UNCHANGED $c"; else bad=$((bad+1)); echo "CHANGED   $c"; diff <(echo "$want") <(echo "$now") | head -6 | sed 's/^/    /'; fi
  done
  [ $n = 0 ] && echo "fresh-disk-sandbox: no protected path was recorded (nothing proven)"
  if [ $bad = 0 ]; then echo "fresh-disk-sandbox: verify OK ($n protected path(s) identical to the manifest)"; exit 0; else echo "fresh-disk-sandbox: verify FAILED ($bad changed)"; exit 1; fi;;
*) die "usage: $0 init|verify ...";;
esac
