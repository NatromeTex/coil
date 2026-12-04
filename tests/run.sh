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

# Smoke: every example app parses cleanly.
for app in examples/*/; do
    if "$COIL" build "$app" >/dev/null 2>"$tmp"; then ok; else bad "build $app"; cat "$tmp"; fi
done

# CLI behaviour.
"$COIL" --version | grep -q '^coil ' && ok || bad "--version"
"$COIL" >/dev/null 2>&1; [ $? -eq 2 ] && ok || bad "no args should exit 2"
"$COIL" frobnicate >/dev/null 2>&1; [ $? -eq 2 ] && ok || bad "unknown command should exit 2"
"$COIL" lex tests/does-not-exist.cl >/dev/null 2>&1; [ $? -eq 2 ] && ok || bad "missing file should exit 2"
"$COIL" build tests >/dev/null 2>&1; [ $? -eq 2 ] && ok || bad "non-project dir should exit 2"

echo "tests: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
