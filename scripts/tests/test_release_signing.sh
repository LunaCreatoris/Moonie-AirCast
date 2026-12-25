#!/usr/bin/env bash
# scripts/release-signing.sh: check-env stops a release build when any of the four key variables is missing or the
# keystore is not a file, names what is missing and never prints a value; both refuse until release-cert.sha256 pins
# the release certificate in its one canonical form; verify passes an APK signed with the pinned certificate only,
# never one signed with another key, with the debug key, or not validly signed.

# shellcheck source=lib.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib.sh"
signing="$REPO_ROOT/scripts/release-signing.sh"

expect_fail "no command" bash "$signing"
expect_output "no command" "usage: release-signing.sh"
expect_fail "unknown command" bash "$signing" sign
expect_output "unknown command" "usage: release-signing.sh"

# The tracked pin is empty until the owner commits the digest, then exactly one canonical digest line.
pin_file="$REPO_ROOT/release-cert.sha256"
[ -f "$pin_file" ] || fail "release-cert.sha256 is not at the repository root"
if [ -s "$pin_file" ]; then
    grep -qxE '[0-9a-f]{64}' "$pin_file" && [ "$(wc -l <"$pin_file")" -eq 1 ] \
        || fail "release-cert.sha256 must be one line: 64 lowercase hex digits, no colons"
fi

# The tests pin their own certificate.
release_digest="0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
other_digest="fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210"
pin="$TEST_TMP/pin dir/release-cert.sha256"
mkdir -p "$(dirname "$pin")"
printf '%s\n' "$release_digest" >"$pin"
export AIRCAST_RELEASE_CERT_FILE="$pin"

keystore="$TEST_TMP/release keystore.p12"
printf 'not a real key' >"$keystore"
secret_store="store-pw-$RANDOM"
secret_key="key-pw-$RANDOM"
full_env=(
    "AIRCAST_RELEASE_KEYSTORE=$keystore"
    "AIRCAST_RELEASE_KEYSTORE_PASSWORD=$secret_store"
    "AIRCAST_RELEASE_KEY_ALIAS=moonie-aircast"
    "AIRCAST_RELEASE_KEY_PASSWORD=$secret_key"
)
no_values() {
    if grep -qF -e "$secret_store" -e "$secret_key" "$TEST_TMP/out"; then
        cat "$TEST_TMP/out" >&2
        fail "$1: a password was printed"
    fi
}

expect_ok "all set" env -u AIRCAST_APKSIGNER "${full_env[@]}" bash "$signing" check-env
expect_output "all set" "the release key is configured"
no_values "all set"

# Each variable missing, or empty, stops the build and is named.
for name in AIRCAST_RELEASE_KEYSTORE AIRCAST_RELEASE_KEYSTORE_PASSWORD AIRCAST_RELEASE_KEY_ALIAS AIRCAST_RELEASE_KEY_PASSWORD; do
    others=()
    for pair in "${full_env[@]}"; do
        [ "${pair%%=*}" = "$name" ] || others+=("$pair")
    done
    expect_fail "$name unset" env -u "$name" "${others[@]}" bash "$signing" check-env
    expect_output "$name unset" "set $name"
    expect_output "$name unset" "never built unsigned or with the debug key"
    no_values "$name unset"
    expect_fail "$name empty" env "${full_env[@]}" "$name=" bash "$signing" check-env
    expect_output "$name empty" "$name"
done
expect_fail "none set" env -u AIRCAST_RELEASE_KEYSTORE -u AIRCAST_RELEASE_KEYSTORE_PASSWORD \
    -u AIRCAST_RELEASE_KEY_ALIAS -u AIRCAST_RELEASE_KEY_PASSWORD bash "$signing" check-env
expect_output "none set" "set AIRCAST_RELEASE_KEYSTORE AIRCAST_RELEASE_KEYSTORE_PASSWORD AIRCAST_RELEASE_KEY_ALIAS AIRCAST_RELEASE_KEY_PASSWORD"

# The keystore must be a file.
expect_fail "keystore missing" env "${full_env[@]}" "AIRCAST_RELEASE_KEYSTORE=$TEST_TMP/nothing.p12" bash "$signing" check-env
expect_output "keystore missing" "AIRCAST_RELEASE_KEYSTORE is not a readable file"
expect_fail "keystore is a folder" env "${full_env[@]}" "AIRCAST_RELEASE_KEYSTORE=$TEST_TMP" bash "$signing" check-env
expect_output "keystore is a folder" "AIRCAST_RELEASE_KEYSTORE is not a readable file"

# The pin is checked before the build: missing, empty, or not in its canonical form (lowercase hex, no colons, as
# apksigner prints it), it stops the build and says how to get the digest. A colon or uppercase form is refused,
# with the canonical form to write instead, so the tracked file has one spelling only.
pin_fails() {
    local label="$1" text="$2"
    expect_fail "$label" env "${full_env[@]}" bash "$signing" check-env
    expect_output "$label" "$text"
    # The canonical-form message gives the digest to write; the others say how to get it
    case "$text" in
        "write it as"*) ;;
        *) expect_output "$label" "keytool -list -v" ;;
    esac
}
mv "$pin" "$pin.kept"
pin_fails "pin missing" "no pinned release certificate"
: >"$pin"
pin_fails "pin empty" "no pinned release certificate"
printf '\n\n' >"$pin"
pin_fails "pin blank" "no pinned release certificate"
upper="$(printf '%s' "$release_digest" | tr 'a-f' 'A-F')"
printf '%s\n' "$upper" >"$pin"
pin_fails "pin uppercase" "write it as $release_digest"
printf '%s\n' "$release_digest" | sed 's/../&:/g; s/:$//' >"$pin"
pin_fails "pin with colons" "write it as $release_digest"
printf '%s\n' "${release_digest:0:63}" >"$pin"
pin_fails "pin too short" "is not a SHA-256 digest"
printf '%s\n%s\n' "$release_digest" "$other_digest" >"$pin"
pin_fails "pin two lines" "is not a SHA-256 digest"
printf '%s' "$release_digest" >"$pin"
expect_ok "pin without final newline" env "${full_env[@]}" bash "$signing" check-env
printf '%s\r\n' "$release_digest" >"$pin"
pin_fails "pin with CRLF" "is not a SHA-256 digest"
mv "$pin.kept" "$pin"
expect_ok "pin restored" env "${full_env[@]}" bash "$signing" check-env

# verify: a fake apksigner answers what FAKE_SIGNER says.
cat >"$TEST_TMP/apksigner" <<'FAKE'
#!/usr/bin/env bash
echo "$*" >>"$TEST_TMP/apksigner-calls"
case "$FAKE_SIGNER" in
    release) echo "Signer #1 certificate DN: CN=Moonie AirCast, O=Release"; echo "Signer #1 certificate SHA-256 digest: $RELEASE_DIGEST" ;;
    other) echo "Signer #1 certificate DN: CN=Moonie AirCast, O=Release"; echo "Signer #1 certificate SHA-256 digest: $OTHER_DIGEST" ;;
    two) echo "Signer #1 certificate DN: CN=Moonie AirCast"; echo "Signer #1 certificate SHA-256 digest: $RELEASE_DIGEST"
         echo "Signer #2 certificate DN: CN=Someone Else"; echo "Signer #2 certificate SHA-256 digest: $OTHER_DIGEST" ;;
    nodigest) echo "Signer #1 certificate DN: CN=Moonie AirCast, O=Release" ;;
    debug) echo "Signer #1 certificate DN: C=US, O=Android, CN=Android Debug"; echo "Signer #1 certificate SHA-256 digest: $RELEASE_DIGEST" ;;
    silent) echo "Verifies" ;;
    broken) echo "DOES NOT VERIFY" >&2; echo "ERROR: Missing META-INF/MANIFEST.MF" >&2; exit 1 ;;
esac
FAKE
export AIRCAST_APKSIGNER="bash $TEST_TMP/apksigner" RELEASE_DIGEST="$release_digest" OTHER_DIGEST="$other_digest"
apk="$TEST_TMP/out dir/app.apk"
mkdir -p "$(dirname "$apk")"
echo apk >"$apk"

expect_fail "verify without APK" bash "$signing" verify
expect_output "verify without APK" "usage: release-signing.sh"
expect_fail "verify missing APK" env FAKE_SIGNER=release bash "$signing" verify "$TEST_TMP/none.apk"
expect_output "verify missing APK" "no APK at"

expect_ok "release key" env FAKE_SIGNER=release bash "$signing" verify "$apk"
expect_output "release key" "signed with the release key"
[ "$(tail -n 1 "$TEST_TMP/apksigner-calls")" = "verify --print-certs $apk" ] \
    || fail "wrong apksigner call: $(tail -n 1 "$TEST_TMP/apksigner-calls")"

expect_output "release key" "matches the pinned release certificate"

# Signed, but not by the pinned certificate: refused, both digests named.
expect_fail "other key" env FAKE_SIGNER=other bash "$signing" verify "$apk"
expect_output "other key" "not the pinned release certificate"
expect_output "other key" "$other_digest"
expect_output "other key" "$release_digest"
expect_fail "a second signer" env FAKE_SIGNER=two bash "$signing" verify "$apk"
expect_output "a second signer" "not the pinned release certificate"
expect_fail "no digest" env FAKE_SIGNER=nodigest bash "$signing" verify "$apk"
expect_output "no digest" "reported no certificate SHA-256 digest"
# apksigner's digest is compared in lowercase, whatever case it prints.
cat >"$TEST_TMP/apksigner-upper" <<'FAKE'
#!/usr/bin/env bash
echo "Signer #1 certificate DN: CN=Moonie AirCast"
echo "Signer #1 certificate SHA-256 digest: $(printf '%s' "$RELEASE_DIGEST" | tr 'a-f' 'A-F')"
FAKE
expect_ok "uppercase report" env AIRCAST_APKSIGNER="bash $TEST_TMP/apksigner-upper" bash "$signing" verify "$apk"
# verify refuses without a usable pin too, before calling apksigner.
mv "$pin" "$pin.kept"
calls_before="$(wc -l <"$TEST_TMP/apksigner-calls")"
expect_fail "verify without pin" env FAKE_SIGNER=release bash "$signing" verify "$apk"
expect_output "verify without pin" "no pinned release certificate"
[ "$(wc -l <"$TEST_TMP/apksigner-calls")" = "$calls_before" ] || fail "verify called apksigner without a pin"
mv "$pin.kept" "$pin"

expect_fail "debug key" env FAKE_SIGNER=debug bash "$signing" verify "$apk"
expect_output "debug key" "signed with the Android debug key"
expect_fail "not signed" env FAKE_SIGNER=broken bash "$signing" verify "$apk"
expect_output "not signed" "is not validly signed"
expect_output "not signed" "DOES NOT VERIFY"
expect_fail "no certificate" env FAKE_SIGNER=silent bash "$signing" verify "$apk"
expect_output "no certificate" "no signer certificate"

# Without AIRCAST_APKSIGNER, the build tools' apksigner is used, and its absence is a clear failure.
mkdir -p "$TEST_TMP/sdk/build-tools/36.0.0"
cp "$TEST_TMP/apksigner" "$TEST_TMP/sdk/build-tools/36.0.0/apksigner"
chmod +x "$TEST_TMP/sdk/build-tools/36.0.0/apksigner"
expect_ok "build tools apksigner" env -u AIRCAST_APKSIGNER ANDROID_HOME="$TEST_TMP/sdk" FAKE_SIGNER=release \
    bash "$signing" verify "$apk"
expect_fail "no apksigner" env -u AIRCAST_APKSIGNER ANDROID_HOME="$TEST_TMP/empty" FAKE_SIGNER=release \
    bash "$signing" verify "$apk"
expect_output "no apksigner" "no apksigner under ANDROID_HOME/build-tools"

echo ok
