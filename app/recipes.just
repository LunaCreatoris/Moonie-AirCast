# Recipes for the Android app: build, build-release (with its two parts), test-app, lint-app (apk-check lives with the device tooling).
# Imported by the root justfile, which defines in_build and in_tools. Owned by this area.

# Gradle runs through scripts/gradle-parts.sh, which `just ci-gradle` also uses to run every part in one Gradle run.

# Build the debug APK for every ABI of config/abis.txt (needs `just deps`) and copy it to build/out/
build:
    {{in_build}} "bash scripts/gradle-parts.sh build"

# Build the release APK signed with the key the AIRCAST_RELEASE_* variables give into build/out/moonie-aircast-release.apk: build-release-prep, then build-release-signed
build-release:
    bash scripts/release-signing.sh check-env
    just --justfile {{quote(justfile())}} build-release-prep build-release-signed

# The part of build-release that needs no release key: fetch the UxPlay submodule, build the build image and the native dependencies when needed
build-release-prep:
    git submodule update --init
    just --justfile {{quote(justfile())}} image deps

# The part of build-release that holds the release key, once build-release-prep has run: build the signed APK, check its certificate against release-cert.sha256 and its native libraries
build-release-signed:
    bash scripts/release-signing.sh check-env
    keystore="$(cd "$(dirname "$AIRCAST_RELEASE_KEYSTORE")" && pwd -P)/$(basename "$AIRCAST_RELEASE_KEYSTORE")" && {{in_build_release}} "bash scripts/gradle-parts.sh build-release && bash scripts/release-signing.sh verify build/out/moonie-aircast-release.apk"
    {{in_tools}} "{{device_tool}} apk-check build/out/moonie-aircast-release.apk"

# Run the app module tests (JVM and Robolectric: engine mapping, mDNS, service, probe, manifest) in the build image
test-app:
    {{in_build}} "bash scripts/gradle-parts.sh test-app"

# Lint the app module: ktlint on its Kotlin and Gradle files, then Android lint
lint-app:
    {{in_build}} "bash scripts/gradle-parts.sh lint-app"

# Format the app module's Kotlin and Gradle files with ktlint
format-app:
    {{in_build}} "bash scripts/ktlint-files.sh | xargs -0 -r ktlint --format"
