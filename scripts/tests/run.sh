#!/usr/bin/env bash
# Runs every script test (test_*.sh) of a folder, each in its own bash, and stops at the first failure.
# Usage: run.sh [folder]. The default folder is this one, whose tests run in the tools image (`just test-scripts`).

set -euo pipefail

here="$(cd "${1:-$(dirname "${BASH_SOURCE[0]}")}" && pwd)"
count=0
for test in "$here"/test_*.sh; do
    [ -f "$test" ] || continue
    echo "== $(basename "$test")"
    bash "$test"
    count=$((count + 1))
done
[ "$count" -gt 0 ] || { echo "no test_*.sh in $here" >&2; exit 1; }
echo "All $count script test files passed."
