#!/usr/bin/env bash
# Coil test runner. Run from the repo root (`make test`).
#   UPDATE=1 bash tests/run.sh   regenerate golden files (review the diff!)
#   ONLY=web bash tests/run.sh   run only the tests whose path matches
#   JOBS=4 bash tests/run.sh     run in 4 parts at the same time
set -u

# JOBS=n: n copies of this script, each with PART=i/n.
if [ "${JOBS:-1}" -gt 1 ]; then
    parts=$JOBS pids=() dir=$(mktemp -d) failed=0
    unset JOBS
    for ((i = 1; i <= parts; i++)); do
        PART=$i/$parts bash "$0" >"$dir/$i" 2>&1 &
        pids+=($!)
    done
    for pid in "${pids[@]}"; do wait "$pid" || failed=1; done
    for ((i = 1; i <= parts; i++)); do
        grep -v '^tests: ' "$dir/$i"
        grep -q '^tests: ' "$dir/$i" || { echo "FAIL: part $i stopped early"; failed=1; }
    done
    cat "$dir"/* | awk '/^tests: [0-9]+ passed/ { p += $2; f += $4 } END { print "tests: " p " passed, " f " failed" }'
    rm -rf "$dir"
    exit $failed
fi
part=${PART:-1/1}
parts=${part#*/}
part=${part%/*}
turn=0
# mine <name>: whether this part runs the test. shared <name>: the same, for
# tests that use what others use, too (a build directory, a database, port
# 8080): they are all in part 1, one after another.
selected() { [ -z "${ONLY:-}" ] || [[ $1 == *"$ONLY"* ]]; }
mine() {
    selected "$1" || return 1
    turn=$((turn + 1))
    [ $((turn % parts + 1)) -eq "$part" ]
}
shared() { selected "$1" && [ "$part" -eq 1 ]; }

COIL=${COIL:-bin/coil}
UPDATE=${UPDATE:-0}
# Windows programs write \r\n, and can't be sent SIGTERM: "kill" ends them at
# once, so shutdown is not tested there.
windows=0
case $(uname -s) in MINGW*|MSYS*) windows=1 ;; esac
# A server on all interfaces makes Windows Firewall ask for an administrator's
# permission, for each new program: listen on this machine only (server.address).
[ $windows = 1 ] && export SERVER_ADDRESS=127.0.0.1
# macOS has no timeout(1), and its Bash 3.2 calls an empty "${a[@]}" unbound
# under set -u, hence ${a[@]+"${a[@]}"} below.
command -v timeout >/dev/null || timeout() { perl -e 'alarm shift; exec @ARGV' "$@"; }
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
    mine "$src" || continue
    "$COIL" lex "$src" >"$tmp" 2>&1
    code=$?
    [ "$code" -eq 0 ] || bad "$src exited $code"
    compare "$src" "${src%.cl}.tokens" "$tmp"
done

# Invalid inputs: diagnostics must match, exit 1.
for src in tests/lexer/errors/*.cl; do
    mine "$src" || continue
    "$COIL" lex "$src" 2>"$tmp" >/dev/null
    code=$?
    [ "$code" -eq 1 ] || bad "$src exited $code (expected 1)"
    compare "$src" "${src%.cl}.err" "$tmp"
done

# Parser: valid inputs dump a syntax tree with no diagnostics.
for src in tests/parser/*.cl; do
    mine "$src" || continue
    "$COIL" parse "$src" >"$tmp" 2>&1
    code=$?
    [ "$code" -eq 0 ] || bad "$src exited $code"
    compare "$src" "${src%.cl}.ast" "$tmp"
done

# Parser: syntax errors (with recovery) must match, exit 1.
for src in tests/parser/errors/*.cl; do
    mine "$src" || continue
    "$COIL" parse "$src" 2>"$tmp" >/dev/null
    code=$?
    [ "$code" -eq 1 ] || bad "$src exited $code (expected 1)"
    compare "$src" "${src%.cl}.err" "$tmp"
done

# Smoke: every file of every example app parses cleanly (later rungs need
# library features that sema does not offer yet).
while IFS= read -r src; do
    mine "$src" || continue
    if "$COIL" parse "$src" >/dev/null 2>"$tmp"; then ok; else bad "parse $src"; cat "$tmp"; fi
done < <(find examples -name '*.cl' | sort)

# Sema: each case is a small project; diagnostics must match, exit 1.
for dir in tests/sema/errors/*/; do
    dir=${dir%/}
    mine "$dir" || continue
    "$COIL" check "$dir" 2>"$tmp" >/dev/null
    code=$?
    [ "$code" -eq 1 ] || bad "$dir exited $code (expected 1)"
    compare "$dir" "$dir.err" "$tmp"
done

# The editor's queries: each file is a project and what is asked about it.
for src in tests/ide/*.ide; do
    mine "$src" || continue
    "$COIL" ide test "$src" >"$tmp" 2>&1
    code=$?
    [ "$code" -eq 0 ] || bad "$src exited $code"
    compare "$src" "${src%.ide}.expected" "$tmp"
done

# Codegen: the generated C++ for a multi-package app.
if shared codegen/02_modules; then
    "$COIL" build --emit-cpp examples/02_modules >/dev/null 2>"$tmp" || { bad "emit 02_modules"; cat "$tmp"; }
    compare "codegen 02_modules" tests/codegen/02_modules.cpp examples/02_modules/build/gen/02_modules.cpp
fi

# Run: build with strict C++ warnings, run, and compare stdout (timestamps
# stripped), stderr and the exit code.
export COIL_CXXFLAGS="-Wall -Wextra -Wpedantic -Werror"
# A test's side files sit next to its golden, <meta>.expected:
#   <meta>.args    program arguments (one line)
#   <meta>.env     environment variables (NAME=value, one line)
#   <meta>.logs    a directory the program writes log files to: emptied first;
#                  the files' names and contents become part of the golden
#   <meta>.signal  start the program in the background and send it this
#                  signal (e.g. TERM) once it has logged "waiting for a signal"
#   <meta>.http    HTTP requests: start the program in the background, wait
#                  for startup ("Started ... seconds", or the regex on a first
#                  line "wait <regex>"), send each request to the web server
#                  and record the responses, then send the signal (default
#                  TERM). Requests are separated by "###" lines; each is
#                  "METHOD /path", header lines, then an empty line and a
#                  body. ":2 GET /x" goes to the second server started; a
#                  "RAW" block sends its lines as they are, each ending CRLF.
#                  "PARALLEL 20 GET /x" sends 20 at once, and counts the answers.
#                  Cookies the server sets are kept: "<jar>" in a request
#                  becomes them ("Cookie: <jar>"), "<jar:NAME>" one of them as
#                  NAME=value, "<location>" the path of the last redirect,
#                  "<state>" its state parameter, "<body>" the last line of the
#                  last response, and "<csrf>" the last CSRF
#                  token seen (a login page's hidden input, or an XSRF-TOKEN
#                  cookie).
byte_length() { local LC_ALL=C; REPLY=${#1}; }

jar_file="" csrf_file="" resp_file=""
# keep_cookies <response file>: Set-Cookie headers update the jar; a CSRF token
# in the response becomes "<csrf>".
keep_cookies() {
    local line name value token
    while IFS= read -r line; do
        [[ $line =~ ^Set-Cookie:\ ([^=]+)=([^\;]*) ]] || continue
        name=${BASH_REMATCH[1]}
        value=${BASH_REMATCH[2]}
        grep -v "^$name=" "$jar_file" >"$jar_file.new"
        mv "$jar_file.new" "$jar_file"
        [[ -n $value && $line != *"Max-Age=0"* ]] && echo "$name=$value" >>"$jar_file"
        [ "$name" = XSRF-TOKEN ] && [ -n "$value" ] && echo "$value" >"$csrf_file"
    done <"$1"
    line=$(sed -nE '/^$/q; s/^Location: (https?:\/\/[^/]*)?//p' "$1" | tail -1)
    if [ -n "$line" ]; then
        echo "$line" >"$resp_file.location"
        [[ $line =~ [?\&]state=([^\&]*) ]] && echo "${BASH_REMATCH[1]}" >"$resp_file.state"
    fi
    tail -1 "$1" >"$resp_file.body"
    token=$(sed -nE 's/.*name="_csrf" type="hidden" value="([^"]*)".*/\1/p' "$1" | tail -1)
    [ -n "$token" ] && echo "$token" >"$csrf_file"
}

http_one() { # http_one <port...> -- <block lines...>
    local ports=() first idx=1 port req l h headers=() body="" inbody=0
    while [ "$1" != -- ]; do ports+=("$1"); shift; done
    shift
    first=$1
    shift
    if [[ $first =~ ^:([0-9]+)\ (.*)$ ]]; then
        idx=${BASH_REMATCH[1]}
        first=${BASH_REMATCH[2]}
    fi
    port=${ports[$((idx - 1))]:-0}
    echo "### $first"
    local v value
    for v in location state body; do
        value=""
        [ -f "$resp_file.$v" ] && read -r value <"$resp_file.$v"
        value=${value//&/$'\x01'} # Bash 5.2 replaces a & by what matched
        first=${first//<$v>/$value}
        first=${first//$'\x01'/\&}
        for l in "$@"; do
            shift
            l=${l//<$v>/$value}
            set -- "$@" "${l//$'\x01'/\&}"
        done
    done
    if [[ $first =~ ^PARALLEL\ ([0-9]+)\ (.*)$ ]]; then
        local i dir sent=()
        dir=$(mktemp -d)
        for ((i = 0; i < BASH_REMATCH[1]; i++)); do
            http_one "$port" -- "${BASH_REMATCH[2]}" "$@" >"$dir/$i" &
            sent+=($!)
        done
        wait "${sent[@]}"
        # The status and the body's last line of each answer, counted.
        for ((i = 0; i < ${#sent[@]}; i++)); do
            sed -n -e '2p' -e '$!{h;d;}' -e '${x;p;}' "$dir/$i" | paste -sd ' ' -
        done | sort | uniq -c | sed -E 's/^ +//'
        rm -rf "$dir"
        echo
        return
    fi
    local jar="" csrf="" c
    while IFS= read -r c; do jar+="${jar:+; }$c"; done <"$jar_file"
    read -r csrf <"$csrf_file"
    if [ "$first" = RAW ]; then
        req=""
        for l in "$@"; do req+="$l"$'\r\n'; done
    else
        for l in "$@"; do
            l=${l//<jar>/$jar}
            if [[ $l =~ \<jar:([^\>]+)\> ]]; then
                l=${l//"${BASH_REMATCH[0]}"/$(grep "^${BASH_REMATCH[1]}=" "$jar_file")}
            fi
            l=${l//<csrf>/$csrf}
            if [ $inbody = 1 ]; then
                body+="${body:+$'\n'}$l"
            elif [ -z "$l" ]; then
                inbody=1
            else
                headers+=("$l")
            fi
        done
        req="$first HTTP/1.1"$'\r\n'"Host: localhost"$'\r\n'
        for h in ${headers[@]+"${headers[@]}"}; do req+="$h"$'\r\n'; done
        # No $(...) here: Git for Windows' Bash 5.3 fails to parse it.
        byte_length "$body"
        [ $inbody = 1 ] && req+="Content-Length: $REPLY"$'\r\n'
        req+="Connection: close"$'\r\n\r\n'"$body"
    fi
    if exec 3<>"/dev/tcp/127.0.0.1/$port"; then
        printf %s "$req" >&3
        local rf=$resp_file.${BASHPID:-$RANDOM$RANDOM} # PARALLEL requests run at once (Bash 3.2 has no BASHPID)
        timeout 5 cat <&3 | tr -d '\r' | grep -v '^Date: ' >"$rf"
        exec 3<&-
        cat "$rf"
        keep_cookies "$rf"
        rm -f "$rf"
    fi
    echo
}

run_http() { # run_http <spec> <ports...>
    local spec=$1 lines=() line
    shift
    jar_file=$(mktemp) csrf_file=$(mktemp) resp_file=$(mktemp)
    while IFS= read -r line || [ -n "$line" ]; do
        if [ "$line" = "###" ]; then
            [ ${#lines[@]} -gt 0 ] && http_one "$@" -- "${lines[@]}"
            lines=()
        else
            lines+=("$line")
        fi
    done < <(sed '1{/^wait /d;}' "$spec")
    [ ${#lines[@]} -gt 0 ] && http_one "$@" -- "${lines[@]}"
    rm -f "$jar_file" "$csrf_file" "$resp_file" "$resp_file".{location,state,body}
}

# Timestamps, PIDs, ports and startup times vary from run to run.
mask() {
    sed -E -e 's/^[0-9]{4}-[0-9]{2}-[0-9]{2} [0-9]{2}:[0-9]{2}:[0-9]{2}\.[0-9]{3} //' \
        -e 's/with PID [0-9]+/with PID <pid>/' \
        -e 's/in [0-9]+\.[0-9]{3} seconds \(process running for [0-9]+\.[0-9]{3}\)/in <t> seconds (process running for <t>)/' \
        -e 's/(port|Port) [0-9]+/\1 <port>/g' \
        -e 's/"timestamp":"[^"]*"/"timestamp":"<t>"/g' \
        -e 's/127\.0\.0\.1:[0-9]+/127.0.0.1:<port>/g' \
        -e 's/([?&](state|nonce|code_challenge))=[A-Za-z0-9_-]{43}/\1=<\2>/g' \
        -e 's/eyJ[A-Za-z0-9_-]+\.eyJ[A-Za-z0-9_-]+\.[A-Za-z0-9_-]{255}[A-Za-z0-9_-]{87,}/<token>/g' \
        -e 's/JSESSIONID=[0-9A-F]{32}/JSESSIONID=<session>/g' \
        -e 's/XSRF-TOKEN=[0-9a-f-]{36}/XSRF-TOKEN=<token>/g' \
        -e 's/^(Set-Cookie: remember-me=)[A-Za-z0-9+/]{60,}/\1<token>/' \
        -e 's/name="_csrf" type="hidden" value="[^"]*"/name="_csrf" type="hidden" value="<csrf>"/g' \
        -e 's/generated security password: [0-9a-f-]{36}/generated security password: <password>/' \
        "$@"
}

# The projects that the data and codegen tests build as well, those that write
# to the same log directory, and servers on the default port.
needs_part_1() {
    case $1 in
        examples/00_hello|examples/02_modules|tests/run/repositories|tests/run/relations|tests/run/entity_indexes|tests/run/logs_*) return 0 ;;
    esac
    grep -Eq '^ *port *= *8080' "$1/application.toml" && return 0
    ! grep -Eq '^ *port *=' "$1/application.toml" && grep -rqE '@RestController|@EnableWebSecurity' "$1/src"
}
# Part 1 has the shared tests and the database tests: the others take the rest.
mine_or_later() {
    [ "$parts" -eq 1 ] && { selected "$1"; return; }
    selected "$1" || return 1
    turn=$((turn + 1))
    [ $((turn % (parts - 1) + 2)) -eq "$part" ]
}

run_case() { # run_case <project-dir> <meta> [program args...]
    local dir=$1 meta=$2 out err code envs=() sig="" http="" wait_re="waiting for a signal" line
    shift 2
    if needs_part_1 "$dir"; then
        shared "$dir" || return 0
    else
        mine_or_later "$dir" || return 0
    fi
    if [ $windows = 1 ] && [ -f "$meta.signal" ]; then
        echo "SKIP: $dir (no signals on Windows)"
        return
    fi
    [ -f "$meta.env" ] && read -r -a envs <"$meta.env"
    local logs="" f
    [ -f "$meta.logs" ] && read -r logs <"$meta.logs" && rm -rf "$logs"
    [ -f "$meta.signal" ] && read -r sig <"$meta.signal"
    if [ -f "$meta.http" ]; then
        http=$(mktemp)
        sig=${sig:-TERM}
        wait_re="Started .* seconds"
        read -r line <"$meta.http"
        [[ $line == "wait "* ]] && wait_re=${line#wait }
    fi
    out=$(mktemp); err=$(mktemp)
    if [ -n "$sig" ]; then
        # Build first, so the wait below does not include compile time.
        "$COIL" build "$dir" >/dev/null 2>"$err" || { bad "build $dir"; cat "$err"; return; }
        # On Windows the program itself: "run" would compile it again.
        local start=("$COIL" run "$dir" --)
        [ $windows = 1 ] && start=("$(ls "$dir"/build/*.exe | head -1)")
        env ${envs[@]+"${envs[@]}"} "${start[@]}" "$@" >"$out" 2>"$err" &
        local pid=$! tries=0
        # Up to a minute: "run" compiles again, which is slow on a busy machine.
        until grep -Eq "$wait_re" "$out" || ! kill -0 "$pid" 2>/dev/null || [ $tries -ge 1200 ]; do
            sleep 0.05
            tries=$((tries + 1))
        done
        if ! grep -Eq "$wait_re" "$out"; then
            # Not compared: with UPDATE=1 this would become the golden file.
            kill -s KILL "$pid" 2>/dev/null
            wait "$pid" 2>/dev/null
            bad "run $dir (did not start: no \"$wait_re\" in its output)"
            tail -n 20 "$out" "$err"
            rm -f "$out" "$err" ${http:+"$http"}
            return
        fi
        if [ -n "$http" ]; then
            local ports=()
            read -r -a ports < <(grep -oE 'started on port [0-9]+' "$out" | grep -oE '[0-9]+$' | tr '\n' ' ')
            run_http "$meta.http" ${ports[@]+"${ports[@]}"} >"$http" 2>&1
        fi
        kill -s "$sig" "$pid" 2>/dev/null
        wait "$pid"
        code=$?
    else
        env ${envs[@]+"${envs[@]}"} "$COIL" run "$dir" -- "$@" >"$out" 2>"$err"
        code=$?
    fi
    {
        mask "$out"
        if [ -n "$http" ]; then
            echo "--- http"
            mask "$http"
        fi
        echo "--- stderr"
        if [ $windows = 1 ]; then tr -d '\r' <"$err"; else cat "$err"; fi
        echo "--- exit $code"
        if [ -n "$logs" ]; then
            while IFS= read -r f; do
                echo "--- file $f" | sed -E 's/[0-9]{8}/<date>/'
                mask "$f"
            done < <(find "$logs" -type f | sort)
        fi
    } >"$tmp"
    if [ $windows = 1 ] && [ -n "$http" ] && [ "$UPDATE" != 1 ]; then
        # Compare the responses only.
        sed -n '/^--- http$/,/^--- stderr$/p' "$tmp" >"$out"
        sed -n '/^--- http$/,/^--- stderr$/p' "$meta.expected" >"$err"
        compare "run $dir" "$err" "$out"
        rm -f "$out" "$err" "$http"
        return
    fi
    rm -f "$out" "$err" ${http:+"$http"}
    compare "run $dir" "$meta.expected" "$tmp"
}
for app in 00_hello 01_basics 02_modules 04_boot example_coil_app; do
    args=()
    [ -f "tests/examples/$app.args" ] && read -r -a args <"tests/examples/$app.args"
    run_case "examples/$app" "tests/examples/$app" ${args[@]+"${args[@]}"}
done
run_case examples/03_generics tests/examples/03_generics alpha beta
for dir in tests/run/*/; do
    dir=${dir%/}
    args=()
    [ -f "$dir.args" ] && read -r -a args <"$dir.args"
    run_case "$dir" "$dir" ${args[@]+"${args[@]}"}
done

# coil test: the output of each project's tests, without times, and the exit
# code. <dir>.args has more arguments, such as --tests x.
for dir in tests/test/*/; do
    dir=${dir%/}
    mine_or_later "$dir" || continue
    args=()
    [ -f "$dir.args" ] && read -r -a args <"$dir.args"
    out=$(mktemp)
    "$COIL" test "$dir" ${args[@]+"${args[@]}"} >"$out" 2>&1
    code=$?
    {
        mask "$out" | tr -d '\r' | sed -E 's/ \([0-9]+ ms\)$//'
        echo "--- exit $code"
    } >"$tmp"
    rm -f "$out"
    compare "test $dir" "$dir.expected" "$tmp"
done
unset COIL_CXXFLAGS

# coil.data drivers: C++ tests against the runtime headers, compiled like Coil
# programs: with $CXX / $CC, else the Clang in coil, else g++ / gcc. The SQLite
# object is compiled once into build/data or build/data-bundled. The conformance suite always runs
# on SQLite, and on PostgreSQL / MySQL when their servers are reachable:
#   COIL_TEST_PG_URL     default jdbc:postgresql://127.0.0.1:5432/coil_test?user=coil&password=coil
#   COIL_TEST_MYSQL_URL  default jdbc:mysql://127.0.0.1:3306/coil_test?user=coil&password=coil&allowPublicKeyRetrieval=true
# (tests/data/setup-servers.sh creates those databases and users.)
if shared data; then
    data_out=build/data
    data_cxx=${CXX:-g++}
    data_cc=${CC:-gcc}
    if [ -z "${CXX:-}" ] && "$COIL" c++ --version >/dev/null 2>&1; then
        data_out=build/data-bundled${COIL_LIBC:+-$COIL_LIBC}
        data_cxx="$COIL c++"
        data_cc="$COIL cc"
    fi
    data_libs=()
    [ $windows = 1 ] && { data_out+=-windows; data_libs=(-lws2_32); }
    mkdir -p "$data_out"
    sqlite_src=runtime/vendor/sqlite3/sqlite3.c
    if [ ! -f "$data_out/sqlite3.o" ] || [ "$sqlite_src" -nt "$data_out/sqlite3.o" ]; then
        $data_cc -O2 -c -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_THREADSAFE=1 "$sqlite_src" -o "$data_out/sqlite3.o" ||
            bad "compiling sqlite3.c"
    fi
    data_flags=(-std=c++17 -O1 -Wall -Wextra -Werror -pthread -Iruntime/include -Iruntime/vendor/sqlite3)
    for t in unit_test driver_test schema_test; do
        { $data_cxx "${data_flags[@]}" "tests/data/$t.cpp" "$data_out/sqlite3.o" -o "$data_out/$t" ${data_libs[@]+"${data_libs[@]}"} \
            2>"$data_out/$t.log" || echo failed >>"$data_out/$t.log"; } &
    done
    wait
    for t in unit_test driver_test schema_test; do
        [ "$(tail -n 1 "$data_out/$t.log")" = failed ] || continue
        bad "tests/data/$t.cpp does not compile"
        head -30 "$data_out/$t.log"
    done
    data_run() { # <label> <program> [args...]
        local label=$1
        shift
        if "$@" >"$tmp" 2>&1; then ok; else bad "data: $label"; cat "$tmp"; fi
    }
    data_run unit "$data_out/unit_test"
    data_run sqlite "$data_out/driver_test" "jdbc:sqlite::memory:"
    data_run sqlite-schema "$data_out/schema_test" "jdbc:sqlite::memory:"
    data_file=$(mktemp -u "$data_out/file-XXXXXX.db")
    data_run sqlite-file "$data_out/driver_test" "jdbc:sqlite:$data_file"
    rm -f "$data_file"
    # The repositories program gives the same results on every database; only
    # the ids of failed inserts and the databases' own messages differ.
    data_program() { # <program> <url>
        local own='Connected to|could not execute statement|^  Detail: |Row was updated or deleted'
        cat "$data_out/$1.log"
        (cd "tests/run/$1" && DATABASE_URL=$2 "$OLDPWD/$data_bin/$1.exe") >"$data_out/$1.out" 2>&1
        diff <(sed '/^--- stderr$/,$d' "tests/run/$1.expected" | grep -Ev "$own") \
            <(mask "$data_out/$1.out" | tr -d '\r' | grep -Ev "$own")
    }
    # Built once for all servers, two at a time; copies, as other tests use
    # the same build directories.
    data_programs=(repositories relations entity_columns entity_inheritance entity_indexes)
    data_bin=$data_out/bin
    rm -rf "$data_bin"
    mkdir -p "$data_bin"
    if (exec 3<>/dev/tcp/127.0.0.1/5432) 2>/dev/null || (exec 3<>/dev/tcp/127.0.0.1/3306) 2>/dev/null; then
        pids=()
        for p in "${data_programs[@]}"; do
            {
                mkdir "$data_bin/$p.src" && cp -r "tests/run/$p/src" "tests/run/$p/application.toml" "$data_bin/$p.src" &&
                    "$COIL" build "$data_bin/$p.src" >/dev/null &&
                    cp "$(find "$data_bin/$p.src/build" -maxdepth 1 -type f | head -1)" "$data_bin/$p.exe"
            } >"$data_out/$p.log" 2>&1 &
            pids+=($!)
            [ $((${#pids[@]} % 2)) = 0 ] && wait "${pids[@]}"
        done
        wait "${pids[@]}" # the last may not have had a pair
    fi
    data_server() { # <label> <url> <port>
        if (exec 3<>"/dev/tcp/127.0.0.1/$3") 2>/dev/null; then
            data_run "$1" "$data_out/driver_test" "$2"
            data_run "$1-schema" "$data_out/schema_test" "$2"
            for p in "${data_programs[@]}"; do data_run "$1-$p" data_program "$p" "$2"; done
        else
            echo "SKIP: data: $1 (no server on 127.0.0.1:$3)"
        fi
    }
    data_server postgresql "${COIL_TEST_PG_URL:-jdbc:postgresql://127.0.0.1:5432/coil_test?user=coil&password=coil}" 5432
    data_server mysql "${COIL_TEST_MYSQL_URL:-jdbc:mysql://127.0.0.1:3306/coil_test?user=coil&password=coil&allowPublicKeyRetrieval=true}" 3306
fi

# Connections that the HTTP client keeps.
if mine net/pool_test; then
    pool_cxx=${CXX:-g++} pool_libs=()
    [ -z "${CXX:-}" ] && "$COIL" c++ --version >/dev/null 2>&1 && pool_cxx="$COIL c++"
    [ $windows = 1 ] && pool_libs=(-lws2_32)
    pool_dir=$(mktemp -d build/pool-XXXXXX)
    if $pool_cxx -std=c++17 -O1 -Wall -Wextra -Wpedantic -Werror -pthread -Iruntime/include tests/net/pool_test.cpp \
        -o "$pool_dir/pool_test" ${pool_libs[@]+"${pool_libs[@]}"} 2>"$tmp" && "$pool_dir/pool_test" >"$tmp" 2>&1; then
        ok
    else
        bad "tests/net/pool_test.cpp"
        head -30 "$tmp"
    fi
    rm -rf "$pool_dir"
fi

# The HTTPS client, against OpenSSL's server.
if mine https; then
    if openssl version 2>/dev/null | grep -qE '^OpenSSL (1\.1\.1|[3-9])'; then
        net_cxx=${CXX:-g++} net_libs=()
        [ -z "${CXX:-}" ] && "$COIL" c++ --version >/dev/null 2>&1 && net_cxx="$COIL c++"
        [ $windows = 1 ] && net_libs=(-lws2_32)
        net_dir=$(mktemp -d build/net-XXXXXX)
        if ! $net_cxx -std=c++17 -O1 -Wall -Wextra -Wpedantic -Werror -pthread -Iruntime/include tests/net/https_test.cpp \
            -o "$net_dir/https_test" ${net_libs[@]+"${net_libs[@]}"} 2>"$tmp"; then
            bad "tests/net/https_test.cpp does not compile"
            head -30 "$tmp"
        elif bash tests/net/https.sh "$PWD/$net_dir/https_test" >"$tmp" 2>&1; then
            ok
        else
            bad "https"
            cat "$tmp"
        fi
        rm -rf "$net_dir"
    else
        echo "SKIP: https (needs OpenSSL 1.1.1 or later)"
    fi
fi

# The multipart parser and chunk decoder, with input split at every offset.
if mine net/multipart; then
    multipart_cxx=${CXX:-g++} multipart_libs=()
    [ -z "${CXX:-}" ] && "$COIL" c++ --version >/dev/null 2>&1 && multipart_cxx="$COIL c++"
    [ $windows = 1 ] && multipart_libs=(-lws2_32)
    mkdir -p build
    multipart_dir=$(mktemp -d build/net-XXXXXX)
    if ! $multipart_cxx -std=c++17 -O1 -Wall -Wextra -Wpedantic -Werror -pthread -Iruntime/include \
        tests/net/multipart_test.cpp -o "$multipart_dir/multipart_test" \
        ${multipart_libs[@]+"${multipart_libs[@]}"} 2>"$tmp"; then
        bad "tests/net/multipart_test.cpp does not compile"
        head -30 "$tmp"
    elif "$multipart_dir/multipart_test" >"$tmp" 2>&1 </dev/null; then
        ok
    else
        bad "net/multipart"
        cat "$tmp"
    fi
    rm -rf "$multipart_dir"
fi

# Uploads: filters before the body, limits, temporary files (tests/net/uploads.py).
if mine net/uploads; then
    if python3 -c '' </dev/null 2>/dev/null; then
        uploads_server=tests/net/uploads/build/uploads_server
        [ $windows = 1 ] && uploads_server+=.exe
        if ! COIL_CXXFLAGS="-Wall -Wextra -Wpedantic -Werror" "$COIL" build tests/net/uploads >"$tmp" 2>&1; then
            bad "build tests/net/uploads"
            cat "$tmp"
        elif python3 -I tests/net/uploads.py "$uploads_server" >"$tmp" 2>&1 </dev/null; then
            ok
        else
            bad "net/uploads"
            cat "$tmp"
        fi
    else
        echo "SKIP: net/uploads (needs python3)"
    fi
fi

# WebSockets: the protocol, slow and lost clients, shutdown (tests/net/websocket.py).
if mine net/websocket; then
    if python3 -c '' </dev/null 2>/dev/null; then
        websocket_server=tests/net/websocket/build/websocket_server
        [ $windows = 1 ] && websocket_server+=.exe
        if ! COIL_CXXFLAGS="-Wall -Wextra -Wpedantic -Werror" "$COIL" build tests/net/websocket >"$tmp" 2>&1; then
            bad "build tests/net/websocket"
            cat "$tmp"
        elif python3 -I tests/net/websocket.py "$websocket_server" >"$tmp" 2>&1 </dev/null; then
            ok
        else
            bad "net/websocket"
            cat "$tmp"
        fi
    else
        echo "SKIP: net/websocket (needs python3)"
    fi
fi

# The server: slow downloads, streams whose client goes away (tests/net/files.py).
if mine net/files; then
    if python3 -c '' </dev/null 2>/dev/null; then
        files_server=tests/net/files/build/files_server
        [ $windows = 1 ] && files_server+=.exe
        if ! COIL_CXXFLAGS="-Wall -Wextra -Wpedantic -Werror" "$COIL" build tests/net/files >"$tmp" 2>&1; then
            bad "build tests/net/files"
            cat "$tmp"
        elif python3 -I tests/net/files.py "$files_server" >"$tmp" 2>&1 </dev/null; then
            ok
        else
            bad "net/files"
            cat "$tmp"
        fi
    else
        echo "SKIP: net/files (needs python3)"
    fi
fi

# Child processes in a server, and static folders (tests/net/process.py, static.py).
for server in process static; do
    mine "net/$server" || continue
    if ! python3 -c '' </dev/null 2>/dev/null; then
        echo "SKIP: net/$server (needs python3)"
        continue
    fi
    built=()
    projects=($server)
    [ $server = static ] && projects+=(static_only)
    for project in "${projects[@]}"; do
        name=$(sed -n 's/^name = "\(.*\)"/\1/p' tests/net/$project/application.toml)
        [ $windows = 1 ] && name+=.exe
        built+=("tests/net/$project/build/$name")
        COIL_CXXFLAGS="-Wall -Wextra -Wpedantic -Werror" "$COIL" build tests/net/$project >"$tmp" 2>&1 ||
            { bad "build tests/net/$project"; cat "$tmp"; }
    done
    if python3 -I tests/net/$server.py "${built[@]}" >"$tmp" 2>&1 </dev/null; then
        ok
    else
        bad "net/$server"
        cat "$tmp"
    fi
done

# coil lsp, the server editors talk to, and the annotation arguments that
# completion offers, which must be those that the compiler takes.
for script in tests/lsp/lsp.py tests/ide/args.py; do
    mine_or_later "$script" || continue
    if ! python3 -c '' </dev/null 2>/dev/null; then
        echo "SKIP: $script (needs python3)"
    elif python3 -I "$script" "$COIL" >"$tmp" 2>&1 </dev/null; then
        ok
    else
        bad "$script"
        cat "$tmp"
    fi
done

# [logs]: rotation and retention, with made-up times.
if shared logs; then
    logs_cxx=${CXX:-g++}
    [ -z "${CXX:-}" ] && "$COIL" c++ --version >/dev/null 2>&1 && logs_cxx="$COIL c++"
    logs_libs=()
    [ $windows = 1 ] && logs_libs=(-lws2_32)
    logs_dir=build/logs-unit
    rm -rf "$logs_dir"
    mkdir -p "$logs_dir"
    if $logs_cxx -std=c++17 -O1 -Wall -Wextra -Werror -pthread -Iruntime/include tests/logs/logs_test.cpp \
        -o "$logs_dir/logs_test" ${logs_libs[@]+"${logs_libs[@]}"} 2>"$tmp" && (cd "$logs_dir" && ./logs_test) >"$tmp" 2>&1; then
        ok
    else
        bad "tests/logs/logs_test.cpp"
        head -30 "$tmp"
    fi
    rm -rf "$logs_dir"
fi

# With the bundled toolchain on Linux, musl programs are static: they name no
# loader. COIL_LIBC picks the C library for the other tests, too.
if shared libc && [ -z "${CXX:-}" ] && [ "$(uname -s)" = Linux ] && "$COIL" c++ --version >/dev/null 2>&1; then
    if COIL_LIBC=musl "$COIL" build examples/00_hello >"$tmp" 2>&1 &&
       ! grep -aqE '/ld-(linux|musl)' examples/00_hello/build/00_hello; then
        ok
    else
        bad "00_hello is not a static program with COIL_LIBC=musl"
        cat "$tmp"
    fi
    COIL_LIBC=bionic "$COIL" build examples/00_hello >/dev/null 2>&1 && bad "unknown COIL_LIBC is accepted" || ok
fi

# CLI behaviour.
if shared cli; then
    "$COIL" --version | grep -q '^coil ' && ok || bad "--version"
    "$COIL" >/dev/null 2>&1; [ $? -eq 2 ] && ok || bad "no args should exit 2"
    "$COIL" frobnicate >/dev/null 2>&1; [ $? -eq 2 ] && ok || bad "unknown command should exit 2"
    "$COIL" lex tests/does-not-exist.cl >/dev/null 2>&1; [ $? -eq 2 ] && ok || bad "missing file should exit 2"
    # Colour is for terminals only: script(1) from util-linux has one to offer.
    "$COIL" frobnicate 2>&1 | grep -q "^\[ERROR\] unknown command 'frobnicate'" && ok || bad "error tag in a pipe"
    if script --version 2>/dev/null | grep -q util-linux; then
        in_terminal() { script -qec "$1 $COIL frobnicate" /dev/null </dev/null; }
        in_terminal 'env -u NO_COLOR TERM=xterm' | grep -qF $'[\033[1;31mERROR\033[0m] unknown' && ok || bad "error tag in a terminal"
        in_terminal 'env NO_COLOR=1 TERM=xterm' | grep -qF '[ERROR] unknown' && ok || bad "error tag with NO_COLOR"
    fi
    "$COIL" build tests >/dev/null 2>&1; [ $? -eq 2 ] && ok || bad "non-project dir should exit 2"
fi

# coil init: in a temporary directory, which must not be in a git repository.
if shared cli/init; then
    init_dir=$(mktemp -d)
    [ $windows = 1 ] && init_dir=$(cygpath -m "$init_dir")
    # init <expected exit code> <arguments...>: output in $tmp.
    init() {
        local want=$1 code
        shift
        "$COIL" init "$@" >"$tmp" 2>&1 </dev/null
        code=$?
        [ $code -eq "$want" ] && ok || { bad "init $* exited $code (expected $want)"; cat "$tmp"; }
    }
    has() { [ -e "$init_dir/$1" ] && ok || bad "init did not create $1"; }

    init 0 "$init_dir/new/my-service"
    has new/my-service/.git
    has new/my-service/src/myservice/MyServiceApp.cl
    [ "$(cat "$init_dir/new/my-service/.gitignore")" = /build/ ] && ok || bad "init .gitignore"
    "$COIL" run "$init_dir/new/my-service" 2>&1 | grep -q 'myservice.MyServiceApp : Hello from Coil' && ok ||
        bad "init: the new project does not run"
    [ -z "$(git -C "$init_dir/new/my-service" status --porcelain build)" ] && ok || bad "init: build/ is not ignored"

    # No second repository inside one, and none with --no-git.
    init 0 "$init_dir/new/my-service/inner"
    [ ! -e "$init_dir/new/my-service/inner/.git" ] && ok || bad "init made a repository in a repository"
    for flag in --no-git -ng; do
        init 0 $flag "$init_dir/plain$flag"
        [ ! -e "$init_dir/plain$flag/.git" ] && ok || bad "init $flag made a repository"
    done
    PATH=/nonexistent init 0 "$init_dir/without-git"
    grep -q '^\[WARNING:\] cannot run git' "$tmp" && ok || bad "init without git should warn"

    # Files that exist are kept.
    init 2 "$init_dir/new/my-service"
    mkdir -p "$init_dir/code/src/a" "$init_dir/files"
    echo 'module a;' >"$init_dir/code/src/a/A.cl"
    init 2 -ng "$init_dir/code"
    [ ! -e "$init_dir/code/application.toml" ] && ok || bad "init changed a directory with code"
    printf '*.log' >"$init_dir/files/.gitignore"
    init 0 -ng "$init_dir/files"
    [ "$(cat "$init_dir/files/.gitignore")" = $'*.log\n/build/' ] && ok || bad "init .gitignore was not kept"
    init 2 "$init_dir/files/.gitignore"
    init 2 --wbe "$init_dir/typo"
    init 2 "$init_dir/one" "$init_dir/two"
    [ ! -e "$init_dir/typo" ] && [ ! -e "$init_dir/one" ] && ok || bad "init with wrong arguments created a directory"

    # Names that can't be a package or a program as they are.
    for name in 2048 coil std gen notes-app 'My Shop' '.x_y.' 'héé'; do
        init 0 -ng --web "$init_dir/names/$name"
        case $name in std|notes-app) want=0 ;; *) want=1 ;; esac
        [ "$(grep -c '^\[WARNING:\] ' "$tmp")" = $want ] && ok || { bad "init: warnings for '$name'"; cat "$tmp"; }
        "$COIL" check "$init_dir/names/$name" >"$tmp" 2>&1 && ok || { bad "init: '$name' does not compile"; cat "$tmp"; }
    done
    has names/notes-app/src/notesapp/NotesApp.cl
    has names/2048/src/app2048/App2048App.cl
    grep -q '^name = "My-Shop"' "$init_dir/names/My Shop/application.toml" && ok || bad "init: name of 'My Shop'"
    for name in gen std; do
        "$COIL" build "$init_dir/names/$name" >"$tmp" 2>&1 && ok || { bad "init: '$name' does not build"; cat "$tmp"; }
    done

    # A keyword is refused, before anything is created.
    for name in class New 'im-port' switch/ enum/.; do
        init 2 -ng "$init_dir/keywords/$name"
        grep -q 'is a keyword' "$tmp" && ok || bad "init: error for '$name'"
    done
    [ ! -e "$init_dir/keywords" ] && ok || bad "init created a directory named by a keyword"

    # The current directory is the default.
    mkdir "$init_dir/here"
    init_coil=$COIL
    [[ $COIL == */* && $COIL != /* && $COIL != ?:* ]] && init_coil=$PWD/$COIL
    (cd "$init_dir/here" && "$init_coil" init -ng) >"$tmp" 2>&1 && ok || bad "init in the current directory"
    has here/src/here/HereApp.cl
    rm -rf "$init_dir"
fi

echo "tests: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
