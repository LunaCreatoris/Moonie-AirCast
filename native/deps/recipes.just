# Recipes for the native dependencies (OpenSSL, libplist): deps, deps-check.
# Imported by native/recipes.just; uses in_build and in_tools from the root justfile. Owned by this area.

# Build static OpenSSL and libplist for every ABI and the host into build/deps/<abi>, skipped when up to date
deps:
    {{in_build}} "bash native/deps/build.sh"

# Build the dependencies (skipped when up to date), then check every library's machine and versions
deps-check: deps
    {{in_tools}} "bash native/deps/check.sh"
