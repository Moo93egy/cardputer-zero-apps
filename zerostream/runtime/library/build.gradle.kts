// CloudStream's library for the JVM only. Versions follow upstream's
// gradle/libs.versions.toml at library/UPSTREAM_COMMIT.
plugins {
    kotlin("multiplatform")
    kotlin("plugin.serialization")
}

kotlin {
    jvm()
    jvmToolchain(21)
    compilerOptions { freeCompilerArgs.add("-Xexpect-actual-classes") }
    sourceSets {
        all {
            languageSettings {
                optIn("com.lagradost.cloudstream3.InternalAPI")
                optIn("com.lagradost.cloudstream3.Prerelease")
            }
        }
        commonMain.dependencies {
            api("androidx.annotation:annotation:1.10.0")
            api("com.fasterxml.jackson.module:jackson-module-kotlin:2.13.1")
            api("org.jsoup:jsoup:1.22.1")
            api("org.jetbrains.kotlinx:atomicfu:0.33.0")
            api("org.jetbrains.kotlinx:kotlinx-coroutines-core:1.11.0")
            api("org.jetbrains.kotlinx:kotlinx-datetime:0.8.0")
            api("org.jetbrains.kotlinx:kotlinx-io-core:0.9.1")
            api("org.jetbrains.kotlinx:kotlinx-serialization-json:1.11.0")
            api("com.fleeksoft.ksoup:ksoup:0.2.6")
            api("io.ktor:ktor-http:3.5.0")
            api("com.github.Blatzar:NiceHttp:0.4.18")
            api("org.mozilla:rhino:1.8.1")
            api("dev.whyoleg.cryptography:cryptography-core:0.6.0")
            api("dev.whyoleg.cryptography:cryptography-provider-optimal:0.6.0")
        }
        jvmMain {
            kotlin.srcDir("src/jvmCommonMain/kotlin")
            dependencies {
                api(kotlin("reflect"))
                api("com.github.teamnewpipe:NewPipeExtractor:v0.26.3")
            }
        }
    }
}
