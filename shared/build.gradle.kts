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
        iosTarget.binaries.configureEach {
            if (outputKind == org.jetbrains.kotlin.gradle.plugin.mpp.NativeOutputKind.TEST) {
                val slice = if (iosTarget.name == "iosArm64") "device" else "simulator"
                val engineLib = rootProject.file("build/ios/$slice/libEsquisseEngine.a")
                if (engineLib.exists()) {
                    linkerOpts(
                        engineLib.absolutePath,
                        "-framework",
                        "Foundation",
                        "-framework",
                        "Metal",
                        "-framework",
                        "QuartzCore",
                        "-framework",
                        "CoreGraphics",
                        "-framework",
                        "PDFKit",
                        "-framework",
                        "AVFoundation",
                        "-framework",
                        "UIKit",
                        "-framework",
                        "Security",
                        "-lz",
                        "-lc++",
                    )
                }
            }
        }
    }

    sourceSets {
        commonMain.dependencies {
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
