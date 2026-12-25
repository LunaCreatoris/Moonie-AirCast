#!/usr/bin/env bash
# Fails when a committed file holds a private IPv4 address (the 10/8, 172.16/12 and 192.168/16 blocks), as an address
# or as a range. Everything committed is written as if public: an example, a fixture or a doc that shows a private
# address reads like someone's home network, so they use the documentation ranges (192.0.2.0/24, 198.51.100.0/24,
# 203.0.113.0/24) instead.
# A dotted number is an address only when it stands alone: four parts, leading zeros or not, not inside a longer
# dotted number (a version, an OID) or after another digit.
# Usage: lint-private-addresses.sh <folder>. The files checked are the ones git would commit (list-files.sh, beside
# this file). Binary files (any file holding a NUL byte, such as the goldens) and third-party code are skipped. The
# patterns are written in pieces so that this file does not match itself.

set -euo pipefail
# The C locale makes every byte a character, for grep and sed alike: under a UTF-8 locale grep silently drops a
# matching line that is not valid UTF-8 (a Latin-1 comment), and sed stops on it. A file is then skipped as binary only
# when it holds a NUL byte (the goldens).
export LC_ALL=C

if [ "$#" -lt 1 ] || [ -z "$1" ]; then
    echo "usage: lint-private-addresses.sh <folder>" >&2
    exit 2
fi
root="$1"
[ -d "$root" ] || { echo "lint-private-addresses: no such folder: $root" >&2; exit 2; }

# Tests of code whose job is to tell private addresses from public ones may hold the addresses they exercise. Each
# entry is a path relative to the repository root, with a comment saying which logic it tests. Adding one needs the
# owner's word. There is no such code today, so the list is empty.
classification_tests=()

# Every part may carry leading zeros: some parsers read a zero-padded part as decimal, and a reader always does.
octet="0*[0-9]{1,3}"
dot="[.]"
private=(
    "0*1""0${dot}${octet}${dot}${octet}${dot}${octet}"
    "0*17""2${dot}0*(1[6-9]|2[0-9]|3[01])${dot}${octet}${dot}${octet}"
    "0*19""2${dot}0*16""8${dot}${octet}${dot}${octet}"
)
blocks="$(IFS='|'; echo "${private[*]}")"
# Not after a digit or a dot; not followed by a digit or by a dot and a digit.
regex="(^|[^0-9.])(${blocks})([^0-9.]|[.]([^0-9]|$)|$)"

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$root"
files=()
while IFS= read -r -d '' file; do
    case "/$file/" in
        */.git/* | */build/* | */.gradle/* | */.kotlin/* | */.worktrees/* | */third_party/* | */node_modules/*) continue ;;
    esac
    case "${file##*/}" in .smbdelete*) continue ;; esac
    for kept in "${classification_tests[@]+"${classification_tests[@]}"}"; do
        [ "$file" = "$kept" ] && continue 2
    done
    files+=("$file")
done < <(bash "$here/list-files.sh" .)

# grep exits 0 on a hit and 1 on none; anything else (an error, grep not runnable) fails the lint.
hits=""
if [ "${#files[@]}" -gt 0 ]; then
    status=0
    hits="$(grep -InHE -e "$regex" -- "${files[@]}")" || status=$?
    if [ "$status" -gt 1 ]; then
        echo "lint-private-addresses: grep failed (exit $status); nothing was checked" >&2
        exit 2
    fi
fi
if [ -n "$hits" ]; then
    echo "lint-private-addresses: use a documentation range (192.0.2.0/24, 198.51.100.0/24, 203.0.113.0/24) instead of these private addresses:" >&2
    printf '%s\n' "$hits" | sed 's|^\./||' >&2
    exit 1
fi
echo "lint-private-addresses: no private address in the committed files."
