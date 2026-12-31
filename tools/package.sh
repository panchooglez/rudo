#!/bin/sh
# Tests rudo and creates in dist/ the packages for Windows x64, Linux x64 and Linux ARM64, with their checksums.
# Runs on Linux (or WSL). On Debian and Ubuntu it needs:
#   sudo apt install cmake ninja-build python3 g++ g++-aarch64-linux-gnu g++-mingw-w64-x86-64-posix
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
work="${RUDO_BUILD:-${TMPDIR:-/tmp}/rudo-packages}"
for tool in cmake ninja python3 g++ aarch64-linux-gnu-g++ x86_64-w64-mingw32-g++-posix; do
  command -v "$tool" >/dev/null || { echo "$tool is missing (see the top of $0)" >&2; exit 1; }
done
mkdir -p "$work" "$root/dist"
rm -f "$root"/dist/rudo-* "$root/dist/SHA256SUMS"

build() {  # build <folder> <cmake options...>
  dir="$work/$1"; shift
  cmake -S "$root" -B "$dir" -G Ninja "$@" >/dev/null
  cmake --build "$dir"
}
package() {
  rm -f "$work/$1"/rudo-*.zip "$work/$1"/rudo-*.tar.gz
  (cd "$work/$1" && cpack >/dev/null)
  cp "$work/$1"/rudo-*.zip "$root/dist/" 2>/dev/null || cp "$work/$1"/rudo-*.tar.gz "$root/dist/"
}

echo "== Tests"
build tests
ctest --test-dir "$work/tests" -j4 --output-on-failure
echo "== Linux x64"
build linux-x64 -DRUDO_TESTS=OFF -DCMAKE_EXE_LINKER_FLAGS=-static
package linux-x64
echo "== Linux ARM64"
build linux-arm64 -DRUDO_TESTS=OFF -DCMAKE_EXE_LINKER_FLAGS=-static -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
  -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++
package linux-arm64
echo "== Windows x64"
build windows-x64 -DRUDO_TESTS=OFF -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=x86_64 \
  -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++-posix -DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres
package windows-x64

cd "$root/dist"
sha256sum rudo-* > SHA256SUMS
echo "== Packages in $root/dist"
cat SHA256SUMS
