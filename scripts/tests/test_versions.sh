#!/usr/bin/env bash
# config/versions.properties: every download has a URL and a real SHA-256; Gradle and the plugin versions agree with
# the wrapper and the version catalog.

# shellcheck source=lib.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib.sh"
props="$REPO_ROOT/config/versions.properties"

prop() {
    local value
    value="$(grep -E "^$1=" "$props" | head -n 1 | cut -d= -f2-)"
    [ -n "$value" ] || fail "versions.properties lacks $1"
    printf '%s' "$value"
}

grep -qi 'todo' "$props" && fail "versions.properties still holds a TODO"
for key in jdk android.cmdline_tools android.build_tools android.platform_tools android.platform android.ndk \
    cmake openssl libplist gradle ktlint shellcheck; do
    prop "$key.version" >/dev/null
    url="$(prop "$key.url")"
    case "$url" in https://*) ;; *) fail "$key.url is not https: $url" ;; esac
    prop "$key.sha256" | grep -qE '^[0-9a-f]{64}$' || fail "$key.sha256 is not a SHA-256"
done
for key in android.compile_sdk android.target_sdk android.min_sdk agp.version kotlin.version; do
    prop "$key" >/dev/null
done

wrapper="$REPO_ROOT/gradle/wrapper/gradle-wrapper.properties"
grep -qF "gradle-$(prop gradle.version)-bin.zip" "$wrapper" || fail "the wrapper does not use gradle $(prop gradle.version)"
grep -qF "distributionSha256Sum=$(prop gradle.sha256)" "$wrapper" || fail "the wrapper's distribution hash differs"
jar_sum="$(sha256sum "$REPO_ROOT/gradle/wrapper/gradle-wrapper.jar" | cut -d' ' -f1)"
[ "$jar_sum" = "$(prop gradle.wrapper_jar.sha256)" ] || fail "gradle-wrapper.jar is not the official one"

# The ShellCheck of the build image and the one of the root justfile's shellcheck image are the same version.
grep -qE "^shellcheck_image := \"[^\"]*:v$(prop shellcheck.version)@sha256:" "$REPO_ROOT/justfile" \
    || fail "the justfile's shellcheck image is not shellcheck $(prop shellcheck.version)"

catalog="$REPO_ROOT/gradle/libs.versions.toml"
grep -qx "kotlin = \"$(prop kotlin.version)\"" "$catalog" || fail "libs.versions.toml kotlin differs"
grep -qx "agp = \"$(prop agp.version)\"" "$catalog" || fail "libs.versions.toml agp differs"
echo "ok"
