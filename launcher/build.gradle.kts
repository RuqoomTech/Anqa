plugins {
    id("com.android.application")
}

android {
    namespace = "com.ruqoomtech.anqa"
    compileSdk = 36
    ndkVersion = "30.0.16248370" // same NDK as CI and the CMake presets (docs/PROGRESS.md)

    defaultConfig {
        applicationId = "com.ruqoomtech.anqa"
        minSdk = 29
        targetSdk = 36
        versionCode = 1
        versionName = "0.0.1"
        ndk {
            abiFilters += "arm64-v8a"
        }
        externalNativeBuild {
            cmake {
                // Only the app's library; it pulls in libSDL3.so. The host tests build from the
                // android-arm64 CMake preset instead.
                targets += "anqa_app"
            }
        }
    }

    // The root CMake project builds the native host (#40). SDK package cmake;3.31.6, the same
    // CMake as CI's image.
    externalNativeBuild {
        cmake {
            path = file("../CMakeLists.txt")
            version = "3.31.6"
        }
    }

    sourceSets {
        getByName("main") {
            // Launcher icon lives in branding/ so it has one source of truth.
            res.directories.add("../branding/android-res")
            // The 512 px icon, which the native app draws (host/android/main.cpp).
            assets.directories.add("../branding/android-assets")
            // SDL's Java side (org.libsdl.app), compiled from the pinned submodule (ADR 0007).
            java.directories.add("../third_party/SDL/android-project/app/src/main/java")
        }
    }
}
