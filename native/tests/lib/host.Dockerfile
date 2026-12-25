# Moonie AirCast: the native host image, for host builds and native tests (cmake, ninja, gcc, OpenSSL 3,
# libplist 2.x from Debian). Temporary: once the build image and the deps builder are merged, host tests move
# to them. The base is the repository's pinned tools image; packages come from a fixed Debian snapshot, so a
# rebuild installs the same versions.
FROM gcc:15.2.0@sha256:3ae15afe768b06d0c0fe088d822ba5f8045c26630bdacc8d8e7713cf5d8e7289

ARG DEBIAN_SNAPSHOT=20261214T000000Z
ARG SNAPSHOT_URL=http://snapshot.debian.org/archive
RUN rm -f /etc/apt/sources.list.d/debian.sources \
 && printf '%s\n' \
    "deb [check-valid-until=no] ${SNAPSHOT_URL}/debian/${DEBIAN_SNAPSHOT} trixie main" \
    "deb [check-valid-until=no] ${SNAPSHOT_URL}/debian/${DEBIAN_SNAPSHOT} trixie-updates main" \
    "deb [check-valid-until=no] ${SNAPSHOT_URL}/debian-security/${DEBIAN_SNAPSHOT} trixie-security main" \
    > /etc/apt/sources.list \
 && apt-get -o Acquire::Retries=5 update \
 && DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=5 install -y --no-install-recommends \
    cmake ninja-build pkg-config libssl-dev libplist-dev \
 && rm -rf /var/lib/apt/lists/*
