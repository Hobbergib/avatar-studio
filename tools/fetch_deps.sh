#!/usr/bin/env bash
# Fetches third-party sources at pinned versions into third_party/ and the
# OpenOrbis toolchain into toolchain/. Safe to run again.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p third_party

clone() { # name url ref
  [ -d "third_party/$1" ] && return 0
  git init -q "third_party/$1"
  git -C "third_party/$1" fetch -q --depth 1 "$2" "$3"
  git -C "third_party/$1" -c advice.detachedHead=false checkout -q FETCH_HEAD
}
clone stb           https://github.com/nothings/stb                    31c1ad37456438565541f4919958214b6e762fb4
clone libjpeg-turbo https://github.com/libjpeg-turbo/libjpeg-turbo     refs/tags/2.1.5.1
clone libwebp       https://github.com/webmproject/libwebp             refs/tags/v1.5.0
clone libjbc        https://github.com/bucanero/ps4-libjbc             835fe016ff0ae5dd89b9249f39cc0fe093fd07dd

if [ "${1:-}" != "--no-toolchain" ] && [ ! -d toolchain ]; then
  tmp="$(mktemp -d)"
  curl -fsSL -o "$tmp/tc.tgz" \
    https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/releases/download/v0.5.4/toolchain-llvm-18.tar.gz
  tar xzf "$tmp/tc.tgz" -C "$tmp"
  mv "$tmp/OpenOrbis/PS4Toolchain" toolchain
  rm -rf "$tmp"
fi
