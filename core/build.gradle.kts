// core: the pure JVM contract between the UI and the engines (no Android dependency).

plugins {
    alias(libs.plugins.kotlin.jvm)
}

kotlin {
    jvmToolchain(17)
}

// Sources in src/, tests beside them in tests/ (the repository's layout for every module).
sourceSets {
    main {
        kotlin.setSrcDirs(listOf("src"))
        resources.setSrcDirs(emptyList<String>())
    }
    test {
        kotlin.setSrcDirs(listOf("tests"))
        resources.setSrcDirs(emptyList<String>())
    }
}

dependencies {
    api(libs.kotlinx.coroutines.core)
    testImplementation(kotlin("test"))
    testImplementation(platform(libs.junit.bom))
    testImplementation(libs.junit.jupiter)
    testImplementation(libs.kotlinx.coroutines.test)
    testRuntimeOnly(libs.junit.platform.launcher)
}

tasks.test {
    useJUnitPlatform()
    // The parity test reads the frozen C headers.
    systemProperty("aircast.nativeInclude", rootProject.file("native/include/aircast").absolutePath)
}
