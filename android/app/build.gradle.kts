import org.gradle.api.DefaultTask
import org.gradle.api.file.DirectoryProperty
import org.gradle.api.file.FileSystemOperations
import org.gradle.api.tasks.InputDirectory
import org.gradle.api.tasks.OutputDirectory
import org.gradle.api.tasks.PathSensitive
import org.gradle.api.tasks.PathSensitivity
import org.gradle.api.tasks.TaskAction
import javax.inject.Inject

plugins {
    id("com.android.application")
}

abstract class SyncWeaponAssetsTask : DefaultTask() {
    @get:InputDirectory
    @get:PathSensitive(PathSensitivity.RELATIVE)
    abstract val sourceDir: DirectoryProperty

    @get:OutputDirectory
    abstract val outputDir: DirectoryProperty

    @get:Inject
    abstract val fs: FileSystemOperations

    @TaskAction
    fun sync() {
        fs.sync {
            from(sourceDir) {
                include("*.glb", "*.gltf", "*.bin", "*.json", "*.png", "*.jpg", "*.jpeg", "*.webp", "*.ktx2")
                exclude("*.blend", "*.blend1", "*.fbx")
            }
            into(outputDir.dir("weapons"))
        }
    }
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
                    "-DANDROID_PLATFORM=android-28",
                    "-DCMAKE_C_FLAGS_DEBUG=-O2 -g",
                    "-DCMAKE_CXX_FLAGS_DEBUG=-O2 -g"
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

    externalNativeBuild {
        cmake {
            path = file("../../CMakeLists.txt")
        }
    }
}

androidComponents {
    onVariants { variant ->
        val capName = variant.name.replaceFirstChar { it.uppercase() }
        val syncTask = tasks.register<SyncWeaponAssetsTask>("syncWeaponAssets$capName") {
            sourceDir.set(layout.projectDirectory.dir("../../assets/weapons"))
        }
        variant.sources.assets?.addGeneratedSourceDirectory(
            syncTask,
            SyncWeaponAssetsTask::outputDir
        )
    }
}

dependencies {
    implementation("androidx.appcompat:appcompat:1.7.0")
    implementation("androidx.core:core-ktx:1.15.0")
    implementation("androidx.games:games-activity:4.4.2")
}
