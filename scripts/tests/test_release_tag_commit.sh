#!/usr/bin/env bash
# .github/scripts/release-tag-commit.sh: the release is made only while the tag, read again from origin, still names
# the commit the workflow built; a tag moved or deleted since is refused, and a fetch that fails stops apart (exit 2).
# The token never reaches git's command line, and git settings already passed by environment are kept.

# shellcheck source=lib.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib.sh"
check="$REPO_ROOT/.github/scripts/release-tag-commit.sh"

origin="$TEST_TMP/origin.git"
work="$TEST_TMP/work"
runner="$TEST_TMP/runner"
git init -q --bare -b main "$origin"
new_repo "$work"
git -C "$work" remote add origin "$origin"
git -C "$work" tag v1.0.0
git -C "$work" tag -a -m "Version 1.1.0" v1.1.0
git -C "$work" push -q origin main v1.0.0 v1.1.0
built="$(git -C "$work" rev-parse HEAD)"
git clone -q "$origin" "$runner"
cd "$runner"

expect_fail "no argument" bash "$check"
expect_output "no argument" "usage: release-tag-commit.sh"
expect_fail "one argument" bash "$check" v1.0.0
expect_output "one argument" "usage: release-tag-commit.sh"

expect_ok "lightweight tag" bash "$check" v1.0.0 "$built"
expect_output "lightweight tag" "v1.0.0 still names $built"
expect_ok "annotated tag" bash "$check" v1.1.0 "$built"
expect_fail "another commit" bash "$check" v1.0.0 "0000000000000000000000000000000000000000"
expect_output "another commit" "not the commit built"

# The tag moved on origin after the runner's checkout: the stale local tag does not hide it.
echo "later" >"$work/README.md"
git -C "$work" commit -q -am "fix: later"
moved="$(git -C "$work" rev-parse HEAD)"
git -C "$work" tag -f v1.0.0 >/dev/null
git -C "$work" push -q --force origin main v1.0.0
[ "$(git rev-parse 'refs/tags/v1.0.0^{commit}')" = "$built" ] || fail "the runner's tag should still be the old one"
expect_fail "moved tag" bash "$check" v1.0.0 "$built"
expect_output "moved tag" "v1.0.0 now names $moved, not the commit built ($built)"

# A tag deleted on origin is refused.
git -C "$work" push -q origin :refs/tags/v1.1.0
expect_fail "deleted tag" bash "$check" v1.1.0 "$built"
expect_output "deleted tag" "could not read v1.1.0 from origin"

# A token and git settings from the environment: the settings stay, the token is never on a command line.
token="token-$RANDOM$RANDOM"
mkdir -p "$TEST_TMP/bin"
real_git="$(command -v git)"
cat >"$TEST_TMP/bin/git" <<FAKE
#!/usr/bin/env bash
echo "\$*" >>"$TEST_TMP/git-calls"
env | grep '^GIT_CONFIG_' | sort >>"$TEST_TMP/git-env"
exec "$real_git" "\$@"
FAKE
chmod +x "$TEST_TMP/bin/git"
expect_ok "with token" env PATH="$TEST_TMP/bin:$PATH" GH_TOKEN="$token" GITHUB_SERVER_URL="https://github.com" \
    GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.quotepath GIT_CONFIG_VALUE_0=false bash "$check" v1.0.0 "$moved"
grep -qF "$token" "$TEST_TMP/git-calls" && fail "the token was passed on the command line"
grep -qxF "GIT_CONFIG_KEY_0=core.quotepath" "$TEST_TMP/git-env" || fail "an existing git setting was dropped"
grep -qxF "GIT_CONFIG_KEY_1=http.https://github.com/.extraheader" "$TEST_TMP/git-env" \
    || fail "the token header is not set for the server: $(cat "$TEST_TMP/git-env")"

# A fetch that fails stops apart.
git remote set-url origin "$TEST_TMP/nowhere.git"
if bash "$check" v1.0.0 "$moved" >"$TEST_TMP/out" 2>&1; then
    fail "passed although origin could not be read"
else
    rc=$?
fi
[ "$rc" -eq 2 ] || fail "unreachable origin: exit $rc, expected 2"
expect_output "unreachable origin" "could not read v1.0.0 from origin"

echo ok
