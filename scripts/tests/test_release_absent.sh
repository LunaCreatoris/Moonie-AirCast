#!/usr/bin/env bash
# .github/scripts/release-absent.sh: passes only when GitHub answers that the tag has no release (404), refuses a tag
# already released, and fails apart (exit 2) when GitHub cannot tell; the token never reaches the command line.

# shellcheck source=lib.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib.sh"
absent="$REPO_ROOT/.github/scripts/release-absent.sh"

mkdir -p "$TEST_TMP/bin"
cat >"$TEST_TMP/bin/gh" <<'FAKE'
#!/usr/bin/env bash
echo "$*" >>"$TEST_TMP/gh-calls"
case "$FAKE_GH" in
    found) exit 0 ;;
    missing) echo "gh: Not Found (HTTP 404)" >&2; exit 1 ;;
    down) echo "error connecting to api.github.com" >&2; exit 1 ;;
    denied) echo "gh: Bad credentials (HTTP 401)" >&2; exit 1 ;;
esac
FAKE
chmod +x "$TEST_TMP/bin/gh"
export PATH="$TEST_TMP/bin:$PATH" GH_TOKEN="token-$RANDOM"

expect_fail "no argument" bash "$absent"
expect_output "no argument" "usage: release-absent.sh"
expect_fail "one argument" bash "$absent" owner/repo
expect_output "one argument" "usage: release-absent.sh"

expect_ok "no release yet" env FAKE_GH=missing bash "$absent" owner/repo v1.2.3
expect_output "no release yet" "no release for v1.2.3 yet"
[ "$(tail -n 1 "$TEST_TMP/gh-calls")" = "api repos/owner/repo/releases/tags/v1.2.3 --silent" ] \
    || fail "wrong gh call: $(tail -n 1 "$TEST_TMP/gh-calls")"
grep -qF "$GH_TOKEN" "$TEST_TMP/gh-calls" && fail "the token was passed on the command line"

expect_fail "already released" env FAKE_GH=found bash "$absent" owner/repo v1.2.3
expect_output "already released" "already has a release for v1.2.3"

for doubt in down denied; do
    if env FAKE_GH="$doubt" bash "$absent" owner/repo v1.2.3 >"$TEST_TMP/out" 2>&1; then
        fail "$doubt: passed although GitHub could not tell"
    else
        rc=$?
    fi
    [ "$rc" -eq 2 ] || fail "$doubt: exit $rc, expected 2"
    expect_output "$doubt" "could not tell whether owner/repo has a release for v1.2.3"
done

echo ok
