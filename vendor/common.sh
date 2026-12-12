# Shared by the scripts in vendor/ and by setup.sh and the Makefile. Sets:
#   vendor   this directory
#   cache    where the toolchain is downloaded and built: $COIL_LLVM_DIR, else
#            ${XDG_CACHE_HOME:-~/.cache}/coil/llvm. Outside the repository, so
#            `make clean` doesn't throw away an hour's build and WSL doesn't
#            build on a slow Windows drive.
#   os       linux, macos or windows (Git Bash)

case $(uname -s) in
    Linux) os=linux ;;
    Darwin) os=macos ;;
    MINGW*|MSYS*) os=windows ;;
    *) echo "error: unsupported system '$(uname -s)'" >&2; exit 1 ;;
esac

# Windows programs don't know Git Bash's /c/... paths; both know C:/...
native_path() { if [ "$os" = windows ]; then cygpath -m "$1"; else printf '%s\n' "$1"; fi; }

vendor=$(native_path "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)")
cache=$(native_path "${COIL_LLVM_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/coil/llvm}")
[ "$os" = windows ] && export PATH="$(cygpath -u "$cache")/tools/bin:$(cygpath -u "$cache")/tools/llvm-mingw/bin:$PATH"

die() { echo "$(basename "$0" .sh): error: $*" >&2; exit 1; }
sha256() { if command -v sha256sum >/dev/null; then sha256sum; else shasum -a 256; fi | cut -d' ' -f1; }

# pin_value <name> <key>: a value from vendor/<name>.pin.
pin_value() { sed -n "s/^$2=//p" "$vendor/$1.pin" | tr -d '\r'; }

# copy_sources <name> <directory>: vendor/<name> with vendor/patches/<name>
# applied, so vendor/<name> stays clean.
copy_sources() {
    local p
    rm -rf "$2"
    mkdir -p "$2"
    # Git Bash can't make a symlink before its target exists: -h copies the file.
    tar -C "$vendor/$1" $([ "$os" = windows ] && echo -h) --exclude=./.git -cf - . | tar -C "$2" -xf -
    for p in "$vendor/patches/$1"/*.patch; do
        [ -f "$p" ] || continue
        echo "applying $(basename "$p")"
        # git apply ignores files in a parent repository; this directory has none.
        (cd "$2" && GIT_CEILING_DIRECTORIES=$(dirname "$2") git apply --whitespace=nowarn "$p") || die "$(basename "$p") does not apply"
    done
}

# source_key <name>: changes with the pinned commit and the patches. Fails if
# vendor/<name> isn't at that commit.
source_key() {
    local pin head
    pin=$(pin_value "$1" commit)
    head=$(git -C "$vendor/$1" rev-parse -q --verify HEAD 2>/dev/null) || die "vendor/$1 is missing; run setup.sh"
    [ "$head" = "$pin" ] || die "vendor/$1 is not at the commit in vendor/$1.pin; run setup.sh"
    { echo "$pin"; cat "$vendor/$1.sparse" "$vendor/patches/$1"/*.patch 2>/dev/null || true; } | sha256
}
