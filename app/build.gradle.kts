plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

val storePath: String? = System.getenv("KEYSTORE_FILE")

android {
    namespace = "dev.lean.term"
    compileSdk = 34

    defaultConfig {
        applicationId = "dev.lean.term"
        minSdk = 26
        // 28 on purpose: from 29 on, Android refuses to run programs stored in the app's own folder.
        targetSdk = 28
        versionCode = 2
        versionName = "0.2.0"
        ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64") }
    }
    externalNativeBuild { cmake { path = file("src/main/c/CMakeLists.txt") } }

    signingConfigs {
        if (storePath != null) create("release") {
            storeFile = file(storePath)
            storePassword = System.getenv("KEYSTORE_PASSWORD")
            keyAlias = System.getenv("KEY_ALIAS")
            keyPassword = System.getenv("KEYSTORE_PASSWORD")
        }
    }
    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard.pro")
            signingConfig = signingConfigs.getByName(if (storePath != null) "release" else "debug")
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_1_8
        targetCompatibility = JavaVersion.VERSION_1_8
    }
    kotlinOptions { jvmTarget = "1.8" }
    packaging { jniLibs.useLegacyPackaging = true }
    lint { disable += "ExpiredTargetSdkVersion" }
}
