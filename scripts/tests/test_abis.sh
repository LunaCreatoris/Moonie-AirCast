#!/usr/bin/env bash
# config/abis.txt: exactly the three shipped ABIs, each once, nothing else.

# shellcheck source=lib.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib.sh"

abis="$(grep -vE '^[[:space:]]*(#|$)' "$REPO_ROOT/config/abis.txt" | tr -d ' \t')"
[ "$(printf '%s\n' "$abis" | sort | uniq -d)" = "" ] || fail "duplicate ABI in config/abis.txt"
expected="$(printf '%s\n' arm64-v8a armeabi-v7a x86_64)"
[ "$(printf '%s\n' "$abis" | sort)" = "$expected" ] || fail "config/abis.txt lists: $abis"
echo "ok"
