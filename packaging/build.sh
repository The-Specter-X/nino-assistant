#!/bin/sh
set -eu
test "$(uname -m)" = x86_64
version=$(cat VERSION)
dir=build/package
appdir=build/AppDir
runtime=build/cache/runtime-x86_64
digest=617aa77314d57c8b8e4fae9c3f0b35af7b30d5529cb69e98f64f92510ed98a46
if [ ! -f "$runtime" ] || ! echo "$digest  $runtime" | sha256sum --check --status; then
    curl -fsSL --retry 6 --retry-delay 2 --proto '=https' --proto-redir '=https' \
        https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-x86_64 -o "$runtime"
    echo "$digest  $runtime" | sha256sum --check
fi
rm -rf "$dir" "$appdir"
mkdir -p "$dir/usr/bin" "$dir/usr/lib/nino-assistant" "$dir/usr/share/doc/nino-assistant" dist
install -m 755 build/nino-assistant "$dir/usr/lib/nino-assistant/"
strip --strip-unneeded "$dir/usr/lib/nino-assistant/nino-assistant"
cp -a build/lib "$dir/usr/lib/nino-assistant/"
ln -s ../lib/nino-assistant/nino-assistant "$dir/usr/bin/nino-assistant"
install -Dm644 packaging/nino-assistant.desktop "$dir/usr/share/applications/nino-assistant.desktop"
install -Dm644 packaging/nino-assistant.svg "$dir/usr/share/icons/hicolor/scalable/apps/nino-assistant.svg"
cp README.md THIRD_PARTY.md build/llama-LICENSE packaging/licenses/*-LICENSE "$dir/usr/share/doc/nino-assistant/"
cp THIRD_PARTY.md "$dir/usr/share/doc/nino-assistant/copyright"
cp -a "$dir" "$appdir"
mkdir "$dir/DEBIAN"
cat > "$dir/DEBIAN/control" <<CONTROL
Package: nino-assistant
Version: $version
Section: utils
Priority: optional
Architecture: amd64
Maintainer: The-Specter-X <325162374+The-Specter-X@users.noreply.github.com>
Homepage: https://github.com/The-Specter-X/nino-assistant
Installed-Size: $(du -sk "$dir/usr" | cut -f1)
Depends: libc6 (>= 2.38), libstdc++6 (>= 12), libgcc-s1, libgomp1, libgtk-3-0t64 | libgtk-3-0, libglib2.0-0t64 | libglib2.0-0, libcairo2, libcurl4t64 | libcurl4, libpulse0, libvulkan1, ca-certificates, tar, bzip2, pulseaudio-utils, coreutils
Recommends: brightnessctl
Suggests: ddcutil
Description: Local English voice assistant for Linux
 Use Whisper and Kokoro on CPU, and LFM2.5 on a discrete Vulkan GPU.
 Download models in the desktop app on first use.
CONTROL
deb="dist/nino-assistant_${version}_amd64.deb"
dpkg-deb --root-owner-group -Zxz -z4 --build "$dir" "$deb"
install -m755 packaging/AppRun "$appdir/AppRun"
cp packaging/nino-assistant.desktop packaging/nino-assistant.svg "$appdir/"
ln -s nino-assistant.svg "$appdir/.DirIcon"
image="dist/Nino-$version-x86_64.AppImage"
mksquashfs "$appdir" build/nino.squashfs -noappend -all-root -no-xattrs -no-progress -comp zstd -Xcompression-level 16 -b 1M -processors 2
cat "$runtime" build/nino.squashfs > "$image"
chmod +x "$image"
(cd dist && sha256sum "$(basename "$deb")" "$(basename "$image")" > SHA256SUMS)
