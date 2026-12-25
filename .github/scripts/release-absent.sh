#!/usr/bin/env bash
# Refuses a version already released: exits 0 when the repository has no GitHub release for the tag, 1 when it has
# one, and 2 when GitHub cannot tell (network, credentials), so a doubt never lets a release be made twice.
# gh reads its token from GH_TOKEN, never from the command line.
# Usage: release-absent.sh <owner/repository> <tag>

set -euo pipefail

if [ "$#" -ne 2 ] || [ -z "$1" ] || [ -z "$2" ]; then
    echo "usage: release-absent.sh <owner/repository> <tag>" >&2
    exit 2
fi
repository="$1"
tag="$2"

if answer="$(gh api "repos/$repository/releases/tags/$tag" --silent 2>&1)"; then
    echo "release-absent: $repository already has a release for $tag; a published version is never replaced" >&2
    exit 1
fi
case "$answer" in
    *"HTTP 404"*)
        echo "release-absent: no release for $tag yet"
        exit 0
        ;;
esac
echo "release-absent: could not tell whether $repository has a release for $tag:" >&2
printf '%s\n' "$answer" >&2
exit 2
