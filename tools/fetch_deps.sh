#!/usr/bin/env bash
# Fetches third-party sources at pinned versions into third_party/ and the
# OpenOrbis toolchain into toolchain/. Safe to run again.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p third_party

clone() { # name url ref
  [ -d "third_party/$1" ] && return 0
  local part="third_party/$1.part"  # gets its real name once it is complete
  rm -rf "$part"
  git init -q "$part"
  git -C "$part" fetch -q --depth 1 "$2" "$3"
  git -C "$part" -c advice.detachedHead=false checkout -q FETCH_HEAD
  mv "$part" "third_party/$1"
}
clone stb           https://github.com/nothings/stb                    31c1ad37456438565541f4919958214b6e762fb4
clone libjpeg-turbo https://github.com/libjpeg-turbo/libjpeg-turbo     refs/tags/2.1.5.1
clone libwebp       https://github.com/webmproject/libwebp             refs/tags/v1.5.0
clone libjbc        https://github.com/bucanero/ps4-libjbc             835fe016ff0ae5dd89b9249f39cc0fe093fd07dd

# Secure connections.
if [ ! -d third_party/mbedtls ]; then
  tmp="$(mktemp -d)"
  curl -fsSL -o "$tmp/mbedtls.tar.bz2" \
    https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.8/mbedtls-3.6.8.tar.bz2
  echo "bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b  $tmp/mbedtls.tar.bz2" | sha256sum -c --quiet
  tar xjf "$tmp/mbedtls.tar.bz2" -C "$tmp"
  mv "$tmp/mbedtls-3.6.8" third_party/mbedtls
  rm -rf "$tmp"
fi

# Three small files every PS4 app carries. The ones in the 0.5.4 toolchain list
# a block of memory twice; these older ones, from the same project, are what
# Apollo Save Tool ships and runs with on real consoles.
if [ ! -d third_party/modules ]; then
  tmp="$(mktemp -d)"
  from=https://raw.githubusercontent.com/OpenOrbis/OpenOrbis-PS4-Toolchain/b6c1869489a42bdcea7f6607308a9e1368532814/samples/piglet
  curl -fsSL -o "$tmp/libc.prx" "$from/sce_module/libc.prx"
  curl -fsSL -o "$tmp/libSceFios2.prx" "$from/sce_module/libSceFios2.prx"
  curl -fsSL -o "$tmp/right.sprx" "$from/sce_sys/about/right.sprx"
  (cd "$tmp" && sha256sum -c --quiet) <<'EOF'
8ac205d14351edb241238b372b2f1c3350a6385a271483d4867fe9a33bc6e4d3  libc.prx
905cf6b7c699eccb6b95291fc4dcaf5ce2d2605f450f36496d9b973777afa745  libSceFios2.prx
1d7b1298bf219ad62a3452fd8ab7fe35fccf674431a24783336a6cb37f45dfed  right.sprx
EOF
  chmod 755 "$tmp"
  mv "$tmp" third_party/modules
fi

if [ "${1:-}" != "--no-toolchain" ] && [ ! -d toolchain ]; then
  tmp="$(mktemp -d)"
  curl -fsSL -o "$tmp/tc.tgz" \
    https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/releases/download/v0.5.4/toolchain-llvm-18.tar.gz
  echo "3c7cd5bb593ca74fa1c13fd59f3938dc0fc07985167f7275063019e63abe4526  $tmp/tc.tgz" | sha256sum -c --quiet
  tar xzf "$tmp/tc.tgz" -C "$tmp"
  mv "$tmp/OpenOrbis/PS4Toolchain" toolchain
  rm -rf "$tmp"
fi

# The package tool needs OpenSSL 1.1, which newer systems no longer include.
# This copy is used only by that tool.
if [ "${1:-}" != "--no-toolchain" ] && [ "$(uname -s)" = Linux ] && [ ! -d third_party/openssl11 ]; then
  tmp="$(mktemp -d)"
  curl -fsSL -o "$tmp/ssl.deb" \
    https://archive.ubuntu.com/ubuntu/pool/main/o/openssl/libssl1.1_1.1.1f-1ubuntu2.24_amd64.deb
  echo "7cf39d70a639017d1dd7c8d36daa2258063608688e449fddf40ffdd46f992a78  $tmp/ssl.deb" | sha256sum -c --quiet
  dpkg-deb -x "$tmp/ssl.deb" "$tmp/x"
  mkdir -p third_party/openssl11
  cp "$tmp"/x/usr/lib/x86_64-linux-gnu/lib{ssl,crypto}.so.1.1 third_party/openssl11/
  rm -rf "$tmp"
fi
