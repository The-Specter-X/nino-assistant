#!/bin/sh
set -eu
version=$(cat VERSION)
(cd dist && sha256sum -c SHA256SUMS)
deb="dist/nino-assistant_${version}_amd64.deb"
image="dist/Nino-$version-x86_64.AppImage"
test "$(dpkg-deb -f "$deb" Version)" = "$version"
root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
dpkg-deb -x "$deb" "$root"
test "$("$root/usr/bin/nino-assistant" --version)" = "Nino $version"
test "$(APPIMAGE_EXTRACT_AND_RUN=1 "$image" --version)" = "Nino $version"
"$root/usr/bin/nino-assistant" --ask "memory usage"
APPIMAGE_EXTRACT_AND_RUN=1 "$image" --ask "What time is it?"
