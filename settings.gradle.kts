// Moonie AirCast Gradle build. Tool and plugin versions are pinned in config/versions.properties and
// gradle/libs.versions.toml (a script test keeps the two in step).

pluginManagement {
    repositories {
        google()
        mavenCentral()
        gradlePluginPortal()
    }
}

dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        google()
        mavenCentral()
    }
}

rootProject.name = "moonie-aircast"

// Only the modules that exist; each later module adds its own line.
include(":core")
include(":settings")
include(":ui")
include(":app")
