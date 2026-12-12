#!/usr/bin/env bash
# Fetches Coil's vendored toolchain sources (Linux, macOS, WSL).
# Windows: setup.bat. Keep the two in step.
#
#   bash vendor/setup.sh          fetch the pinned commit, or update to it
#   bash vendor/setup.sh --force  same, discarding local edits under vendor/llvm
#
# Sources are fetched at the commit in <name>.pin only, without history, and
# checked out sparsely (see <name>.sparse). Safe to run again at any time.
#
# These are not git submodules because Coil's repository uses SHA-256 object
# ids, and git cannot pin a SHA-1 repository such as LLVM's from one.
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"

die() { echo "setup: error: $*" >&2; exit 1; }

force=0
case "${1:-}" in
    "") ;;
    --force) force=1 ;;
    *) die "unknown argument '$1' (usage: vendor/setup.sh [--force])" ;;
esac

command -v git >/dev/null || die "git is not installed"

# pin_value <name> <key>: a value from vendor/<name>.pin.
pin_value() { sed -n "s/^$2=//p" "vendor/$1.pin" | tr -d '\r'; }

# fetch_source <name>: vendor/<name>, limited to vendor/<name>.sparse.
fetch_source() {
    local name=$1 path=vendor/$1 sparse=$root/vendor/$1.sparse
    local url tag pin head

    url=$(pin_value "$name" url)
    tag=$(pin_value "$name" tag)
    pin=$(pin_value "$name" commit)
    [ -n "$url" ] && [ -n "$tag" ] && [ -n "$pin" ] || die "vendor/$name.pin needs url, tag and commit"

    if [ ! -e "$path/.git" ]; then
        git init -q --object-format=sha1 "$path"
        git -C "$path" remote add origin "$url"
    else
        git -C "$path" remote set-url origin "$url"
        head=$(git -C "$path" rev-parse -q --verify HEAD || true)
        if [ -n "$head" ] && [ "$force" = 0 ] &&
           [ -n "$(git -C "$path" status --porcelain --untracked-files=no)" ]; then
            die "$path has local edits; put them in vendor/patches/$name, or use --force to discard them"
        fi
    fi
    # The sources are LF everywhere, and some paths are long for Windows.
    git -C "$path" config core.autocrlf false
    git -C "$path" config core.longpaths true

    if ! git -C "$path" cat-file -e "$pin^{commit}" 2>/dev/null; then
        echo "setup: fetching $path: $tag (${pin:0:12})"
        git -C "$path" fetch --depth 1 --filter=blob:none --no-tags origin "$pin"
    fi
    grep -v '^#' "$sparse" | tr -d '\r' | git -C "$path" sparse-checkout set --no-cone --stdin
    echo "setup: checking out $path"
    if [ "$force" = 1 ]; then
        git -C "$path" checkout -q --force --detach "$pin"
    else
        git -C "$path" checkout -q --detach "$pin"
    fi
    echo "setup: $path is at $tag (${pin:0:12})"
}

fetch_source llvm

missing=
for tool in cmake ninja python3; do
    command -v "$tool" >/dev/null || missing="$missing $tool"
done
if [ -n "$missing" ]; then
    echo "setup: to build LLVM, also install:$missing"
    case "$(uname -s)" in
        Darwin) echo "setup:   brew install cmake ninja python" ;;
        *)      echo "setup:   e.g. sudo apt install cmake ninja-build python3" ;;
    esac
fi
echo "setup: done; build LLVM with 'make llvm'"
