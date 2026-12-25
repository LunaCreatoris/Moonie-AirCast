#!/usr/bin/env bash
# Shared helpers for the script tests: a temp folder per test and plain assertions.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
export REPO_ROOT
TEST_TMP="$(mktemp -d)"
export TEST_TMP
trap 'rm -rf "$TEST_TMP"' EXIT

fail() {
    echo "FAIL: $*" >&2
    exit 1
}

# Runs a command that must succeed; its output goes to $TEST_TMP/out.
expect_ok() {
    local label="$1"
    shift
    "$@" >"$TEST_TMP/out" 2>&1 || { cat "$TEST_TMP/out" >&2; fail "$label: expected success"; }
}

# Runs a command that must fail; its output goes to $TEST_TMP/out.
expect_fail() {
    local label="$1"
    shift
    if "$@" >"$TEST_TMP/out" 2>&1; then
        cat "$TEST_TMP/out" >&2
        fail "$label: expected a failure"
    fi
}

# Checks that the last command output contains a fixed string.
expect_output() {
    local label="$1" text="$2"
    grep -qF -- "$text" "$TEST_TMP/out" || { cat "$TEST_TMP/out" >&2; fail "$label: output lacks '$text'"; }
}

# Creates a git repository with one commit in the given folder.
new_repo() {
    local dir="$1"
    mkdir -p "$dir"
    git -C "$dir" init -q -b main
    git -C "$dir" config user.name test
    git -C "$dir" config user.email test@example.invalid
    echo "nothing to see" >"$dir/README.md"
    git -C "$dir" add README.md
    git -C "$dir" commit -q -m "chore: start"
}
