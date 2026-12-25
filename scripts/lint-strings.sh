#!/usr/bin/env bash
# Fails when a translation is not complete: every locale of config/locales.txt has every default string of every
# module, the same placeholders, the plural quantities of its language, and every values-<locale> folder is listed
# (scripts/strings_check.py says every rule). Usage: lint-strings.sh <folder>. Needs Python 3.

set -euo pipefail

if [ "$#" -lt 1 ] || [ -z "$1" ]; then
    echo "usage: lint-strings.sh <folder>" >&2
    exit 2
fi
[ -d "$1" ] || { echo "lint-strings: no such folder: $1" >&2; exit 2; }
command -v python3 >/dev/null 2>&1 || { echo "lint-strings: needs python3" >&2; exit 2; }

exec python3 -B "$(dirname "${BASH_SOURCE[0]}")/strings_check.py" --root "$1"
