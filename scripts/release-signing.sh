#!/usr/bin/env bash
# The release signing guard of `just build-release`. The key never lives in the repository: it
# comes from four environment variables, and a release APK is only ever built signed with it. The certificate it
# must be signed with is pinned in release-cert.sha256 at the repository root: the SHA-256 digest of the release
# certificate, one line of 64 lowercase hex digits without colons (the form apksigner prints). Until the owner
# commits it, every release build stops.
#   check-env     On the host, before the build: every variable is set, the keystore is a readable file and the pin
#                 is there in its canonical form. Without them the build stops here, so no unsigned or debug-signed
#                 APK is ever made for publishing. It names the missing variables and never prints a value.
#   verify <apk>  In the build image, after the build: apksigner verifies the APK, its certificate is not the Android
#                 debug one, and every signer's certificate digest is the pinned one.
# AIRCAST_APKSIGNER is the apksigner command (default: the one of the build image's build tools) and
# AIRCAST_RELEASE_CERT_FILE the pin file (default: release-cert.sha256 at the repository root); tests change them.
# Exits 1 when a check fails, 2 on a usage error.

set -euo pipefail

variables=(AIRCAST_RELEASE_KEYSTORE AIRCAST_RELEASE_KEYSTORE_PASSWORD AIRCAST_RELEASE_KEY_ALIAS AIRCAST_RELEASE_KEY_PASSWORD)

pin_file="${AIRCAST_RELEASE_CERT_FILE:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/release-cert.sha256}"
how_to_pin="get it with \`keytool -list -v -storetype PKCS12 -keystore <keystore> -alias moonie-aircast\`: its SHA256 line, colons removed, in lowercase, written alone on the first line of release-cert.sha256"

usage() {
    echo "usage: release-signing.sh check-env | verify <apk>" >&2
    exit 2
}

check_env() {
    local name missing=()
    for name in "${variables[@]}"; do
        [ -n "${!name:-}" ] || missing+=("$name")
    done
    if [ "${#missing[@]}" -gt 0 ]; then
        echo "release-signing: the release key is not configured; set ${missing[*]}: the keystore path (a PKCS12 file), its password, the key alias moonie-aircast and the key password." >&2
        echo "release-signing: a release APK is never built unsigned or with the debug key." >&2
        exit 1
    fi
    if [ ! -f "$AIRCAST_RELEASE_KEYSTORE" ] || [ ! -r "$AIRCAST_RELEASE_KEYSTORE" ]; then
        echo "release-signing: AIRCAST_RELEASE_KEYSTORE is not a readable file." >&2
        exit 1
    fi
    pinned_digest >/dev/null
    echo "release-signing: the release key is configured."
}

# Prints the pinned digest, or stops when the pin is missing, empty or not in its canonical form. The colon or
# uppercase forms keytool prints are refused, with the canonical form to write instead: the tracked file has one
# spelling only, so a change of it is always a change of the key.
pinned_digest() {
    local content normalised
    if [ ! -f "$pin_file" ] || ! content="$(cat "$pin_file")" || [ -z "${content//[[:space:]]/}" ]; then
        echo "release-signing: no pinned release certificate in $(basename "$pin_file"); commit the SHA-256 digest of the release certificate there, as one line of lowercase hex without colons; $how_to_pin." >&2
        exit 1
    fi
    if [[ "$content" =~ ^[0-9a-f]{64}$ ]]; then
        printf '%s' "$content"
        return
    fi
    normalised="$(printf '%s' "$content" | tr -d ': \t' | tr 'A-F' 'a-f')"
    if [[ "$normalised" =~ ^[0-9a-f]{64}$ ]]; then
        echo "release-signing: $(basename "$pin_file") is not in its canonical form; write it as $normalised (lowercase hex, no colons)." >&2
    else
        echo "release-signing: $(basename "$pin_file") is not a SHA-256 digest (one line of 64 lowercase hex digits); $how_to_pin." >&2
    fi
    exit 1
}

apksigner_cmd() {
    if [ -n "${AIRCAST_APKSIGNER:-}" ]; then
        printf '%s' "$AIRCAST_APKSIGNER"
        return
    fi
    local found
    for found in "${ANDROID_HOME:-/nonexistent}"/build-tools/*/apksigner; do
        if [ -x "$found" ]; then
            printf '%s' "$found"
            return
        fi
    done
    echo "release-signing: no apksigner under ANDROID_HOME/build-tools" >&2
    exit 1
}

verify() {
    local apk="$1" signer report pin digests digest
    [ -f "$apk" ] || { echo "release-signing: no APK at $apk" >&2; exit 1; }
    pin="$(pinned_digest)"
    signer="$(apksigner_cmd)"
    # shellcheck disable=SC2086 # the apksigner command is words on purpose (tests pass "bash fake")
    if ! report="$($signer verify --print-certs "$apk" 2>&1)"; then
        printf '%s\n' "$report" >&2
        echo "release-signing: $apk is not validly signed" >&2
        exit 1
    fi
    printf '%s\n' "$report"
    if ! printf '%s\n' "$report" | grep -q 'certificate DN: '; then
        echo "release-signing: apksigner reported no signer certificate for $apk" >&2
        exit 1
    fi
    if printf '%s\n' "$report" | grep -q 'certificate DN: .*CN=Android Debug'; then
        echo "release-signing: $apk is signed with the Android debug key, never published" >&2
        exit 1
    fi
    digests="$(printf '%s\n' "$report" | sed -n 's/^Signer #[0-9][0-9]* certificate SHA-256 digest: *\([0-9A-Fa-f]*\) *$/\1/p' | tr 'A-F' 'a-f')"
    if [ -z "$digests" ]; then
        echo "release-signing: apksigner reported no certificate SHA-256 digest for $apk" >&2
        exit 1
    fi
    while IFS= read -r digest; do
        if [ "$digest" != "$pin" ]; then
            echo "release-signing: $apk is signed by the certificate $digest, not the pinned release certificate $pin (release-cert.sha256)" >&2
            exit 1
        fi
    done <<<"$digests"
    echo "release-signing: $apk is signed with the release key; its certificate matches the pinned release certificate."
}

[ "$#" -ge 1 ] || usage
case "$1" in
    check-env)
        [ "$#" -eq 1 ] || usage
        check_env
        ;;
    verify)
        [ "$#" -eq 2 ] && [ -n "$2" ] || usage
        verify "$2"
        ;;
    *) usage ;;
esac
