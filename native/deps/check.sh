#!/usr/bin/env bash
# Checks the output of build.sh: every target has its headers and static libraries, every object in every .a is
# built for that target's machine (ELF e_machine, read with readelf -h; for "host", the machine recorded at build
# time in <out>/host/.machine), and the OpenSSL and libplist headers and
# pkg-config files carry the pinned versions (OpenSSL 3.x).
#
# Usage: check.sh [target...]   default: every ABI of config/abis.txt plus "host".
# Needs readelf (GNU or LLVM: READELF overrides it). Same overrides as build.sh for the tests.

set -euo pipefail
shopt -s inherit_errexit

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
# shellcheck source-path=SCRIPTDIR source=lib.sh
source "$here/lib.sh"

versions="${AIRCAST_VERSIONS_FILE:-$repo/config/versions.properties}"
abis_file="${AIRCAST_ABIS_FILE:-$repo/config/abis.txt}"
out="${AIRCAST_DEPS_OUT:-$repo/build/deps}"
readelf="${READELF:-$(command -v readelf || command -v llvm-readelf || true)}"
[ -n "$readelf" ] || { echo "deps-check: no readelf found (set READELF)" >&2; exit 1; }

ossl_version="$(deps_prop "$versions" openssl.version)"
plist_version="$(deps_prop "$versions" libplist.version)"

if [ "$#" -gt 0 ]; then
    targets=("$@")
else
    mapfile -t targets < <(deps_abis "$abis_file")
    targets+=("host")
fi

errors=0
problem() {
    echo "deps-check: $*" >&2
    errors=$((errors + 1))
}

for target in "${targets[@]}"; do
    prefix="$out/$target"
    if [ "$target" = "host" ]; then
        # The host prefix is checked against the machine it was built on, which build.sh records.
        if [ -f "$prefix/.machine" ]; then
            machine="$(deps_elf_machine "host:$(cat "$prefix/.machine")")"
        else
            problem "host: .machine is missing"
            machine="$(deps_elf_machine host)"
        fi
    else
        machine="$(deps_elf_machine "$target")"
    fi
    for file in include/openssl/ssl.h include/openssl/opensslv.h include/plist/plist.h \
        lib/libcrypto.a lib/libssl.a lib/libplist-2.0.a; do
        [ -f "$prefix/$file" ] || problem "$target: $file is missing"
    done

    for lib in "$prefix"/lib/*.a; do
        [ -f "$lib" ] || continue
        machines="$("$readelf" -h "$lib" 2>/dev/null | sed -n 's/^[[:space:]]*Machine:[[:space:]]*\(.*[^[:space:]]\)[[:space:]]*$/\1/p' || true)"
        if [ -z "$machines" ]; then
            problem "$target: $(basename "$lib") holds no ELF object"
            continue
        fi
        wrong="$(printf '%s\n' "$machines" | grep -vxF "$machine" | sort -u || true)"
        [ -z "$wrong" ] || problem "$target: $(basename "$lib") has objects for '$wrong', expected '$machine'"
    done

    header="$prefix/include/openssl/opensslv.h"
    if [ -f "$header" ]; then
        major="$(sed -n 's/^#[[:space:]]*define[[:space:]]*OPENSSL_VERSION_MAJOR[[:space:]]*\([0-9]*\).*/\1/p' "$header")"
        [ "$major" = "3" ] || problem "$target: OpenSSL major version is '$major', expected 3"
        text="$(sed -n 's/^#[[:space:]]*define[[:space:]]*OPENSSL_VERSION_STR[[:space:]]*"\([^"]*\)".*/\1/p' "$header")"
        [ "$text" = "$ossl_version" ] || problem "$target: OpenSSL headers are '$text', expected '$ossl_version'"
    fi
    pc="$prefix/lib/pkgconfig/libplist-2.0.pc"
    if [ -f "$pc" ]; then
        text="$(sed -n 's/^Version:[[:space:]]*//p' "$pc")"
        [ "$text" = "$plist_version" ] || problem "$target: libplist is '$text', expected '$plist_version'"
    else
        problem "$target: lib/pkgconfig/libplist-2.0.pc is missing"
    fi
    [ "$errors" -gt 0 ] || echo "deps-check: $target ok ($machine, OpenSSL $ossl_version, libplist $plist_version)"
done

if [ "$errors" -gt 0 ]; then
    echo "deps-check: $errors problem(s)" >&2
    exit 1
fi
