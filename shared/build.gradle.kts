import org.jetbrains.kotlin.gradle.dsl.JvmTarget

plugins {
    id("org.jetbrains.kotlin.multiplatform")
    id("com.android.library")
    id("org.jetbrains.compose")
    kotlin("plugin.compose")
}

kotlin {
    androidTarget {
        compilerOptions {
            jvmTarget.set(JvmTarget.JVM_17)
        }
    }

    listOf(
        iosX64(),
        iosArm64(),
        iosSimulatorArm64(),
    ).forEach { iosTarget ->
        iosTarget.compilations.getByName("main").cinterops.create("esquisse") {
            definitionFile.set(project.file("src/nativeInterop/cinterop/esquisse.def"))
            includeDirs(
                rootProject.file("engine/include"),
                rootProject.file("engine/render_metal/include"),
            )
        }
        iosTarget.binaries.framework {
            baseName = "EsquisseShared"
            isStatic = true
        }
    }

    sourceSets {
        commonMain.dependencies {
            implementation("fr.pilmil.core:core-platform:0.1.0")
            implementation("fr.pilmil.core:core-designsystem:0.1.0")
            implementation(compose.runtime)
            implementation(compose.foundation)
            implementation(compose.material3)
            implementation(compose.ui)
            implementation("org.jetbrains.kotlinx:kotlinx-coroutines-core:1.9.0")
        }
        androidMain.dependencies {
            implementation("androidx.core:core-ktx:1.13.1")
        }
        commonTest.dependencies {
            implementation(kotlin("test"))
        }
    }
}

android {
    namespace = "fr.pilmil.esquisse.shared"
    compileSdk = 35

    defaultConfig {
        minSdk = 29
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}
