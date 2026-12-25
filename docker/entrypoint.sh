#!/usr/bin/env bash
# Entry point of the build image: runs the command as the non-root user "builder".
# builder takes the owner of the mounted repository (/src), so the files it writes there belong to the host user
# on every OS; a root-owned or missing /src keeps the image's default ids. The folders in AIRCAST_OWNED_DIRS (the
# Gradle home and build output named volumes, the home folder) are handed to builder when another user owns any
# file inside them, not only the folder itself: for example a volume that a root container wrote into.
# Started as a non-root user (docker run --user), it runs the command unchanged.
set -euo pipefail

if [[ $(id -u) -ne 0 ]]; then
    exec "$@"
fi

uid=$(stat -c %u /src 2>/dev/null || echo 0)
gid=$(stat -c %g /src 2>/dev/null || echo 0)
if [[ $uid -eq 0 ]]; then
    uid=$(id -u builder)
    gid=$(id -g builder)
fi
if [[ $gid -ne $(id -g builder) ]]; then
    groupmod -o -g "$gid" builder
fi
if [[ $uid -ne $(id -u builder) ]]; then
    usermod -o -u "$uid" builder
fi

for dir in ${AIRCAST_OWNED_DIRS:-/gradle-home /out /home/builder}; do
    if [[ -d $dir ]] && [[ -n $(find "$dir" \( ! -uid "$uid" -o ! -gid "$gid" \) -print -quit) ]]; then
        chown -R "$uid:$gid" "$dir"
    fi
done

exec setpriv --reuid="$uid" --regid="$gid" --init-groups env HOME=/home/builder USER=builder "$@"
