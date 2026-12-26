#!/bin/bash
# libslirp + its dependencies as STATIC arm64 Android (bionic, API 30) libraries, for the guest-network variant of the clone runner (docs/research/g7-guest-network-design.md).
# Builds libffi, pcre2, glib (glib-2.0 only needed by libslirp; gobject/gio come along but are not linked), libslirp into <prefix>. CI-only: needs the NDK, network access to the source hosts.
# Every source is downloaded, hashed and printed. A hash given in <NAME>_SHA256 (environment) must match; a name without one prints "UNPINNED" with the hash it saw, so it can be pinned from the first run.
# Usage: NDK_ROOT=<ndk> tools/android-slirp-deps-build.sh <work dir> <prefix>
set -eu
SELF_DIR=$(cd "$(dirname "$0")" && pwd)   # before any cd: the patch file lives next to this script
W=$(realpath -m "${1:?work dir}"); P=$(realpath -m "${2:?prefix}"); : "${NDK_ROOT:?NDK_ROOT}"
TC="$NDK_ROOT/toolchains/llvm/prebuilt/linux-x86_64"; API=${API:-30}; TRIPLE=aarch64-linux-android
export CC="$TC/bin/${TRIPLE}${API}-clang" AR="$TC/bin/llvm-ar" RANLIB="$TC/bin/llvm-ranlib" STRIP="$TC/bin/llvm-strip" CFLAGS="-O2 -fPIC" 
mkdir -p "$W" "$P/lib/pkgconfig"; cd "$W"
export PKG_CONFIG_LIBDIR="$P/lib/pkgconfig" PKG_CONFIG_PATH=
# The SAME release as a .tar.bz2, second accepted hash of libslirp only: since 2026-12-26 15:09 UTC the server answers the .tar.gz address with the bz2 archive (CI run 51964979913, twice). The value is not taken from that download:
# it is the one Buildroot published for libslirp-v4.9.1.tar.bz2 (package/slirp, 2025-10, lists.buildroot.org/pipermail/buildroot/2025-October/788612.html). tar detects the compression itself.
SLIRP_SHA256_BZ2=3caff6e2de445f4995629d4929c55419f661b2b1d14f12481e155a71c1e8f811
LIBFFI_URL=https://github.com/libffi/libffi/releases/download/v3.4.6/libffi-3.4.6.tar.gz
LIBFFI_SHA256=${LIBFFI_SHA256:-b0dea9df23c863a7a50e825440f3ebffabd65df1497108e5d437747843895a4e}
PCRE2_URL=https://github.com/PCRE2Project/pcre2/releases/download/pcre2-10.42/pcre2-10.42.tar.gz
PCRE2_SHA256=${PCRE2_SHA256:-c33b418e3b936ee3153de2c61cc638e7e4fe3156022a5c77d0711bcbb9d64f1f}
GLIB_URL=https://download.gnome.org/sources/glib/2.80/glib-2.80.0.tar.xz
GLIB_SHA256=${GLIB_SHA256:-8228a92f92a412160b139ae68b6345bd28f24434a7b5af150ebe21ff587a561d}   # first seen in CI run 47592383131 (trust on first use; the upstream release hash was not reachable from the agent)
SLIRP_URL=https://gitlab.freedesktop.org/slirp/libslirp/-/archive/v4.9.1/libslirp-v4.9.1.tar.gz
SLIRP_SHA256=${SLIRP_SHA256:-3970542143b7c11e6a09a4d2b50f30a133473c41f15ed0bdcc3b7a1c450d9a5c}   # first seen in CI run 47593658199 (trust on first use); v4.9.1: host/net_slirp.c uses slirp_os_socket / slirp_pollfds_fill_socket (added in 4.9.0, absent in 4.8.0: CI error); pin from the first CI run
fetch() {  # name url expected-sha -> prints "src <name> <sha> <PINNED|UNPINNED>"
  local n=$1 u=$2 want=$3 f; f=$(basename "$u")
  curl -fsSL --retry 3 -o "$f" "$u"
  local got; got=$(sha256sum "$f" | cut -d' ' -f1)
  if [ -n "$want" ]; then [ "$got" = "$want" ] || { [ -n "${4:-}" ] && [ "$got" = "$4" ]; } || { echo "FAILED  $n sha256 $got != pinned $want"; exit 1; }; echo "src $n $got PINNED"
  else echo "src $n $got UNPINNED"; fi
  tar xf "$f"
}
fetch libffi "$LIBFFI_URL" "$LIBFFI_SHA256"; fetch pcre2 "$PCRE2_URL" "$PCRE2_SHA256"; fetch glib "$GLIB_URL" "$GLIB_SHA256"; fetch libslirp "$SLIRP_URL" "$SLIRP_SHA256" "$SLIRP_SHA256_BZ2"
# Henge patch on the EXTRACTED libslirp (the tarball pin above is unchanged): an incoming RST on a tuple with no socket is no longer answered with RST|ACK (docs/research/rst-mechanism-analysis.md). No fuzz; the build fails if it does not apply.
SLIRP_PATCH="$SELF_DIR/patches/libslirp-4.9.1-no-reset-for-reset.patch"
( cd libslirp-v4.9.1 && patch -p1 -F0 < "$SLIRP_PATCH" ) || { echo "FAILED  libslirp patch does not apply: $SLIRP_PATCH"; exit 1; }
grep -n -A1 'if (tiflags & TH_RST)' libslirp-v4.9.1/src/tcp_input.c | grep -B1 'goto drop;' | tail -2 | sed 's/^/patched line: /'
grep -q 'Henge patch; resets for non-RST segments' libslirp-v4.9.1/src/tcp_input.c || { echo "FAILED  libslirp patch marker missing"; exit 1; }

echo "== libffi"
( cd libffi-3.4.6 && ./configure --host=$TRIPLE --prefix="$P" --disable-shared --enable-static --disable-docs --disable-multi-os-directory > ../libffi.log 2>&1 && make -j4 >> ../libffi.log 2>&1 && make install >> ../libffi.log 2>&1 ) || { tail -30 libffi.log; exit 1; }
echo "== pcre2"
( cd pcre2-10.42 && ./configure --host=$TRIPLE --prefix="$P" --disable-shared --enable-static --disable-pcre2-16 --disable-pcre2-32 --disable-jit --disable-pcre2grep-libz --disable-pcre2grep-libbz2 > ../pcre2.log 2>&1 && make -j4 >> ../pcre2.log 2>&1 && make install >> ../pcre2.log 2>&1 ) || { tail -30 pcre2.log; exit 1; }

cat > cross.ini <<INI
[binaries]
c = '$CC'
ar = '$AR'
strip = '$STRIP'
pkg-config = 'pkg-config'
[built-in options]
c_args = ['-fPIC', '-O2']
[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'armv8-a'
endian = 'little'
[properties]
needs_exe_wrapper = true
INI
echo "== glib"
# glib needs a libintl on bionic even with nls disabled: its own proxy-libintl wrap (downloaded by meson; libffi and pcre2 come from pkg-config first, so their wraps are not used)
meson setup glib-b glib-2.80.0 --cross-file cross.ini --prefix "$P" --libdir lib --default-library static --wrap-mode default \
  -Dtests=false -Dnls=disabled -Dlibmount=disabled -Dselinux=disabled -Dxattr=false -Dintrospection=disabled -Dglib_debug=disabled -Dlibelf=disabled -Dsysprof=disabled \
  -Dman-pages=disabled -Ddocumentation=false -Ddtrace=false -Dsystemtap=false > glib-setup.log 2>&1 || { tail -40 glib-setup.log; exit 1; }
ninja -C glib-b > glib-build.log 2>&1 || { grep -E "error|FAILED" glib-build.log | head -20; exit 1; }
ninja -C glib-b install > glib-install.log 2>&1 || { tail -20 glib-install.log; exit 1; }
echo "== libslirp"
meson setup slirp-b libslirp-v4.9.1 --cross-file cross.ini --prefix "$P" --libdir lib --default-library static --wrap-mode nodownload > slirp-setup.log 2>&1 || { tail -40 slirp-setup.log; exit 1; }
ninja -C slirp-b > slirp-build.log 2>&1 || { grep -E "error|FAILED" slirp-build.log | head -20; exit 1; }
ninja -C slirp-b install > slirp-install.log 2>&1 || { tail -20 slirp-install.log; exit 1; }
echo "== result"
ls -l "$P/lib"/*.a; ls "$P/include/slirp" 2>/dev/null | head
"$TC/bin/llvm-readelf" -h "$P/lib/libslirp.a" 2>/dev/null | grep -E "Machine|Class" | sort -u | head -3 || true
echo "OK libslirp + glib + pcre2 + libffi in $P"
