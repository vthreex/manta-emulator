import java.io.File

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
    id("org.jetbrains.kotlin.plugin.compose")
}

val repoRoot: File = rootDir.parentFile
val versionText = File(repoRoot, "VERSION").takeIf { it.exists() }?.readText()?.trim() ?: "0.0.0"
// ccache in front of the NDK compilers when it is on PATH (CI installs it): native/gen is ~68 MB of generated C++ and is byte-identical
// between builds of the same firmware, so a warm cache turns most of the native compile into cache hits. -PmantaCcache=false turns it off.
val ccachePath: String? = if ((project.findProperty("mantaCcache") as String?) == "false") null else
    System.getenv("PATH").orEmpty().split(File.pathSeparator).asSequence()
        .flatMap { dir -> sequenceOf(File(dir, "ccache"), File(dir, "ccache.exe")) }
        .firstOrNull { it.isFile && it.canExecute() }?.absolutePath

android {
    namespace = "dev.vthreex.manta"
    compileSdk = 36
    ndkVersion = "27.2.12479018"

    defaultConfig {
        applicationId = "dev.vthreex.manta"
        minSdk = 26
        targetSdk = 36
        versionCode = versionText.split(".").map { it.toIntOrNull() ?: 0 }.let { (it.getOrElse(0) { 0 } * 10000) + (it.getOrElse(1) { 0 } * 100) + it.getOrElse(2) { 0 } }
        versionName = versionText
        ndk { abiFilters += listOf("arm64-v8a") + ((project.findProperty("mantaAbis") as String?)?.split(",")?.filter { it.isNotBlank() && it != "arm64-v8a" } ?: emptyList()) }
        externalNativeBuild { cmake {
            arguments += listOf("-DANDROID_STL=c++_static")
            ccachePath?.let { arguments += listOf("-DCMAKE_C_COMPILER_LAUNCHER=$it", "-DCMAKE_CXX_COMPILER_LAUNCHER=$it") }
        } }
    }

    signingConfigs {
        // Test builds are signed with a key kept in the repo (android/test-signing.jks) so updates install over each other.
        // NOT a release identity: anyone can sign with it.
        create("test") {
            storeFile = file("../test-signing.jks")
            storePassword = "manta-test"
            keyAlias = "manta"
            keyPassword = "manta-test"
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
            signingConfig = signingConfigs.getByName("test")
        }
        debug { signingConfig = signingConfigs.getByName("test") }
    }

    externalNativeBuild { cmake { path = file("src/main/cpp/CMakeLists.txt"); version = "3.22.1" } }

    // The emulator's runtime files: the same tree the browser build puts in its in-memory file system (site/live/config.json "files"),
    // generated into build/ by the prepareMantaAssets task below (nothing copied into src/).
    sourceSets["main"].assets.srcDir(layout.buildDirectory.dir("generated/mantaAssets"))

    // compressed: a smaller download; the app unpacks the tree once anyway, and the library is extracted at install
    packaging { jniLibs { useLegacyPackaging = true } }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    buildFeatures { compose = true; buildConfig = true }
    testOptions { unitTests { isIncludeAndroidResources = true } }
}

kotlin { compilerOptions { jvmTarget.set(org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17) } }

val prepareMantaAssets by tasks.registering(Exec::class) {
    description = "Collects firmware, save state, profile and input files into build/generated/mantaAssets"
    val out = layout.buildDirectory.dir("generated/mantaAssets").get().asFile
    inputs.files(File(repoRoot, "site/live/config.json"), File(repoRoot, "site/live/state.snap"), File(repoRoot, "firmware/manta-lcd4214-original.bin"))
    inputs.dir(File(repoRoot, "site/live/files"))
    inputs.file(File(rootDir, "tools/prepare_assets.py"))
    outputs.dir(out)
    commandLine("python3", File(rootDir, "tools/prepare_assets.py").absolutePath, out.absolutePath)
}
val prepareMantaGen by tasks.registering(Exec::class) {
    description = "Recompiles the firmware into native/gen (only when native/gen is missing)"
    onlyIf { File(repoRoot, "native/gen/tables.cpp").exists().not() }
    commandLine("python3", File(rootDir, "tools/prepare_gen.py").absolutePath)
}
tasks.named("preBuild") { dependsOn(prepareMantaAssets, prepareMantaGen) }

dependencies {
    val bom = platform("androidx.compose:compose-bom:2025.12.01")
    implementation(bom)
    implementation("androidx.core:core-ktx:1.17.0")
    implementation("androidx.activity:activity-compose:1.12.1")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.10.0")
    implementation("androidx.lifecycle:lifecycle-viewmodel-compose:2.10.0")
    implementation("androidx.navigation:navigation-compose:2.9.6")
    implementation("androidx.compose.material3:material3")
    implementation("androidx.compose.material:material-icons-extended")
    implementation("androidx.compose.ui:ui")
    implementation("androidx.compose.ui:ui-tooling-preview")
    implementation("androidx.datastore:datastore-preferences:1.2.0")
    implementation("com.google.android.material:material:1.13.0")
    debugImplementation("androidx.compose.ui:ui-tooling")
    // UI tests on the JVM (Robolectric), no device needed: ./gradlew testDebugUnitTest
    testImplementation("junit:junit:4.13.2")
    testImplementation("org.robolectric:robolectric:4.16")
    testImplementation(platform("androidx.compose:compose-bom:2025.12.01"))
    testImplementation("androidx.compose.ui:ui-test-junit4")
    debugImplementation("androidx.compose.ui:ui-test-manifest")
}
