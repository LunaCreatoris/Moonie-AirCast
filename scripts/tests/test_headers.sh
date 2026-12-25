#!/usr/bin/env bash
# The frozen C headers compile alone in C11 and C++17 with every warning as an error, and every port struct
# starts with uint32_t size then void *ctx (checked at compile time by headers/check_ports.c).

# shellcheck source=lib.sh
source "$(dirname "${BASH_SOURCE[0]}")/lib.sh"
include="$REPO_ROOT/native/include"
flags=(-Wall -Wextra -Werror -pedantic -I"$include")

for header in aircast/aircast.h aircast/events.h; do
    printf '#include "%s"\n#include "%s"\nint main(void) { return 0; }\n' "$header" "$header" >"$TEST_TMP/one.c"
    gcc -std=c11 "${flags[@]}" -c "$TEST_TMP/one.c" -o "$TEST_TMP/one.o" || fail "$header does not compile in C11"
    cp "$TEST_TMP/one.c" "$TEST_TMP/one.cpp"
    g++ -std=c++17 "${flags[@]}" -c "$TEST_TMP/one.cpp" -o "$TEST_TMP/one.o" || fail "$header does not compile in C++17"
done
gcc -std=c11 "${flags[@]}" "$REPO_ROOT/scripts/tests/headers/check_ports.c" -o "$TEST_TMP/check" ||
    fail "check_ports.c does not compile"
"$TEST_TMP/check" || fail "check_ports failed"
echo "ok"
