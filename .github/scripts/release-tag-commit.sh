#!/usr/bin/env bash
# Refuses a release whose tag no longer names the commit the workflow built: the tag is fetched again from origin,
# over the one the checkout made (which always names the commit built), and must still name that commit. Run by the
# release workflow from the root of the checkout, right before the release is created.
# The checkout keeps no credentials: with GH_TOKEN set, the token reaches git for this fetch only, through the
# environment (GIT_CONFIG_*, after any setting already there), never on the command line. GITHUB_SERVER_URL is the
# server it is sent to, https://github.com by default.
# Usage: release-tag-commit.sh <tag> <commit>. Exits 0 when the tag names the commit, 1 when it names another one,
# and 2 on a usage error or when origin cannot be read, so a doubt never lets the release be made.

set -euo pipefail

if [ "$#" -ne 2 ] || [ -z "$1" ] || [ -z "$2" ]; then
    echo "usage: release-tag-commit.sh <tag> <commit>" >&2
    exit 2
fi
tag="$1"
commit="$2"

if [ -n "${GH_TOKEN:-}" ]; then
    count="${GIT_CONFIG_COUNT:-0}"
    server="${GITHUB_SERVER_URL:-https://github.com/}"
    basic="$(printf 'x-access-token:%s' "$GH_TOKEN" | base64 | tr -d '\n')"
    export "GIT_CONFIG_KEY_$count=http.${server%/}/.extraheader"
    export "GIT_CONFIG_VALUE_$count=AUTHORIZATION: basic $basic"
    export GIT_CONFIG_COUNT="$((count + 1))"
fi

if ! answer="$(git fetch --quiet --no-tags --force origin "+refs/tags/$tag:refs/tags/$tag" 2>&1)"; then
    echo "release-tag-commit: could not read $tag from origin:" >&2
    printf '%s\n' "$answer" >&2
    exit 2
fi
if ! named="$(git rev-parse --verify --quiet "refs/tags/$tag^{commit}")"; then
    echo "release-tag-commit: $tag names no commit" >&2
    exit 1
fi
if [ "$named" != "$commit" ]; then
    echo "release-tag-commit: $tag now names $named, not the commit built ($commit); the release is not made" >&2
    exit 1
fi
echo "release-tag-commit: $tag still names $commit"
