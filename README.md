# Moonie AirCast

An AirPlay receiver for Android TV. An iPhone, iPad or Mac on the same network sees the TV box as an AirPlay
screen and mirrors to it. The receiver is built on the open-source [UxPlay](https://github.com/FDH2/UxPlay)
library, with its own native engine, an Android hardware video decoder and a TV interface written with Compose
for TV.

**Status: in development.** Nothing is released yet; the repository is not ready for use.

The user guide, in English and French, is the [GitHub wiki](https://github.com/LunaCreatoris/Moonie-AirCast/wiki):
installing the app, using it and troubleshooting. Its pages are kept in [wiki/](wiki), ready to copy into the wiki's
repository. What each version brings is in the [changelog](CHANGELOG.md). This README is the technical reference.

## Layout

| Folder | What it holds |
|---|---|
| `app/` | The Android app: the receiver service and the engine bridge |
| `core/` | The pure Kotlin contract between the interface and the engines |
| `ui/`, `settings/` | The TV interface (Compose for TV) and the stored settings |
| `native/` | The native engine in C, its headers (`native/include/aircast`) and UxPlay as a submodule |
| `config/` | The ABI list, the languages and the pinned toolchain versions |
| `assets/` | The source assets: fonts, marks, images the derived ones come from |
| `docker/` | The build image |
| `scripts/` | Repository lints and device tooling |
| `wiki/` | The user guide, in English and French, as GitHub wiki pages |

Each module keeps its tests in its own `tests/` folder.

## Requirements

Docker, [just](https://github.com/casey/just), Git and bash (on Windows, the bash that comes with Git). Every step
runs in Docker, adb included, the same way on macOS, Linux and Windows.

## Building from source

Clone the repository with its submodule, the [UxPlay](https://github.com/FDH2/UxPlay) library the receiver is built
on, then build the app and install it on the box:

```sh
git clone --recurse-submodules https://github.com/LunaCreatoris/Moonie-AirCast.git
cd Moonie-AirCast
just image
just deps
just build
export SHIELD_ADDR=192.0.2.50
just device-connect
just device-install
just device-grant
just device-start
```

`just image` builds the build image (the Android SDK, the NDK and CMake), and `just deps` builds the native
dependencies (OpenSSL and libplist); each one is skipped when it is already up to date. `just build` then builds the
APK into `build/out/`; run `just apk-check` to check that it holds the native libraries of every supported ABI. The
build image is `linux/amd64` only, since the Android NDK has no build for 64-bit ARM Linux: on an ARM computer, such
as an Apple silicon Mac, Docker runs it under emulation, more slowly.

`just device-connect` connects to the box, `just device-install` installs the APK from `build/out/`,
`just device-grant` lets the app display over other apps, and `just device-start` opens it. These recipes read the
box's address from `SHIELD_ADDR`, and stop with a clear error when it is not set; add `:port` when the port is not
5555, as with Wireless debugging. With Wireless debugging, pair first: on the box, select Pair device with pairing
code, then run `just device-pair <port> <code>` with the pairing port and the 6-digit code it shows.

- Every build on your computer is signed with the same debug key, kept in the Docker volume
  `moonie-aircast-debug-keystore`, so a new build installs over the previous one and the app keeps its settings.
  When the app already on the box was signed with another key, `just device-install` stops and says so;
  `just device-reinstall` then backs up the app's files, replaces the app and restores the files.
- `just device-logs` follows the app's log, the native library's included. `just device-log-level debug` logs every
  request a client sends, until the box restarts; `just device-log-level info` goes back to the usual level.
- `just device-probe` reports the ABIs the box supports and the one the app runs with; `just device-disconnect`
  closes the connection.

Run `just` alone to list every recipe, each with one line saying what it does.

## The gate and the recipes

Every change must pass `just ci` before it is merged, the same way on your computer as in the repository's CI. It
runs every lint, test suite, screenshot comparison and build side by side, then prints a summary of each part with
its time. Each part's output is in `build/ci/<recipe>.log`.

- Commit before running it: it compares the screenshots of the interface (the goldens) with the last commit.
- Run only one at a time in a checkout, since two runs would write the same logs. Ctrl-C stops every part and its
  containers.
- A part can run on its own: `just lint-scripts`, `just test-scripts`, `just test-core`, `just test-ui`, and so on.
- After a change to the interface, `just goldens` records the screenshots again: look at every image before you
  commit it.

## CPU cap

Every container gets 4 cores, so several builds can share one computer. Set `AIRCAST_DOCKER_CPUS` to change it, for
example `AIRCAST_DOCKER_CPUS=8 just ci`. Every parallel step inside a container (make, ninja, CMake, CTest, Gradle's
workers and test forks) uses that same count, passed as `JOBS`. Memory is not capped.

## Gradle dependency verification

`gradle/verification-metadata.xml` records the SHA-256 of every artifact Gradle resolves: plugins, libraries, test
libraries and the tools Gradle downloads. Every build, debug and release alike, stops with "Dependency verification
failed" when an artifact differs from its recorded checksum or has none. Signatures are not checked: many artifacts of
Google's Maven repository are not signed, and the checksums already pin each file byte for byte. What Gradle does not
resolve is pinned elsewhere: the Gradle distribution in `gradle/wrapper/gradle-wrapper.properties`, the Android SDK,
NDK, CMake and ktlint in `config/versions.properties`, and the native dependencies are checked by `just deps-check`.

To bump a dependency:

1. Change its version, in `gradle/libs.versions.toml` or a module's `build.gradle.kts`.
2. Run `just lock-gradle-verification`, on a network you trust: it rewrites the file from scratch, recording the new
   artifacts without checking them.
3. Review the file's diff: the old version's entries go, and the new version's come in, with whatever it brings
   along. A new group you did not expect deserves a look; a checksum that changed for the same version is never
   normal, so stop and find out why. A value can be checked against the `.sha256` file Maven Central publishes next
   to the artifact.
4. Commit the new version and the file together, then run `just ci`.

A new kind of build or test task must be added to `scripts/gradle-parts.sh` first, so that the regeneration sees
what it resolves. An artifact that a task fetches only while it runs, as the Android plugin does for aapt2, needs that
task in `execution_tasks` of `scripts/gradle-verification.sh`.

## UxPlay patches

The receiver is built on the `lib/` folder of UxPlay v1.73.7, a release that rejects every PIN pairing. The fixes
made upstream since then, and local fixes for security holes upstream has not closed yet, are kept as numbered
patches in `native/patches/uxplay`. They are applied at build time to a copy of `lib/`, so the UxPlay sources are
never changed. A patch that no longer applies stops the build and names the patch.

- `just test-native-lib` checks that every patch applies and runs a full PIN pairing against the patched `lib/`.
- `just uxplay-patches-export` regenerates the upstream patches from the list in `native/patches/uxplay/upstream.txt`.
- `native/patches/README.md` lists every patch with its reason, and what to do when UxPlay moves to a newer release.

## Adding a language

The app follows the TV box's language, and uses English when it has no translation for it. `config/locales.txt` is
the only list of languages: one line each, its BCP 47 tag then its Android resource qualifier (`pt-BR pt-rBR`;
Indonesian is `id in`, Filipino `fil fil`).

1. Copy every strings file of `ui/src/res/values/` and `app/src/res/values/` into `values-<qualifier>/` and translate
   every string, keeping the keys and placeholders (`%1$s`). Plurals get the quantities of the language's
   [CLDR plural rules](https://www.unicode.org/cldr/charts/latest/supplemental/language_plural_rules.html); a language
   `scripts/strings_check.py` does not know yet gets its quantities added to `PLURALS` there.
2. Add the `<tag> <qualifier>` line to `config/locales.txt` in the same change.
3. Run `just lint-scripts`, which checks every language holds every key with the same placeholders, and
   `just test-assets`, which checks that the fonts hold every character. A missing character needs a font that
   covers it in `assets/fonts`.
4. Run `just test-ui`: its layout checks show the screens in each language and fail on text that overlaps or is
   cut off. The goldens are English only, so a translation records none.

## Build problems

- **"Dependency verification failed"** after you changed nothing: an artifact was not the one recorded. Do not
  regenerate the file to get past it; find out why first.
- **Gradle lock timeouts, or `Permission denied` on `registry.bin`**: a Gradle volume was left broken by an older
  recipe. Remove it with `docker volume rm <name>` (each checkout has its own `moonie-aircast-gradle-<key>` and
  `moonie-aircast-out-<key>`); the next recipe creates it again.

## Licence

GPL-3.0, see [LICENSE](LICENSE). UxPlay is GPL-3.0 as well. Apple's ALAC decoder, vendored unchanged in
`native/third_party/alac`, is Apache-2.0: see its [NOTICE](native/third_party/alac/NOTICE) and
[LICENSE](native/third_party/alac/LICENSE). The llhttp HTTP parser, linked from UxPlay's `lib/llhttp`, is MIT: see
its [LICENSE-MIT](native/third_party/UxPlay/lib/llhttp/LICENSE-MIT); the app ships that text after its own licence.
