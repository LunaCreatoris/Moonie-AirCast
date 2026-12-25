# Recipes for the engine core (native/src/core, tests in native/tests/core): test-native-core, test-native-asan,
# test-native-tsan.
# Imported by native/recipes.just; uses native-host-image and in_native_host from there.

# Build the native tree for the host and run the engine core tests (label core, ctest -j JOBS)
test-native-core: native-host-image
    git submodule update --init native/third_party/UxPlay
    {{in_native_host}} "cmake -S native -B build/native-host/core -G Ninja -DAIRCAST_BUILD_TESTS=ON \
        && cmake --build build/native-host/core -j \"\$JOBS\" \
        && ctest --test-dir build/native-host/core -L '^core$' -j \"\$JOBS\" --output-on-failure"

# Same engine core tests built with AddressSanitizer and UndefinedBehaviorSanitizer
test-native-asan: native-host-image
    git submodule update --init native/third_party/UxPlay
    {{in_native_host}} "cmake -S native -B build/native-host/core-asan -G Ninja -DAIRCAST_BUILD_TESTS=ON \
        -DAIRCAST_SANITIZERS=address,undefined -DCMAKE_BUILD_TYPE=Debug \
        && cmake --build build/native-host/core-asan -j \"\$JOBS\" \
        && ASAN_OPTIONS=detect_leaks=1:abort_on_error=1 UBSAN_OPTIONS=print_stacktrace=1 \
           ctest --test-dir build/native-host/core-asan -L '^core$' -j \"\$JOBS\" --output-on-failure"

# Same engine core tests and the lib/ suite built with ThreadSanitizer (engine threads, UxPlay's HTTP thread)
test-native-tsan: native-host-image
    git submodule update --init native/third_party/UxPlay
    {{in_native_host}} "cmake -S native -B build/native-host/core-tsan -G Ninja -DAIRCAST_BUILD_TESTS=ON \
        -DAIRCAST_SANITIZERS=thread -DCMAKE_BUILD_TYPE=Debug \
        && cmake --build build/native-host/core-tsan -j \"\$JOBS\" \
        && TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1 \
           ctest --test-dir build/native-host/core-tsan -L '^(core|lib)$' -j \"\$JOBS\" --output-on-failure"
