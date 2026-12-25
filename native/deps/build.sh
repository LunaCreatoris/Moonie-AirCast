#!/usr/bin/env bash
# Builds OpenSSL and libplist as static libraries for every Android ABI of config/abis.txt, plus one build for the
# machine running it ("host", used by the host-side native tests). Versions, URLs and SHA-256 come from
# config/versions.properties. Each target builds in its own work folder into its own prefix, <out>/<abi>/{include,lib},
# all targets at once as parallel jobs, each make using every CPU. A failing target fails the run and prints its log.
# A target whose stamp (versions, minSdk, NDK or host machine, this builder's own code) still matches is not
# rebuilt.
#
# Usage: build.sh [target...]   targets: ABIs of config/abis.txt and "host"; default: all of them.
# Runs in the build image (`just deps`). Needs bash, curl, tar with gzip and bzip2, perl, make, a host C compiler,
# and the NDK (ANDROID_NDK_ROOT, ANDROID_NDK_HOME, or <ANDROID_HOME or ANDROID_SDK_ROOT>/ndk/<android.ndk.version>).
# Overrides, for the tests: AIRCAST_VERSIONS_FILE, AIRCAST_ABIS_FILE, AIRCAST_DEPS_OUT, AIRCAST_DEPS_WORK.

set -euo pipefail
shopt -s inherit_errexit

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="$(cd "$here/../.." && pwd)"
# shellcheck source-path=SCRIPTDIR source=lib.sh
source "$here/lib.sh"

versions="${AIRCAST_VERSIONS_FILE:-$repo/config/versions.properties}"
abis_file="${AIRCAST_ABIS_FILE:-$repo/config/abis.txt}"
out="${AIRCAST_DEPS_OUT:-$repo/build/deps}"

ossl_version="$(deps_prop "$versions" openssl.version)"
ossl_url="$(deps_prop "$versions" openssl.url)"
ossl_sha="$(deps_prop "$versions" openssl.sha256)"
plist_version="$(deps_prop "$versions" libplist.version)"
plist_url="$(deps_prop "$versions" libplist.url)"
plist_sha="$(deps_prop "$versions" libplist.sha256)"
api="$(deps_prop "$versions" android.min_sdk)"
ndk_version="$(deps_prop "$versions" android.ndk.version)"
cores="$(deps_cores)"

# The targets: the arguments, or every listed ABI plus the host. Unknown ABIs stop the run before any work.
if [ "$#" -gt 0 ]; then
    targets=("$@")
else
    mapfile -t targets < <(deps_abis "$abis_file")
    targets+=("host")
fi
# A target listed twice (a merge leftover in abis.txt, a repeated argument) is built once: two builds of one target
# would share its work folder and prefix at the same time and corrupt each other.
unique=()
for target in "${targets[@]}"; do
    case " ${unique[*]} " in
        *" $target "*) echo "deps: $target is listed twice, building it once" >&2 ;;
        *) unique+=("$target") ;;
    esac
done
targets=("${unique[@]}")
android=0
for target in "${targets[@]}"; do
    if [ "$target" != "host" ]; then
        deps_triple "$target" >/dev/null
        android=1
    fi
done

# Finds the NDK and its LLVM tool folder, only when an Android target is asked for.
ndk=""
ndk_bin=""
if [ "$android" = 1 ]; then
    for candidate in "${ANDROID_NDK_ROOT:-}" "${ANDROID_NDK_HOME:-}" \
        "${ANDROID_HOME:+$ANDROID_HOME/ndk/$ndk_version}" "${ANDROID_SDK_ROOT:+$ANDROID_SDK_ROOT/ndk/$ndk_version}"; do
        if [ -n "$candidate" ] && [ -d "$candidate/toolchains/llvm/prebuilt" ]; then
            ndk="$candidate"
            break
        fi
    done
    [ -n "$ndk" ] || { echo "deps: no NDK found (set ANDROID_NDK_ROOT, or install NDK $ndk_version)" >&2; exit 1; }
    for candidate in "$ndk"/toolchains/llvm/prebuilt/*/bin; do
        ndk_bin="$candidate"
        break
    done
    [ -d "$ndk_bin" ] || { echo "deps: the NDK at $ndk has no toolchains/llvm/prebuilt/<host>/bin" >&2; exit 1; }
fi

# The stamp of a target: everything its output depends on. A change of any of them rebuilds it.
stamp_of() {
    {
        echo "target=$1"
        echo "openssl=$ossl_version $ossl_url $ossl_sha"
        echo "libplist=$plist_version $plist_url $plist_sha"
        if [ "$1" = "host" ]; then
            echo "machine=$(uname -m)"
        else
            echo "api=$api"
            echo "ndk=$ndk_version"
        fi
        cat "$here/build.sh" "$here/lib.sh"
    } | { if command -v sha256sum >/dev/null 2>&1; then sha256sum; else shasum -a 256; fi; } | cut -d ' ' -f 1
}

up_to_date() {
    local prefix="$out/$1"
    [ -f "$prefix/.stamp" ] && [ "$(cat "$prefix/.stamp")" = "$(stamp_of "$1")" ] \
        && [ -f "$prefix/lib/libcrypto.a" ] && [ -f "$prefix/lib/libssl.a" ] && [ -f "$prefix/lib/libplist-2.0.a" ]
}

todo=()
for target in "${targets[@]}"; do
    if up_to_date "$target"; then
        echo "deps: $target is up to date"
    else
        todo+=("$target")
    fi
done
if [ "${#todo[@]}" = 0 ]; then
    echo "deps: nothing to build"
    exit 0
fi

# Downloads a source archive once into <out>/downloads and checks its SHA-256 (also when it was already there).
fetch() {
    local url="$1" sha="$2" file
    file="$out/downloads/$(basename "$url")"
    mkdir -p "$out/downloads"
    if [ ! -f "$file" ]; then
        echo "deps: downloading $url" >&2
        curl -fsSL --retry 3 -o "$file.part" "$url"
        mv -f "$file.part" "$file"
    fi
    deps_verify_sha256 "$file" "$sha" || return 1
    printf '%s\n' "$file"
}
ossl_tar="$(fetch "$ossl_url" "$ossl_sha")"
plist_tar="$(fetch "$plist_url" "$plist_sha")"

work="${AIRCAST_DEPS_WORK:-}"
if [ -z "$work" ]; then
    work="$(mktemp -d)"
    trap 'rm -rf "$work"' EXIT
fi

# Builds one target in its own work folder, then copies its staging prefix into <out>/<target>. The prefix is
# emptied in place, never deleted and recreated (network share rule), and its stamp is written last.
build_target() {
    local target="$1" dir="$work/$1" stage="$work/$1/stage" prefix="$out/$1"
    local ossl_conf=() plist_conf=() extra
    mkdir -p "$dir"
    extra="$(deps_openssl_extra "$target")"
    if [ "$target" = "host" ]; then
        ossl_conf=(no-shared no-tests no-docs -fPIC)
        plist_conf=()
    else
        local triple
        triple="$(deps_triple "$target")"
        export ANDROID_NDK_ROOT="$ndk" ANDROID_NDK_HOME="$ndk"
        export PATH="$ndk_bin:$PATH"
        command -v "$triple$api-clang" >/dev/null \
            || { echo "deps: $triple$api-clang not found in $ndk_bin" >&2; return 1; }
        ossl_conf=("$(deps_openssl_target "$target")" no-shared no-tests no-docs -fPIC "-D__ANDROID_API__=$api")
        plist_conf=("--host=$triple" "CC=$triple$api-clang" "CXX=$triple$api-clang++"
            AR=llvm-ar RANLIB=llvm-ranlib STRIP=llvm-strip NM=llvm-nm)
    fi
    if [ -n "$extra" ]; then
        # shellcheck disable=SC2206 # the extra options are words on purpose
        ossl_conf+=($extra)
    fi

    echo "== $target: OpenSSL $ossl_version (${ossl_conf[*]})"
    tar -xzf "$ossl_tar" -C "$dir"
    (
        cd "$dir/openssl-$ossl_version"
        perl ./Configure "${ossl_conf[@]}" "--prefix=$stage" --libdir=lib
        make "-j$cores" build_libs
        make install_dev
    )

    echo "== $target: libplist $plist_version (${plist_conf[*]})"
    tar -xjf "$plist_tar" -C "$dir"
    (
        cd "$dir/libplist-$plist_version"
        sh ./configure "${plist_conf[@]}" "--prefix=$stage" --without-cython --disable-shared --enable-static --with-pic
        make "-j$cores"
        make install
    )

    mkdir -p "$prefix"
    find "$prefix" -mindepth 1 -delete
    cp -R "$stage/include" "$stage/lib" "$prefix/"
    [ "$target" != "host" ] || uname -m >"$prefix/.machine"
    stamp_of "$target" >"$prefix/.stamp"
    echo "== $target: done"
}

# Every target at once, each with its own log. All of them run to the end, then the failures are reported.
# Job control puts each target build in its own process group, so that a stop (SIGTERM from a stopped container or a
# timeout, SIGINT from Ctrl-C) reaches the whole group, every configure and make inside included, and not only the
# subshell. A stopped target has no stamp (removed before it starts, written last), so the next run rebuilds it.
mkdir -p "$out/logs"
pids=()
stop_builds() {
    trap - TERM INT
    echo "deps: stopped, stopping the target builds" >&2
    for pid in "${pids[@]}"; do
        kill -TERM -- "-$pid" 2>/dev/null || true
    done
    wait 2>/dev/null || true
    for target in "${todo[@]}"; do
        rm -f "$out/$target/.stamp"
    done
    exit 143
}
trap stop_builds TERM INT
set -m
for target in "${todo[@]}"; do
    rm -f "$out/$target/.stamp"
    echo "deps: building $target (log: $out/logs/$target.log)"
    (
        start="$(date +%s)"
        build_target "$target" >"$out/logs/$target.log" 2>&1
        echo "deps: $target built in $(($(date +%s) - start)) s"
    ) &
    pids+=("$!")
done
set +m
failed=()
for i in "${!todo[@]}"; do
    if ! wait "${pids[$i]}"; then
        failed+=("${todo[$i]}")
    fi
done
for target in "${failed[@]}"; do
    echo "deps: $target FAILED; end of $out/logs/$target.log:" >&2
    tail -n 80 "$out/logs/$target.log" >&2
done
if [ "${#failed[@]}" -gt 0 ]; then
    echo "deps: failed targets: ${failed[*]}" >&2
    exit 1
fi
echo "deps: built ${todo[*]} into $out"
