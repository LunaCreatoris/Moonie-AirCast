#!/usr/bin/env bash
# The release preflight: the tag is vX.Y.Z, its commit is on origin/main, and X.Y.Z is the app's versionName
# (app/build.gradle.kts). Prints X.Y.Z on success. Run by the release workflow from the root of the checkout, which
# needs its whole history (fetch-depth 0) to tell whether the commit is on main.
# Usage: release-preflight.sh <tag> [<commit, default HEAD>]. Exits 1 when a check fails, 2 on a usage error.

set -euo pipefail

if [ "$#" -lt 1 ] || [ -z "$1" ]; then
    echo "usage: release-preflight.sh <tag> [<commit>]" >&2
    exit 2
fi
tag="$1"
commit="${2:-HEAD}"

version="${tag#v}"
if [ "v$version" != "$tag" ] || ! [[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
    echo "release-preflight: $tag is not vX.Y.Z" >&2
    exit 1
fi

git fetch --quiet origin main
if ! git merge-base --is-ancestor "$commit" origin/main; then
    echo "release-preflight: $tag is not on main" >&2
    exit 1
fi

gradle=app/build.gradle.kts
[ -f "$gradle" ] || { echo "release-preflight: no $gradle" >&2; exit 1; }
names="$(sed -n 's/^[[:space:]]*versionName[[:space:]]*=[[:space:]]*"\([^"]*\)"[[:space:]]*$/\1/p' "$gradle")"
if [ -z "$names" ] || [ "$(printf '%s\n' "$names" | wc -l)" -ne 1 ]; then
    echo "release-preflight: $gradle must set versionName exactly once" >&2
    exit 1
fi
if [ "$names" != "$version" ]; then
    echo "release-preflight: $tag does not match the app's versionName ($names)" >&2
    exit 1
fi
printf '%s\n' "$version"
