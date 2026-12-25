#!/usr/bin/env bash
# Prints the content hash that tags the build image: the first 16 hex digits of a SHA-256 over the name and
# bytes of every input of the image build (the Dockerfile, its ignore file, the docker/ scripts and properties,
# and config/versions.properties). Same inputs, same tag, on every host. Run from the repository root.
set -euo pipefail

inputs=(config/versions.properties)
while IFS= read -r f; do
    inputs+=("$f")
done < <(find docker -maxdepth 1 -type f \( -name '*.sh' -o -name '*.properties' -o -name 'build.Dockerfile*' \) \
    | LC_ALL=C sort)

for f in "${inputs[@]}"; do
    printf '%s\n' "$f"
    sha256sum <"$f" | cut -d' ' -f1
done | sha256sum | cut -c1-16
