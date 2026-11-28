import java.net.URI
import java.security.MessageDigest
import java.util.zip.ZipInputStream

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
                // The app's library (it pulls in libSDL3.so), the runtimes it runs (#42, #83) and
                // the game packs' modules (#92). The host tests build from the android-arm64
                // CMake preset instead.
                targets += listOf("anqa_app", "anqa_runtime_test", "anqa_runtime_ps1", "anqa_pack_ridge-racer-ntsc-u")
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

    // Extract the native libraries at install: the plugin loader opens runtimes by file path,
    // which a library kept inside the APK doesn't have (#42).
    packaging {
        jniLibs {
            useLegacyPackaging = true
        }
    }

    // JVM tests of the launcher's plain Kotlin (ADR 0009, #44).
    testOptions {
        unitTests.all { it.useJUnitPlatform() }
    }

    sourceSets {
        getByName("main") {
            // Launcher icon lives in branding/ so it has one source of truth.
            res.directories.add("../branding/android-res")
            // SDL's Java side (org.libsdl.app), compiled from the pinned submodule (ADR 0007).
            java.directories.add("../third_party/SDL/android-project/app/src/main/java")
        }
    }
}

// Test-only (ADR 0009): AGP never packages these, and CI fails if one reaches an APK.
// org.json: the android.jar stubs throw in JVM tests; on the device Android's own is used.
dependencies {
    testImplementation(platform("org.junit:junit-bom:6.1.3"))
    testImplementation("org.junit.jupiter:junit-jupiter")
    testRuntimeOnly("org.junit.platform:junit-platform-launcher")
    testImplementation("org.json:json:20260814")
}

// The Khronos validation layer for debug APKs only (ADR 0008, #41): the pinned release zip,
// checked against its SHA-256, and only its arm64-v8a library unpacked into build/. Nothing is
// committed, and release builds never get it (CI checks the release APK).
abstract class ValidationLayer : DefaultTask() {
    @get:Input abstract val url: Property<String>
    @get:Input abstract val sha256: Property<String>
    @get:OutputDirectory abstract val outputDir: DirectoryProperty

    @TaskAction
    fun unpack() {
        val zip = URI(url.get()).toURL().openStream().use { it.readBytes() }
        val digest = MessageDigest.getInstance("SHA-256").digest(zip).joinToString("") { "%02x".format(it) }
        check(digest == sha256.get()) { "validation layer zip: sha256 $digest, expected ${sha256.get()}" }
        val out = outputDir.get().asFile.resolve("arm64-v8a/libVkLayer_khronos_validation.so")
        out.parentFile.mkdirs()
        ZipInputStream(zip.inputStream()).use { entries ->
            while (true) {
                val entry = entries.nextEntry ?: error("validation layer zip: no arm64-v8a library")
                if (entry.name.endsWith("/arm64-v8a/libVkLayer_khronos_validation.so")) {
                    out.outputStream().use { entries.copyTo(it) }
                    return
                }
            }
        }
    }
}

val validationLayer = tasks.register<ValidationLayer>("validationLayer") {
    url = "https://github.com/KhronosGroup/Vulkan-ValidationLayers/releases/download/" +
        "vulkan-sdk-1.4.363.1/android-binaries-1.4.363.1.zip"
    sha256 = "2c17b00a95b18fd63244b27332ef86f45c9269769f798a6261ce80b869c41af4"
}

androidComponents {
    onVariants(selector().withBuildType("debug")) { variant ->
        variant.sources.jniLibs?.addGeneratedSourceDirectory(validationLayer, ValidationLayer::outputDir)
    }
}
