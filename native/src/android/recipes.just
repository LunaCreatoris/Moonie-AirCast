# Recipes for the Android adapters of the native engine (native/src/android): test-native-android.
# Imported by native/recipes.just; uses docker_run, tools_image and jdk_image from the root justfile.

# Run the Android adapter host tests (fake NDK, ASan+UBSan then TSan, ctest -j JOBS) and compile-check the JNI bridge
test-native-android:
    docker run --rm {{docker_cap}} -v moonie-aircast-jni-headers:/jni {{jdk_image}} sh -c 'cp -R "$JAVA_HOME/include/." /jni/'
    {{docker_run}} -v moonie-aircast-jni-headers:/jni:ro {{tools_image}} \
        bash -euo pipefail -c "bash native/tests/android/run.sh"
