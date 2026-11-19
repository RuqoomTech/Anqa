plugins {
    id("com.android.application")
}

android {
    namespace = "com.ruqoomtech.anqa"
    compileSdk = 36

    defaultConfig {
        applicationId = "com.ruqoomtech.anqa"
        minSdk = 29
        targetSdk = 36
        versionCode = 1
        versionName = "0.0.1"
        ndk {
            abiFilters += "arm64-v8a"
        }
    }

    sourceSets {
        getByName("main") {
            // Launcher icon lives in branding/ so it has one source of truth.
            res.directories.add("../branding/android-res")
        }
    }
}
