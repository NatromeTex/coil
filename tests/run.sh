#!/usr/bin/env bash
# Coil test runner. Run from the repo root (`make test`).
#   UPDATE=1 bash tests/run.sh   regenerate golden files (review the diff!)
set -u

COIL=${COIL:-bin/coil}
UPDATE=${UPDATE:-0}
pass=0
fail=0
tmp=$(mktemp)
trap 'rm -f "$tmp"' EXIT

ok()  { pass=$((pass + 1)); }
bad() { fail=$((fail + 1)); echo "FAIL: $*"; }

# compare <name> <expected-file> <actual-file>
compare() {
    if [ "$UPDATE" = 1 ]; then
        cp "$3" "$2"
        ok
    elif [ ! -f "$2" ]; then
        bad "$1 (missing golden $2; run with UPDATE=1)"
    elif diff -u "$2" "$3" >/dev/null; then
        ok
    else
        bad "$1"
        diff -u "$2" "$3" | head -40
    fi
}

# Valid inputs: token dump must match, no diagnostics, exit 0.
for src in tests/lexer/*.cl; do
    "$COIL" lex "$src" >"$tmp" 2>&1
    code=$?
    [ "$code" -eq 0 ] || bad "$src exited $code"
    compare "$src" "${src%.cl}.tokens" "$tmp"
done

# Invalid inputs: diagnostics must match, exit 1.
for src in tests/lexer/errors/*.cl; do
    "$COIL" lex "$src" 2>"$tmp" >/dev/null
    code=$?
    [ "$code" -eq 1 ] || bad "$src exited $code (expected 1)"
    compare "$src" "${src%.cl}.err" "$tmp"
done

# Parser: valid inputs dump a syntax tree with no diagnostics.
for src in tests/parser/*.cl; do
    "$COIL" parse "$src" >"$tmp" 2>&1
    code=$?
    [ "$code" -eq 0 ] || bad "$src exited $code"
    compare "$src" "${src%.cl}.ast" "$tmp"
done

# Parser: syntax errors (with recovery) must match, exit 1.
for src in tests/parser/errors/*.cl; do
    "$COIL" parse "$src" 2>"$tmp" >/dev/null
    code=$?
    [ "$code" -eq 1 ] || bad "$src exited $code (expected 1)"
    compare "$src" "${src%.cl}.err" "$tmp"
done

# Smoke: every file of every example app parses cleanly (later rungs need
# library features that sema does not offer yet).
while IFS= read -r src; do
    if "$COIL" parse "$src" >/dev/null 2>"$tmp"; then ok; else bad "parse $src"; cat "$tmp"; fi
done < <(find examples -name '*.cl' | sort)

# Sema: each case is a small project; diagnostics must match, exit 1.
for dir in tests/sema/errors/*/; do
    dir=${dir%/}
    "$COIL" check "$dir" 2>"$tmp" >/dev/null
    code=$?
    [ "$code" -eq 1 ] || bad "$dir exited $code (expected 1)"
    compare "$dir" "$dir.err" "$tmp"
done

# Codegen: the generated C++ for a multi-package app.
"$COIL" build --emit-cpp examples/02_modules >/dev/null 2>"$tmp" || { bad "emit 02_modules"; cat "$tmp"; }
compare "codegen 02_modules" tests/codegen/02_modules.cpp examples/02_modules/build/gen/02_modules.cpp

# Run: build with strict C++ warnings, run, and compare stdout (timestamps
# stripped), stderr and the exit code.
export COIL_CXXFLAGS="-Wall -Wextra -Wpedantic -Werror"
run_case() { # run_case <project-dir> <golden> [program args...]
    local dir=$1 golden=$2 out err code
    shift 2
    out=$(mktemp); err=$(mktemp)
    "$COIL" run "$dir" -- "$@" >"$out" 2>"$err"
    code=$?
    {
        sed -E 's/^[0-9]{4}-[0-9]{2}-[0-9]{2} [0-9]{2}:[0-9]{2}:[0-9]{2}\.[0-9]{3} //' "$out"
        echo "--- stderr"
        cat "$err"
        echo "--- exit $code"
    } >"$tmp"
    rm -f "$out" "$err"
    compare "run $dir" "$golden" "$tmp"
}
for app in 00_hello 01_basics 02_modules; do
    run_case "examples/$app" "tests/examples/$app.expected"
done
run_case examples/03_generics tests/examples/03_generics.expected alpha beta
# A test's program arguments, if any, are in <dir>.args (one line).
for dir in tests/run/*/; do
    dir=${dir%/}
    args=()
    [ -f "$dir.args" ] && read -r -a args <"$dir.args"
    run_case "$dir" "$dir.expected" "${args[@]}"
done
unset COIL_CXXFLAGS

# CLI behaviour.
"$COIL" --version | grep -q '^coil ' && ok || bad "--version"
"$COIL" >/dev/null 2>&1; [ $? -eq 2 ] && ok || bad "no args should exit 2"
"$COIL" frobnicate >/dev/null 2>&1; [ $? -eq 2 ] && ok || bad "unknown command should exit 2"
"$COIL" lex tests/does-not-exist.cl >/dev/null 2>&1; [ $? -eq 2 ] && ok || bad "missing file should exit 2"
"$COIL" build tests >/dev/null 2>&1; [ $? -eq 2 ] && ok || bad "non-project dir should exit 2"

echo "tests: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
