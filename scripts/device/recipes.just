# Recipes for the device tooling: device-pair, device-connect, device-install, device-reinstall, device-start,
# device-logs, device-log-level, device-probe, device-grant, device-checklist, device-disconnect, apk-check, apk-cert,
# test-apk-check.
# Imported by the root justfile, which defines in_build and in_tools. Owned by this area.
#
# The adb server runs in its own long-lived container (device_server), so the connection to the box lasts
# between recipes. Each recipe then runs scripts/device/aircast_device.py in a short-lived container that
# shares the server's network, with the repository mounted as usual. The adb keys live in a named volume:
# the box asks to allow this computer once. The box address comes from the SHIELD_ADDR environment variable.
#
# Image: the build image, which carries adb from the platform tools pinned in config/versions.properties. Its entry
# point runs everything as the builder user, whose home (/home/builder) is the adb keys volume; the entry point
# hands that volume to builder when another user owns any file inside.

device_image := build_image
device_server := "moonie-aircast-adb"
device_volumes := "-v moonie-aircast-adb-home:/home/builder"
device_tool := "python3 -B scripts/device/aircast_device.py"

# Start the adb server container unless it already runs
[private]
device-server:
    @if [ "$(docker inspect -f '{{{{.State.Running}}' {{device_server}} 2>/dev/null)" != "true" ]; then \
        docker rm -f {{device_server}} >/dev/null 2>&1 || true; \
        docker run -d {{docker_cap}} --name {{device_server}} --platform linux/amd64 {{device_volumes}} {{device_image}} \
            adb -a nodaemon server start >/dev/null; \
    fi

# Run one aircast_device.py command next to the adb server, with SHIELD_ADDR from the host. Each argument is quoted
# into the command line as one word (a path with a space stays whole, a ";" is never run on the host); an empty one
# is left out, which gives the tool its default.
[private]
device-run command arg1="" arg2="": device-server
    @{{docker_run}} -i $([ -t 0 ] && [ -t 1 ] && printf -- -t) --platform linux/amd64 --network container:{{device_server}} {{device_volumes}} -e SHIELD_ADDR -e AIRCAST_EXPECT_SERVER=1 {{device_image}} {{device_tool}} {{quote(command)}}{{ if arg1 == "" { "" } else { " " + quote(arg1) } }}{{ if arg2 == "" { "" } else { " " + quote(arg2) } }}

# Pair with the box (Android 11+ wireless debugging): just device-pair <port or host:port> <6-digit code>
device-pair address code: (device-run "pair" address code)

# Connect to the box at SHIELD_ADDR (port 5555 when none is given)
device-connect: (device-run "connect")

# Disconnect from the box and stop the adb server container (stopped even when the disconnect fails)
device-disconnect:
    @rc=0; if [ "$(docker inspect -f '{{{{.State.Running}}' {{device_server}} 2>/dev/null)" = "true" ]; then \
        {{docker_run}} --platform linux/amd64 --network container:{{device_server}} {{device_volumes}} -e SHIELD_ADDR -e AIRCAST_EXPECT_SERVER=1 {{device_image}} {{device_tool}} disconnect || rc=$?; \
    fi; docker rm -f {{device_server}} >/dev/null 2>&1 || true; exit $rc

# Install the APK from build/out on the box, or the one named (path from the repository root)
device-install apk="": (device-run "install" apk)

# Replace the app on the box when its signing key differs: back up its files, uninstall, install, restore, grant
device-reinstall apk="": (device-run "reinstall" apk)

# Open the app on the box (its activity starts the receiver service)
device-start: (device-run "start")

# Follow the app's logcat tags on the box, the native library's included (Ctrl-C to stop)
device-logs: (device-run "logs")

# Set the receiver's log level on the box (error, warn, info, debug or off), then restart it
device-log-level level: (device-run "log-level" level)

# Allow the app to display over other apps (needed to show itself when a client connects)
device-grant: (device-run "grant")

# Report the box ABIs, the installed primaryCpuAbi and the app's probe answer (build/reports/device-probe.json)
device-probe: (device-run "probe")

# Answer the device checklist item by item; writes build/reports/device-checklist-<n>.txt
device-checklist:
    @{{docker_run}} -i $([ -t 0 ] && [ -t 1 ] && printf -- -t) -e SHIELD_ADDR {{tools_image}} {{device_tool}} checklist

# Check the APKs in build/out: every ABI of config/abis.txt, no other, arm64 libraries 16 KB aligned
apk-check:
    {{in_tools}} "{{device_tool}} apk-check"

# Print the signing certificate of each APK in build/out (two builds in a row must show the same one)
apk-cert:
    {{in_build}} 'for apk in build/out/*.apk; do echo "$apk"; "$ANDROID_HOME"/build-tools/*/apksigner verify --print-certs "$apk"; done'

# Test apk-check on synthetic APKs: every ABI, no other, ELF kind, 16 KB alignment, needed libraries
test-apk-check:
    {{in_tools}} "cd scripts/device/tests && PYTHONDONTWRITEBYTECODE=1 python3 -B -m unittest -v test_apk_check"
