#!/usr/bin/env bash
set -euo pipefail

builder=xgram-builder
work=/var/tmp/xgram-arch-build
cache=/workspace/.arch-ccache
result=/workspace/dist
mkdir -p "$work" "$cache" "$result"

# These installs take place inside the disposable Arch container.
pacman -Syu --noconfirm --needed curl git
useradd -m "$builder"
install -m 644 /workspace/packaging/arch/PKGBUILD "$work/PKGBUILD"
chown -R "$builder:$builder" "$work" "$cache"
cd "$work"
mapfile -t build_dependencies < <(
    runuser -u "$builder" -- makepkg --printsrcinfo |
        awk '/^[[:space:]]*(depends|makedepends) = / && $3 !~ /^libtg_owt=/ { print $3 }' |
        sort -u
)
test "${#build_dependencies[@]}" -gt 30
pacman -S --noconfirm --needed "${build_dependencies[@]}" \
    desktop-file-utils dbus file mesa xorg-server-xvfb xorg-xauth

# XGram 7.2.9 uses the WebRTC API shipped in this signed Arch package.
webrtc=libtg_owt-0.git35.19d51d3-6-x86_64.pkg.tar.zst
archive=https://archive.archlinux.org/packages/l/libtg_owt
curl -fsSL --retry 3 "$archive/$webrtc" -o "$webrtc"
curl -fsSL --retry 3 "$archive/$webrtc.sig" -o "$webrtc.sig"
echo "c3abe1be89f502f562d4c321c1b554bc590e7a600903d7762c30d8ec3c048f12  $webrtc" | sha256sum --check
pacman-key --verify "$webrtc.sig" "$webrtc"
pacman -U --noconfirm "$webrtc"
test -r /usr/include/tg_owt/system_wrappers/include/field_trial.h

runuser -u "$builder" -- env \
    CMAKE_BUILD_PARALLEL_LEVEL="${XGRAM_JOBS:-4}" \
    CCACHE_DIR="$cache" CCACHE_MAXSIZE=2G \
    CCACHE_BASEDIR="$work" \
    makepkg --noconfirm --clean

package="$work/xgram-desktop-7.2.9-1-x86_64.pkg.tar.zst"
test -s "$package"
pacman -Qip "$package"
pacman -U --noconfirm "$package"
bin=/usr/bin/XGram
file "$bin" | grep -E 'ELF 64-bit .*x86-64'
ldd "$bin" | tee /tmp/xgram-ldd.log
if grep -q 'not found' /tmp/xgram-ldd.log; then
    echo 'XGram has unresolved shared libraries.' >&2
    exit 1
fi
desktop-file-validate /usr/share/applications/com.xgramdesktop.XGramDesktop.desktop

profile="$(mktemp -d)"
mkdir -p "$profile/runtime"
chmod 700 "$profile/runtime"
chown -R "$builder:$builder" "$profile"
set +e
runuser -u "$builder" -- env XDG_RUNTIME_DIR="$profile/runtime" \
    QT_QPA_PLATFORM=xcb LIBGL_ALWAYS_SOFTWARE=1 \
    timeout -k 5s 18s xvfb-run -a dbus-run-session -- \
    "$bin" -many -workdir "$profile" > /tmp/xgram-startup.log 2>&1
status=$?
set -e
if [[ "$status" != 124 ]] || ! grep -Eq 'Qt version|Logs started' "$profile/log.txt"; then
    cat /tmp/xgram-startup.log
    if [[ -f "$profile/log.txt" ]]; then tail -n 40 "$profile/log.txt"; fi
    echo "XGram startup verification failed (exit $status)." >&2
    exit 1
fi
echo 'Native XGram startup passed on an isolated Arch Linux profile.'
install -m 644 "$package" "$result/$(basename "$package")"
sha256sum "$result/$(basename "$package")"
