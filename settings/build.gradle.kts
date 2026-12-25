// settings: the app's SettingsRepository, the receiver settings stored with DataStore (Android library).

plugins {
    alias(libs.plugins.android.library)
}

// Library versions of this module. They move to gradle/libs.versions.toml once the catalog takes them
// (contract change request of the UI foundation); until then they are pinned here.
val datastoreVersion = "1.3.0"

android {
    namespace = "fr.lunacreatoris.moonie.aircast.settings"
    compileSdk = 35
    defaultConfig {
        minSdk = 30
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    // Sources in src/, tests beside them in tests/ (the repository's layout for every module).
    sourceSets {
        getByName("main") {
            manifest.srcFile("src/AndroidManifest.xml")
            kotlin.directories.add("src/kotlin")
        }
        getByName("test") {
            kotlin.directories.add("tests/kotlin")
        }
    }
    testOptions {
        unitTests.all { it.useJUnitPlatform() }
    }
}

kotlin {
    jvmToolchain(17)
}

dependencies {
    api(project(":core"))
    implementation("androidx.datastore:datastore-core:$datastoreVersion")
    testImplementation(kotlin("test"))
    testImplementation(kotlin("test-junit5"))
    testImplementation(platform(libs.junit.bom))
    testImplementation(libs.junit.jupiter)
    testImplementation(libs.kotlinx.coroutines.test)
    testRuntimeOnly(libs.junit.platform.launcher)
}
