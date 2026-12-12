#!/bin/sh
# Build the emulator on Linux (x86-64, GCC/Clang + Ninja).
#
# The project was developed on Windows/MinGW and needs a source-built Unicorn 2.1.4 carrying the two
# Manta extensions (CP0 timer tick + external interrupt lines IP2..IP6). Neither the distro package nor
# plain 2.1.4 has them, so this script builds Unicorn from third_party/ and then the emulator against it.
#
# Usage:
#   tools/linux-build.sh [BUILD_DIR]
#
#   BUILD_DIR   where everything is built (default: ./build-linux). The repository is never written to.
#               Pass a directory on local disk if the repository lives on a slow mount.
#
# Environment:
#   JOBS        parallel jobs for the Unicorn build (default: nproc). Unicorn's TCG is memory hungry;
#               lower this if the machine has little RAM.
#   TARGETS     CMake targets to build (default: "manta core_tests"). Add manta_native_full for the
#               statically recompiled engine, which needs native/gen/ to be present.
#   UNICORN_ARCH  architectures to compile (default: mips -- that is all this project opens).
set -eu

repo=$(cd "$(dirname "$0")/.." && pwd)
build_arg=${1:-$repo/build-linux}
mkdir -p "$build_arg"
build=$(cd "$build_arg" && pwd)
jobs=${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}
targets=${TARGETS:-manta core_tests}
arch=${UNICORN_ARCH:-mips}

say() { printf '\n==> %s\n' "$*"; }

for tool in cmake ninja cc c++ python3; do
  command -v "$tool" >/dev/null 2>&1 || { echo "error: $tool not found (install it first)" >&2; exit 1; }
done

src="$build/src/unicorn-2.1.4-manta"
prefix="$build/unicorn-install"

# 1. Unicorn: the vendor source archive is already 2.1.4 (the CP0 timer extension is in it); the
#    interrupt-line extension is applied here so the tree is reproducible from the archive alone.
if [ ! -f "$src/qemu/target/mips/unicorn.c" ]; then
  say "extracting Unicorn 2.1.4 source"
  rm -rf "$src"
  mkdir -p "$build/src"
  python3 -c 'import sys,zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' \
    "$repo/third_party/unicorn-2.1.4-manta-source.zip" "$build/src"
fi
if ! grep -q UC_MIPS_MANTA_IRQ_API "$src/include/unicorn/mips.h"; then
  say "applying the Manta interrupt-line extension"
  # The archive ships some of these files with CRLF endings and the patch is LF: normalise them first or every hunk fails.
  ( cd "$src" && sed -i 's/\r$//' include/unicorn/mips.h qemu/target/mips/unicorn.c qemu/include/tcg/tcg.h &&
    patch -p1 < "$repo/third_party/unicorn-manta-irq.patch" )
fi

# 2. Unicorn, static, MIPS only. UNICORN_LEGACY_STATIC_ARCHIVE keeps it as one libunicorn.a.
say "configuring Unicorn"
cmake -S "$src" -B "$build/unicorn" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$prefix" \
  -DBUILD_SHARED_LIBS=OFF \
  -DUNICORN_ARCH="$arch" \
  -DUNICORN_BUILD_TESTS=OFF \
  -DUNICORN_INSTALL=ON \
  -DUNICORN_LEGACY_STATIC_ARCHIVE=ON >/dev/null

say "building Unicorn (jobs=$jobs)"
cmake --build "$build/unicorn" -j "$jobs"

say "installing Unicorn into $prefix"
cmake --install "$build/unicorn" >/dev/null
# Upstream installs into lib64 on some platforms; the project's find_library looks in <root>/lib.
[ -d "$prefix/lib" ] || ln -s lib64 "$prefix/lib"

# 3. The emulator.
say "configuring the emulator"
cmake -S "$repo" -B "$build/manta" -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DUNICORN_ROOT="$prefix"

# word-split on purpose: TARGETS is a list
say "building: $targets"
# shellcheck disable=SC2086
cmake --build "$build/manta" -j "$jobs" --target $targets

say "done"
printf '  binaries: %s/manta\n' "$build/manta"
printf '  tests:    %s/manta/core_tests\n\n' "$build/manta"
