#!/usr/bin/env bash
# Installs one pinned component of the build image: install-toolchain.sh <component> <properties>...
# Versions, URLs and SHA-256 come only from the properties files given (config/versions.properties in the image);
# each key is looked up in the first file that holds its prefix. Every download is
# checked against its SHA-256 and the install fails on a mismatch.
# AIRCAST_OPT (default /opt) is the install root, so the tests can install into a scratch folder.
# AIRCAST_DL (default: a temporary folder) keeps the verified downloads, so a cache can serve the next build.
set -euo pipefail

here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
# shellcheck source=docker/lib.sh
source "$here/lib.sh"

if [[ $# -lt 2 ]]; then
    echo "usage: install-toolchain.sh <component> <properties>..." >&2
    exit 2
fi
component=$1
shift
prop_files=("$@")

opt=${AIRCAST_OPT:-/opt}
sdk=$opt/android-sdk
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
downloads=${AIRCAST_DL:-$work/downloads}

# props_for <prefix>: the first properties file that defines <prefix>.url.
props_for() {
    local f
    for f in "${prop_files[@]}"; do
        if grep -q "^$1\.url=" "$f"; then
            printf '%s\n' "$f"
            return 0
        fi
    done
    echo "error: no properties file defines $1.url" >&2
    return 1
}

# value <key>: the value of <key> in the file that defines its prefix.
value() {
    local prefix=${1%.*}
    prop "$(props_for "$prefix")" "$1"
}

# get <prefix>: download the component into the work folder, keeping the URL's file name so unpack knows the
# archive type, and set $file to the verified file. Not called in a subshell, so a failure stops the script.
get() {
    local props url
    props=$(props_for "$1")
    url=$(prop "$props" "$1.url")
    mkdir -p "$downloads"
    file=$downloads/${url##*/}
    fetch_prop "$props" "$1" "$file"
}

case $component in
    jdk)
        get jdk
        unpack "$file" "$opt/jdk"
        ;;
    cmdline-tools)
        get android.cmdline_tools
        unpack "$file" "$sdk/cmdline-tools/latest"
        ;;
    build-tools)
        get android.build_tools
        version=$(value android.build_tools.version)
        unpack "$file" "$sdk/build-tools/$version"
        ;;
    platform-tools)
        get android.platform_tools
        unpack "$file" "$sdk/platform-tools"
        ;;
    platform)
        get android.platform
        version=$(value android.platform.version)
        unpack "$file" "$sdk/platforms/android-$version"
        ;;
    ndk)
        get android.ndk
        version=$(value android.ndk.version)
        unpack "$file" "$sdk/ndk/$version"
        ;;
    cmake)
        get cmake
        version=$(value cmake.version)
        unpack "$file" "$sdk/cmake/$version"
        ;;
    ktlint)
        mkdir -p "$opt/tools/bin"
        get ktlint
        install -m 755 "$file" "$opt/tools/bin/ktlint"
        ;;
    shellcheck)
        get shellcheck
        unpack "$file" "$work/shellcheck"
        mkdir -p "$opt/tools/bin"
        install -m 755 "$work/shellcheck/shellcheck" "$opt/tools/bin/shellcheck"
        ;;
    *)
        echo "error: unknown component '$component'" >&2
        exit 2
        ;;
esac
