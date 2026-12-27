#!/usr/bin/env bash
# Build the Arch Linux package zterminal-<pkgver>-1-x86_64.pkg.tar.zst from the
# current commit (git archive, so untracked and ignored files stay out).
# Run as a non-root user on Arch Linux with base-devel, cmake, ninja, qt6-base,
# qt6-serialport and libsodium installed:
#   packaging/arch/build-pkg.sh [output-dir]      (default: ./build-arch)
set -euo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
out=${1:-$root/build-arch}
mkdir -p "$out"
out=$(cd "$out" && pwd)

if [ "$(id -u)" -eq 0 ]; then
  echo "build-pkg.sh: makepkg must not run as root" >&2
  exit 1
fi

version=$(sed -nE 's/^project\(zterminal VERSION ([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' "$root/CMakeLists.txt" | head -n1)
[ -n "$version" ] || { echo "build-pkg.sh: no project(zterminal VERSION x.y.z) in CMakeLists.txt" >&2; exit 1; }
# Arch pkgver can't contain '-'; prereleases would spell it with '.'.
pkgver=${version//-/.}

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
git -C "$root" archive --format=tar.gz --prefix="zterminal-$pkgver/" -o "$work/zterminal-$pkgver.tar.gz" HEAD
sed "s/@PKGVER@/$pkgver/" "$root/packaging/arch/PKGBUILD.in" > "$work/PKGBUILD"

cd "$work"
makepkg --cleanbuild --clean --noconfirm
pkg="zterminal-$pkgver-1-x86_64.pkg.tar.zst"
test -f "$pkg"
cp "$pkg" "$out/"
echo "$out/$pkg"
