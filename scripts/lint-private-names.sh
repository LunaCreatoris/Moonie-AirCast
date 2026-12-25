#!/usr/bin/env bash
# Fails when a private word appears in anything a commit would publish: a file's content (working copy and index,
# symbolic link targets included), a file name, a commit message, or a commit's author or committer name and email.
# The words come from a git-ignored list, one word per line (blank lines and lines starting with # are ignored,
# leading and trailing blanks and a UTF-8 byte order mark are dropped), by default <folder>/.private-names. In a
# linked git worktree that has no list of its own, the main checkout's list is used (the parent of git's common
# folder), since the git-ignored list is never copied into new worktrees. Without any list the check is skipped, and
# says so. The word is never printed, only the places that hold it.
# Text and words are compared after Unicode NFC normalisation and case folding, whatever the locale, so accented
# words match in any case and in their decomposed (NFD) spelling. Files are read whole, NUL bytes included, and also
# decoded as UTF-16 when they look like it, so binary-looking and Windows-saved text files are scanned too.
# Usage: lint-private-names.sh <folder> [word-list]. In a git repository, the files checked are the tracked ones
# and the untracked ones that are not ignored; elsewhere, every file the folder's .gitignore files keep. Git-ignored
# files such as the word list and the decision register are never committed, so never scanned.
# Submodules are not scanned. Needs Python 3 (the tools image has it).

set -euo pipefail

if [ "$#" -lt 1 ] || [ -z "$1" ]; then
    echo "usage: lint-private-names.sh <folder> [word-list]" >&2
    exit 2
fi
root="$1"
[ -d "$root" ] || { echo "lint-private-names: no such folder: $root" >&2; exit 2; }
list="${2:-$root/.private-names}"

# No list of its own in a linked worktree: use the main checkout's, the folder that holds git's common folder.
if [ "$#" -lt 2 ] && [ ! -f "$list" ] && common="$(git -C "$root" rev-parse --git-common-dir 2>/dev/null)"; then
    main="$(cd "$root" && cd "$common" && cd .. && pwd)" || main=""
    if [ -n "$main" ] && [ -f "$main/.private-names" ]; then
        list="$main/.private-names"
    fi
fi

if [ ! -f "$list" ]; then
    echo "lint-private-names: skipped, no word list at $list (one private word per line, git-ignored)."
    exit 0
fi
command -v python3 >/dev/null 2>&1 || { echo "lint-private-names: needs python3" >&2; exit 2; }

exec python3 -I - "$root" "$list" <<'PY'
import os
import subprocess
import sys
import tempfile
import unicodedata


def fold(text):
    """Compares text the same whatever its case, composition or locale."""
    return unicodedata.normalize("NFC", unicodedata.normalize("NFC", text).casefold())


def git(*args, cwd=".", env=None):
    return subprocess.run(["git", *args], cwd=cwd, env=env, check=True, capture_output=True).stdout


def decodings(data):
    """Every reading of the bytes worth scanning: UTF-8 (NUL bytes kept), and UTF-16 when it looks like it."""
    texts = [data.decode("utf-8", errors="replace")]
    if data[:2] in (b"\xff\xfe", b"\xfe\xff"):
        texts.append(data.decode("utf-16", errors="replace"))
    elif data.count(b"\0") * 4 >= len(data) > 1:
        texts.append(data[len(data) % 2:].decode("utf-16-le", errors="replace"))
        texts.append(data[len(data) % 2:].decode("utf-16-be", errors="replace"))
    return texts


def lines_with_word(data, words):
    """Line numbers (1-based) of the lines holding a word, in any reading of the bytes."""
    found = set()
    for text in decodings(data):
        folded = fold(text)
        if not any(word in folded for word in words):
            continue
        for number, line in enumerate(text.splitlines(), 1):
            line = fold(line)
            if any(word in line for word in words):
                found.add(number)
        if not found:
            # The word spans a line break of this reading: report the file itself.
            found.add(1)
    return found


def main():
    root, list_path = sys.argv[1], sys.argv[2]
    with open(list_path, "rb") as handle:
        raw = handle.read().decode("utf-8-sig", errors="replace")
    words = []
    for line in raw.splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            words.append(fold(line))
    if not words:
        print(f"lint-private-names: skipped, the word list {list_path} is empty.")
        return 0
    list_real = os.path.realpath(list_path)

    os.chdir(root)
    found = []

    def report(message):
        found.append(message)
        print(f"lint-private-names: {message}", file=sys.stderr)

    in_repo = False
    try:
        top = git("rev-parse", "--show-toplevel").decode().strip()
        in_repo = os.path.realpath(top) == os.path.realpath(".")
    except (subprocess.CalledProcessError, OSError):
        pass

    # Paths that would be committed, and the index blobs of the tracked ones.
    staged = {}
    if in_repo:
        listing = git("ls-files", "-z", "--cached", "--others", "--exclude-standard")
        for entry in git("ls-files", "-z", "--stage").split(b"\0"):
            if not entry:
                continue
            meta, path = entry.split(b"\t", 1)
            mode, blob, _ = meta.split(b" ")
            if mode != b"160000":
                staged[path] = blob
    else:
        with tempfile.TemporaryDirectory() as scratch:
            index = os.path.join(scratch, "index")
            git("init", "-q", index)
            listing = git("--git-dir=" + os.path.join(index, ".git"), "--work-tree=.", "ls-files", "-z", "--others",
                          "--exclude-standard")
    paths = []
    for path in dict.fromkeys(p for p in listing.split(b"\0") if p):
        if not in_repo and os.path.realpath(os.fsdecode(path)) == list_real:
            continue
        if path.split(b"/")[-1].startswith(b".smbdelete"):
            continue
        if os.path.isdir(path) and not os.path.islink(path) and path not in staged:
            continue
        paths.append(path)

    # File names.
    named = [p for p in paths if any(w in fold(p.decode("utf-8", errors="replace")) for w in words)]
    if named:
        report(f"private word in a file name: {len(named)} file(s)")

    # File contents: the working copy (a link's target for a symbolic link) and the index.
    places = set()

    def scan(path, data, where=""):
        for number in lines_with_word(data, words):
            places.add(f"{path.decode('utf-8', errors='replace')}{where}:{number}")

    for path in paths:
        if os.path.islink(path):
            scan(path, os.fsencode(os.readlink(path)))
        elif os.path.isfile(path):
            with open(path, "rb") as handle:
                scan(path, handle.read())
    # What the next commit carries is the index: a word staged then removed from the working copy still counts.
    kept = set(paths)
    blobs = [(path, blob) for path, blob in staged.items() if path in kept]
    if blobs:
        request = b"".join(blob + b"\n" for _, blob in blobs)
        out = subprocess.run(["git", "cat-file", "--batch"], input=request, check=True, capture_output=True).stdout
        offset = 0
        for path, _ in blobs:
            header_end = out.index(b"\n", offset)
            header = out[offset:header_end].split(b" ")
            offset = header_end + 1
            if len(header) < 3:
                continue
            size = int(header[2])
            data = out[offset:offset + size]
            offset += size + 1
            scan(path, data)
    if places:
        listed = "\n".join(sorted(places))
        report(f"private word in these lines (shown by place only):\n{listed}")

    # Commits: messages, author and committer names and emails.
    if in_repo and subprocess.run(["git", "rev-parse", "--verify", "-q", "HEAD"], capture_output=True).returncode == 0:
        log = git("log", "--format=%h%x00%an%x00%ae%x00%cn%x00%ce%x00%B%x00%x01", "HEAD")
        messages, people = [], []
        for record in log.split(b"\0\x01"):
            fields = record.lstrip(b"\n").split(b"\0")
            if len(fields) < 6:
                continue
            short = fields[0].decode()
            if lines_with_word(fields[5], words):
                messages.append(short)
            if any(lines_with_word(field, words) for field in fields[1:5]):
                people.append(short)
        if messages:
            report("private word in a commit message: " + " ".join(messages))
        if people:
            report("private word in a commit's author or committer name or email: " + " ".join(people))

    if found:
        return 1
    print("lint-private-names: no private word found.")
    return 0


sys.exit(main())
PY
