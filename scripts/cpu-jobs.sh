#!/usr/bin/env bash
# Prints how many parallel jobs a build or test step may run. The docker wrapper of the root justfile sets JOBS in
# every container, so this is JOBS; run without it, this falls back to the container's cgroup CPU quota (cgroup v2,
# then v1, rounded up), and last to the CPUs of the machine. nproc alone is not enough: it ignores the CPU quota a
# capped container runs under and reports the host's cores. AIRCAST_CGROUP_ROOT moves the cgroup folder (tests).
set -euo pipefail

if [ -n "${JOBS:-}" ]; then
    case "$JOBS" in
        *[!0-9]* | 0*) echo "cpu-jobs: JOBS must be a positive whole number, got '$JOBS'" >&2; exit 2 ;;
    esac
    echo "$JOBS"
    exit 0
fi

# Prints quota / period rounded up, at least 1; prints nothing when there is no quota.
from_quota() {
    local quota="$1" period="$2"
    case "$quota$period" in *[!0-9]* | "") return 0 ;; esac
    [ "$period" -gt 0 ] && [ "$quota" -gt 0 ] || return 0
    echo $(((quota + period - 1) / period))
}

cgroup="${AIRCAST_CGROUP_ROOT:-/sys/fs/cgroup}"
jobs=""
if [ -r "$cgroup/cpu.max" ]; then
    read -r quota period <"$cgroup/cpu.max" || true
    jobs="$(from_quota "${quota:-}" "${period:-}")"
elif [ -r "$cgroup/cpu/cpu.cfs_quota_us" ] && [ -r "$cgroup/cpu/cpu.cfs_period_us" ]; then
    jobs="$(from_quota "$(cat "$cgroup/cpu/cpu.cfs_quota_us")" "$(cat "$cgroup/cpu/cpu.cfs_period_us")")"
fi
if [ -z "$jobs" ]; then
    jobs="$(nproc 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)"
fi
echo "$jobs"
