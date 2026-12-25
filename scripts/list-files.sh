#!/usr/bin/env bash
# Prints, NUL-separated and relative to the folder, the files git would commit from it: tracked files and new files
# that are not ignored. Git-ignored files (decision register, word lists, build output) are never listed,
# nor symbolic links, folders or submodule contents. Outside a git repository, such as a worktree mounted alone in a
# container, a throwaway git index applies the folder's .gitignore files.
# Usage: list-files.sh <folder>. Shared by the repository lints and the ShellCheck recipe.

set -euo pipefail

if [ "$#" -lt 1 ] || [ -z "$1" ]; then
    echo "usage: list-files.sh <folder>" >&2
    exit 2
fi
[ -d "$1" ] || { echo "list-files: no such folder: $1" >&2; exit 2; }
cd "$1"

scratch="$(mktemp -d)"
trap 'rm -rf "$scratch"' EXIT
if git rev-parse --is-inside-work-tree >/dev/null 2>&1 && [ "$(git rev-parse --show-toplevel)" = "$(pwd -P)" ]; then
    git ls-files -z --cached --others --exclude-standard >"$scratch/list"
else
    git init -q "$scratch/index"
    git --git-dir="$scratch/index/.git" --work-tree=. ls-files -z --others --exclude-standard >"$scratch/list"
fi

while IFS= read -r -d '' file; do
    if [ -f "$file" ] && [ ! -L "$file" ]; then
        printf '%s\0' "$file"
    fi
done <"$scratch/list"
