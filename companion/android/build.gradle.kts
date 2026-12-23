buildscript {
    // Only with an Android SDK, so that :core also builds without one.
    if (System.getenv("ANDROID_HOME") != null || file("local.properties").exists()) {
        repositories {
            google()
            mavenCentral()
        }
        dependencies { classpath("com.android.tools.build:gradle:9.5.0") }
    }
}

plugins {
    id("org.jetbrains.kotlin.jvm") version "2.5.0" apply false
    id("org.jetbrains.kotlin.plugin.serialization") version "2.5.0" apply false
    id("org.jetbrains.kotlin.plugin.compose") version "2.5.0" apply false
}
