#!/usr/bin/env bash
# https.sh <https_test binary>: runs it against `openssl s_server`, with a CA
# and certificates made here. Needs OpenSSL 1.1.1 or later.
set -u
export MSYS_NO_PATHCONV=1
bin=$1
dir=$(mktemp -d)
native=$dir
command -v cygpath >/dev/null && native=$(cygpath -m "$dir")
pids=()
trap '[ ${#pids[@]} -gt 0 ] && kill "${pids[@]}" 2>/dev/null; rm -rf "$dir"' EXIT
cd "$dir" || exit 1

quiet() { "$@" >>log 2>&1 || { echo "failed: $*"; tail -5 log; exit 1; }; }
ec="-newkey ec -pkeyopt ec_paramgen_curve:P-256"
make() { # make <name> <issuer or "self"> <key options> <extensions, one per line>
    local name=$1 issuer=$2 key=$3 ext=$4
    printf '%s\n' "$ext" >"$name.ext"
    # shellcheck disable=SC2086
    quiet openssl req -new $key -nodes -keyout "$name.key" -out "$name.csr" -subj "/CN=$name" -config empty.cnf
    if [ "$issuer" = self ]; then
        quiet openssl x509 -req -in "$name.csr" -signkey "$name.key" -days 30 -extfile "$name.ext" -out "$name.pem" ${digest:-}
    else
        quiet openssl x509 -req -in "$name.csr" -CA "$issuer.pem" -CAkey "$issuer.key" -set_serial $((RANDOM + 1)) \
            -days ${days:-30} -extfile "$name.ext" -out "$name.pem" ${digest:-}
    fi
}
printf '[req]\ndistinguished_name=dn\n[dn]\n' >empty.cnf
ca=$'basicConstraints=critical,CA:TRUE\nkeyUsage=critical,keyCertSign'
local=$'subjectAltName=DNS:localhost,IP:127.0.0.1\nextendedKeyUsage=serverAuth'
make root self "-newkey ec -pkeyopt ec_paramgen_curve:P-384" "$ca"
make stranger self "$ec" "$ca"
make middle root "-newkey rsa:2048" "$ca,cRLSign"
make short root "$ec" $'basicConstraints=critical,CA:TRUE,pathlen:0\nkeyUsage=critical,keyCertSign'
make below short "$ec" "$ca"
make narrow root "$ec" "$ca"$'\nnameConstraints=critical,permitted;DNS:example.com'
make plain root "$ec" "basicConstraints=CA:FALSE"
make ec root "$ec" "$local"
make rsa middle "-newkey rsa:2048" "$local"
make p384 middle "-newkey ec -pkeyopt ec_paramgen_curve:P-384" "$local"
make unknown stranger "$ec" "$local"
make other root "$ec" $'subjectAltName=DNS:example.com,DNS:*.localhost'
make client root "$ec" $'subjectAltName=DNS:localhost\nextendedKeyUsage=clientAuth'
make deep below "$ec" "$local"
make outside narrow "$ec" "$local"
make forged plain "$ec" "$local"
# Expired: newer OpenSSL takes dates, older ones a negative number of days.
(days="1 -not_before 20200101000000Z -not_after 20200102000000Z"; make old root "$ec" "$local") >/dev/null 2>&1 ||
    (days=-1; make old root "$ec" "$local") >/dev/null 2>&1
digest=-sha1 make sha1 root "$ec" "$local"

cat below.pem short.pem >chain.pem
args=()
serve() { # serve <case> <expected> <s_server options...>
    local name=$1 want=$2 port try
    shift 2
    for try in 1 2 3 4 5; do
        port=$((20000 + RANDOM % 30000))
        # -www answers every GET with a page about the connection.
        openssl s_server -accept "127.0.0.1:$port" -www -quiet "$@" >"$name.out" 2>&1 </dev/null &
        pids+=($!)
        for _ in $(seq 100); do
            (exec 3<>"/dev/tcp/127.0.0.1/$port") 2>/dev/null && break 2
            kill -0 $! 2>/dev/null || break
            sleep 0.05
        done
    done
    args+=("https://${host:-localhost}:$port/$name" "$want")
}
cert() { echo -cert "$1.pem" -key "$1.key"; }
t13="-tls1_3"
# shellcheck disable=SC2046
{
    serve ec "200 " $(cert ec) $t13
    host=127.0.0.1 serve ip "200 " $(cert ec) $t13
    serve rsa "200 " $(cert rsa) -cert_chain middle.pem $t13
    serve p384 "200 " $(cert p384) -cert_chain middle.pem $t13
    serve asks "200 " $(cert ec) $t13 -verify 1
    serve no_chain "not signed by an authority" $(cert rsa) $t13
    serve stranger "not signed by an authority" $(cert unknown) $t13
    serve path_length "not signed by an authority" $(cert deep) -cert_chain chain.pem $t13
    serve constraints "not signed by an authority" $(cert outside) -cert_chain narrow.pem $t13
    serve not_a_ca "not signed by an authority" $(cert forged) -cert_chain plain.pem $t13
    serve sha1 "error: " $(cert sha1) $t13
    serve name "is not for 'localhost'" $(cert other) $t13
    serve client "not for a server" $(cert client) $t13
    serve tls12 "has to support TLS 1.3" $(cert ec) -tls1_2
    serve group "refused the handshake" $(cert ec) $t13 -groups P-384
    serve cipher "refused the handshake" $(cert ec) $t13 -ciphersuites TLS_AES_256_GCM_SHA384
}
[ -s old.pem ] && openssl x509 -in old.pem -noout -checkend 0 >/dev/null || serve old "has expired" $(cert old) $t13
SSL_CERT_FILE="$native/root.pem" "$bin" "${args[@]}"
