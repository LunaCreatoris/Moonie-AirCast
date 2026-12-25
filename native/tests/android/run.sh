#!/usr/bin/env bash
# Host tests of the Android adapters (native/src/android), run inside the pinned tools image by
# `just test-native-android`: builds the tests against the fake NDK twice (AddressSanitizer + UBSan, then
# ThreadSanitizer) and runs them with CTest on JOBS cores, then compile-checks the JNI bridge against the JDK's
# jni.h when the recipe mounted it at /jni. The build stays in the container's temp folder, off the repository.
set -euo pipefail

# The tools image has no CMake: install the pinned Debian package (trixie) until the project build image exists.
cmake_package="cmake=3.31.6-2"
if ! command -v cmake >/dev/null 2>&1; then
    apt-get update -qq
    DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends "$cmake_package" >/dev/null
fi

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
native="$(cd "$here/../.." && pwd)"
build="${TMPDIR:-/tmp}/aircast-android-tests"
# JOBS comes from the docker wrapper of the root justfile; cpu-jobs.sh falls back to the cgroup CPU quota.
jobs="$(bash "$native/../scripts/cpu-jobs.sh")"

for sanitize in "address,undefined" "thread"; do
    dir="$build/${sanitize//,/-}"
    echo "== Android adapter tests, sanitizers: $sanitize"
    cmake -S "$here" -B "$dir" -DAIRCAST_SANITIZERS="$sanitize" >/dev/null
    cmake --build "$dir" -j "$jobs"
    ctest --test-dir "$dir" -j "$jobs" --output-on-failure
done

if [ -f /jni/jni.h ]; then
    echo "== JNI bridge compile check (JDK jni.h, fake NDK headers)"
    gcc -std=c11 -fsyntax-only -Wall -Wextra -Werror -D_POSIX_C_SOURCE=200809L \
        -I "$native/include" -I "$native/src/android" -I "$native/tests/fakes/include" -I /jni -I /jni/linux \
        "$native/src/android/jni_bridge.c"
    echo "jni_bridge.c compiles"
else
    echo "== JNI bridge compile check skipped: no jni.h mounted at /jni (run through just test-native-android)"
fi
