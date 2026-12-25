import java.util.Properties

plugins {
    id("com.android.application")
    kotlin("android")
    kotlin("plugin.compose")
    id("app.cash.paparazzi")
}

// Version de référence (version.properties) ; la CI la remplace à partir de l'étiquette.
val versionProps = Properties().apply { rootProject.file("version.properties").inputStream().use { load(it) } }

android {
    namespace = "fr.pilmil.esquisse"
    compileSdk = 35
    ndkVersion = "28.2.13676358"

    // Pas de bloc de dépendances chiffré dans la signature de l'APK (illisible hors Google, refusé par F-Droid).
    dependenciesInfo {
        includeInApk = false
        includeInBundle = false
    }

    defaultConfig {
        applicationId = "fr.esquisse.app"
        minSdk = 29
        targetSdk = 36
        versionCode = System.getenv("ESQUISSE_VERSION_CODE")?.toIntOrNull() ?: versionProps.getProperty("versionCode").toInt()
        versionName = System.getenv("ESQUISSE_VERSION_NAME")?.removePrefix("v") ?: versionProps.getProperty("versionName")
        // Journaux de diagnostic (EsqPerf, EsqStart, EsqOpen) : actifs seulement en debug et en « mesure ».
        buildConfigField("boolean", "DIAGNOSTIC_LOGS", "false")
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"

        ndk {
            abiFilters += listOf("armeabi-v7a", "arm64-v8a")
        }

        externalNativeBuild {
            cmake {
                cppFlags += listOf("-std=c++17", "-O2", "-Wall", "-Wextra")
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "4.1.2"
        }
    }

    signingConfigs {
        // Clé de release fournie par l'environnement : aucun secret dans le dépôt.
        val keystore = System.getenv("RELEASE_KEYSTORE")
        if (keystore != null && file(keystore).exists()) {
            create("release") {
                storeFile = file(keystore)
                storePassword = System.getenv("RELEASE_STORE_PASSWORD")
                keyAlias = System.getenv("RELEASE_KEY_ALIAS")
                // Mot de passe de clé distinct si fourni, sinon celui du keystore (cas courant).
                keyPassword = System.getenv("RELEASE_KEY_PASSWORD") ?: System.getenv("RELEASE_STORE_PASSWORD")
            }
        }
    }

    buildTypes {
        debug {
            buildConfigField("boolean", "DIAGNOSTIC_LOGS", "true")
        }
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(
                getDefaultProguardFile("proguard-android-optimize.txt"),
                "proguard-rules.pro",
            )
            // Jamais de repli sur la clé de debug : un APK release mal signé serait inutilisable pour les mises à jour.
            // L'absence de keystore est refusée plus bas, au moment où une tâche release est demandée.
            signingConfig = signingConfigs.findByName("release")
        }
        // Mesure de performance sur appareil : mêmes optimisations que la release, mais signée avec la clé de
        // debug et installée à côté de l'appli de debug (autre identifiant, autres données).
        create("mesure") {
            initWith(getByName("release"))
            signingConfig = signingConfigs.getByName("debug")
            applicationIdSuffix = ".mesure"
            matchingFallbacks += listOf("release")
            buildConfigField("boolean", "DIAGNOSTIC_LOGS", "true")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }

    buildFeatures {
        compose = true
        buildConfig = true
    }

    androidResources {
        generateLocaleConfig = true
    }
}

// Le debug, la mesure et les tests n'ont pas besoin de keystore : on n'échoue que si une tâche release est demandée.
gradle.taskGraph.whenReady {
    val releaseTasks = setOf("assembleRelease", "bundleRelease", "packageRelease", "validateSigningRelease")
    if (allTasks.any { it.project == project && it.name in releaseTasks }) {
        val keystore = System.getenv("RELEASE_KEYSTORE")
        if (keystore.isNullOrBlank() || !file(keystore).exists()) {
            throw GradleException(
                "Signature release impossible : RELEASE_KEYSTORE est absent ou ne pointe pas vers un fichier existant " +
                    "(valeur : ${keystore ?: "non définie"}). Définissez RELEASE_KEYSTORE, RELEASE_STORE_PASSWORD, " +
                    "RELEASE_KEY_ALIAS (et RELEASE_KEY_PASSWORD si elle diffère du mot de passe du keystore).",
            )
        }
        val missing = listOf("RELEASE_STORE_PASSWORD", "RELEASE_KEY_ALIAS").filter { System.getenv(it).isNullOrBlank() }
        if (missing.isNotEmpty()) {
            throw GradleException("Signature release impossible : variable(s) manquante(s) : ${missing.joinToString()}.")
        }
    }
}

dependencies {
    implementation(project(":shared"))
    implementation("fr.pilmil.core:core-platform:0.1.0")
    implementation("fr.pilmil.core:core-designsystem:0.1.0")

    val composeBom = platform("androidx.compose:compose-bom:2024.10.01")
    implementation(composeBom)
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.ui:ui-tooling-preview")
    implementation("androidx.compose.material3:material3")
    implementation("androidx.compose.material:material-icons-core")
    implementation("androidx.activity:activity-compose:1.9.3")
    implementation("androidx.core:core-ktx:1.13.1")
    implementation("androidx.datastore:datastore-preferences:1.1.1")
    implementation("androidx.graphics:graphics-core:1.0.2")
    implementation("androidx.input:input-motionprediction:1.0.0-beta05")
    // Applique le profil de démarrage (baseline-prof.txt) à l'installation, sans permission.
    implementation("androidx.profileinstaller:profileinstaller:1.4.1")

    testImplementation("junit:junit:4.13.2")
    testImplementation(kotlin("test"))

    androidTestImplementation("junit:junit:4.13.2")
    androidTestImplementation("androidx.test:runner:1.6.2")
    androidTestImplementation("androidx.test.ext:junit:1.2.1")
}

tasks.withType<Test>().configureEach {
    inputs.dir("src/main/res")
}
