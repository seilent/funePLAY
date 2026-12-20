import net.seilent.funekit.logic.Gen
import java.util.Properties

plugins {
    alias(libs.plugins.android.library)
}

val noLastFm = providers.gradleProperty("noLastFm").isPresent
val lastFm = rootProject.file("app/keystores/lastfm.properties").takeIf { it.exists() && !noLastFm }?.let { f ->
    Properties().apply { f.inputStream().use { load(it) } }
}
val lastFmHex = Regex("[0-9a-f]{32}")

fun lastFmValue(name: String) = "\"" + lastFm?.getProperty(name)?.trim()?.takeIf { lastFmHex.matches(it) }.orEmpty() + "\""

android {
    namespace = "net.seilent.funeplayer.engine"
    compileSdk = 36
    ndkVersion = "29.0.14206865"

    defaultConfig {
        minSdk = 24
        consumerProguardFiles("consumer-rules.pro")
        buildConfigField("String", "LASTFM_KEY", "\"\"")
        buildConfigField("String", "LASTFM_SECRET", "\"\"")
        externalNativeBuild {
            cmake {
                arguments += listOf("-DANDROID_STL=c++_static")
                targets += "funeplayer"
            }
        }
    }

    buildTypes {
        getByName("debug") {
            ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64") }
        }
        getByName("release") {
            ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a") }
            buildConfigField("String", "LASTFM_KEY", lastFmValue("lastfm.key"))
            buildConfigField("String", "LASTFM_SECRET", lastFmValue("lastfm.secret"))
        }
    }

    buildFeatures {
        buildConfig = true
    }

    externalNativeBuild {
        cmake {
            path = file("CMakeLists.txt")
            version = "4.1.2"
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

abstract class EngineSetCheck : DefaultTask() {
    @get:InputDirectory
    abstract val funeos: DirectoryProperty

    @get:InputFile
    abstract val setPin: RegularFileProperty

    @get:InputDirectory
    abstract val third: DirectoryProperty

    @get:InputFile
    abstract val tube: RegularFileProperty

    @get:InputFile
    abstract val tubePin: RegularFileProperty

    @get:InputFile
    abstract val funeosFrom: RegularFileProperty

    @get:OutputFile
    abstract val stamp: RegularFileProperty

    @TaskAction
    fun run() {
        val set = Gen.sha256(Gen.setList(funeos.get().asFile, "checkEngineSet").toByteArray())
        val pinned = setPin.get().asFile.readText().trim()
        check(set == pinned) { "engine/funeos hashes to $set, engine/SET.sha256 pins $pinned" }
        val dir = third.get().asFile
        val files = dir.walkTopDown().filter { it.isFile && it.name != "SHA256SUMS" && it.name != "PINS" }.map { it.relativeTo(dir).invariantSeparatorsPath }.sorted().toList()
        val sums = dir.resolve("SHA256SUMS").readLines().filter { it.isNotBlank() }.map { it.trim().split(Regex("\\s+"), 2) }
        check(sums.all { it.size == 2 } && files == sums.map { it[1].removePrefix("*") }.sorted()) { "engine/third_party differs from its SHA256SUMS" }
        val off = sums.filter { Gen.sha256(dir.resolve(it[1].removePrefix("*")).readBytes()) != it[0] }.map { it[1] }
        check(off.isEmpty()) { "engine/third_party differs from its SHA256SUMS: ${off.joinToString(", ")}" }
        val pin = tubePin.get().asFile.readText().trim().split(' ')
        val tables = Gen.sha256(tube.get().asFile.readBytes())
        check(tables == pin[0]) { "engine/tube/tube_tables.h hashes to $tables, engine/TUBE.sha256 pins ${pin[0]}" }
        val from = funeosFrom.get().asFile.readText().trim()
        check(pin.getOrNull(1) == from) { "engine/TUBE.sha256 does not name engine/FUNEOS_FROM $from" }
        stamp.get().asFile.writeText("$set\n")
    }
}

val checkEngineSet = tasks.register<EngineSetCheck>("checkEngineSet") {
    funeos.set(layout.projectDirectory.dir("funeos"))
    setPin.set(layout.projectDirectory.file("SET.sha256"))
    third.set(layout.projectDirectory.dir("third_party"))
    tube.set(layout.projectDirectory.file("tube/tube_tables.h"))
    tubePin.set(layout.projectDirectory.file("TUBE.sha256"))
    funeosFrom.set(layout.projectDirectory.file("FUNEOS_FROM"))
    stamp.set(layout.buildDirectory.file("checks/checkEngineSet"))
}

tasks.named("preBuild") { dependsOn(checkEngineSet) }

dependencies {
    api(project(":wire"))
    implementation(project(":artist"))
    implementation("net.seilent.funekit:core")
    implementation("net.seilent.funekit:artist")
    implementation(libs.media3.session)
    implementation(libs.androidx.core)
    debugImplementation("net.seilent.funekit:fake")
}
