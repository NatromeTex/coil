#!/usr/bin/env bash
# Fetches the sources pinned in vendor/*.pin. Run by setup.sh.
#
#   bash vendor/fetch.sh          fetch the pinned commits, or update to them
#   bash vendor/fetch.sh --force  same, discarding local edits to the sources
#
# Sources are fetched without history, and checked out sparsely if there is a
# <name>.sparse. Safe to run again at any time.
#
# These are not git submodules because Coil's repository uses SHA-256 object
# ids, and git cannot pin a SHA-1 repository such as LLVM's from one.
set -euo pipefail

. "$(dirname "${BASH_SOURCE[0]}")/common.sh"
cd "$vendor/.."

force=0
case "${1:-}" in
    "") ;;
    --force) force=1 ;;
    *) die "unknown argument '$1' (usage: vendor/fetch.sh [--force])" ;;
esac

command -v git >/dev/null || die "git is not installed"

# done_key <name>: what a finished checkout was made from.
done_key() { cat "vendor/$1.pin" "vendor/$1.sparse" 2>/dev/null | tr -d '\r' || true; }

# fetch_source <name>: vendor/<name>, limited to vendor/<name>.sparse if it exists.
fetch_source() {
    local name=$1 path=vendor/$1 sparse=vendor/$1.sparse
    local url tag pin head

    url=$(pin_value "$name" url)
    tag=$(pin_value "$name" tag)
    pin=$(pin_value "$name" commit)
    [ -n "$url" ] && [ -n "$tag" ] && [ -n "$pin" ] || die "vendor/$name.pin needs url, tag and commit"

    # Nothing to do? Asking git is slow on a Windows drive under WSL.
    if [ "$force" = 0 ] && [ "$(cat "$path/.git/coil-done" 2>/dev/null)" = "$(done_key "$name")" ]; then
        echo "fetch: $path is up to date at $tag (${pin:0:12})"
        return
    fi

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
    rm -f "$path/.git/coil-done"

    if ! git -C "$path" cat-file -e "$pin^{commit}" 2>/dev/null; then
        echo "fetch: fetching $path: $tag (${pin:0:12})"
        git -C "$path" fetch --depth 1 --filter=blob:none --no-tags origin "$pin"
    fi
    if [ -f "$sparse" ]; then
        grep -v '^#' "$sparse" | tr -d '\r' | git -C "$path" sparse-checkout set --no-cone --stdin
    fi
    echo "fetch: checking out $path"
    if [ "$force" = 1 ]; then
        git -C "$path" checkout -q --force --detach "$pin"
    else
        git -C "$path" checkout -q --detach "$pin"
    fi
    done_key "$name" >"$path/.git/coil-done"
    echo "fetch: $path is at $tag (${pin:0:12})"
}

fetch_source llvm
fetch_source musl
