#!/usr/bin/env bash
# Builds the LLVM, Clang and LLD static libraries that coil links, plus the
# clang, lld and llvm-ar tools used to build the target libraries.
# Run by `make llvm`, after fetch.sh. The result is <cache>/install (see
# common.sh). Nothing happens if it is already up to date.
#
#   CC, CXX   host compiler
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"
out=$cache

for tool in cmake ninja git; do
    command -v "$tool" >/dev/null || die "$tool is not installed"
done

# X86 and AArch64 cover every platform Coil targets.
options=(
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_INSTALL_PREFIX="$out/install"
    "-DLLVM_ENABLE_PROJECTS=clang;lld"
    "-DLLVM_TARGETS_TO_BUILD=X86;AArch64"

    # Libraries coil links, then tools.
    "-DLLVM_DISTRIBUTION_COMPONENTS=llvm-libraries;llvm-headers;cmake-exports;clang-libraries;clang-headers;clang-cmake-exports;clang-resource-headers;lld-libraries;lld-headers;lld-cmake-exports;clang;lld;llvm-ar;llvm-ranlib"

    # Nothing from the host beyond its C and C++ libraries.
    -DLLVM_ENABLE_ZLIB=OFF
    -DLLVM_ENABLE_ZSTD=OFF
    -DLLVM_ENABLE_LIBXML2=OFF
    -DLLVM_ENABLE_LIBEDIT=OFF
    -DLLVM_ENABLE_LIBPFM=OFF
    -DLLVM_ENABLE_CURL=OFF
    -DLLVM_ENABLE_HTTPLIB=OFF
    -DLLVM_ENABLE_FFI=OFF
    -DLLVM_ENABLE_Z3_SOLVER=OFF

    # Parts coil doesn't use.
    -DLLVM_ENABLE_ASSERTIONS=OFF
    -DLLVM_ENABLE_PLUGINS=OFF
    -DLLVM_ENABLE_BINDINGS=OFF
    -DLLVM_ENABLE_OCAMLDOC=OFF
    -DLLVM_INCLUDE_BENCHMARKS=OFF
    -DLLVM_INCLUDE_DOCS=OFF
    -DLLVM_INCLUDE_EXAMPLES=OFF
    -DLLVM_INCLUDE_TESTS=OFF
    -DLLVM_APPEND_VC_REV=OFF
    -DLLVM_TOOL_LTO_BUILD=OFF
    -DLLVM_TOOL_REMARKS_SHLIB_BUILD=OFF
    -DCLANG_TOOL_CLANG_SHLIB_BUILD=OFF
    -DCLANG_TOOL_LIBCLANG_BUILD=OFF
    -DCLANG_PLUGIN_SUPPORT=OFF
    -DCLANG_ENABLE_OBJC_REWRITER=OFF
    -DCLANG_ENABLE_STATIC_ANALYZER=OFF

    # Limit parallel jobs by memory (MB per job). Clang's Sema needs over 1.1 GB.
    -DLLVM_RAM_PER_COMPILE_JOB=1300
    -DLLVM_RAM_PER_LINK_JOB=2500
)

if [ "$os" = windows ]; then
    export CC=clang CXX=clang++
    options+=(
        # LLVM's build runs some of what it builds.
        -DCMAKE_EXE_LINKER_FLAGS=-static
        "-DPython3_EXECUTABLE=$out/tools/llvm-mingw/python/bin/python3.exe"
    )
fi

# Rebuild when the sources, the patches or the options change.
src_key=$(source_key llvm)
key=$(printf '%s\n' "$src_key" "${options[@]}" | sha256)
if [ "$(cat "$out/install/.coil-key" 2>/dev/null)" = "$key" ]; then
    echo "build-llvm: $out/install is up to date"
    exit 0
fi
mkdir -p "$out"
if [ "$(cat "$out/src/.coil-key" 2>/dev/null)" != "$src_key" ]; then
    echo "build-llvm: copying sources to $out/src"
    copy_sources llvm "$out/src"
    echo "$src_key" >"$out/src/.coil-key"
fi

echo "build-llvm: configuring $(pin_value llvm tag)"
cmake -S "$out/src/llvm" -B "$out/build" -G Ninja "${options[@]}" >"$out/configure.log" 2>&1 || {
    tail -40 "$out/configure.log" >&2
    die "configuring failed; see $out/configure.log"
}
echo "build-llvm: building (the first time can take an hour or more)"
cmake --build "$out/build" --target distribution
echo "build-llvm: installing to $out/install"
rm -rf "$out/install"
cmake --build "$out/build" --target install-distribution-stripped >"$out/install.log" 2>&1 || {
    tail -40 "$out/install.log" >&2
    die "installing failed; see $out/install.log"
}
# The clang and lld programs' own code, which LLVM doesn't install as a library.
# coil calls clang_main and lld_main in it (compiler/src/toolchain.cpp).
clang_objs=$out/build/tools/clang/tools/driver/CMakeFiles/clang.dir
"$out/install/bin/llvm-ar" rcs "$out/install/lib/libcoilTools.a" \
    "$clang_objs"/{driver,cc1_main,cc1as_main,cc1gen_reproducer_main}.cpp.o* \
    "$out"/build/tools/lld/tools/lld/CMakeFiles/lld.dir/lld.cpp.o*
echo "$key" >"$out/install/.coil-key"
echo "build-llvm: done"
