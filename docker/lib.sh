# shellcheck shell=bash
# Shared helpers for the build image scripts, sourced by install-toolchain.sh.
# prop reads one key of a properties file, fetch_verified downloads a pinned file and checks its SHA-256,
# unpack extracts an archive and drops its single top-level folder when it has one.

# prop <file> <key>: print the value of <key>. Fails when the key is missing, duplicated or empty.
prop() {
    local file=$1 key=$2 value
    if ! value=$(awk -v k="$key" '
        /^[[:space:]]*#/ { next }
        index($0, k "=") == 1 { v = substr($0, length(k) + 2); n++ }
        END { if (n != 1 || v == "") exit 1; print v }' "$file"); then
        echo "error: key '$key' is missing, duplicated or empty in $file" >&2
        return 1
    fi
    printf '%s\n' "$value"
}

# is_sha256 <value>: true when <value> is 64 lowercase hexadecimal digits.
is_sha256() {
    [[ $1 =~ ^[0-9a-f]{64}$ ]]
}

# fetch_verified <url> <sha256> <out>: download <url> to <out>, then check its SHA-256. On a mismatch the file
# is deleted and the call fails, so nothing unverified is ever left behind. An <out> that already holds the
# expected bytes is kept without downloading.
fetch_verified() {
    local url=$1 expected=$2 out=$3 actual
    if ! is_sha256 "$expected"; then
        echo "error: '$expected' is not a SHA-256 (64 lowercase hex digits) for $url" >&2
        return 1
    fi
    # A file already verified by an earlier run (download cache) is reused as it is.
    if [[ -f $out ]] && [[ $(sha256sum "$out" | cut -d' ' -f1) == "$expected" ]]; then
        return 0
    fi
    rm -f "$out" "$out.part"
    if ! curl -fsSL --retry 3 --retry-delay 5 -o "$out.part" "$url"; then
        rm -f "$out.part"
        echo "error: download failed: $url" >&2
        return 1
    fi
    actual=$(sha256sum "$out.part" | cut -d' ' -f1)
    if [[ $actual != "$expected" ]]; then
        rm -f "$out.part"
        echo "error: SHA-256 mismatch for $url" >&2
        echo "  expected $expected" >&2
        echo "  actual   $actual" >&2
        return 1
    fi
    mv "$out.part" "$out"
}

# fetch_prop <props> <prefix> <out>: fetch_verified with <prefix>.url and <prefix>.sha256 from <props>.
fetch_prop() {
    local props=$1 prefix=$2 out=$3 url sha
    url=$(prop "$props" "$prefix.url")
    sha=$(prop "$props" "$prefix.sha256")
    fetch_verified "$url" "$sha" "$out"
}

# unpack <archive> <dest>: extract a .zip or a tar archive (gz, bz2, xz) into <dest>, which must not exist yet.
# When the archive holds exactly one top-level folder, that folder becomes <dest>. Everything unpacked is made
# readable (and folders and executables runnable) by every user.
unpack() {
    local archive=$1 dest=$2 tmp entries
    if [[ -e $dest ]]; then
        echo "error: $dest already exists" >&2
        return 1
    fi
    mkdir -p "$(dirname "$dest")"
    tmp=$(mktemp -d "$(dirname "$dest")/.unpack.XXXXXX")
    # mktemp creates the folder 0700; it may become <dest> itself, which every user must read.
    chmod 755 "$tmp"
    case $archive in
        *.zip) unzip -q "$archive" -d "$tmp" ;;
        *.tar.gz | *.tgz | *.tar.bz2 | *.tar.xz | *.tar) tar -xf "$archive" -C "$tmp" ;;
        *)
            rm -rf "$tmp"
            echo "error: unknown archive type: $archive" >&2
            return 1
            ;;
    esac
    entries=$(find "$tmp" -mindepth 1 -maxdepth 1 | wc -l)
    if [[ $entries -eq 1 ]] && [[ -d $(find "$tmp" -mindepth 1 -maxdepth 1) ]] \
        && [[ ! -L $(find "$tmp" -mindepth 1 -maxdepth 1) ]]; then
        mv "$(find "$tmp" -mindepth 1 -maxdepth 1)" "$dest"
        rmdir "$tmp"
    else
        mv "$tmp" "$dest"
    fi
    # Some archives (the SDK CMake) carry owner-only modes; every user of the image must read and run them.
    chmod -R a+rX "$dest"
}
