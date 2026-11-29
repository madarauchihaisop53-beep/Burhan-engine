plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}

// Target device is a Samsung Galaxy A17 5G (arm64-v8a). Emulator support is opt-in so the
// native build stays fast: `./gradlew assembleDebug -Pburhan.abis=arm64-v8a,x86_64`.
val targetAbis: List<String> =
    (project.findProperty("burhan.abis") as String?)
        ?.split(',')
        ?.map { it.trim() }
        ?.filter { it.isNotEmpty() }
        ?: listOf("arm64-v8a")

android {
    namespace = "com.burhan.engine"
    compileSdk = 35
    // Pinned: the native build must not change under us between machines.
    ndkVersion = "27.0.12077973"

    defaultConfig {
        applicationId = "com.burhan.engine"
        minSdk = 26
        targetSdk = 35
        versionCode = 1
        versionName = "0.1.0"
        resourceConfigurations += listOf("en")

        ndk {
            // 64-bit only: the editor runs a full renderer and physics world in-process.
            abiFilters += targetAbis
        }

        externalNativeBuild {
            cmake {
                arguments += listOf(
                    "-DANDROID_STL=c++_shared",
                    "-DBURHAN_BUILD_TESTS=OFF",
                    "-DBURHAN_WARNINGS_AS_ERRORS=OFF"
                )
                cppFlags += listOf("-std=c++20")
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    buildFeatures {
        compose = true
        buildConfig = true
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    kotlinOptions {
        jvmTarget = "17"
    }

    buildTypes {
        debug {
            // Same application id as release: this is a sideloaded developer build, and a
            // distinct id would hide an installed release behind it.
            isMinifyEnabled = false
        }
        release {
            isMinifyEnabled = false // JNI + reflection-free code: keep it simple and debuggable for now
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
        }
    }

    packaging {
        jniLibs {
            useLegacyPackaging = false
        }
        resources {
            excludes += setOf("META-INF/*.kotlin_module", "kotlin/**")
        }
    }

    testOptions {
        unitTests.isIncludeAndroidResources = false
    }

    lint {
        abortOnError = true
        warningsAsErrors = false
    }
}

dependencies {
    val composeBom = platform("androidx.compose:compose-bom:2024.10.01")
    implementation(composeBom)

    implementation("androidx.core:core-ktx:1.13.1")
    implementation("androidx.activity:activity-compose:1.9.3")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.8.7")

    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.foundation:foundation")
    implementation("androidx.compose.material3:material3")

    implementation("org.jetbrains.kotlinx:kotlinx-coroutines-android:1.9.0")

    // Host-side JVM tests (no Android framework needed for the logic under test).
    testImplementation("junit:junit:4.13.2")
}
