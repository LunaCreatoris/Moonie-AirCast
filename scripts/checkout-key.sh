#!/usr/bin/env bash
# Prints the key that names this checkout's Docker volumes (Gradle home, build output). The main checkout keeps the
# stable key "main"; a worktree (any folder below .worktrees/, nested ones such as .worktrees/<group>/<topic>
# included) gets its own name: its path below .worktrees, lowered and limited to the characters of a Docker volume
# name, cut to 64 characters, plus the CRC of its full path (POSIX cksum, the same on every OS), so two worktrees
# never share Gradle's locks, daemon registry or build output, and the volume names stay far below Docker's limit.
# Usage: checkout-key.sh <checkout folder>.
set -euo pipefail

[ "$#" -eq 1 ] && [ -n "$1" ] || { echo "usage: checkout-key.sh <checkout folder>" >&2; exit 2; }
path="${1//\\//}"
while [ "${#path}" -gt 1 ] && [ "${path%/}" != "$path" ]; do
    path="${path%/}"
done
case "$path" in
    */.worktrees/?*) ;;
    *) echo "main"; exit 0 ;;
esac
# The path below the last .worktrees folder; a nested worktree's separators become dashes below.
name="${path##*/.worktrees/}"
# Lower case, and every other character than a letter, digit, dot, dash or underscore becomes a dash.
safe="$(printf '%s' "$name" | LC_ALL=C tr '[:upper:]' '[:lower:]' | LC_ALL=C tr -c 'a-z0-9_.-' '-')"
safe="$(printf '%s' "$safe" | cut -c 1-64)"
crc="$(printf '%s' "$path" | cksum | cut -d ' ' -f 1)"
echo "${safe:-worktree}-$crc"
