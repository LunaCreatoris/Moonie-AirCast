// Root build: shared settings for every module.

plugins {
    alias(libs.plugins.kotlin.jvm) apply false
    alias(libs.plugins.android.library) apply false
    alias(libs.plugins.android.application) apply false
    alias(libs.plugins.kotlin.compose) apply false
    alias(libs.plugins.roborazzi) apply false
}

// The app's translations (config/locales.txt, the only list): BCP 47 tag -> resource qualifier, in file order,
// English (the default, values/) never listed. The app module filters the shipped locales and writes the locale
// config from it, the ui module records a golden folder per tag. scripts/strings_check.py checks the format.
val aircastLocales: Map<String, String> =
    file("config/locales.txt")
        .readLines(Charsets.UTF_8)
        .map { it.trim() }
        .filter { it.isNotEmpty() && !it.startsWith("#") }
        .associate { line ->
            val parts = line.split(Regex("\\s+"))
            require(parts.size == 2) { "config/locales.txt: expected '<tag> <qualifier>', got '$line'" }
            parts[0] to parts[1]
        }
extra["aircastLocales"] = aircastLocales

// Build output goes where AIRCAST_BUILD_DIR points (a named Docker volume in the build container), so the
// repository share never carries Gradle's intermediate files. Without it, each module builds into its own build/.
val externalBuildDir: String? = System.getenv("AIRCAST_BUILD_DIR")?.takeIf { it.isNotBlank() }

allprojects {
    if (externalBuildDir != null) {
        layout.buildDirectory.set(file("$externalBuildDir/${path.removePrefix(":").replace(':', '/').ifEmpty { "root" }}"))
    }
    tasks.withType<Test>().configureEach {
        // As many test forks as the container's CPU cap: JOBS from the docker wrapper of the root justfile, else
        // Gradle's own worker count, which the wrapper sets to the same value.
        maxParallelForks = System.getenv("JOBS")?.toIntOrNull()?.takeIf { it > 0 } ?: gradle.startParameter.maxWorkerCount
    }
}
