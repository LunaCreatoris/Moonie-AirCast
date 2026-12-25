#!/usr/bin/env bash
# Gradle dependency verification (gradle/verification-metadata.xml): Gradle refuses, in every build, any plugin,
# library or tool artifact whose SHA-256 is not the one this file records. Runs inside the build image.
# Modes:
#   write  regenerates the file in the checkout, from scratch so that entries nothing uses any more go away: it is
#          removed, then Gradle writes it again while it resolves the dependencies of every task of the gate and of the
#          release build (scripts/gradle-parts.sh --print-tasks), without running them (--dry-run), into an empty
#          dependency cache (it downloads every dependency again, which needs the network).
#   check  (in `just ci`) resolves, with strict verification against the committed file, the files of every resolvable
#          configuration each project declares (the release build's included; scripts/gradle/resolve-all.gradle),
#          then runs the execution tasks, with the usual Gradle caches (Gradle checks a cached file against the file
#          too). A wrong checksum or a missing entry fails. Entries nothing uses any more are allowed.
#          Not covered: the detached configurations the Android plugin creates while a task runs, outside the
#          project's list, such as the lint tool of the release build's lint analysis (lintVitalAnalyzeRelease, run
#          by assembleRelease). A wrong entry there fails the release build, not this check. Running that analysis
#          here would compile every module's release variant first (about five minutes on a fresh checkout).
# Usage: gradle-verification.sh write|check. AIRCAST_GRADLEW (default "sh ./gradlew") can be changed.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
metadata=gradle/verification-metadata.xml
# The cheapest tasks that resolve what only a running task resolves: compiling a library's resources fetches aapt2.
execution_tasks=(:settings:compileDebugLibraryResources)

usage() {
    echo "usage: gradle-verification.sh write|check" >&2
    exit 2
}

# Fills the array tasks with every task of the gate and of the release build.
gate_tasks() {
    mapfile -t tasks < <(bash "$here/gradle-parts.sh" --print-tasks)
    [ "${#tasks[@]}" -gt 0 ] || { echo "gradle-verification: no Gradle task to resolve" >&2; return 1; }
}

# Makes an empty Gradle home and prints its path; the caller's Gradle distributions are reused, when it has some, and
# the files of its dependency cache are copied in as plain files, without Gradle's
# index of them. Gradle then still resolves everything as on a new machine, reads every metadata file and records it,
# but when the repository confirms a file's checksum it takes the local copy instead of downloading it again. Without
# that, every check downloaded all the dependencies again, and the repository started refusing the largest one (HTTP
# 429, Too Many Requests).
empty_home() {
    local home src store
    home="$(mktemp -d)" || return 1
    if [ -n "${GRADLE_USER_HOME:-}" ] && [ -d "$GRADLE_USER_HOME/wrapper" ]; then
        ln -s "$GRADLE_USER_HOME/wrapper" "$home/wrapper" || { rm -rf "$home"; return 1; }
    fi
    store="$home/caches/modules-2/files-2.1"
    src="${GRADLE_USER_HOME:+$GRADLE_USER_HOME/caches/modules-2/files-2.1}"
    if [ -n "$src" ] && [ -d "$src" ] && [ -n "$(ls -A "$src")" ]; then
        if ! { mkdir -p "$store" && cp -R "$src/." "$store/"; }; then
            rm -rf "$home"
            return 1
        fi
    fi
    echo "$home"
}

# Runs a Gradle command line (given --info) that writes metadata, its output kept in a log, and fails when Gradle
# could not fetch a file. Gradle resolves every configuration leniently while it writes the file, so a refused
# download (an HTTP error status such as a rate limit, or a network error such as a timeout, which Gradle reports as
# "Could not GET '<url>'") would only leave the file's entry out, silently, at info level. A file
# Gradle got in the end, on a retry, from a local copy or from another repository, does not count.
run_writing() {
    local log url lost=0 rc=0
    log="$(mktemp)" || return 1
    "$@" >"$log" 2>&1 || rc=$?
    while IFS= read -r url; do
        grep -qF -e "Downloading $url " -e "matching checksum: [$url," "$log" && continue
        echo "gradle-verification: could not download $url" >&2
        lost=1
    done < <(sed -n -e 's/^Failed to get resource: [A-Z]*\. \[HTTP [0-9]*: \(.*\))\]$/\1/p' \
        -e "s/.*Could not [A-Z]* '\\(https*:[^']*\\)'.*/\\1/p" "$log" | sort -u)
    if [ "$lost" -ne 0 ]; then
        echo "gradle-verification: Gradle could not download every file; the file would miss their entries, retry later" >&2
        rc=1
    elif [ "$rc" -ne 0 ]; then
        tail -n 40 "$log" >&2
    else
        grep -E "^BUILD " "$log" || true
    fi
    rm -f "$log"
    return "$rc"
}

# Resolves, with strict verification against the metadata file of the current folder and the caller's Gradle caches,
# the files of every resolvable configuration each project declares, then runs the execution tasks. A dry run would
# not do: it resolves the plugins, but no configuration, so an entry only the release build needs would go unchecked
# until that build. The detached configurations of the Android plugin stay out (see check above). Nothing is written.
check_metadata() {
    # shellcheck disable=SC2206 # the Gradle command is words on purpose
    local gradle=(${AIRCAST_GRADLEW:-sh ./gradlew} --no-daemon --console=plain --dependency-verification strict)
    "${gradle[@]}" --no-configuration-cache -I "$here/gradle/resolve-all.gradle" aircastResolveAll || return 1
    "${gradle[@]}" "${execution_tasks[@]}"
}

# Fails when the metadata file of the current folder is missing.
require_metadata() {
    if [ ! -f "$metadata" ]; then
        echo "gradle-verification: $metadata is missing; run \`just lock-gradle-verification\`" >&2
        exit 1
    fi
}

# Regenerates the metadata file of the checkout in the current folder.
write_metadata() {
    local tasks
    gate_tasks || return 1
    # With --dry-run, Gradle writes its result beside the file, as verification-metadata.dryrun.xml, and leaves the
    # file itself alone; the result then replaces it. Without the file, Gradle verifies nothing while it resolves.
    local dryrun="${metadata%.xml}.dryrun.xml"
    rm -f "$metadata" "$dryrun"
    # Gradle resolves into an empty dependency cache of its own, as a first build on a new machine does. With a warm
    # cache it skips the metadata of versions that lose a conflict (an older BOM a library asks for), so they would
    # be missing from the file, and a first build, which downloads them, would refuse them. Only the Gradle
    # distribution is reused from the caller's Gradle home, when it has one.
    local home rc=0
    home="$(empty_home)" || return 1
    local gradle=(env GRADLE_USER_HOME="$home")
    # shellcheck disable=SC2206 # the Gradle command is words on purpose
    gradle+=(${AIRCAST_GRADLEW:-sh ./gradlew} --no-daemon --console=plain --info --write-verification-metadata sha256)
    run_writing "${gradle[@]}" --dry-run "${tasks[@]}" || rc=$?
    if [ "$rc" -eq 0 ]; then
        if [ -s "$dryrun" ]; then
            mv "$dryrun" "$metadata" || rc=1
        else
            echo "gradle-verification: Gradle wrote no $dryrun" >&2
            rc=1
        fi
    else
        echo "gradle-verification: Gradle failed" >&2
    fi
    # A dry run resolves every configuration Gradle knows while it configures, but not the ones a task creates when it
    # runs: the Android plugin fetches aapt2 that way. The tasks of execution_tasks really run, and Gradle adds what
    # they resolve to the file (written in place this time, keeping every entry already there).
    if [ "$rc" -eq 0 ]; then
        run_writing "${gradle[@]}" "${execution_tasks[@]}" || { rc=1; echo "gradle-verification: Gradle failed" >&2; }
    fi
    rm -rf "$home"
    if [ "$rc" -ne 0 ]; then
        rm -f "$dryrun" "$metadata"
        return 1
    fi
}

[ "$#" -ge 1 ] || usage
case "$1" in
    write)
        [ "$#" -eq 1 ] || usage
        write_metadata
        echo "wrote $metadata"
        ;;
    check)
        [ "$#" -eq 1 ] || usage
        require_metadata
        check_metadata || {
            echo "gradle-verification: the committed $metadata does not verify (a wrong or a missing checksum)" >&2
            exit 1
        }
        echo "ok: the artifacts of every configuration and of the execution tasks verify against $metadata"
        ;;
    *) usage ;;
esac
