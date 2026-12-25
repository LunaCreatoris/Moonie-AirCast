# Recipes for the native engine and its dependencies: deps, test-native, test-native-asan, test-deps, uxplay-patches-export.
# Imported by the root justfile, which defines in_build and in_tools. Owned by this area.
# Other native parts keep their recipes in their own folder and add one `import` line at the end of this file.

# The native host image (native/tests/lib/host.Dockerfile): cmake, ninja, gcc, OpenSSL 3, libplist. Temporary,
# until the build image and the deps builder are merged and host tests move to them.
native_host_image := "moonie-aircast-native-host:local"

# Runs a bash command line in the native host image. Host build trees live in build/native-host/<name>.
in_native_host := docker_run + " " + native_host_image + " bash -euo pipefail -c"

# Build the native host image (cached by Docker; quick when nothing changed)
native-host-image:
    docker build -q -t {{native_host_image}} -f native/tests/lib/host.Dockerfile native/tests/lib

# Configure and build the native tree for the host, with its tests (extra CMake arguments are passed through)
build-native-host *cmake_args: native-host-image
    git submodule update --init native/third_party/UxPlay
    {{in_native_host}} "cmake -S native -B build/native-host/default -G Ninja -DAIRCAST_BUILD_TESTS=ON {{cmake_args}} \
        && cmake --build build/native-host/default -j \"\$JOBS\""

# Run the lib/ suite: dns_sd shim, TXT goldens, lib/ drift, UxPlay patches, loopback and PIN pairing against the patched lib/ (ctest -j JOBS)
test-native-lib: build-native-host
    {{in_native_host}} "ctest --test-dir build/native-host/default -L '^lib$' -j \"\$JOBS\" --output-on-failure"

# Rewrite the TXT record goldens (native/tests/lib/goldens) from the current lib/; review the diff before committing
update-native-lib-goldens: build-native-host
    {{in_native_host}} "cd build/native-host/default/tests/lib/scratch/lib_txt_golden \
        && AIRCAST_UPDATE_GOLDENS=1 ../../lib_txt_golden"

# Regenerate native/patches/uxplay from upstream UxPlay as listed in its upstream.txt (fetches upstream first); review the diff
uxplay-patches-export: native-host-image
    git submodule update --init native/third_party/UxPlay
    git -C native/third_party/UxPlay fetch origin
    {{in_native_host}} "cmake -DUXPLAY_DIR=native/third_party/UxPlay -P native/cmake/uxplay_patches_export.cmake"

import 'src/android/recipes.just'
import 'src/core/recipes.just'
import 'deps/recipes.just'
