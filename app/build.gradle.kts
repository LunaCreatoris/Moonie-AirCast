// app: the Android application. Platform side of the receiver: the foreground service, the mDNS advertiser over
// NsdManager, the JNI bridge to libaircast.so and the real engine behind core's ReceiverEngine, the boot receiver,
// the probe receiver, and the one activity that hosts the ui module's screens on the real engine and the stored
// settings. libaircast.so is built from native/ by CMake, one build per ABI.

import java.util.Properties

plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.compose)
}

// Library versions of this module, the same as ui/build.gradle.kts pins (the activity hosts the ui module's
// Compose screens). They move to gradle/libs.versions.toml with the ui module's once the catalog takes them.
val composeBom = "androidx.compose:compose-bom:2026.06.01"
val activityCompose = "androidx.activity:activity-compose:1.10.1"

// The pinned toolchain (config/versions.properties) and the ABI list (config/abis.txt): the only places they live.
val versions =
    Properties().apply {
        rootProject.file("config/versions.properties").reader(Charsets.UTF_8).use { load(it) }
    }

fun version(key: String): String = requireNotNull(versions.getProperty(key)) { "config/versions.properties has no $key" }

val abis: List<String> =
    rootProject
        .file("config/abis.txt")
        .readLines(Charsets.UTF_8)
        .map { it.trim() }
        .filter { it.isNotEmpty() && !it.startsWith("#") }

// The translations of config/locales.txt (read by the root build: tag -> qualifier). English, the default,
// comes first.
@Suppress("UNCHECKED_CAST")
val locales = rootProject.extra["aircastLocales"] as Map<String, String>
val shippedLocaleTags: List<String> = listOf("en") + locales.keys
val shippedLocaleQualifiers: List<String> = listOf("en") + locales.values

// Writes res/xml/locales_config.xml, the android:localeConfig of the manifest (the per-app language list of Android
// 13 and later), from config/locales.txt: the languages the system offers are always the ones that ship.
abstract class LocaleConfigTask : DefaultTask() {
    @get:Input
    abstract val tags: ListProperty<String>

    @get:OutputDirectory
    abstract val outputDir: DirectoryProperty

    @TaskAction
    fun write() {
        val xml = outputDir.get().asFile.resolve("xml")
        xml.mkdirs()
        val entries = tags.get().joinToString("") { "    <locale android:name=\"$it\" />\n" }
        xml.resolve("locales_config.xml").writeText(
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n" +
                "<!-- Generated from config/locales.txt by app/build.gradle.kts: never edited by hand. -->\n" +
                "<locale-config xmlns:android=\"http://schemas.android.com/apk/res/android\">\n" +
                entries +
                "</locale-config>\n",
            Charsets.UTF_8,
        )
    }
}

// Static OpenSSL and libplist, one prefix per ABI (include/, lib/), built by `just deps` into build/deps/<abi>.
// AIRCAST_DEPS_DIR points elsewhere when needed.
val depsRoot: File =
    System.getenv("AIRCAST_DEPS_DIR")?.takeIf { it.isNotBlank() }?.let { file(it) }
        ?: rootProject.file("build/deps")
val depsLibraries = listOf("lib/libcrypto.a", "lib/libssl.a", "lib/libplist-2.0.a", "include/openssl/ssl.h", "include/plist/plist.h")

val cxxStagingDir: File =
    System.getenv("AIRCAST_BUILD_DIR")?.takeIf { it.isNotBlank() }?.let { file("$it/cxx/app") }
        ?: rootProject.file("build/cxx/app")

// The release key comes only from the environment, never from a file of the repository, so no key is ever committed:
// `just build-release` checks the four variables first and mounts the keystore read-only into the build container.
// The release build type gets a signing config only when every variable is set; otherwise AGP makes an unsigned
// app-release-unsigned.apk, which scripts/gradle-parts.sh refuses. Debug builds keep AGP's debug key.
val releaseSigningVariables =
    listOf(
        "AIRCAST_RELEASE_KEYSTORE",
        "AIRCAST_RELEASE_KEYSTORE_PASSWORD",
        "AIRCAST_RELEASE_KEY_ALIAS",
        "AIRCAST_RELEASE_KEY_PASSWORD",
    )
val releaseSigning: Map<String, String>? =
    releaseSigningVariables
        .associateWith { System.getenv(it).orEmpty() }
        .takeIf { values -> values.values.all { it.isNotEmpty() } }

android {
    namespace = "fr.lunacreatoris.moonie.aircast"
    compileSdk = version("android.compile_sdk").toInt()
    ndkVersion = version("android.ndk.version")

    defaultConfig {
        applicationId = "fr.lunacreatoris.moonie.aircast"
        minSdk = version("android.min_sdk").toInt()
        targetSdk = version("android.target_sdk").toInt()
        versionCode = 1
        versionName = "0.1.0"
        ndk {
            abiFilters.clear()
            abiFilters.addAll(abis)
        }
        externalNativeBuild {
            cmake {
                // c++_static: the ALAC wrapper (ac_alac.cpp) needs the C++ headers (<new> for placement new). The
                // core is built without exceptions or RTTI and uses no library part of libc++, so nothing of it is
                // linked in and no libc++_shared.so ships (apk-check fails if a library NEEDs it).
                arguments += listOf("-DAIRCAST_DEPS_ROOT=${depsRoot.absolutePath}", "-DANDROID_STL=c++_static")
                // CMake picks its job count from the cores; never capped here.
            }
        }
    }

    signingConfigs {
        if (releaseSigning != null) {
            create("release") {
                storeFile = file(releaseSigning.getValue("AIRCAST_RELEASE_KEYSTORE"))
                storePassword = releaseSigning.getValue("AIRCAST_RELEASE_KEYSTORE_PASSWORD")
                keyAlias = releaseSigning.getValue("AIRCAST_RELEASE_KEY_ALIAS")
                keyPassword = releaseSigning.getValue("AIRCAST_RELEASE_KEY_PASSWORD")
            }
        }
    }

    buildTypes {
        getByName("release") {
            signingConfig = releaseSigning?.let { signingConfigs.getByName("release") }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("native/CMakeLists.txt")
            version = version("cmake.version")
            // CMake's work folder: beside the Gradle output (the named volume) when AIRCAST_BUILD_DIR is set, else
            // under the git-ignored build/; never inside the module's own build folder, which clean wipes.
            buildStagingDirectory = cxxStagingDir
        }
    }

    androidResources {
        // Only the app's languages ship: the translations libraries bring for any other language are left out
        // (their default resources stay), so the app never shows a half-translated screen.
        localeFilters += shippedLocaleQualifiers
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    buildFeatures {
        compose = true
    }

    // Sources in src/, tests beside them in tests/ (the repository's layout for every module).
    sourceSets {
        getByName("main") {
            manifest.srcFile("src/AndroidManifest.xml")
            kotlin.srcDirs("src/kotlin")
            res.srcDirs("src/res")
        }
        getByName("test") {
            kotlin.srcDirs("tests/kotlin")
            resources.srcDirs("tests/resources")
        }
    }

    testOptions {
        unitTests {
            isIncludeAndroidResources = true
            isReturnDefaultValues = false
            all {
                it.systemProperty("aircast.repoRoot", rootProject.projectDir.absolutePath)
                // What Gradle actually configured, checked by the tests against config/locales.txt.
                it.systemProperty("aircast.localeFilters", android.androidResources.localeFilters.joinToString(","))
                // What Gradle actually configured, checked by the tests against config/abis.txt.
                it.systemProperty(
                    "aircast.abiFilters",
                    android.defaultConfig.ndk.abiFilters
                        .joinToString(","),
                )
            }
        }
    }

    lint {
        abortOnError = true
        warningsAsErrors = false
        checkDependencies = false
        // Versions are pinned on purpose (config/versions.properties, gradle/libs.versions.toml).
        disable += listOf("GradleDependency", "NewerVersionAvailable", "AndroidGradlePluginVersion")
    }
}

kotlin {
    jvmToolchain(17)
}

dependencies {
    implementation(project(":core"))
    implementation(project(":settings"))
    implementation(project(":ui"))
    implementation(libs.kotlinx.coroutines.android)
    implementation(platform(composeBom))
    implementation("androidx.compose.foundation:foundation")
    implementation("androidx.compose.ui:ui")
    implementation(activityCompose)

    testImplementation(libs.junit4)
    testImplementation(kotlin("test"))
    testImplementation(libs.robolectric)
    testImplementation(libs.androidx.test.core)
    testImplementation(libs.kotlinx.coroutines.test)
    testImplementation(platform(composeBom))
    testImplementation("androidx.compose.ui:ui-test-junit4")
    testImplementation("androidx.compose.ui:ui-test-manifest")
}

androidComponents {
    onVariants { variant ->
        val task =
            tasks.register<LocaleConfigTask>("generate${variant.name.replaceFirstChar { it.uppercase() }}AircastLocaleConfig") {
                tags.set(shippedLocaleTags)
            }
        variant.sources.res?.addGeneratedSourceDirectory(task, LocaleConfigTask::outputDir)
    }
}

// The native build needs the static dependencies of every ABI: fail early with the way to get them.
val checkNativeDeps by tasks.registering {
    description = "Checks that build/deps holds OpenSSL and libplist for every ABI of config/abis.txt."
    val root = depsRoot
    val wanted = abis
    val files = depsLibraries
    doLast {
        val missing = wanted.flatMap { abi -> files.map { File(root, "$abi/$it") } }.filterNot { it.isFile }
        if (missing.isNotEmpty()) {
            throw GradleException(
                "The native dependencies are missing (${missing.size} files, first ${missing.first()}).\n" +
                    "Run `just deps` to build OpenSSL and libplist for every ABI into build/deps/<abi>.",
            )
        }
    }
}

tasks.configureEach {
    if (name.startsWith("configureCMake") || name.startsWith("buildCMake") || name.startsWith("externalNativeBuild")) {
        dependsOn(checkNativeDeps)
    }
}
