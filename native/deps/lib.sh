#!/usr/bin/env bash
# Shared functions of the native dependency builder (build.sh, check.sh) and its tests. Source it, do not run it.
# Pure helpers: no global state is changed here, every input is an argument.

# Prints the value of <key> in a .properties file (key=value lines, # comments). Fails when the key is missing.
deps_prop() {
    local file="$1" key="$2" line
    line="$(grep -E "^[[:space:]]*${key//./\\.}[[:space:]]*=" "$file" | tail -n 1 || true)"
    if [ -z "$line" ]; then
        echo "deps: '$key' is missing from $file" >&2
        return 1
    fi
    line="${line#*=}"
    line="${line#"${line%%[![:space:]]*}"}"
    line="${line%"${line##*[![:space:]]}"}"
    printf '%s\n' "$line"
}

# Prints the ABIs listed in an abis.txt file, one per line, without comments and blank lines.
deps_abis() {
    grep -vE '^[[:space:]]*(#|$)' "$1" | tr -d ' \t\r'
}

# Prints the clang target triple of an Android ABI (the prefix of the NDK's <triple><api>-clang).
deps_triple() {
    case "$1" in
        arm64-v8a) echo "aarch64-linux-android" ;;
        armeabi-v7a) echo "armv7a-linux-androideabi" ;;
        x86_64) echo "x86_64-linux-android" ;;
        *) echo "deps: unknown ABI '$1' (known: arm64-v8a, armeabi-v7a, x86_64)" >&2; return 1 ;;
    esac
}

# Prints the OpenSSL Configure target of an Android ABI.
deps_openssl_target() {
    case "$1" in
        arm64-v8a) echo "android-arm64" ;;
        armeabi-v7a) echo "android-arm" ;;
        x86_64) echo "android-x86_64" ;;
        *) echo "deps: unknown ABI '$1' (known: arm64-v8a, armeabi-v7a, x86_64)" >&2; return 1 ;;
    esac
}

# Prints the extra OpenSSL Configure options of an ABI. Assembly stays on for every ABI, armeabi-v7a included:
# OpenSSL 3.x builds its ARMv7 assembly with the NDK clang, and AES and ChaCha speed matter most on the 32-bit
# TVs. If a toolchain ever breaks it, add no-asm here for that ABI only, with the toolchain and the failure it works
# around written next to it.
deps_openssl_extra() {
    case "$1" in
        arm64-v8a | armeabi-v7a | x86_64 | host) echo "" ;;
        *) echo "deps: unknown ABI '$1'" >&2; return 1 ;;
    esac
}

# Prints the ELF machine name readelf -h reports for the objects of an ABI. "host" is the machine running this;
# "host:<uname -m>" is a given machine (the one a host prefix was built on).
deps_elf_machine() {
    local abi="$1" machine
    case "$abi" in
        host) machine="$(uname -m)" ;;
        host:*) machine="${abi#host:}" ;;
        *) machine="" ;;
    esac
    if [ -n "$machine" ]; then
        case "$machine" in
            x86_64 | amd64) abi="x86_64" ;;
            aarch64 | arm64) abi="arm64-v8a" ;;
            armv7* | armv8l) abi="armeabi-v7a" ;;
            *) echo "deps: unsupported host machine '$machine'" >&2; return 1 ;;
        esac
    fi
    case "$abi" in
        arm64-v8a) echo "AArch64" ;;
        armeabi-v7a) echo "ARM" ;;
        x86_64) echo "Advanced Micro Devices X86-64" ;;
        *) echo "deps: unknown ABI '$abi'" >&2; return 1 ;;
    esac
}

# Prints the SHA-256 of a file, with whichever tool the system has.
deps_sha256_of() {
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum "$1" | cut -d ' ' -f 1
    else
        shasum -a 256 "$1" | cut -d ' ' -f 1
    fi
}

# Fails, and removes the file so that the next run downloads it again, when its SHA-256 is not <expected>. The pin is
# hexadecimal in either case (upstream pages often print it in upper case). A pin that is not 64 hexadecimal digits
# is a configuration error: it fails without touching the file, which may well be the right download.
deps_verify_sha256() {
    local file="$1" expected actual
    expected="$(printf '%s' "$2" | tr '[:upper:]' '[:lower:]')"
    if ! printf '%s' "$expected" | grep -qxE '[0-9a-f]{64}'; then
        echo "deps: malformed SHA-256 pin for $(basename "$file"): '$2' (64 hexadecimal digits expected)" >&2
        return 1
    fi
    actual="$(deps_sha256_of "$file" | tr '[:upper:]' '[:lower:]')"
    if [ "$actual" != "$expected" ]; then
        echo "deps: SHA-256 mismatch for $(basename "$file"): expected $expected, got $actual" >&2
        rm -f "$file"
        return 1
    fi
}

# Prints the number of parallel make jobs: JOBS, set by the docker wrapper of the root justfile (the container's CPU
# cap); scripts/cpu-jobs.sh falls back to the cgroup CPU quota when it is not set.
deps_cores() {
    bash "$(dirname "${BASH_SOURCE[0]}")/../../scripts/cpu-jobs.sh"
}
