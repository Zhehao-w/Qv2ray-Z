#!/usr/bin/env bash
set -euo pipefail

xray=${1:?Usage: validate-xray-compatibility.sh /path/to/xray}
fixtures="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../xray-fixtures" && pwd)"
temporary="$(mktemp -d)"
trap 'rm -rf -- "$temporary"' EXIT

validate() {
    echo "Validating ${1##*/}"
    "$xray" run -test -c "$1"
}

assert_fixture() {
    local config=$1 assertion=$2
    shift 2
    if ! jq -e "$@" ".outbounds[0] | ($assertion)" "$config" > /dev/null; then
        echo "::error file=$config::Unexpected Xray fixture structure."
        exit 1
    fi
    validate "$config"
}

reject() {
    local config=$1 output
    echo "Expecting rejection of ${config##*/}" >&2
    if output=$("$xray" run -test -c "$config" 2>&1); then
        echo "::error::Xray unexpectedly accepted ${config##*/}." >&2
        printf '%s\n' "$output" >&2
        return 1
    fi
    printf '%s\n' "$output"
}

"$xray" version
help_text="$("$xray" help run 2>&1)"
if [[ "$help_text" != *-test* ]]; then
    echo "::error::Xray help does not list the config-validation option."
    exit 1
fi

for security in tls reality; do
    assert_fixture "$fixtures/vless-$security-vision.json" '
        .protocol == "vless"
        and .settings.vnext[0].users[0].encryption == "none"
        and .settings.vnext[0].users[0].flow == "xtls-rprx-vision"
        and .streamSettings.network == "tcp"
        and .streamSettings.security == $security
        and (.streamSettings[$security + "Settings"].serverName | length > 0)
        and (if $security == "tls" then
            (.streamSettings | has("xtlsSettings") | not)
        else
            .streamSettings.realitySettings
            | .fingerprint == "chrome"
            and (.password | length > 0)
            and (has("publicKey") | not)
            and .shortId == "0123456789abcdef"
            and .spiderX == "/"
        end)' --arg security "$security"

    assert_fixture "$fixtures/vless-$security-xhttp.json" '
        .protocol == "vless"
        and .settings.vnext[0].users[0].encryption == "none"
        and (.settings.vnext[0].users[0] | has("flow") | not)
        and .streamSettings.network == "xhttp"
        and .streamSettings.security == $security
        and (.streamSettings[$security + "Settings"].serverName | length > 0)
        and ($security == "tls" or .streamSettings.realitySettings.fingerprint == "chrome")
        and .streamSettings.xhttpSettings.path == "/xhttp"
        and .streamSettings.xhttpSettings.mode == "auto"
        and .streamSettings.xhttpSettings.extra.xPaddingBytes == "100-1000"' --arg security "$security"
done

for network in tcp xhttp; do
    config="$fixtures/vless-reality-finalmask.json"
    if [[ "$network" == xhttp ]]; then
        config="$fixtures/vless-reality-xhttp-finalmask.json"
    fi
    assert_fixture "$config" '
        .protocol == "vless"
        and .streamSettings.network == $network
        and .streamSettings.security == "reality"
        and ($network == "tcp" or .streamSettings.xhttpSettings.mode == "auto")
        and (.streamSettings.finalmask.tcp[0]
             | .type == "fragment"
             and .settings.packets == "tlshello"
             and .settings.length == "3-5"
             and .settings.delay == "10-20")' --arg network "$network"
done

assert_fixture "$fixtures/hysteria2-client.json" '
    .protocol == "hysteria"
    and .settings.version == 2
    and .streamSettings.network == "hysteria"
    and .streamSettings.security == "tls"
    and (.streamSettings.tlsSettings.serverName | length > 0)
    and .streamSettings.hysteriaSettings.version == 2
    and (.streamSettings.hysteriaSettings.auth | length > 0)
    and any(.streamSettings.finalmask.udp[];
            .type == "salamander" and (.settings.password | length > 0))
    and any(.streamSettings.finalmask.udp[];
            .type == "udphop" and .settings.mode == "intervalRemote" and .settings.remotePorts == "443,5000-5010")'

verify="$("$xray" mldsa65 | awk '/^Verify: / { sub(/^Verify: /, ""); print; exit }')"
if [[ -z "$verify" ]]; then
    echo "::error::Xray did not generate an ML-DSA-65 verification key."
    exit 1
fi
reality="$fixtures/vless-reality-vision.json"
tls="$fixtures/vless-tls-vision.json"
jq --arg verify "$verify" '.outbounds[0].streamSettings.realitySettings.mldsa65Verify = $verify' \
    "$reality" > "$temporary/vless-reality-vision-mldsa65.json"
validate "$temporary/vless-reality-vision-mldsa65.json"

printf '{ invalid json\n' > "$temporary/invalid.json"
diagnostic="$(reject "$temporary/invalid.json")"
if [[ -z "${diagnostic//[[:space:]]/}" ]]; then
    echo "::error::Xray returned no diagnostic for an invalid config."
    exit 1
fi
printf '%s\n' "$diagnostic"

jq '.outbounds[0].streamSettings.security = "xtls"
    | .outbounds[0].streamSettings.xtlsSettings = .outbounds[0].streamSettings.tlsSettings
    | del(.outbounds[0].streamSettings.tlsSettings)' "$tls" > "$temporary/legacy-xtls.json"
reject "$temporary/legacy-xtls.json"

jq '.outbounds[0].settings.vnext[0].users[0].flow = "xtls-rprx-splice"' "$reality" > "$temporary/legacy-flow.json"
reject "$temporary/legacy-flow.json"

jq '.outbounds[0].streamSettings.tlsSettings.allowInsecure = true' "$tls" > "$temporary/allow-insecure.json"
reject "$temporary/allow-insecure.json"
