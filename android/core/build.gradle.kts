import org.jetbrains.kotlin.gradle.dsl.JvmTarget

// The protocol, shared by the app and by tests that run on a computer:
// finding people, TLS between self-signed keys, messages, files and calls.
plugins {
    id("org.jetbrains.kotlin.jvm")
    id("org.jetbrains.kotlin.plugin.serialization")
}

java {
    sourceCompatibility = JavaVersion.VERSION_17
    targetCompatibility = JavaVersion.VERSION_17
}

kotlin {
    compilerOptions { jvmTarget.set(JvmTarget.JVM_17) }
}

dependencies {
    api("org.jetbrains.kotlinx:kotlinx-serialization-json:1.13.0")
    testImplementation(kotlin("test"))
}

tasks.test {
    useJUnitPlatform()
    // Interop tests talk to a real Sandesh on this computer when asked to.
    environment("SANDESH_INTEROP", System.getenv("SANDESH_INTEROP") ?: "")
    testLogging { events("passed", "failed", "skipped"); showStandardStreams = true }
}
