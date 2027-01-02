#!/bin/sh
# 1-line installer for emelac. Run it again to put the newest version in the place of the old one.
#
# Usage:
#   curl -fsSL https://raw.githubusercontent.com/emela-lang/emelac/main/install.sh | sh
#
# With the newest build of the branch `develop`, which every merge makes, instead of the newest release:
#   curl -fsSL https://raw.githubusercontent.com/emela-lang/emelac/main/install.sh | EMELAC_CHANNEL=nightly sh
#
# Environment overrides:
#   EMELAC_CHANNEL  stable (default) or nightly
#   EMELAC_VERSION  Release tag (e.g. v0.2.0), whatever the channel is
#   EMELAC_PREFIX   Install prefix (default: $HOME/.local)
#   EMELAC_TARGET   Target override: macos-arm64, linux-arm64, linux-x86_64, js

{ # `sh` reads up to the brace at the end before it starts, so half of a download does nothing.

set -eu

REPO="emela-lang/emelac"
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
  # For a minute or two, GitHub repeats its answer to everybody who asks for the same address, even that there
  # is no such file. The name of the temporary folder is random, and makes it another address each time.
  # The exit code of curl does not tell a missing file from a bad network: both can be 56.
  if ! answer=$(curl -fsSL "${BASE_URL}/$1?${TMP_DIR##*/}" -o "${TMP_DIR}/$1" -w '%{http_code}'); then
    echo "error: could not download ${BASE_URL}/$1" >&2
    if [ "$answer" = 404 ]; then hint; fi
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

BIN="${PREFIX}/bin/emelac"
LIB="${PREFIX}/lib/emelac"
# What is not an emelac stays. The library of every version has the file prelude.emel, and `rmdir` takes only
# an empty folder.
if [ -d "$BIN" ]; then
  echo "error: ${BIN} is a folder" >&2
  exit 1
fi
if [ -e "$LIB" ] && [ ! -f "${LIB}/prelude.emel" ] && ! rmdir "$LIB" 2>/dev/null; then
  echo "error: ${LIB} is not the library of an emelac. Move it to another place first" >&2
  exit 1
fi

TMP_DIR="" STAGE_BIN="" STAGE_LIB="" LOCK=""
cleanup() {
  unstoppable
  if [ -n "$LOCK" ]; then rmdir "$LOCK" || true; fi
  LOCK=""
  rm -rf ${TMP_DIR:+"$TMP_DIR"} ${STAGE_BIN:+"$STAGE_BIN"} ${STAGE_LIB:+"$STAGE_LIB"} || true
}

# A signal ends the installation, but not at the moments when that would leave something behind.
stoppable() {
  trap 'cleanup; exit 1' HUP INT QUIT PIPE TERM
}
unstoppable() {
  trap '' HUP INT QUIT PIPE TERM
}

trap cleanup EXIT
unstoppable
TMP_DIR=$(mktemp -d 2>/dev/null || mktemp -d -t emelac)
stoppable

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

NEW=$(version_of "${TMP_DIR}/lib/emelac")
if [ -z "$NEW" ] && [ "$VERSION" != "latest" ]; then NEW="$VERSION"; fi

# The new files are next to the old ones before those go, so a full disk leaves the old version as it is.
mkdir -p "${PREFIX}/bin" "${PREFIX}/lib"
unstoppable
STAGE_BIN=$(mktemp "${PREFIX}/bin/.emelac.XXXXXX")
STAGE_LIB=$(mktemp -d "${PREFIX}/lib/.emelac.XXXXXX")
stoppable
cp "${TMP_DIR}/bin/emelac" "$STAGE_BIN"
chmod 755 "$STAGE_BIN"
cp -R "${TMP_DIR}/lib/emelac" "${STAGE_LIB}/new"

has_old() {
  [ -e "${STAGE_LIB}/old" ] || [ -L "${STAGE_LIB}/old" ]
}

# The program moves last. If one of them cannot move, those that did go back.
replace() {
  if [ -e "$LIB" ] || [ -L "$LIB" ]; then
    mv "$LIB" "${STAGE_LIB}/old" || return 1
  fi
  if mv "${STAGE_LIB}/new" "$LIB"; then
    if [ ! -d "$BIN" ] && mv -f "$STAGE_BIN" "$BIN"; then return 0; fi
    mv "$LIB" "${STAGE_LIB}/new" || return 1
  fi
  if has_old; then mv "${STAGE_LIB}/old" "$LIB"; fi
  return 1
}

# One installation at a time moves its files, and no signal stops it half way: this takes no time.
lock="${PREFIX}/lib/.emelac.lock"
tries=1
while
  unstoppable
  ! mkdir "$lock" 2> "${TMP_DIR}/lock"
do
  stoppable
  if [ "$tries" = 10 ]; then
    cat "${TMP_DIR}/lock" >&2
    if [ -e "$lock" ]; then
      echo "error: another installation into ${PREFIX} is at work. If there is none, remove ${lock}" >&2
    fi
    exit 1
  fi
  tries=$((tries + 1))
  sleep 1
done
LOCK="$lock"
IS_FIRST=yes
if [ -e "$BIN" ]; then IS_FIRST=""; fi
OLD=$(version_of "$LIB")
if ! replace; then
  kept=""
  # These can be the only ones then, so `cleanup` must not have them.
  if has_old; then kept="${STAGE_LIB}/old" STAGE_LIB=""; fi
  echo "error: could not move the new files to their places${kept:+. Files of the old library are in ${kept}}" >&2
  exit 1
fi
stoppable

echo ""
if [ -n "$NEW" ] && [ "$OLD" = "$NEW" ]; then
  echo "Installed emelac ${NEW} again:"
else
  echo "Installed emelac${NEW:+ ${NEW}}${OLD:+ in the place of ${OLD}}:"
fi
echo "  binary: ${BIN}"
echo "  stdlib: ${LIB}"

# The folder in PATH can have another name, or only a link to the program.
if ! [ "$(command -v emelac)" -ef "$BIN" ]; then
  echo ""
  echo "Add ${PREFIX}/bin to your PATH:"
  echo "  export PATH=\"${PREFIX}/bin:\$PATH\""
fi

if [ -n "$IS_FIRST" ]; then
  echo ""
  echo "Quick start:"
  echo "  \"${BIN}\" build hello.emel -o hello && ./hello"
  echo "  \"${BIN}\" build hello.emel --target js -o hello.mjs && node hello.mjs"
  echo "  \"${BIN}\" build hello.emel --target wasm -o hello.wasm && wasmtime hello.wasm"
fi

}
