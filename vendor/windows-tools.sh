#!/usr/bin/env bash
# Downloads the build tools in windows-tools.pin to <cache>/tools, without
# installing anything on the machine. Run by setup.sh on Windows.
set -euo pipefail
. "$(dirname "${BASH_SOURCE[0]}")/common.sh"

[ "$(uname -m)" = x86_64 ] || die "only x86_64 Windows is supported for now"
tools=$cache/tools
mkdir -p "$tools/bin"

while read -r name sum url; do
    case $name in ''|'#'*) continue ;; esac
    [ "$name" = cmake ] && [ ! -d "$tools/cmake" ] && command -v cmake >/dev/null && continue
    [ "$(cat "$tools/$name/.coil-sum" 2>/dev/null)" = "$sum" ] && continue
    echo "windows-tools: downloading $name"
    curl -fL --retry 3 --progress-bar -o "$tools/$name.zip" "$url"
    [ "$(sha256 <"$tools/$name.zip")" = "$sum" ] || die "$url does not have the expected checksum"
    rm -rf "$tools/$name" "$tools/unpack"
    unzip -q "$tools/$name.zip" -d "$tools/unpack"
    # Archives have one top directory, except ninja's.
    if [ "$name" = ninja ]; then mv "$tools/unpack" "$tools/$name"; else mv "$tools"/unpack/* "$tools/$name"; fi
    rm -rf "$tools/unpack" "$tools/$name.zip"
    case $name in
        ninja) cp "$tools/ninja/ninja.exe" "$tools/bin/" ;;
        llvm-mingw) cp "$tools/llvm-mingw/bin/mingw32-make.exe" "$tools/bin/make.exe" ;;
        # cmake finds its files relative to itself, so it can't be copied.
        cmake) printf '#!/bin/sh\nexec "%s/cmake/bin/cmake.exe" "$@"\n' "$tools" >"$tools/bin/cmake" ;;
    esac
    echo "$sum" >"$tools/$name/.coil-sum"
done < <(tr -d '\r' <"$vendor/windows-tools.pin")
