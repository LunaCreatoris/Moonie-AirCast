#!/usr/bin/env bash
# Runs the parts of the merge gate as concurrent lanes, then prints which parts passed or failed and how long each
# took. Used by `just ci`.
# Usage: ci-run.sh <log folder> <lane>...
#   A lane is "<name>=<recipe>[,<recipe>...]": its recipes run one after another (a later one may need an earlier
#   one's output), and every lane runs at the same time as the others.
#   Every recipe runs even when an earlier one failed, so one run reports every failure.
#   Each recipe's output goes to <log folder>/<recipe>.log (<recipe>.<n>.log for its n-th run when it is listed
#   more than once). Lines "ci-part <name> <status>" in a log (printed by scripts/gradle-parts.sh) are shown under
#   that recipe in the summary. Each run keeps its results in its own private folder, so a recipe listed twice
#   reports both runs, and two gates of one checkout never read each other's results (their logs may still
#   overwrite each other: run one gate per checkout).
#   SIGTERM or SIGINT stops every lane at once (each lane runs in its own process group, killed whole, which
#   stops its recipes and their containers); the gate then exits 143 or 130.
# AIRCAST_CI_JUST is the command that runs one recipe (default "just"); AIRCAST_CI_JUSTFILE, when set, is passed to
# it as --justfile (one argument, spaces kept). Exits 1 when any part failed.
# Written for bash 3.2 too (macOS), since it runs on the host.
set -euo pipefail

usage() {
    echo "usage: ci-run.sh <log folder> <name=recipe[,recipe...]>..." >&2
    exit 2
}
[ "$#" -ge 2 ] || usage
logs="$1"
shift

just_cmd="${AIRCAST_CI_JUST:-just}"
just_args=()
[ -z "${AIRCAST_CI_JUSTFILE:-}" ] || just_args=(--justfile "$AIRCAST_CI_JUSTFILE")

for lane in "$@"; do
    case "$lane" in
        *=*) ;;
        *) echo "ci-run: a lane needs a name and recipes: $lane" >&2; usage ;;
    esac
    case "${lane#*=}" in
        "" | ,* | *, | *,,*) echo "ci-run: a lane needs recipes: $lane" >&2; usage ;;
    esac
done

mkdir -p "$logs"
find "$logs" -maxdepth 1 \( -name '*.log' -o -name '*.result' \) -delete
# Result folders left by a gate killed with SIGKILL are removed a day later; a live gate's is never that old.
find "$logs" -maxdepth 1 -name '.run.*' -mmin +1440 -exec rm -rf {} + 2>/dev/null || true
results="$(mktemp -d "$logs/.run.XXXXXX")"

now() { date +%s; }

# The log of the <n>-th listing of a recipe (counted over every lane, in order).
log_of() {
    if [ "$2" -le 1 ]; then echo "$logs/$1.log"; else echo "$logs/$1.$2.log"; fi
}

# Runs one recipe; writes "<status> <seconds>" then its ci-part lines to <results>/<key>.result.
run_part() {
    local recipe="$1" key="$2" log="$3" start rc=0 status
    start=$(now)
    echo "ci: start $recipe"
    # shellcheck disable=SC2086 # the just command is words on purpose
    $just_cmd ${just_args[@]+"${just_args[@]}"} "$recipe" >"$log" 2>&1 </dev/null || rc=$?
    status=ok
    [ "$rc" -eq 0 ] || status=FAILED
    {
        echo "$status $(($(now) - start))"
        sed -n 's/^ci-part \([^ ]*\) \(.*\)$/            - \1: \2/p' "$log" 2>/dev/null || true
    } >"$results/$key.result.tmp"
    mv "$results/$key.result.tmp" "$results/$key.result"
    if [ "$rc" -eq 0 ]; then echo "ci: ok $recipe"; else echo "ci: FAILED $recipe (see $log)"; fi
}

# Prints, for each recipe of every lane in order, "<lane index> <position> <listing number> <recipe>".
plan() {
    local lane l=0 p seen="" recipe n
    for lane in "$@"; do
        l=$((l + 1))
        p=0
        IFS=, read -r -a recipes <<<"${lane#*=}"
        for recipe in "${recipes[@]}"; do
            p=$((p + 1))
            n=$(printf '%s' "$seen" | grep -cxF -- "$recipe" || true)
            n=$((n + 1))
            seen="$seen$recipe
"
            echo "$l $p $n $recipe"
        done
    done
}

run_lane() {
    local index="$1" l p n recipe
    trap 'exit 130' INT
    trap 'exit 143' TERM
    while read -r l p n recipe; do
        [ "$l" = "$index" ] || continue
        run_part "$recipe" "$l-$p" "$(log_of "$recipe" "$n")"
    done <"$results/plan"
}

plan "$@" >"$results/plan"

pids=""
# Each lane is its own process group (job control), so stopping the gate kills a lane with everything it started.
set -m
# shellcheck disable=SC2329 # called by the INT and TERM traps
stop() {
    local code="$1" pid
    trap - INT TERM
    echo "ci: stopped, stopping every lane" >&2
    for pid in $pids; do
        kill -TERM -- "-$pid" 2>/dev/null || kill -TERM "$pid" 2>/dev/null || true
    done
    wait || true
    exit "$code"
}
trap 'stop 130' INT
trap 'stop 143' TERM
trap 'rm -rf "$results"' EXIT

start=$(now)
index=0
for lane in "$@"; do
    index=$((index + 1))
    run_lane "$index" &
    pids="$pids $!"
done
wait || true
set +m
total=$(($(now) - start))

rc=0
echo
echo "ci summary:"
while read -r l p n recipe; do
    status="FAILED"
    secs="-"
    [ ! -f "$results/$l-$p.result" ] || read -r status secs <"$results/$l-$p.result"
    [ "$status" = "ok" ] || rc=1
    label="$recipe"
    [ "$n" -le 1 ] || label="$recipe (run $n)"
    printf '  %-7s %6ss  %s\n' "$status" "$secs" "$label"
    [ ! -f "$results/$l-$p.result" ] || tail -n +2 "$results/$l-$p.result"
done <"$results/plan"
echo "  total   ${total}s"
if [ "$rc" -eq 0 ]; then echo "ci: every part passed"; else echo "ci: FAILED, logs in $logs"; fi
exit "$rc"
