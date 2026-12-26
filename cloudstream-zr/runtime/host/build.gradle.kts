plugins {
    kotlin("jvm")
    application
}

kotlin { jvmToolchain(21) }

dependencies {
    implementation(project(":library"))
}

application { mainClass = "cszr.HostKt" }
