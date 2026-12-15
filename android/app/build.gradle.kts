plugins {
    id("com.android.application")
}

val isTermuxHost = System.getProperty("user.home")?.contains("com.agy") == true ||
    file("/data/user/0/com.agy").exists()

val localGameActivityPrefabDir: String? = if (isTermuxHost) {
    gradle.gradleUserHomeDir.resolve("caches")
        .walkTopDown()
        .maxDepth(9)
        .firstOrNull { it.isDirectory && it.path.endsWith("games-activity-4.4.2/prefab/modules/game-activity") }
        ?.absolutePath
} else {
    null
}

val generatedWeaponAssetsDir = layout.buildDirectory.dir("generated/weaponAssets")

val syncWeaponAssets by tasks.registering(Sync::class) {
    from(file("../../assets/weapons")) {
        include("*.glb", "*.gltf", "*.bin", "*.png", "*.jpg", "*.jpeg", "*.webp", "*.ktx2")
        exclude("*.blend", "*.blend1", "*.fbx")
    }
    into(generatedWeaponAssetsDir.map { it.dir("weapons") })
}

android {
    namespace = "com.g68.engine"
    compileSdk = 36
    buildToolsVersion = "37.0.0"
    ndkVersion = "29.0.14206865"

    defaultConfig {
        applicationId = "com.g68.engine"
        minSdk = 28
        targetSdk = 36
        versionCode = 1
        versionName = "0.1.0"

        ndk {
            abiFilters += listOf("arm64-v8a")
        }

        externalNativeBuild {
            cmake {
                val cmakeArgs = mutableListOf(
                    "-DANDROID_STL=c++_shared",
                    "-DANDROID_PLATFORM=android-28"
                )
                if (localGameActivityPrefabDir != null) {
                    cmakeArgs += "-DG68_GAME_ACTIVITY_PREFAB=$localGameActivityPrefabDir"
                }
                arguments += cmakeArgs
            }
        }
    }

    signingConfigs {
        getByName("debug") {
            enableV1Signing = true
            enableV2Signing = true
            enableV3Signing = true
        }
    }

    packaging {
        jniLibs {
            useLegacyPackaging = false
        }
    }

    buildTypes {
        debug {
            signingConfig = signingConfigs.getByName("debug")
        }
        release {
            isMinifyEnabled = false
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    buildFeatures {
        prefab = !isTermuxHost || localGameActivityPrefabDir == null
    }

    sourceSets {
        getByName("main") {
            assets.srcDir(generatedWeaponAssetsDir)
        }
    }

    externalNativeBuild {
        cmake {
            path = file("../../CMakeLists.txt")
        }
    }
}

tasks.named("preBuild").configure {
    dependsOn(syncWeaponAssets)
}

dependencies {
    implementation("androidx.appcompat:appcompat:1.7.0")
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.games:games-activity:4.4.2")
}
