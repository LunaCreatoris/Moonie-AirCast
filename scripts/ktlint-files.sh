#!/usr/bin/env bash
# Prints, NUL-separated, sorted and relative to the folder, the files ktlint checks: the app module's Kotlin sources
# and tests (app/src, app/tests) and its Gradle scripts (app/*.gradle.kts). ktlint gets these paths, never a glob:
# given a glob, ktlint walks the whole folder, build output and worktrees included, and dies when a file there
# disappears while it walks (another lane's temp file). Only app/src and app/tests are searched.
# Usage: ktlint-files.sh [folder] (default: the current folder).

set -euo pipefail

cd "${1:-.}"
{
    for dir in app/src app/tests; do
        [ ! -d "$dir" ] || find "$dir" -type f -name '*.kt' -print0
    done
    for file in app/*.gradle.kts; do
        [ ! -f "$file" ] || printf '%s\0' "$file"
    done
} | LC_ALL=C sort -z
