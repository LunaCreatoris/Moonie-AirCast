#!/usr/bin/env bash
# Runs Gradle parts of the gate in ONE Gradle invocation (one JVM, one configuration), inside the build image, then
# prints one "ci-part <part> ok|FAILED" line per part. Every Gradle recipe calls it, with one part or several.
# Parts:
#   test-core      :core:test
#   test-app       :app:testDebugUnitTest
#   lint-app       ktlint on the app module's files (scripts/ktlint-files.sh), then :app:lintDebug
#   test-ui        :settings:testDebugUnitTest :ui:testDebugUnitTest
#   goldens        empties ui/tests/goldens, then :ui:recordRoborazziDebug (records every golden)
#   goldens-check  :ui:recordRoborazziDebug into <build folder>/goldens-check (emptied first), never into
#                  ui/tests/goldens, then fails on any golden that differs from HEAD by a byte, is missing or is new
#                  (commit first). The tracked goldens stay in the working tree, untouched, while other lanes of the
#                  gate read it (the private-names lint reads every tracked file), and after a failed run.
#   build          :app:assembleDebug, then copies the APK to build/out/moonie-aircast-debug.apk
#   build-release  :app:assembleRelease, then copies the signed APK to build/out/moonie-aircast-release.apk. The
#                  release output folder is emptied first, so a signed APK left by an earlier run never stands in
#                  for this one; without the release key Gradle makes only an unsigned APK and the part fails.
# Gradle runs with --continue, so one failing task does not hide the others. A part fails when one of its own tasks
# fails, or its own step does; when Gradle fails on a task no part names (a compile task, the configuration), every
# part that has not failed on its own is reported "FAILED (gradle)", since Gradle may have skipped it.
# Usage: gradle-parts.sh <part>... AIRCAST_GRADLEW (default "sh ./gradlew") and AIRCAST_BUILD_DIR (Gradle's build
# folder, default build) can be changed (tests). goldens and goldens-check record into different folders, so they
# never run in one call.
set -euo pipefail

usage() {
    echo "usage: gradle-parts.sh <part>... (test-core test-app lint-app test-ui goldens goldens-check build build-release)" >&2
    exit 2
}
[ "$#" -ge 1 ] || usage

gradlew="${AIRCAST_GRADLEW:-sh ./gradlew}"
build_dir="${AIRCAST_BUILD_DIR:-build}"
goldens_dir=ui/tests/goldens
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

part_tasks() {
    case "$1" in
        test-core) echo ":core:test" ;;
        test-app) echo ":app:testDebugUnitTest" ;;
        lint-app) echo ":app:lintDebug" ;;
        test-ui) echo ":settings:testDebugUnitTest :ui:testDebugUnitTest" ;;
        goldens | goldens-check) echo ":ui:recordRoborazziDebug" ;;
        build) echo ":app:assembleDebug" ;;
        build-release) echo ":app:assembleRelease" ;;
        *) return 1 ;;
    esac
}

all_parts="test-core test-app lint-app test-ui goldens build build-release"
if [ "$1" = "--print-tasks" ]; then
    for part in $all_parts; do
        for task in $(part_tasks "$part"); do echo "$task"; done
    done | awk '!seen[$0]++'
    exit 0
fi

parts=()
tasks=()
gradle_args=()
for part in "$@"; do
    part_tasks "$part" >/dev/null || { echo "gradle-parts: unknown part: $part" >&2; usage; }
    case " ${parts[*]:-} " in *" $part "*) continue ;; esac
    parts+=("$part")
    for task in $(part_tasks "$part"); do
        case " ${tasks[*]:-} " in *" $task "*) ;; *) tasks+=("$task") ;; esac
    done
done

# Failure reason per part, by index ("" while it passes).
reasons=()
for _ in "${parts[@]}"; do reasons+=(""); done
set_reason() {
    local i
    for i in "${!parts[@]}"; do
        if [ "${parts[$i]}" = "$1" ] && [ -z "${reasons[$i]}" ]; then reasons[i]="$2"; fi
    done
}
has_part() {
    case " ${parts[*]} " in *" $1 "*) return 0 ;; *) return 1 ;; esac
}

if has_part goldens && has_part goldens-check; then
    echo "gradle-parts: goldens and goldens-check cannot run together" >&2
    usage
fi

# Steps before Gradle.
if has_part lint-app; then
    echo "== ktlint (lint-app)"
    # Plain paths, never globs: ktlint walks the whole folder for a glob and dies on another lane's temp file.
    ktlint_files=()
    while IFS= read -r -d '' file; do ktlint_files+=("$file"); done < <(bash "$here/ktlint-files.sh")
    if [ "${#ktlint_files[@]}" -eq 0 ]; then
        echo "no Kotlin file to check"
    else
        ktlint "${ktlint_files[@]}" || set_reason lint-app "ktlint"
    fi
fi
if has_part goldens; then
    # The folder stays (never deleted and recreated on the share).
    mkdir -p "$goldens_dir"
    find "$goldens_dir" -name '*.png' -delete
fi
if has_part goldens-check; then
    # Gradle resolves a relative folder against the ui module, so the path is made absolute here.
    check_dir="$build_dir/goldens-check"
    case "$check_dir" in /*) ;; *) check_dir="$PWD/$check_dir" ;; esac
    mkdir -p "$check_dir"
    find "$check_dir" -mindepth 1 -delete
    gradle_args+=("-Paircast.goldensDir=$check_dir")
fi
release_apk_dir="$build_dir/app/outputs/apk/release"
if has_part build-release && [ -d "$release_apk_dir" ]; then
    find "$release_apk_dir" -maxdepth 1 -name '*.apk' -delete
fi

echo "== gradle ${tasks[*]}"
log="$(mktemp)"
trap 'rm -f "$log"' EXIT
gradle_rc=0
# shellcheck disable=SC2086 # the Gradle command is words on purpose
$gradlew --no-daemon --console=plain --continue ${gradle_args[@]+"${gradle_args[@]}"} "${tasks[@]}" 2>&1 | tee "$log" || gradle_rc=$?

if [ "$gradle_rc" -ne 0 ]; then
    unclaimed=0
    while IFS= read -r failed; do
        claimed=0
        for part in "${parts[@]}"; do
            for task in $(part_tasks "$part"); do
                if [ "$task" = "$failed" ]; then set_reason "$part" "$failed"; claimed=1; fi
            done
        done
        [ "$claimed" -eq 1 ] || unclaimed=1
    done < <(sed -n "s/.*Execution failed for task '\\([^']*\\)'.*/\\1/p" "$log" | sort -u)
    if [ "$unclaimed" -eq 1 ] || ! grep -q "Execution failed for task" "$log"; then
        for part in "${parts[@]}"; do set_reason "$part" "gradle"; done
    fi
fi

# Compares the goldens recorded in $1 with the ones HEAD holds in ui/tests/goldens, by blob id (raw bytes, no
# filter): same names, same bytes. Prints each golden that differs, is missing or is new; fails when one does.
goldens_match_head() {
    # Called under `if !`, where set -e is off: every git call is checked by hand (pipefail carries its status).
    local recorded="$1" expected actual
    expected="$(git ls-tree -r --full-tree HEAD -- "$goldens_dir" \
        | awk -F '\t' '$2 ~ /\.png$/ { split($1, meta, " "); print meta[3] "\t" $2 }' | LC_ALL=C sort)" \
        || { echo "gradle-parts: cannot list the goldens of HEAD" >&2; return 1; }
    actual="$(find "$recorded" -type f -print | while IFS= read -r file; do
        blob="$(git hash-object --no-filters -- "$file")" \
            || { echo "gradle-parts: cannot read the id of the recorded golden $file" >&2; exit 1; }
        printf '%s\t%s/%s\n' "$blob" "$goldens_dir" "${file#"$recorded"/}"
    done | LC_ALL=C sort)" || return 1
    [ "$expected" != "$actual" ] || return 0
    printf '%s\n' "$expected" "$actual" | sed '/^$/d' | LC_ALL=C sort | uniq -u | cut -f2 | LC_ALL=C sort -u \
        | sed 's/^/golden differs from HEAD: /' >&2
    return 1
}

# Steps after Gradle, for the parts that passed so far.
for i in "${!parts[@]}"; do
    [ -z "${reasons[$i]}" ] || continue
    case "${parts[$i]}" in
        build)
            apk="$build_dir/app/outputs/apk/debug/app-debug.apk"
            if mkdir -p build/out && find build/out -maxdepth 1 -name '*.apk' -delete \
                && cp "$apk" build/out/moonie-aircast-debug.apk; then
                ls -l build/out/moonie-aircast-debug.apk
            else
                reasons[i]="no APK at $apk"
            fi
            ;;
        build-release)
            apk="$release_apk_dir/app-release.apk"
            if [ ! -f "$apk" ]; then
                reasons[i]="no signed APK at $apk; the release key is not configured (set AIRCAST_RELEASE_KEYSTORE, AIRCAST_RELEASE_KEYSTORE_PASSWORD, AIRCAST_RELEASE_KEY_ALIAS and AIRCAST_RELEASE_KEY_PASSWORD, then run just build-release)"
            elif mkdir -p build/out && rm -f build/out/moonie-aircast-release.apk \
                && cp "$apk" build/out/moonie-aircast-release.apk; then
                ls -l build/out/moonie-aircast-release.apk
            else
                reasons[i]="could not copy $apk to build/out"
            fi
            ;;
        goldens-check)
            if ! goldens_match_head "$check_dir"; then
                echo "goldens differ from HEAD" >&2
                reasons[i]="goldens differ from HEAD"
            fi
            ;;
    esac
done

rc=0
for i in "${!parts[@]}"; do
    if [ -z "${reasons[$i]}" ]; then
        echo "ci-part ${parts[$i]} ok"
    else
        echo "ci-part ${parts[$i]} FAILED (${reasons[$i]})"
        rc=1
    fi
done
exit "$rc"
