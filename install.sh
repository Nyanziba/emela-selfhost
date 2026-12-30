#!/bin/sh
# 1-line installer for emela-selfhost (emelac).
#
# Usage:
#   curl -fsSL https://raw.githubusercontent.com/Nyanziba/emela-selfhost/main/install.sh | sh
#
# Environment overrides:
#   EMELAC_VERSION  Release tag (e.g. v0.1.0) or "latest" (default: latest)
#   EMELAC_PREFIX   Install prefix (default: $HOME/.local)
#   EMELAC_TARGET   Target override: macos-arm64, linux-arm64, linux-x86_64, js

set -eu

REPO="Nyanziba/emela-selfhost"
VERSION="${EMELAC_VERSION:-latest}"
PREFIX="${EMELAC_PREFIX:-$HOME/.local}"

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

TARGET=$(detect_target)
ARCHIVE="emelac-${TARGET}.tar.gz"

if [ "$VERSION" = "latest" ]; then
  BASE_URL="https://github.com/${REPO}/releases/latest/download"
else
  BASE_URL="https://github.com/${REPO}/releases/download/${VERSION}"
fi

TMP_DIR=$(mktemp -d 2>/dev/null || mktemp -d -t emelac)
trap 'rm -rf "$TMP_DIR"' EXIT INT TERM

echo "Installing emelac (${TARGET}, ${VERSION}) into ${PREFIX}..."
curl -fsSL "${BASE_URL}/${ARCHIVE}" -o "${TMP_DIR}/${ARCHIVE}"
curl -fsSL "${BASE_URL}/SHA256SUMS.txt" -o "${TMP_DIR}/SHA256SUMS.txt"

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
  exit 1
fi
echo "Verified SHA-256: ${ACTUAL}"

mkdir -p "${PREFIX}/bin" "${PREFIX}/lib/emelac"
tar -xzf "${TMP_DIR}/${ARCHIVE}" -C "${TMP_DIR}"

if [ -f "${TMP_DIR}/bin/emelac" ]; then
  rm -f "${PREFIX}/bin/emelac"
  cp "${TMP_DIR}/bin/emelac" "${PREFIX}/bin/emelac"
  chmod 755 "${PREFIX}/bin/emelac"
fi

if [ -d "${TMP_DIR}/lib/emelac" ]; then
  rm -rf "${PREFIX}/lib/emelac"
  mkdir -p "${PREFIX}/lib/emelac"
  cp -R "${TMP_DIR}/lib/emelac/." "${PREFIX}/lib/emelac/"
fi

echo ""
echo "Installed:"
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

echo ""
echo "Quick start:"
echo "  ${PREFIX}/bin/emelac build hello.emel -o hello && ./hello"
echo "  ${PREFIX}/bin/emelac build hello.emel --target js -o hello.mjs && node hello.mjs"
echo "  ${PREFIX}/bin/emelac build hello.emel --target wasm -o hello.wasm && wasmtime hello.wasm"
