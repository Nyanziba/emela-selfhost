#!/bin/sh
# 1-line installer for emelac. Run it again to put the newest version in the place of the old one.
#
# Usage:
#   curl -fsSL https://raw.githubusercontent.com/Nyanziba/emelac/main/install.sh | sh
#
# With the newest build of the branch `develop`, which every merge makes, instead of the newest release:
#   curl -fsSL https://raw.githubusercontent.com/Nyanziba/emelac/main/install.sh | EMELAC_CHANNEL=nightly sh
#
# Environment overrides:
#   EMELAC_CHANNEL  stable (default) or nightly
#   EMELAC_VERSION  Release tag (e.g. v0.2.0), whatever the channel is
#   EMELAC_PREFIX   Install prefix (default: $HOME/.local)
#   EMELAC_TARGET   Target override: macos-arm64, linux-arm64, linux-x86_64, js

{ # `sh` reads up to the brace at the end before it starts, so half of a download does nothing.

set -eu

REPO="Nyanziba/emelac"
VERSION="${EMELAC_VERSION:-}"
PREFIX="${EMELAC_PREFIX:-$HOME/.local}"

if [ -z "$VERSION" ]; then
  case "${EMELAC_CHANNEL:-stable}" in
    stable) VERSION="latest" ;;
    nightly) VERSION="nightly" ;;
    *)
      echo "error: there is no EMELAC_CHANNEL '${EMELAC_CHANNEL}', only stable and nightly" >&2
      exit 1
      ;;
  esac
fi

need_cmd() {
  if ! command -v "$1" >/dev/null 2>&1; then
    echo "error: required command '$1' not found" >&2
    exit 1
  fi
}

need_cmd curl
need_cmd tar

detect_target() {
  if [ -n "${EMELAC_TARGET:-}" ]; then
    echo "$EMELAC_TARGET"
    return
  fi
  os=$(uname -s)
  arch=$(uname -m)
  case "$os/$arch" in
    Darwin/arm64)
      echo "macos-arm64"
      ;;
    Linux/aarch64|Linux/arm64)
      echo "linux-arm64"
      ;;
    Linux/x86_64|Linux/amd64)
      echo "linux-x86_64"
      ;;
    *)
      if command -v node >/dev/null 2>&1; then
        echo "js"
      else
        echo "error: unsupported platform $os/$arch (install Node.js to use the portable 'js' target)" >&2
        exit 1
      fi
      ;;
  esac
}

sha256_file() {
  if command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$1" | awk '{print $1}'
  elif command -v shasum >/dev/null 2>&1; then
    shasum -a 256 "$1" | awk '{print $1}'
  else
    echo "error: neither sha256sum nor shasum found to verify download" >&2
    exit 1
  fi
}

download() {
  if ! curl -fsSL "${BASE_URL}/$1" -o "${TMP_DIR}/$1"; then
    echo "error: could not download ${BASE_URL}/$1" >&2
    hint
    exit 1
  fi
}

# For some seconds after a merge there is no nightly, or only a part of what was downloaded is the new one.
hint() {
  if [ "$VERSION" = "nightly" ]; then
    echo "  A new nightly may be taking the place of the old one: try again in a minute." >&2
  fi
}

# What the library in the folder $1 tells about its version. Older releases tell nothing.
version_of() {
  if [ -f "$1/VERSION" ]; then
    sed -n 's/^version=//p' "$1/VERSION"
  fi
}

TARGET=$(detect_target)
ARCHIVE="emelac-${TARGET}.tar.gz"

if [ "$VERSION" = "latest" ]; then
  BASE_URL="https://github.com/${REPO}/releases/latest/download"
else
  BASE_URL="https://github.com/${REPO}/releases/download/${VERSION}"
fi

# The new files are next to the old ones before those go, so a full disk leaves the old version as it is.
NEW_BIN="${PREFIX}/bin/.emelac-new-$$"
NEW_LIB="${PREFIX}/lib/.emelac-new-$$"
TMP_DIR=$(mktemp -d 2>/dev/null || mktemp -d -t emelac)
trap 'rm -rf "$TMP_DIR" "$NEW_BIN" "$NEW_LIB"' EXIT
trap 'exit 1' HUP INT TERM

echo "Installing emelac (${TARGET}, ${VERSION}) into ${PREFIX}..."
download "$ARCHIVE"
download SHA256SUMS.txt

EXPECTED=$(awk -v f="$ARCHIVE" '$2 == f || $2 == ("*" f) {print $1; exit}' "${TMP_DIR}/SHA256SUMS.txt")
if [ -z "$EXPECTED" ]; then
  echo "error: ${ARCHIVE} not listed in SHA256SUMS.txt" >&2
  exit 1
fi

ACTUAL=$(sha256_file "${TMP_DIR}/${ARCHIVE}")
if [ "$ACTUAL" != "$EXPECTED" ]; then
  echo "error: SHA-256 mismatch for ${ARCHIVE}" >&2
  echo "  expected: ${EXPECTED}" >&2
  echo "  actual:   ${ACTUAL}" >&2
  hint
  exit 1
fi
echo "Verified SHA-256: ${ACTUAL}"

tar -xzf "${TMP_DIR}/${ARCHIVE}" -C "${TMP_DIR}"
mkdir -p "${PREFIX}/bin" "${PREFIX}/lib"
cp "${TMP_DIR}/bin/emelac" "$NEW_BIN"
chmod 755 "$NEW_BIN"
cp -R "${TMP_DIR}/lib/emelac" "$NEW_LIB"

IS_FIRST=yes
if [ -e "${PREFIX}/bin/emelac" ]; then IS_FIRST=""; fi
OLD=$(version_of "${PREFIX}/lib/emelac")
NEW=$(version_of "$NEW_LIB")
NEW="${NEW:-$VERSION}"

rm -rf "${PREFIX}/lib/emelac"
mv "$NEW_LIB" "${PREFIX}/lib/emelac"
mv -f "$NEW_BIN" "${PREFIX}/bin/emelac"

echo ""
if [ "$OLD" = "$NEW" ]; then
  echo "Installed emelac ${NEW} again:"
else
  echo "Installed emelac ${NEW}${OLD:+ in the place of ${OLD}}:"
fi
echo "  binary: ${PREFIX}/bin/emelac"
echo "  stdlib: ${PREFIX}/lib/emelac"

case ":${PATH}:" in
  *":${PREFIX}/bin:"*) ;;
  *)
    echo ""
    echo "Add ${PREFIX}/bin to your PATH:"
    echo "  export PATH=\"${PREFIX}/bin:\$PATH\""
    ;;
esac

if [ -n "$IS_FIRST" ]; then
  echo ""
  echo "Quick start:"
  echo "  ${PREFIX}/bin/emelac build hello.emel -o hello && ./hello"
  echo "  ${PREFIX}/bin/emelac build hello.emel --target js -o hello.mjs && node hello.mjs"
  echo "  ${PREFIX}/bin/emelac build hello.emel --target wasm -o hello.wasm && wasmtime hello.wasm"
fi

}
