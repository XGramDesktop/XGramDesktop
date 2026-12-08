#!/usr/bin/env bash
set -euo pipefail

builder=xgram-builder
work=/var/tmp/xgram-arch-build
cache=/workspace/.arch-ccache
result=/workspace/dist
mkdir -p "$work" "$cache" "$result"

# These installs take place inside the disposable Arch container.
pacman -Syu --noconfirm --needed git
useradd -m "$builder"
install -m 644 /workspace/packaging/arch/PKGBUILD "$work/PKGBUILD"
chown -R "$builder:$builder" "$work" "$cache"
cd "$work"
mapfile -t build_dependencies < <(
    runuser -u "$builder" -- makepkg --printsrcinfo |
        awk '/^[[:space:]]*(depends|makedepends) = / { print $3 }' |
        sort -u
)
test "${#build_dependencies[@]}" -gt 30
pacman -S --noconfirm --needed "${build_dependencies[@]}" \
    desktop-file-utils dbus file mesa xorg-server-xvfb xorg-xauth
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
