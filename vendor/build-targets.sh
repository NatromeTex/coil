#!/usr/bin/env bash
# Puts together what coil compiles and links programs with. Run by `make llvm`,
# after build-llvm.sh. The result, <cache>/targets/lib (see common.sh), is laid
# out as coil's own lib/:
#
#   clang/include          Clang's headers
#   clang/lib              compiler-rt: builtins, crtbegin and crtend
#   <target>/include       C library headers (not glibc's), libc++'s in c++/v1
#   <target>/lib           static libraries and startup files
#   licenses               to ship with them
#
# On Linux it compiles them for two targets: <arch>-linux-musl, which needs
# nothing from the machine, and, if glibc's headers are installed,
# <arch>-linux-gnu, which uses the machine's glibc. On Windows they are
# llvm-mingw's. On macOS everything but Clang's headers is Apple's.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"
work=$cache/targets
lib=$work/lib
llvm=$cache/src # patched by build-llvm.sh
bin=$cache/install/bin

llvm_key=$(cat "$cache/install/.coil-key" 2>/dev/null) || die "LLVM is not built; run 'make llvm'"
arch=$(uname -m)

# glibc's version as <major> * 1000 + <minor>; empty without its headers.
glibc=
case $os in
    linux)
        case $arch in x86_64|aarch64) ;; *) die "unsupported architecture '$arch'" ;; esac
        source_key musl >/dev/null
        inputs="$(source_key musl)"
        glibc=$(printf '#include <gnu/libc-version.h>\n__GLIBC__ * 1000 + __GLIBC_MINOR__\n' |
            "$bin/clang" --no-default-config "--target=$arch-linux-gnu" -E -P - 2>/dev/null | tail -1) || true
        case $glibc in *\**) glibc=$(($glibc)) ;; *) glibc= ;; esac
        ;;
    windows) inputs=$(cat "$cache/tools/llvm-mingw/.coil-sum") ;;
    macos) inputs= ;;
esac
key=$({ echo "$llvm_key $inputs $arch $glibc"; cat "${BASH_SOURCE[0]}"; } | sha256)
if [ "$(cat "$lib/.coil-key" 2>/dev/null)" = "$key" ]; then
    echo "build-targets: $lib is up to date"
    exit 0
fi

rm -rf "$work"
mkdir -p "$work/log" "$lib/clang" "$lib/licenses"
cp -R "$cache"/install/lib/clang/*/include "$lib/clang/include"
for part in clang compiler-rt libunwind libcxxabi libcxx; do
    cp "$llvm/$part/LICENSE.TXT" "$lib/licenses/$part.txt"
done

finish() {
    rm -rf "$work/build" "$work/src" "$work/kernel"
    echo "$key" >"$lib/.coil-key"
    echo "build-targets: done: $lib"
    exit 0
}

[ "$os" = macos ] && finish

if [ "$os" = windows ]; then
    mingw=$cache/tools/llvm-mingw
    target=$arch-w64-mingw32
    echo "build-targets: $target, from llvm-mingw"
    mkdir -p "$lib/$target" "$lib/clang/lib/windows"
    cp -R "$mingw/include" "$lib/$target/include"
    cp -R "$mingw/$target/lib" "$lib/$target/lib"
    cp "$mingw"/lib/clang/*/lib/windows/libclang_rt.builtins-"$arch".a "$lib/clang/lib/windows/"
    # Programs link these statically.
    rm -f "$lib/$target"/lib/{libc++,libunwind,libwinpthread}.dll.a
    for f in "$mingw/$target"/share/mingw32/COPYING*; do
        cp "$f" "$lib/licenses/mingw-w64-$(basename "$f" .txt).txt"
    done
    finish
fi

jobs=$(getconf _NPROCESSORS_ONLN)
section_flags="-ffunction-sections -fdata-sections"

# run <log name> <command...>: shows the output only if the command fails.
run() {
    local log=$work/log/$1.log
    shift
    "$@" >>"$log" 2>&1 || { tail -40 "$log" >&2; die "failed; see $log"; }
}

build_musl() {
    local target=$1 sysroot=$lib/$1
    echo "build-targets: musl $(pin_value musl tag)"
    copy_sources musl "$work/src/musl"
    cd "$work/src/musl"
    run musl env CC="$bin/clang --no-default-config --target=$target --sysroot=$sysroot -resource-dir $lib/clang" \
        AR="$bin/llvm-ar" RANLIB="$bin/llvm-ranlib" CFLAGS="$section_flags" \
        ./configure --target="$target" --prefix= --disable-shared --disable-wrapper --enable-optimize
    run musl make -j"$jobs"
    run musl make DESTDIR="$sysroot" install
    cd "$work"
    cp "$work/src/musl/COPYRIGHT" "$lib/licenses/musl.txt"
}

# libc++ uses a few constants from the kernel's headers, which musl doesn't
# have. Only its .cpp files do, so they aren't needed to compile programs.
mkdir -p "$work/kernel/linux"
cat >"$work/kernel/linux/futex.h" <<'H'
#define FUTEX_WAIT_PRIVATE 128
#define FUTEX_WAKE_PRIVATE 129
H

# build_runtimes <target>: compiler-rt, libunwind, libc++abi and libc++, against
# the C library in <target> or, for glibc, the machine's.
build_runtimes() {
    local target=$1 sysroot=$lib/$1 musl=OFF
    local c_flags="--no-default-config -resource-dir $lib/clang $section_flags"
    local link_flags="--rtlib=compiler-rt --unwindlib=none -nostdlib++ -fuse-ld=lld"
    local cmake_flags=(
        -G Ninja
        -DCMAKE_BUILD_TYPE=Release
        -DCMAKE_SYSTEM_NAME=Linux
        "-DCMAKE_SYSTEM_PROCESSOR=$arch"
        "-DCMAKE_C_COMPILER=$bin/clang"
        "-DCMAKE_CXX_COMPILER=$bin/clang++"
        "-DCMAKE_ASM_COMPILER=$bin/clang"
        "-DCMAKE_AR=$bin/llvm-ar"
        "-DCMAKE_RANLIB=$bin/llvm-ranlib"
        "-DCMAKE_C_COMPILER_TARGET=$target"
        "-DCMAKE_CXX_COMPILER_TARGET=$target"
        "-DCMAKE_ASM_COMPILER_TARGET=$target"
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON
        -DLLVM_INCLUDE_TESTS=OFF
        -DLLVM_INCLUDE_DOCS=OFF
    )
    if [[ $target == *musl ]]; then
        musl=ON
        link_flags+=" -static"
        cmake_flags+=("-DCMAKE_SYSROOT=$sysroot")
    fi

    echo "build-targets: compiler-rt for $target"
    # Nothing can be linked until the builtins exist.
    run "$target" cmake -S "$llvm/compiler-rt" -B "$work/build/$target/compiler-rt" "${cmake_flags[@]}" \
        "-DCMAKE_C_FLAGS=$c_flags" "-DCMAKE_CXX_FLAGS=$c_flags" "-DCMAKE_ASM_FLAGS=$c_flags" \
        -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
        -DLLVM_ENABLE_PER_TARGET_RUNTIME_DIR=ON \
        "-DCOMPILER_RT_INSTALL_PATH=$lib/clang" \
        "-DCMAKE_INSTALL_PREFIX=$lib/clang" \
        -DCOMPILER_RT_DEFAULT_TARGET_ONLY=ON \
        -DCOMPILER_RT_BUILD_BUILTINS=ON \
        -DCOMPILER_RT_BUILD_CRT=ON \
        -DCOMPILER_RT_BUILD_{SANITIZERS,XRAY,LIBFUZZER,PROFILE,CTX_PROFILE,MEMPROF,ORC,GWP_ASAN}=OFF \
        -DCOMPILER_RT_INCLUDE_TESTS=OFF
    run "$target" cmake --build "$work/build/$target/compiler-rt" --target builtins crt
    run "$target" cmake --build "$work/build/$target/compiler-rt" --target install-builtins install-crt
    [ -f "$lib/clang/lib/${target/-linux/-unknown-linux}/libclang_rt.builtins.a" ] || die "compiler-rt for $target is not where Clang looks"

    echo "build-targets: libunwind, libc++abi and libc++ for $target"
    run "$target" cmake -S "$llvm/runtimes" -B "$work/build/$target/libcxx" "${cmake_flags[@]}" \
        "-DCMAKE_C_FLAGS=$c_flags -idirafter $work/kernel" \
        "-DCMAKE_CXX_FLAGS=$c_flags -idirafter $work/kernel" \
        "-DCMAKE_ASM_FLAGS=$c_flags" \
        "-DCMAKE_EXE_LINKER_FLAGS=$link_flags" \
        "-DCMAKE_INSTALL_PREFIX=$sysroot" \
        -DLLVM_ENABLE_PER_TARGET_RUNTIME_DIR=OFF \
        "-DLLVM_ENABLE_RUNTIMES=libunwind;libcxxabi;libcxx" \
        -DLIBUNWIND_ENABLE_SHARED=OFF \
        -DLIBUNWIND_USE_COMPILER_RT=ON \
        -DLIBUNWIND_INCLUDE_TESTS=OFF \
        -DLIBCXXABI_ENABLE_SHARED=OFF \
        -DLIBCXXABI_USE_COMPILER_RT=ON \
        -DLIBCXXABI_USE_LLVM_UNWINDER=ON \
        -DLIBCXXABI_INCLUDE_TESTS=OFF \
        -DLIBCXX_ENABLE_SHARED=OFF \
        "-DLIBCXX_HAS_MUSL_LIBC=$musl" \
        -DLIBCXX_USE_COMPILER_RT=ON \
        -DLIBCXX_CXX_ABI=libcxxabi \
        -DLIBCXX_ENABLE_STATIC_ABI_LIBRARY=ON \
        -DLIBCXX_INCLUDE_TESTS=OFF \
        -DLIBCXX_INCLUDE_BENCHMARKS=OFF \
        -DLIBCXX_INCLUDE_DOCS=OFF
    run "$target" cmake --build "$work/build/$target/libcxx"
    run "$target" cmake --install "$work/build/$target/libcxx"
}

build_musl "$arch-linux-musl"
build_runtimes "$arch-linux-musl"
if [ -n "$glibc" ]; then
    build_runtimes "$arch-linux-gnu"
    echo "$glibc" >"$lib/$arch-linux-gnu/glibc-version"
else
    echo "build-targets: glibc's headers are not installed; programs will use musl"
fi
finish
