# Recipes for the UI: assets-derive, test-assets, test-ui, goldens, goldens-check, goldens-stability.
# Imported by the root justfile, which defines in_build and in_tools. Owned by this area.

# Python for the asset recipes; its packages are pinned by hash in ui/scripts/requirements.txt.
ui_python_image := "python:3.13-slim@sha256:168d3a5d10f2152f8e8d77b6843ac82c22a846cfefeef7afdf9aa630404e82a7"
ui_in_python := docker_run + " -e PYTHONDONTWRITEBYTECODE=1 -e HOME=/tmp " + ui_python_image + " bash -euo pipefail -c"
ui_pip := "pip install --quiet --disable-pip-version-check --no-cache-dir --root-user-action=ignore --only-binary=:all: --require-hashes -r ui/scripts/requirements.txt --target /tmp/py && export PYTHONPATH=/tmp/py"

# Derive the fonts (ttf), the mark, the TV banner, the Source QR and the release QR from assets/ into ui/src/res
assets-derive:
    {{ui_in_python}} "{{ui_pip}} && python ui/scripts/assets_derive.py"

# Test the asset derivation: committed outputs up to date, two runs byte-identical, fonts and drawables valid
test-assets:
    {{ui_in_python}} "{{ui_pip}} && python -m unittest discover -s ui/scripts/tests -p 'test_*.py' -v"

# Gradle in the build image, for the settings and ui modules.
ui_gradle := "sh ./gradlew --no-daemon --console=plain"

# Run the settings and ui module tests (DataStore, components, navigation, harness) in the build image
test-ui:
    {{in_build}} "bash scripts/gradle-parts.sh test-ui"

# Record every UI golden into ui/tests/goldens, in English only (emptied and refilled, never deleted)
goldens:
    {{in_build}} "bash scripts/gradle-parts.sh goldens"

# Record the goldens again and fail on any byte that differs from HEAD (commit before running it)
goldens-check:
    {{in_build}} "bash scripts/gradle-parts.sh goldens-check"

# Record the goldens twice and fail when the two runs differ by a byte (a flaky capture is a bug)
goldens-stability:
    {{in_build}} "sums() { find ui/tests/goldens -name '*.png' -print0 | sort -z | xargs -0 -r sha256sum; } && find ui/tests/goldens -name '*.png' -delete && {{ui_gradle}} :ui:recordRoborazziDebug && sums > /tmp/first && find ui/tests/goldens -name '*.png' -delete && {{ui_gradle}} :ui:recordRoborazziDebug && sums > /tmp/second && diff /tmp/first /tmp/second && grep -c '' /tmp/first | sed 's/.*/goldens stable: & images/'"
