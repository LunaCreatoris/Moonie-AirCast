# The build image of moonie-aircast: JDK 17, Android SDK and NDK, CMake, the host toolchain the native
# dependency builder needs (perl, make, autotools), and the lint and asset tools. Built by `just image`; every other recipe runs in it.
# linux/amd64 only: the stable Android NDK has no linux-arm64 host and aapt2 has no linux-aarch64 build. ARM hosts
# run it under emulation; it can move to arm64 once both exist.
# Every version, URL and SHA-256 comes from config/versions.properties; each download is checked against its SHA-256 and the build fails on a mismatch. Distribution packages
# come from the Debian snapshot of the pinned base image, so they do not drift either.
# The components are installed in parallel stages and copied into the final image.

FROM --platform=linux/amd64 debian:trixie-slim@sha256:8aa5a7bf5a1955bddbe7d74fcdd0b91ab30e74362a8b73af672b0481b35b44a0 AS base
SHELL ["/bin/bash", "-euo", "pipefail", "-c"]
# Point apt at the snapshot the base image was built from (its sources carry that URL as a comment).
RUN f=/etc/apt/sources.list.d/debian.sources; \
    grep -q '^# http://snapshot.debian.org/' "$f"; \
    sed -i -E '/^# http:\/\/snapshot\.debian\.org\//{s/^# /URIs: /;n;d}' "$f"; \
    sed -i -E 's/^(Components: .*)$/\1\nCheck-Valid-Until: no/' "$f"; \
    apt-get update; \
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        ca-certificates curl unzip xz-utils bzip2 file git procps \
        build-essential clang clang-format clang-tidy llvm \
        autoconf automake libtool pkg-config perl python3 \
        librsvg2-bin fontconfig python3-fonttools python3-brotli woff2; \
    rm -rf /var/lib/apt/lists/*
COPY --chmod=644 docker/lib.sh config/versions.properties /usr/local/lib/aircast/
COPY --chmod=755 docker/install-toolchain.sh /usr/local/lib/aircast/
ENV AIRCAST_DL=/var/cache/aircast-dl

FROM base AS jdk
RUN --mount=type=cache,id=moonie-aircast-dl,target=/var/cache/aircast-dl \
    cd /usr/local/lib/aircast && ./install-toolchain.sh jdk versions.properties

FROM base AS cmdline-tools
RUN --mount=type=cache,id=moonie-aircast-dl,target=/var/cache/aircast-dl \
    cd /usr/local/lib/aircast && ./install-toolchain.sh cmdline-tools versions.properties

FROM base AS build-tools
RUN --mount=type=cache,id=moonie-aircast-dl,target=/var/cache/aircast-dl \
    cd /usr/local/lib/aircast && ./install-toolchain.sh build-tools versions.properties

FROM base AS platform-tools
RUN --mount=type=cache,id=moonie-aircast-dl,target=/var/cache/aircast-dl \
    cd /usr/local/lib/aircast && ./install-toolchain.sh platform-tools versions.properties

FROM base AS platform
RUN --mount=type=cache,id=moonie-aircast-dl,target=/var/cache/aircast-dl \
    cd /usr/local/lib/aircast && ./install-toolchain.sh platform versions.properties

FROM base AS ndk
RUN --mount=type=cache,id=moonie-aircast-dl,target=/var/cache/aircast-dl \
    cd /usr/local/lib/aircast && ./install-toolchain.sh ndk versions.properties

FROM base AS cmake
RUN --mount=type=cache,id=moonie-aircast-dl,target=/var/cache/aircast-dl \
    cd /usr/local/lib/aircast && ./install-toolchain.sh cmake versions.properties

FROM base AS lint-tools
RUN --mount=type=cache,id=moonie-aircast-dl,target=/var/cache/aircast-dl \
    cd /usr/local/lib/aircast \
    && ./install-toolchain.sh ktlint versions.properties \
    && ./install-toolchain.sh shellcheck versions.properties

FROM base
COPY --from=jdk /opt/jdk /opt/jdk
COPY --from=cmdline-tools /opt/android-sdk/cmdline-tools /opt/android-sdk/cmdline-tools
COPY --from=build-tools /opt/android-sdk/build-tools /opt/android-sdk/build-tools
COPY --from=platform-tools /opt/android-sdk/platform-tools /opt/android-sdk/platform-tools
COPY --from=platform /opt/android-sdk/platforms /opt/android-sdk/platforms
COPY --from=ndk /opt/android-sdk/ndk /opt/android-sdk/ndk
COPY --from=cmake /opt/android-sdk/cmake /opt/android-sdk/cmake
COPY --from=lint-tools /opt/tools /opt/tools
ENV JAVA_HOME=/opt/jdk \
    ANDROID_HOME=/opt/android-sdk \
    ANDROID_SDK_ROOT=/opt/android-sdk \
    ANDROID_NDK_HOME=/opt/ndk \
    ANDROID_NDK_ROOT=/opt/ndk \
    GRADLE_USER_HOME=/gradle-home \
    PATH=/opt/jdk/bin:/opt/cmake/bin:/opt/android-sdk/cmdline-tools/latest/bin:/opt/android-sdk/platform-tools:/opt/tools/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
# Stable paths to the pinned NDK and CMake. The SDK manager is never run: from cmdline-tools 24 it downloads an
# unpinned "latest" Android CLI at run time. The packages are found from their source.properties instead.
RUN source /usr/local/lib/aircast/lib.sh; \
    p=/usr/local/lib/aircast/versions.properties; \
    ln -s "/opt/android-sdk/ndk/$(prop "$p" android.ndk.version)" /opt/ndk; \
    ln -s "/opt/android-sdk/cmake/$(prop "$p" cmake.version)" /opt/cmake; \
    useradd --create-home --uid 1000 --user-group --shell /bin/bash builder; \
    mkdir -p /gradle-home /out /src; \
    chown builder:builder /gradle-home /out
COPY --chmod=755 docker/entrypoint.sh /usr/local/lib/aircast/
WORKDIR /src
ENTRYPOINT ["/usr/local/lib/aircast/entrypoint.sh"]
CMD ["bash"]
