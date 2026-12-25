#!/usr/bin/env bash
# Prints the `docker run` mount and working-folder arguments, shell-quoted, that let git work in the container for a
# checkout. Run on the host by the root justfile.
#
# A main checkout (or a plain folder) is mounted alone at the container root, as it always was. A linked worktree
# cannot be mounted alone: its .git file names the worktree's git folder by an absolute host path, which does not
# exist in the container (and cannot, a Windows path is no container path). Worktrees live under the main checkout
# (.worktrees/<topic>), so the main checkout is mounted at the container root instead, the working folder is the
# worktree inside it, and a container copy of the .git file, naming the same git folder by its container path, is
# mounted over the worktree's .git file. The host's .git file and git's own metadata are never changed; the copy
# lives in the worktree's git folder, which `git worktree remove` deletes. Submodules need nothing: git writes their
# .git files and core.worktree as relative paths, which hold in the container since the layout is the same.
#
# Usage: docker-mount.sh <checkout> [<container root, default /src>]

set -euo pipefail

if [ "$#" -lt 1 ] || [ -z "$1" ]; then
    echo "usage: docker-mount.sh <checkout> [<container root>]" >&2
    exit 2
fi
[ -d "$1" ] || { echo "docker-mount: no such folder: $1" >&2; exit 2; }
checkout="$(cd "$1" && pwd -P)"
root="${2:-/src}"

# Prints the canonical absolute form of a folder git reports, so that every path compared comes from pwd -P.
canonical() {
    (cd "$checkout" && cd "$1" && pwd -P)
}

alone() {
    printf -- '-v %q:%q -w %q\n' "$checkout" "$root" "$root"
}

if ! git_dir="$(git -C "$checkout" rev-parse --git-dir 2>/dev/null)"; then
    alone
    exit 0
fi
git_dir="$(canonical "$git_dir")"
common_dir="$(canonical "$(git -C "$checkout" rev-parse --git-common-dir)")"
if [ "$git_dir" = "$common_dir" ]; then
    alone
    exit 0
fi

top="$(canonical "$(git -C "$checkout" rev-parse --show-toplevel)")"
main="$(dirname "$common_dir")"
case "$top/" in
    "$main"/*/) ;;
    *)
        echo "docker-mount: the worktree $top is not under the main checkout $main, so the container cannot reach" \
            "its git folder: create worktrees under the main checkout (.worktrees/<topic>)" >&2
        exit 1
        ;;
esac
case "$git_dir/" in
    "$main"/*/) ;;
    *)
        echo "docker-mount: the git folder $git_dir is not under the main checkout $main" >&2
        exit 1
        ;;
esac
rel="${top#"$main"/}"
gitfile="$git_dir/container-gitfile"
content="gitdir: $root/${git_dir#"$main"/}"
if [ ! -f "$gitfile" ] || [ "$(cat "$gitfile")" != "$content" ]; then
    printf '%s\n' "$content" >"$gitfile"
fi
printf -- '-v %q:%q -v %q:%q:ro -w %q\n' "$main" "$root" "$gitfile" "$root/$rel/.git" "$root/$rel"
