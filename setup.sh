#!/usr/bin/env bash
# Builds coil from a fresh clone, with everything it needs to compile programs.
# On Windows run setup.bat, which runs this.
#
#   ./setup.sh          build, or bring up to date
#   ./setup.sh --force  same, discarding local edits under vendor/llvm and vendor/musl
#
# The first time compiles LLVM, which takes 40 minutes on 12 cores, and several GB in
# ~/.cache/coil (COIL_LLVM_DIR overrides). After that it takes seconds.
#
# The result is bin/coil, which needs lib/ and runtime/ beside bin/.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
. vendor/common.sh

# What has to be installed. On Windows windows-tools.sh downloads it.
if [ "$os" = windows ]; then
    bash vendor/windows-tools.sh
else
    missing=
    for tool in git cmake ninja python3 make gcc g++; do
        command -v "$tool" >/dev/null || missing="$missing $tool"
    done
    if [ -n "$missing" ]; then
        echo "setup: these are needed to build coil:$missing" >&2
        if [ "$os" = macos ]; then echo "setup: install them with: xcode-select --install; brew install cmake ninja"
        elif command -v apt-get >/dev/null; then echo "setup: install them with: sudo apt-get install git cmake ninja-build python3 make g++"
        elif command -v dnf >/dev/null; then echo "setup: install them with: sudo dnf install git cmake ninja-build python3 make gcc gcc-c++"
        elif command -v pacman >/dev/null; then echo "setup: install them with: sudo pacman -S git cmake ninja python make gcc"
        fi >&2
        exit 1
    fi
fi

bash vendor/fetch.sh "$@"
bash vendor/build-llvm.sh
bash vendor/build-targets.sh
make LLVM=1

echo "setup: trying it out"
exe=
[ "$os" = windows ] && exe=.exe
"./bin/coil$exe" run examples/00_hello

bin=$PWD/bin
[ "$os" = windows ] && bin=$(cygpath -w "$bin")
echo
echo "setup: coil is ready: $bin"
echo "setup: add that directory to PATH, then use 'coil run' and 'coil build' in a project"
