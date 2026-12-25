#!/usr/bin/env bash
# UxPlay is pinned to tag v1.73.7: the commit recorded in the index and the one checked out.

# shellcheck source=lib.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib.sh"
pin="df67c212a433cf6dda3676dd40c097900d24e645"
path="native/third_party/UxPlay"

recorded="$(git -C "$REPO_ROOT" ls-files --stage -- "$path" | awk '{print $1, $2}')"
[ "$recorded" = "160000 $pin" ] || fail "index records '$recorded' for $path, expected $pin"
url="$(git -C "$REPO_ROOT" config -f .gitmodules --get "submodule.$path.url")"
[ "$url" = "https://github.com/FDH2/UxPlay" ] || fail "submodule url is $url"
[ -e "$REPO_ROOT/$path/.git" ] || fail "$path is not checked out: run git submodule update --init"
head="$(git -C "$REPO_ROOT/$path" rev-parse HEAD)"
[ "$head" = "$pin" ] || fail "$path is at $head, expected $pin"
echo "ok"
