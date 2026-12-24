#!/usr/bin/env bash
# the crisp OS — m68k-elf GCC toolchain setup script
#
# Adapted from the Sega Genesis / SGDK gcc-toolchain-setup.sh so that a single
# m68k-elf-gcc installation (defaulting to ~/build/m68k-gcc-toolchain) serves
# both Sega Genesis builds and the crisp OS seamlessly.
#
# Usage:
#   ./scripts/setup-toolchain.sh                 # check/build into ~/build/m68k-gcc-toolchain
#   ./scripts/setup-toolchain.sh /custom/prefix  # check/build into a custom directory
#   ./scripts/setup-toolchain.sh --check [DIR]   # verify only; exit 0 if ready, 1 if rebuild needed
#   ./scripts/setup-toolchain.sh --force [DIR]   # force clean rebuild

set -euo pipefail

BASE_BUILD_DIR="${BASE_BUILD_DIR:-$HOME/build}"
DEFAULT_PREFIX="${BASE_BUILD_DIR}/m68k-gcc-toolchain"

GCC_MIRROR="${GCC_MIRROR:-https://mirrors.ocf.berkeley.edu/gnu}"
GCC_VERSION="${GCC_VERSION:-13.2.0}"
GCC_DIR="gcc-${GCC_VERSION}"
GCC_FILE="${GCC_DIR}.tar.gz"
GCC_URL="${GCC_MIRROR}/gcc/${GCC_DIR}/${GCC_FILE}"

BINUTILS_VERSION="${BINUTILS_VERSION:-2.44}"
BINUTILS_DIR="binutils-${BINUTILS_VERSION}"
BINUTILS_FILE="${BINUTILS_DIR}.tar.gz"
BINUTILS_URL="${GCC_MIRROR}/binutils/${BINUTILS_FILE}"

OS_CHECK="$(uname)"
if [ "$OS_CHECK" = "Darwin" ]; then
  CORE_COUNT="$(sysctl -n hw.ncpu)"
else
  CORE_COUNT="$(nproc)"
fi

CHECK_ONLY=0
FORCE_BUILD=0
PREFIX="$DEFAULT_PREFIX"

while [ $# -gt 0 ]; do
  case "$1" in
    --check)
      CHECK_ONLY=1
      shift
      ;;
    --force)
      FORCE_BUILD=1
      shift
      ;;
    -h|--help)
      sed -n '2,14p' "$0"
      exit 0
      ;;
    *)
      PREFIX="$1"
      shift
      ;;
  esac
done

check_toolchain() {
  local gcc="${PREFIX}/bin/m68k-elf-gcc"
  local ld="${PREFIX}/bin/m68k-elf-ld"
  local as="${PREFIX}/bin/m68k-elf-as"
  local objcopy="${PREFIX}/bin/m68k-elf-objcopy"

  for bin in "$gcc" "$ld" "$as" "$objcopy"; do
    if [ ! -x "$bin" ]; then
      echo "the crisp toolchain check: missing $bin"
      return 1
    fi
  done

  # Verify 68000 and 68020 libgcc multilibs are present
  local libgcc_000 libgcc_020
  libgcc_000="$("$gcc" -m68000 -print-libgcc-file-name 2>/dev/null || true)"
  libgcc_020="$("$gcc" -m68020 -print-libgcc-file-name 2>/dev/null || true)"
  if [ ! -f "$libgcc_000" ] || [ ! -f "$libgcc_020" ]; then
    echo "the crisp toolchain check: missing libgcc.a for 68000 or 68020"
    return 1
  fi

  local ver
  ver="$("$gcc" -dumpversion)"
  echo "the crisp toolchain ready: ${gcc} (GCC ${ver}, 68000 + 68020 multilibs OK)"
  return 0
}

deps_check() {
  for cmd in git make wget makeinfo tar; do
    if ! command -v "$cmd" >/dev/null 2>&1; then
      echo "error: '$cmd' is not installed"
      if [ "$cmd" = "makeinfo" ]; then
        echo "hint: install texinfo (e.g. brew install texinfo)"
      fi
      exit 1
    fi
  done
}

build_toolchain() {
  deps_check

  mkdir -p "$(dirname "$PREFIX")"
  if [ -d "$PREFIX" ]; then
    echo "removing existing toolchain at ${PREFIX}..."
    rm -rf "$PREFIX"
  fi

  export PATH="${PREFIX}/bin:${PATH}"
  mkdir -p "${PREFIX}/src" "${PREFIX}/build"

  cd "${PREFIX}/src"
  echo "downloading binutils ${BINUTILS_VERSION}..."
  wget -q --show-progress "$BINUTILS_URL"
  echo "extracting binutils..."
  tar -xzf "$BINUTILS_FILE"
  rm -f "$BINUTILS_FILE"

  echo "downloading gcc ${GCC_VERSION}..."
  wget -q --show-progress "$GCC_URL"
  echo "extracting gcc..."
  tar -xzf "$GCC_FILE"
  rm -f "$GCC_FILE"

  cd "${PREFIX}/src/${GCC_DIR}"
  echo "downloading gcc prerequisites..."
  ./contrib/download_prerequisites

  if [ "$OS_CHECK" = "Darwin" ]; then
    if command -v gcc-13 >/dev/null 2>&1; then
      export CC=gcc-13
      export CXX=g++-13
    fi
  fi

  mkdir -p "${PREFIX}/build/${BINUTILS_DIR}"
  cd "${PREFIX}/build/${BINUTILS_DIR}"
  "${PREFIX}/src/${BINUTILS_DIR}/configure" \
    --target=m68k-elf \
    --prefix="$PREFIX" \
    --disable-nls \
    --disable-werror \
    --without-headers \
    --without-newlib
  make -j"$CORE_COUNT"
  make install

  mkdir -p "${PREFIX}/build/${GCC_DIR}"
  cd "${PREFIX}/build/${GCC_DIR}"
  "${PREFIX}/src/${GCC_DIR}/configure" \
    --target=m68k-elf \
    --prefix="$PREFIX" \
    --enable-languages=c \
    --without-headers \
    --without-newlib \
    --disable-shared \
    --disable-libstdcxx \
    --disable-threads \
    --disable-libssp \
    --disable-libgomp \
    --disable-libquadmath \
    --disable-libquadmath-support \
    --disable-libmudflap \
    --disable-libmpx \
    --disable-nls \
    --disable-libstdcxx-verbose \
    --with-cpu=68000 \
    --enable-lto \
    --enable-target-optspace \
    --enable-multiarch \
    --enable-__cxa_atexit

  make -j"$CORE_COUNT" all-gcc
  make -j"$CORE_COUNT" all-target-libgcc
  make install-gcc
  make install-target-libgcc

  cd "$PREFIX"
  rm -rf build src
  find "$PREFIX" -type f -perm +111 -exec strip --strip-unneeded {} + 2>/dev/null || true
  find "$PREFIX" -name '*.a' -exec strip -g {} + 2>/dev/null || true

  echo ""
  echo "----------------------------------------------------"
  echo "the crisp OS m68k-elf toolchain installed to:"
  echo "  ${PREFIX}/bin"
  echo "(also compatible with Sega Genesis / SGDK builds)"
  echo "----------------------------------------------------"
}

if [ "$CHECK_ONLY" -eq 1 ]; then
  check_toolchain
  exit $?
fi

if [ "$FORCE_BUILD" -eq 0 ] && check_toolchain; then
  exit 0
fi

build_toolchain
check_toolchain
