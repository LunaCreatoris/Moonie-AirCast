#!/usr/bin/env bash
# .github/scripts/release-preflight.sh: a tag is released only when it is vX.Y.Z, its commit is on origin/main and
# X.Y.Z is the app's versionName in app/build.gradle.kts; it prints X.Y.Z.

# shellcheck source=lib.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib.sh"
preflight="$REPO_ROOT/.github/scripts/release-preflight.sh"

# The real build file names one versionName, which the script reads.
expect_ok "real build file" grep -cE '^[[:space:]]*versionName = "[0-9]+\.[0-9]+\.[0-9]+"$' "$REPO_ROOT/app/build.gradle.kts"
[ "$(cat "$TEST_TMP/out")" = "1" ] || fail "app/build.gradle.kts must set versionName = \"X.Y.Z\" exactly once"

origin="$TEST_TMP/origin.git"
work="$TEST_TMP/work"
git init -q --bare -b main "$origin"
new_repo "$work"
mkdir -p "$work/app"
cat >"$work/app/build.gradle.kts" <<'GRADLE'
android {
    defaultConfig {
        versionCode = 3
        versionName = "1.2.3"
    }
}
GRADLE
git -C "$work" add -A
git -C "$work" commit -q -m "feat: version 1.2.3"
git -C "$work" remote add origin "$origin"
git -C "$work" push -q origin main
cd "$work"

expect_fail "no tag" bash "$preflight"
expect_output "no tag" "usage: release-preflight.sh"

expect_ok "good tag" bash "$preflight" v1.2.3
[ "$(cat "$TEST_TMP/out")" = "1.2.3" ] || fail "the version printed is not 1.2.3: $(cat "$TEST_TMP/out")"

for bad in 1.2.3 v1.2 v1.2.3-rc1 v1.2.3.4 va.b.c "v1.2.3 " V1.2.3; do
    expect_fail "tag $bad" bash "$preflight" "$bad"
    expect_output "tag $bad" "is not vX.Y.Z"
done

expect_fail "other version" bash "$preflight" v1.2.4
expect_output "other version" "does not match the app's versionName (1.2.3)"

# A commit that is not on main is refused, even with the right version.
git checkout -q -b side
git commit -q --allow-empty -m "test: off main"
expect_fail "off main" bash "$preflight" v1.2.3
expect_output "off main" "is not on main"
expect_ok "explicit commit on main" bash "$preflight" v1.2.3 main
git checkout -q main

# versionName missing, or set twice, is refused.
sed -i.bak '/versionName/d' app/build.gradle.kts
git commit -q -am "test: no version"
git push -q origin main
expect_fail "no versionName" bash "$preflight" v1.2.3
expect_output "no versionName" "must set versionName exactly once"
printf '        versionName = "1.2.3"\n        versionName = "1.2.3"\n' >>app/build.gradle.kts
git commit -q -am "test: two versions"
git push -q origin main
expect_fail "two versionNames" bash "$preflight" v1.2.3
expect_output "two versionNames" "must set versionName exactly once"

echo ok
