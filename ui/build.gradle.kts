// ui: every screen of the receiver, in Compose for TV (Android library). Depends on core only: screens are
// stateless composables fed by the core reducers, tested on the fake engine, and pinned by Roborazzi goldens.

plugins {
    alias(libs.plugins.android.library)
    alias(libs.plugins.kotlin.compose)
    alias(libs.plugins.roborazzi)
}

// Library versions of this module. They move to gradle/libs.versions.toml once the catalog takes them
// (contract change request of the UI foundation); until then they are pinned here.
// Compose 1.11 is the newest line that compiles against compileSdk 35 (1.12 and later need 37).
val composeBom = "androidx.compose:compose-bom:2026.06.01"
val activityCompose = "androidx.activity:activity-compose:1.10.1"
val robolectric = "org.robolectric:robolectric:4.18.1"
val roborazzi = "1.82.0"
val junit4 = "junit:junit:4.13.2"

// Where the goldens are recorded and compared: ui/tests/goldens, or the folder the Gradle property aircast.goldensDir
// names. `just goldens-check` records into the build output and compares that with HEAD (scripts/gradle-parts.sh),
// so the tracked goldens are never emptied while another lane of the gate reads the working tree.
val goldensDir: File = providers.gradleProperty("aircast.goldensDir").map { file(it) }.getOrElse(file("tests/goldens"))

android {
    namespace = "fr.lunacreatoris.moonie.aircast.ui"
    compileSdk = 35
    defaultConfig {
        minSdk = 30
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
            kotlin.directories.add("src/kotlin")
            res.directories.add("src/res")
        }
        getByName("test") {
            kotlin.directories.add("tests/kotlin")
            kotlin.directories.add("tests/harness")
            resources.directories.add("tests/resources")
        }
    }
    testOptions {
        unitTests {
            isIncludeAndroidResources = true
            all {
                // Goldens are written to and compared with goldensDir, ui/tests/goldens by default (see GoldenHarness).
                it.systemProperty("aircast.goldens", goldensDir.absolutePath)
                it.systemProperty("roborazzi.test.record.dir", goldensDir.absolutePath)
                // The translations of config/locales.txt ("tag=qualifier,..."): the layout checks run in each of
                // them (see LocaleLayout). Goldens are English only.
                @Suppress("UNCHECKED_CAST")
                val locales = rootProject.extra["aircastLocales"] as Map<String, String>
                it.systemProperty("aircast.locales", locales.entries.joinToString(",") { (tag, qualifier) -> "$tag=$qualifier" })
                it.systemProperty("robolectric.graphicsMode", "NATIVE")
                it.systemProperty("robolectric.pixelCopyRenderMode", "hardware")
            }
        }
    }
}

roborazzi {
    outputDir.set(goldensDir)
}

kotlin {
    jvmToolchain(17)
}

dependencies {
    api(project(":core"))
    implementation(platform(composeBom))
    implementation("androidx.compose.foundation:foundation")
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.ui:ui-text")
    implementation(activityCompose)

    testImplementation(platform(composeBom))
    testImplementation(junit4)
    testImplementation(kotlin("test-junit"))
    testImplementation(robolectric)
    testImplementation("androidx.compose.ui:ui-test-junit4")
    testImplementation("androidx.compose.ui:ui-test-manifest")
    testImplementation("io.github.takahirom.roborazzi:roborazzi:$roborazzi")
    testImplementation("io.github.takahirom.roborazzi:roborazzi-compose:$roborazzi")
    testImplementation("io.github.takahirom.roborazzi:roborazzi-junit-rule:$roborazzi")
    testImplementation(libs.kotlinx.coroutines.test)
}

// UI tests render the goldens: they must really run every time, never come back from the build cache or be
// skipped as up to date, or `just goldens-check` and `just goldens-stability` would compare old images.
tasks.withType<Test>().configureEach {
    outputs.cacheIf { false }
    outputs.upToDateWhen { false }
}
