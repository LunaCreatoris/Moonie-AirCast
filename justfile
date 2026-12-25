# Moonie AirCast, an AirPlay receiver for Android TV. `just` lists the recipes. Every step runs in Docker, the
# same on macOS, Linux and Windows. Each area keeps its own recipes in its recipes.just, imported below.

set shell := ["bash", "-eu", "-o", "pipefail", "-c"]

repo := justfile_directory()

# The build image (docker/build.Dockerfile, built by `just image`): JDK, Android SDK, NDK, CMake. linux/amd64
# only: the stable NDK has no linux-arm64 host and aapt2 no linux-aarch64 build; it runs under emulation on ARM hosts.
build_image := "moonie-aircast-build:local"

# Small pinned images for the steps that need no Android tool. gcc: C compiler, bash, git and Python 3. ShellCheck
# for the scripts. Temurin JDK 17 only lends its JNI headers to the native Android adapter tests: Gradle always
# runs in the build image, since the build includes the Android modules and configuring it needs the Android SDK.
tools_image := "gcc:15.2.0@sha256:3ae15afe768b06d0c0fe088d822ba5f8045c26630bdacc8d8e7713cf5d8e7289"
shellcheck_image := "koalaman/shellcheck-alpine:v0.11.0@sha256:9955be09ea7f0dbf7ae942ac1f2094355bb30d96fffba0ec09f5432207544002"
# actionlint for the GitHub Actions workflows (it carries its own ShellCheck for their run steps).
actionlint_image := "rhysd/actionlint:1.7.12@sha256:b1934ee5f1c509618f2508e6eb47ee0d3520686341fec936f3b79331f9315667"
jdk_image := "eclipse-temurin:17.0.21.1_2-jdk@sha256:1d0ac6d98a063ae0e3971141faa815077dbf7a76aff7759fd1123d7256307ca9"

# The checkout is mounted at /src and is the working folder. From a worktree (.worktrees/<topic>), the main checkout
# is mounted at /src instead and the worktree inside it is the working folder, so git finds the worktree's git folder
# and its submodules (scripts/docker-mount.sh says how). Git inside the container trusts /src although its owner
# differs.
docker_mount := shell('bash scripts/docker-mount.sh "$1" /src', repo)

# The CPU cap of every container, and the only place a CPU count is written:
# each container gets docker_cpus cores, so several builds share the machine side by side
# (README.md, CPU cap). JOBS carries the same count into the container, where every make, ninja, CMake and CTest run
# reads it (scripts/cpu-jobs.sh is the fallback), and Gradle gets as many workers and test forks. Set
# AIRCAST_DOCKER_CPUS to change it. Memory is never capped.
docker_cpus := if env("AIRCAST_DOCKER_CPUS", "4") =~ '^[1-9][0-9]*$' { env("AIRCAST_DOCKER_CPUS", "4") } else { error("AIRCAST_DOCKER_CPUS must be a positive whole number") }
docker_cap := "--cpus " + docker_cpus + " -e JOBS=" + docker_cpus + " -e GRADLE_OPTS=-Dorg.gradle.workers.max=" + docker_cpus

# Every container of every recipe starts through docker_run, or passes docker_cap itself. --init makes a small init
# (tini) PID 1: the recipe's shell would be PID 1 otherwise, and the kernel drops every signal PID 1 has no handler
# for, so Ctrl-C or SIGTERM to a recipe left its container running. TINI_KILL_PROCESS_GROUP makes tini pass each
# signal to the whole process group, so a shell waiting for its command does not hold the signal back until the end.
docker_init := "--init -e TINI_KILL_PROCESS_GROUP=1"
docker_run := "docker run --rm " + docker_init + " " + docker_cap + " " + docker_mount + " -e GIT_CONFIG_COUNT=1 -e GIT_CONFIG_KEY_0=safe.directory -e " + quote("GIT_CONFIG_VALUE_0=*")

# Gradle home and build output live in named volumes, off the repository share, one pair per checkout: the main
# checkout keeps the key "main", each worktree gets its own (scripts/checkout-key.sh), so runs from several worktrees
# never share Gradle's locks, daemon registry or build output.
checkout_key := shell('bash scripts/checkout-key.sh "$1"', repo)
gradle_home_volume := "moonie-aircast-gradle-" + checkout_key
gradle_volumes := "-v " + gradle_home_volume + ":/gradle-home -v moonie-aircast-out-" + checkout_key + ":/out -e GRADLE_USER_HOME=/gradle-home -e AIRCAST_BUILD_DIR=/out/gradle"

# The debug signing key: AGP creates ~/.android/debug.keystore once and signs every debug build with it. That folder
# lives in one named volume shared by every checkout, so each build signs with the same key and installs over the
# previous one on the box (in the container's own home, every run made a new key). The key is never committed and
# is never a release key; removing the volume makes a new key, and the box then needs `just device-reinstall`.
debug_keystore_volume := "-v moonie-aircast-debug-keystore:/home/builder/.android"

# The docker run options every build image container shares: the cap, the checkout, linux/amd64, the Gradle volumes.
build_options := docker_run + " --platform linux/amd64 " + gradle_volumes

# Runs a bash command line in the build image.
in_build := build_options + " " + debug_keystore_volume + " " + build_image + " bash -euo pipefail -c"

# The release key, never in the repository, for `just build-release` only: the keystore the recipe resolves into $keystore
# is mounted read-only, and the other three variables cross by name, so their values never sit on a command line.
# The debug key volume is not mounted: a release build never sees the debug key.
release_key_options := "-v \"$keystore:/run/aircast-release.keystore:ro\" -e AIRCAST_RELEASE_KEYSTORE=/run/aircast-release.keystore -e AIRCAST_RELEASE_KEYSTORE_PASSWORD -e AIRCAST_RELEASE_KEY_ALIAS -e AIRCAST_RELEASE_KEY_PASSWORD"

# Runs a bash command line in the build image with the release key.
in_build_release := build_options + " " + release_key_options + " " + build_image + " bash -euo pipefail -c"

# Runs a bash command line in the tools image.
in_tools := docker_run + " " + tools_image + " bash -euo pipefail -c"

import 'docker/recipes.just'
import 'native/recipes.just'
import 'app/recipes.just'
import 'ui/recipes.just'
import 'scripts/device/recipes.just'

# List the recipes
default:
    @just --list

# Check every shell script of the repository with ShellCheck, then run every repository lint, scripts/lint-*.sh (no private word, no private address, translations complete)
lint-scripts:
    {{in_tools}} "bash scripts/list-files.sh . | grep -zE '\.sh$' | grep -zvE '^native/third_party/|/fixtures/'" | docker run --rm -i {{docker_init}} {{docker_cap}} {{docker_mount}} {{shellcheck_image}} sh -c 'xargs -0 -r shellcheck -x --source-path=SCRIPTDIR'
    {{in_tools}} "for lint in scripts/lint-*.sh; do bash \$lint . || failed=1; done; exit \${failed:-0}"

# Lint the GitHub Actions workflows (.github/workflows) with actionlint, ShellCheck of their run steps included
lint-workflows:
    {{docker_run}} {{actionlint_image}}

# Run the script tests: ABI list, submodule pin, versions, C headers, release signing and release scripts
test-scripts:
    {{in_tools}} "bash scripts/tests/run.sh"

# Compile the core module (the Kotlin contract) and run its unit tests
test-core:
    {{in_build}} "bash scripts/gradle-parts.sh test-core"

# Regenerate gradle/verification-metadata.xml, the SHA-256 of every Gradle artifact the gate and the release build resolve, from scratch (README.md, Gradle dependency verification); review the diff before committing
lock-gradle-verification:
    {{in_build}} "bash scripts/gradle-verification.sh write"

# Resolve every configuration each project declares (release included; not the Android plugin's detached ones), then the aapt2 task, with strict Gradle verification against gradle/verification-metadata.xml: fails on a wrong or missing checksum, allows unused entries; part of just ci
gradle-verification-check:
    {{in_build}} "bash scripts/gradle-verification.sh check"

# The Gradle parts of the gate in one Gradle run: test-core, test-app, lint-app, test-ui, goldens-check, build
ci-gradle:
    {{in_build}} "bash scripts/gradle-parts.sh test-core test-app lint-app test-ui goldens-check build"

# The merge gate: every lint, test suite, golden check and build, as concurrent lanes, then a summary (commit first)
ci:
    git submodule update --init
    just --justfile {{quote(justfile())}} image native-host-image
    AIRCAST_CI_JUSTFILE={{quote(justfile())}} bash scripts/ci-run.sh build/ci \
        android=deps-check,gradle-verification-check,ci-gradle,apk-check \
        native=test-native-core,test-native-asan,test-native-tsan,test-native-lib,test-native-android \
        scripts=lint-scripts,lint-workflows,test-scripts \
        tools=test-apk-check,test-assets
