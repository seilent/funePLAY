import com.android.build.api.artifact.ScopedArtifact
import com.android.build.api.artifact.SingleArtifact
import com.android.build.api.variant.ScopedArtifacts
import net.seilent.funekit.logic.CheckNoScrapeTask
import org.gradle.api.artifacts.component.ModuleComponentIdentifier
import org.gradle.api.artifacts.component.ProjectComponentIdentifier
import org.gradle.api.attributes.Attribute
import org.gradle.process.ExecOperations
import org.w3c.dom.Element
import java.io.ByteArrayOutputStream
import java.net.URLEncoder
import java.nio.file.Files
import java.util.Properties
import java.util.zip.ZipFile
import javax.inject.Inject
import javax.xml.parsers.DocumentBuilderFactory

plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.compose)
    alias(libs.plugins.baselineprofile)
}

val keystoreFile = rootProject.file("app/keystores/keystore.properties")

val flavor = "fdroid"

android {
    namespace = "net.seilent.funeplayer"
    compileSdk = 36
    ndkVersion = "29.0.14206865"

    defaultConfig {
        applicationId = "net.seilent.funeplayer"
        minSdk = 27
        targetSdk = 36
        versionCode = 5
        versionName = "0.2.2"
        buildConfigField("boolean", "SAVER_ON", "true")
        buildConfigField("boolean", "UPDATE_ON", "true")
    }

    flavorDimensions += "store"
    productFlavors {
        create(flavor) { dimension = "store" }
    }

    buildTypes {
        release {
            isMinifyEnabled = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"))
            ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a") }
        }
        debug {
            ndk { abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64") }
            buildConfigField("boolean", "SAVER_ON", "false")
        }
        create("benchmark") {
            initWith(getByName("release"))
            buildConfigField("boolean", "SAVER_ON", "false")
            buildConfigField("boolean", "UPDATE_ON", "false")
            isDebuggable = false
            signingConfig = signingConfigs.getByName("debug")
            matchingFallbacks += listOf("release")
        }
        create("flip") {
            initWith(getByName("benchmark"))
            buildConfigField("boolean", "SAVER_ON", "true")
            buildConfigField("boolean", "UPDATE_ON", "false")
            matchingFallbacks += listOf("release")
        }
    }

    sourceSets {
        getByName("debug") {
            kotlin.directories += "src/reads/kotlin"
        }
        getByName("benchmark") {
            kotlin.directories += "src/reads/kotlin"
        }
        getByName("flip") {
            kotlin.directories += "src/reads/kotlin"
            kotlin.directories += "src/benchmark/kotlin"
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    packaging {
        resources {
            excludes += "/assets/org/hipparchus/random/new-joe-kuo-6.21201"
        }
    }

    buildFeatures {
        compose = true
        buildConfig = true
    }
}

dependencies {
    implementation(project(":state"))
    implementation("net.seilent.funekit:core")
    implementation("net.seilent.funekit:artist")
    implementation(project(":ui"))
    implementation(project(":engine"))
    implementation(project(":client"))
    add("${flavor}Implementation", project(":netease"))
    add("${flavor}Implementation", project(":youtube"))
    implementation(libs.androidx.profileinstaller)
    baselineProfile(project(":baselineprofile"))
    implementation(platform(libs.compose.bom))
    implementation(libs.compose.ui)
    implementation(libs.compose.foundation)
    implementation(libs.activity.compose)
    implementation(libs.androidx.core)
    implementation(libs.lifecycle.runtime.compose)
    implementation(libs.androidx.browser)
    debugImplementation("net.seilent.funekit:fake")
    debugImplementation("net.seilent.funekit:drive")
}

val gmsBans = listOf("com.google.android.gms", "com.google.firebase", "com.android.billingclient")

val checkNoGms = tasks.register("checkNoGms")

fun banName(check: String, flavor: String, type: String) =
    check + flavor.replaceFirstChar { it.uppercase() } + if (type == "Release") "" else type

listOf("Release", "Benchmark", "Flip").forEach { type ->
    val task = tasks.register(banName("checkNoGms", flavor, type)) {
        val conf = "${flavor}${type}RuntimeClasspath"
        val banned = gmsBans
        val ids = configurations.named(conf)
            .map { c -> c.incoming.resolutionResult.allComponents.mapNotNull { (it.id as? ModuleComponentIdentifier)?.let { m -> "${m.group}:${m.module}" } } }
        inputs.property("ids", ids)
        doLast {
            val bad = ids.get().filter { id -> banned.any { id.startsWith(it) } }
            check(bad.isEmpty()) { "$conf has $banned: $bad" }
        }
    }
    checkNoGms.configure { dependsOn(task) }
}

val checkNoScrape = tasks.register("checkNoScrape")

val artifactType = Attribute.of("artifactType", String::class.java)

val scrapers = mapOf(":netease" to "netease", ":youtube" to "youtube")

listOf("Release", "Benchmark", "Flip").forEach { type ->
    val conf = "${flavor}${type}RuntimeClasspath"
    val scans = listOf(Triple("", scrapers.keys.toSet(), emptySet<String>())) +
        scrapers.map { (path, source) -> Triple(source.replaceFirstChar { it.uppercase() }, setOf(path), setOf(source)) }
    scans.forEach { (source, paths, allowed) ->
        val inside = allowed.isNotEmpty()
        val task = tasks.register<CheckNoScrapeTask>(banName("checkNoScrape$source", flavor, type)) {
            classes.from(configurations.named(conf).map { c ->
                c.incoming.artifactView {
                    attributes { attribute(artifactType, "android-classes-jar") }
                    componentFilter { id -> ((id as? ProjectComponentIdentifier)?.buildTreePath in paths) == inside }
                }.files
            })
            allow.set(allowed)
            stamp.set(layout.buildDirectory.file("checks/$name"))
        }
        checkNoScrape.configure { dependsOn(task) }
    }
}

val checkNoFakeRelease = tasks.register("checkNoFakeRelease")

val checkHomeAlias = tasks.register("checkHomeAlias")

val flipTypes = setOf("flip", "benchmarkFlip", "nonMinifiedFlip")

abstract class HomeAliasCheck : DefaultTask() {
    @get:InputFile
    abstract val manifest: RegularFileProperty

    @get:Input
    abstract val wanted: Property<Boolean>

    @TaskAction
    fun run() {
        val has = Regex("<activity-alias\\b[^>]*android:name=\"[^\"]*\\.Home\"").containsMatchIn(manifest.get().asFile.readText())
        check(has == wanted.get()) { "${manifest.get().asFile}: the .Home alias is ${if (has) "present" else "absent"}" }
    }
}

val checkNoHomeFlip = tasks.register("checkNoHomeFlip")

abstract class HomeFlipCheck : DefaultTask() {
    @get:InputFile
    abstract val manifest: RegularFileProperty

    @TaskAction
    fun run() {
        val file = manifest.get().asFile
        check("android.intent.category.HOME" !in file.readText()) { "$file: the HOME category in a flip manifest" }
    }
}

val checkNoUsbAskFlip = tasks.register("checkNoUsbAskFlip")

abstract class UsbAskCheck : DefaultTask() {
    @get:InputFile
    abstract val manifest: RegularFileProperty

    @TaskAction
    fun run() {
        val file = manifest.get().asFile
        val text = file.readText()
        check("android.hardware.usb.action.USB_DEVICE_ATTACHED" !in text) { "$file: a USB_DEVICE_ATTACHED filter in a flip manifest" }
    }
}

val checkNoSensitive = tasks.register("checkNoSensitive")

val sensitiveNames = listOf(
    "RECORD_AUDIO", "READ_SMS", "RECEIVE_SMS", "SEND_SMS", "RECEIVE_MMS", "READ_CALL_LOG", "READ_CONTACTS", "QUERY_ALL_PACKAGES",
    "SYSTEM_ALERT_WINDOW", "REQUEST_INSTALL_PACKAGES", "MANAGE_EXTERNAL_STORAGE", "PACKAGE_USAGE_STATS",
    "BIND_NOTIFICATION_LISTENER_SERVICE", "BIND_ACCESSIBILITY_SERVICE", "BIND_DEVICE_ADMIN",
).map { "android.permission.$it" }.toSet() + setOf(
    "android.service.notification.NotificationListenerService",
    "android.accessibilityservice.AccessibilityService",
    "android.app.action.DEVICE_ADMIN_ENABLED",
    "android.hardware.microphone",
)

abstract class SensitiveCheck : DefaultTask() {
    @get:InputFile
    abstract val manifest: RegularFileProperty

    @get:Input
    abstract val names: SetProperty<String>

    @get:Input
    abstract val allowed: SetProperty<String>

    @TaskAction
    fun run() {
        val ns = "http://schemas.android.com/apk/res/android"
        val file = manifest.get().asFile
        val listed = names.get()
        val pass = allowed.get()
        val bad = mutableListOf<String>()
        val doc = DocumentBuilderFactory.newInstance().apply { isNamespaceAware = true }.newDocumentBuilder().parse(file)
        val all = doc.getElementsByTagName("*")
        for (i in 0 until all.length) {
            val e = all.item(i) as Element
            for (a in listOf("name", "permission")) {
                val v = e.getAttributeNS(ns, a)
                if (v in listed && "${e.tagName} $v" !in pass) bad += "$file: ${e.tagName} $v"
            }
        }
        check(bad.isEmpty()) { bad.joinToString("; ") }
    }
}

val releaseTypes = setOf("release", "benchmarkRelease", "nonMinifiedRelease")

val checkNoReadRelease = tasks.register("checkNoReadRelease")

abstract class ReadCheck : DefaultTask() {
    @get:InputFile
    abstract val manifest: RegularFileProperty

    @TaskAction
    fun run() {
        val file = manifest.get().asFile
        check(".ReadActivity" !in file.readText()) { "$file: ReadActivity in a release manifest" }
    }
}

val checkNoDrive = tasks.register("checkNoDrive")

abstract class DriveCheck : DefaultTask() {
    @get:Input
    abstract val classpath: Property<String>

    @get:Input
    abstract val ids: ListProperty<String>

    @get:InputFile
    abstract val manifest: RegularFileProperty

    @TaskAction
    fun run() {
        val bad = mutableListOf<String>()
        val conf = classpath.get()
        val found = ids.get().sorted()
        logger.lifecycle("$conf: ${found.joinToString(" ")}")
        for (id in listOf(":drive", "net.seilent.funekit:drive")) if (id in found) bad += "$conf has $id"
        val ns = "http://schemas.android.com/apk/res/android"
        val file = manifest.get().asFile
        val tags = setOf("activity", "activity-alias", "service", "receiver", "provider")
        val names = mutableListOf<String>()
        val authorities = mutableListOf<String>()
        val doc = DocumentBuilderFactory.newInstance().apply { isNamespaceAware = true }.newDocumentBuilder().parse(file)
        val all = doc.getElementsByTagName("*")
        for (i in 0 until all.length) {
            val e = all.item(i) as Element
            if (e.tagName in tags) names += e.getAttributeNS(ns, "name")
            authorities += e.getAttributeNS(ns, "authorities").split(';').filter { it.isNotEmpty() }
        }
        logger.lifecycle("$file: components ${names.joinToString(" ")}; authorities ${authorities.joinToString(" ")}")
        names.filter { ".drive." in it }.forEach { bad += "$file: component $it" }
        authorities.filter { it == "net.seilent.funeplayer.drive" }.forEach { bad += "$file: authority $it" }
        check(bad.isEmpty()) { "drive in a non debug build: ${bad.joinToString("; ")}" }
    }
}

abstract class DriveClassCheck : DefaultTask() {
    @get:InputFiles
    abstract val jars: ListProperty<RegularFile>

    @get:InputFiles
    abstract val dirs: ListProperty<Directory>

    @get:Optional
    @get:InputFile
    abstract val mapping: RegularFileProperty

    @TaskAction
    fun run() {
        val bad = mutableListOf<String>()
        val prefix = "net/seilent/funeplayer/drive/"
        var classes = 0
        for (d in dirs.get()) {
            val root = d.asFile
            root.walkTopDown().filter { it.isFile && it.name.endsWith(".class") }.forEach { f ->
                classes++
                val rel = f.relativeTo(root).invariantSeparatorsPath
                if (rel.startsWith(prefix)) bad += "$root: $rel"
            }
        }
        for (j in jars.get()) {
            ZipFile(j.asFile).use { z ->
                z.entries().asSequence().filter { it.name.endsWith(".class") }.forEach { e ->
                    classes++
                    if (e.name.startsWith(prefix)) bad += "${j.asFile}: ${e.name}"
                }
            }
        }
        logger.lifecycle("project classes: ${dirs.get().size} dirs, ${jars.get().size} jars, $classes classes")
        if (mapping.isPresent) {
            val map = mapping.get().asFile
            val kept = Regex("^(net\\.seilent\\.(funekit|funeplayer)\\.drive\\.\\S+) -> ")
            var mapped = 0
            map.useLines { lines ->
                for (line in lines) {
                    if (line.isEmpty() || line[0] == ' ' || line[0] == '#') continue
                    mapped++
                    kept.find(line)?.let { bad += "$map: keeps ${it.groupValues[1]}" }
                }
            }
            logger.lifecycle("$map: $mapped classes")
        }
        check(bad.isEmpty()) { "drive in a non debug build: ${bad.joinToString("; ")}" }
    }
}

val checkKeyguard = tasks.register("checkKeyguard")

val keyguardShown = setOf("net.seilent.funeplayer.LockActivity")

val keyguardAllowed = setOf(
    "app/src/main/kotlin/net/seilent/funeplayer/Keyguard.kt requestDismissKeyguard",
    "app/src/main/kotlin/net/seilent/funeplayer/Keyguard.kt FLAG_DISMISS_KEYGUARD",
    "app/src/main/kotlin/net/seilent/funeplayer/LockActivity.kt FLAG_SHOW_WHEN_LOCKED",
)

val keyguardNames = listOf(
    "setShowWhenLocked", "FLAG_SHOW_WHEN_LOCKED", "FLAG_DISMISS_KEYGUARD", "setInheritShowWhenLocked",
    "setTurnScreenOn", "FLAG_TURN_SCREEN_ON", "disableKeyguard", "requestDismissKeyguard",
)

val keyguardSources = rootProject.fileTree(rootProject.projectDir) {
    include("*/src/**/*.kt", "*/src/**/*.java", "kit/*/src/**/*.kt", "kit/*/src/**/*.java")
    exclude(".*/**", "**/src/test*/**", "**/src/androidTest*/**", "build-logic/**", "kit/build-logic/**")
}

abstract class KeyguardCheck : DefaultTask() {
    @get:InputFile
    abstract val manifest: RegularFileProperty

    @get:InputFiles
    @get:PathSensitive(PathSensitivity.RELATIVE)
    abstract val sources: ConfigurableFileCollection

    @get:Internal
    abstract val root: DirectoryProperty

    @get:Input
    abstract val shown: SetProperty<String>

    @get:Input
    abstract val names: ListProperty<String>

    @get:Input
    abstract val allowed: SetProperty<String>

    @TaskAction
    fun run() {
        val ns = "http://schemas.android.com/apk/res/android"
        val file = manifest.get().asFile
        val ok = shown.get()
        val bad = mutableListOf<String>()
        val doc = DocumentBuilderFactory.newInstance().apply { isNamespaceAware = true }.newDocumentBuilder().parse(file)
        val all = doc.getElementsByTagName("*")
        for (i in 0 until all.length) {
            val e = all.item(i) as Element
            val name = e.getAttributeNS(ns, "name")
            if (e.hasAttributeNS(ns, "showWhenLocked") && (e.tagName != "activity" || name !in ok)) bad += "$file: showWhenLocked on ${e.tagName} $name"
            for (a in listOf("turnScreenOn", "inheritShowWhenLocked")) if (e.hasAttributeNS(ns, a)) bad += "$file: $a on ${e.tagName} $name"
            if (name == "android.permission.DISABLE_KEYGUARD") bad += "$file: ${e.tagName} $name"
        }
        val base = root.get().asFile
        val calls = allowed.get()
        val words = names.get().map { it to Regex("\\b$it\\b") }
        for (f in sources.files.sorted()) {
            val rel = f.relativeTo(base).invariantSeparatorsPath
            f.readLines().forEachIndexed { i, line ->
                for ((n, r) in words) if (r.containsMatchIn(line) && "$rel $n" !in calls) bad += "$rel:${i + 1}: $n"
            }
        }
        check(bad.isEmpty()) { "keyguard flags outside the lock screen: ${bad.joinToString("; ")}" }
    }
}

abstract class R8KeepCheck : DefaultTask() {
    @get:InputFile
    abstract val mapping: RegularFileProperty

    @get:InputFile
    abstract val usage: RegularFileProperty

    @get:InputFile
    abstract val upcalls: RegularFileProperty

    @get:OutputFile
    abstract val stamp: RegularFileProperty

    @TaskAction
    fun run() {
        val map = mapping.get().asFile
        val used = usage.get().asFile
        val calls = Regex("get\\([A-Za-z0-9_]*, \"([A-Za-z0-9_]*)\"").findAll(upcalls.get().asFile.readText()).map { it.groupValues[1] }.toList()
        check(calls.isNotEmpty()) { "${upcalls.get().asFile}: no JniHost upcall in Upcalls::bind" }
        val keep = listOf("JniHost", "JniCore").associateWith { "net.seilent.funeplayer.engine.$it -> net.seilent.funeplayer.engine.$it:" }
        val hostClass = Regex("^net\\.seilent\\.funeplayer\\.engine\\.(JniHost|JniNative\\\$Host) -> ")
        val call = Regex(" (${calls.joinToString("|")})\\(")
        val ws = Regex("\\s+")
        val bad = mutableListOf<String>()
        val kept = mutableSetOf<String>()
        val seen = mutableSetOf<String>()
        var host = false
        map.useLines { lines ->
            for (line in lines) {
                if (line.isNotEmpty() && line[0] != ' ' && line[0] != '#') {
                    host = hostClass.containsMatchIn(line)
                    for ((c, l) in keep) if (line == l) kept += c
                }
                val m = if (host) call.find(line) else null
                if (m != null) {
                    seen += m.groupValues[1]
                    if (line.trim().split(ws).last() != m.groupValues[1]) bad += "upcall ${line.trim()}"
                }
            }
        }
        (keep.keys - kept).forEach { bad += "$it renamed or removed" }
        (calls.toSet() - seen).forEach { bad += "upcall $it not in the JniHost or JniNative\$Host mapping" }
        val gone = Regex("^net\\.seilent\\.funeplayer\\.engine\\.(JniHost|JniNative\\\$Host|JniCore)(:|\$)")
        used.useLines { lines -> lines.filter { gone.containsMatchIn(it) }.forEach { bad += "removed $it" } }
        check(bad.isEmpty()) { "R8 renamed or removed JniHost, JniCore or a JniHost upcall ($map, $used): ${bad.joinToString("; ")}" }
        stamp.get().asFile.writeText("ok\n")
    }
}

abstract class NativeLibCheck : DefaultTask() {
    @get:Inject
    abstract val exec: ExecOperations

    @get:InputFiles
    abstract val stripped: ConfigurableFileCollection

    @get:Input
    abstract val abis: SetProperty<String>

    @get:Internal
    abstract val ndk: DirectoryProperty

    @get:Internal
    abstract val sdk: DirectoryProperty

    @get:Internal
    abstract val root: DirectoryProperty

    @get:Internal
    abstract val gradleHome: DirectoryProperty

    private fun out(vararg args: Any): String {
        val o = ByteArrayOutputStream()
        exec.exec {
            commandLine(*args)
            standardOutput = o
        }
        return o.toString()
    }

    @TaskAction
    fun run() {
        val dir = ndk.get().asFile
        val prebuilt = dir.resolve("toolchains/llvm/prebuilt").listFiles { f -> f.isDirectory }.orEmpty()
        check(prebuilt.size == 1) { "want one dir under $dir/toolchains/llvm/prebuilt, found ${prebuilt.map { it.name }}" }
        val bin = prebuilt[0].resolve("bin")
        val (readelf, strings, nm) = listOf("llvm-readelf", "llvm-strings", "llvm-nm").map { bin.resolve(it) }
        for (t in listOf(readelf, strings, nm)) check(t.canExecute()) { "no $t" }
        val homes = listOf(root, sdk, gradleHome).map { it.get().asFile }
        val forms = (homes.map { it.path } + homes.map { it.canonicalPath }).toMutableList()
        forms += System.getProperty("user.home")
        forms += System.getProperty("java.io.tmpdir").trimEnd('/') + "/"
        var p = dir.toPath()
        forms += p.toString()
        while (Files.isSymbolicLink(p)) {
            p = p.resolveSibling(Files.readSymbolicLink(p))
            forms += p.toString()
        }
        forms += dir.canonicalPath
        val wanted = abis.get()
        check(wanted.isNotEmpty()) { "no ndk.abiFilters for this variant" }
        val found = stripped.asFileTree.files.filter { it.name == "libfuneplayer.so" && it.parentFile.parentFile?.name == "lib" }.groupBy { it.parentFile.name }
        for (abi in wanted) check(found[abi]?.size == 1) { "want one lib/$abi/libfuneplayer.so in ${stripped.files}, found ${found[abi].orEmpty()}" }
        val ws = Regex("\\s+")
        val source = Regex("^/.*\\.(c|cc|cpp|h|hpp|inc)$", RegexOption.MULTILINE)
        val bad = mutableListOf<String>()
        for ((abi, files) in found) for (s in files) {
            if (" .debug_" in out(readelf, "-S", "-W", s)) bad += "$s holds .debug_ sections"
            val text = out(strings, "-a", s)
            if (text.isBlank()) bad += "llvm-strings printed nothing for $s"
            for (f in forms.distinct().filter { it.length >= 2 }) if (f in text) bad += "$s holds the path $f"
            val paths = source.findAll(text).map { it.value }.take(5).toList()
            if (paths.isNotEmpty()) bad += "$s holds absolute source paths: ${paths.joinToString(", ")}"
            val syms = out(nm, "-D", "--defined-only", s).lines().filter { it.isNotBlank() }.map { it.trim().split(ws).last() }
            if (syms != listOf("JNI_OnLoad")) bad += "$s exports $syms, want JNI_OnLoad alone"
            val aligns = out(readelf, "-l", "-W", s).lines().map { it.trim().split(ws) }.filter { it.first() == "LOAD" }.map { it.last() }
            if (aligns.isEmpty()) bad += "llvm-readelf -l shows no LOAD in $s"
            if (abi == "arm64-v8a") for (a in aligns) if (a.removePrefix("0x").toLong(16) < 0x4000) bad += "a LOAD of $s aligns at $a, want at least 0x4000"
        }
        check(bad.isEmpty()) { bad.joinToString("; ") }
    }
}

androidComponents {
    onVariants { v ->
        if (v.buildType !in flipTypes) return@onVariants
        val task = tasks.register<UsbAskCheck>("checkNoUsbAsk" + v.name.replaceFirstChar { it.uppercase() }) {
            manifest.set(v.artifacts.get(SingleArtifact.MERGED_MANIFEST))
        }
        checkNoUsbAskFlip.configure { dependsOn(task) }
    }
    onVariants { v ->
        val variant = v.name.replaceFirstChar { it.uppercase() }
        val task = tasks.register<SensitiveCheck>("checkNoSensitive$variant") {
            manifest.set(v.artifacts.get(SingleArtifact.MERGED_MANIFEST))
            names.set(sensitiveNames)
            allowed.set(if (v.flavorName == flavor) setOf("uses-permission android.permission.REQUEST_INSTALL_PACKAGES") else emptySet())
        }
        checkNoSensitive.configure { dependsOn(task) }
        if (v.buildType == "debug") return@onVariants
        val built = setOf("package$variant", "package${variant}Bundle")
        tasks.matching { t -> t.name in built }.configureEach { dependsOn(task) }
    }
    onVariants { v ->
        if (!v.isMinifyEnabled) return@onVariants
        val variant = v.name.replaceFirstChar { it.uppercase() }
        val mappingFile = v.artifacts.get(SingleArtifact.OBFUSCATION_MAPPING_FILE)
        val task = tasks.register<R8KeepCheck>("checkR8Keep$variant") {
            mapping.set(mappingFile)
            usage.set(layout.file(mappingFile.map { it.asFile.resolveSibling("usage.txt") }))
            upcalls.set(rootProject.layout.projectDirectory.file("engine/android/jni_core.cpp"))
            stamp.set(layout.buildDirectory.file("checks/$name"))
        }
        val built = setOf("package$variant", "package${variant}Bundle")
        tasks.matching { t -> t.name in built }.configureEach { dependsOn(task) }
    }
    onVariants { v ->
        val type = v.buildType ?: return@onVariants
        if (type == "debug") return@onVariants
        val variant = v.name.replaceFirstChar { it.uppercase() }
        val strip = "strip${variant}DebugSymbols"
        val dims = listOf(android.defaultConfig.ndk) + v.productFlavors.mapNotNull { android.productFlavors.findByName(it.second)?.ndk } +
            listOfNotNull(android.buildTypes.findByName(type)?.ndk)
        val filters = dims.flatMap { it.abiFilters }.toSet()
        val task = tasks.register<NativeLibCheck>("checkNativeLib$variant") {
            stripped.from(tasks.named { n -> n == strip })
            abis.set(filters)
            ndk.set(androidComponents.sdkComponents.ndkDirectory)
            sdk.set(androidComponents.sdkComponents.sdkDirectory)
            root.set(rootProject.layout.projectDirectory)
            gradleHome.set(gradle.gradleUserHomeDir)
        }
        val built = setOf("package$variant", "package${variant}Bundle")
        tasks.matching { t -> t.name in built }.configureEach { dependsOn(task) }
    }
    onVariants { v ->
        if (v.buildType !in releaseTypes) return@onVariants
        val task = tasks.register<ReadCheck>("checkNoRead" + v.name.replaceFirstChar { it.uppercase() }) {
            manifest.set(v.artifacts.get(SingleArtifact.MERGED_MANIFEST))
        }
        checkNoReadRelease.configure { dependsOn(task) }
    }
    onVariants { v ->
        val type = v.buildType ?: return@onVariants
        if (type == "debug") return@onVariants
        val variant = v.name.replaceFirstChar { it.uppercase() }
        val conf = "${v.name}RuntimeClasspath"
        val task = tasks.register<DriveCheck>("checkNoDrive$variant") {
            classpath.set(conf)
            ids.set(configurations.named(conf).map { c ->
                c.incoming.resolutionResult.allComponents.mapNotNull { r ->
                    when (val id = r.id) {
                        is ProjectComponentIdentifier -> id.projectPath
                        is ModuleComponentIdentifier -> "${id.group}:${id.module}"
                        else -> null
                    }
                }
            })
            manifest.set(v.artifacts.get(SingleArtifact.MERGED_MANIFEST))
        }
        val classes = tasks.register<DriveClassCheck>("checkNoDriveClasses$variant") {
            if (v.isMinifyEnabled) mapping.set(v.artifacts.get(SingleArtifact.OBFUSCATION_MAPPING_FILE))
        }
        v.artifacts.forScope(ScopedArtifacts.Scope.PROJECT).use(classes).toGet(ScopedArtifact.CLASSES, DriveClassCheck::jars, DriveClassCheck::dirs)
        checkNoDrive.configure { dependsOn(task) }
        val built = setOf("package$variant", "package${variant}Bundle")
        tasks.matching { t -> t.name in built }.configureEach { dependsOn(task, classes) }
    }
    onVariants { v ->
        val type = v.buildType ?: return@onVariants
        if (type == "debug") return@onVariants
        val task = tasks.register(banName("checkNoFakeRelease", v.flavorName.orEmpty(), type.replaceFirstChar { it.uppercase() })) {
            val conf = "${v.name}RuntimeClasspath"
            val paths = configurations.named(conf)
                .map { c -> c.incoming.resolutionResult.allComponents.mapNotNull { (it.id as? ProjectComponentIdentifier)?.projectPath } }
            inputs.property("paths", paths)
            doLast {
                check(":fake" !in paths.get()) { "$conf has project :fake" }
            }
        }
        checkNoFakeRelease.configure { dependsOn(task) }
    }
    onVariants { v ->
        val type = v.buildType ?: return@onVariants
        val task = tasks.register<HomeAliasCheck>("checkHomeAlias" + v.name.replaceFirstChar { it.uppercase() }) {
            manifest.set(v.artifacts.get(SingleArtifact.MERGED_MANIFEST))
            wanted.set(type !in flipTypes)
        }
        checkHomeAlias.configure { dependsOn(task) }
    }
    onVariants { v ->
        val task = tasks.register<KeyguardCheck>("checkKeyguard" + v.name.replaceFirstChar { it.uppercase() }) {
            manifest.set(v.artifacts.get(SingleArtifact.MERGED_MANIFEST))
            sources.from(keyguardSources)
            root.set(rootProject.layout.projectDirectory)
            shown.set(keyguardShown)
            names.set(keyguardNames)
            allowed.set(keyguardAllowed)
        }
        checkKeyguard.configure { dependsOn(task) }
    }
    onVariants { v ->
        if (v.buildType !in flipTypes) return@onVariants
        val task = tasks.register<HomeFlipCheck>("checkNoHomeFlip" + v.name.replaceFirstChar { it.uppercase() }) {
            manifest.set(v.artifacts.get(SingleArtifact.MERGED_MANIFEST))
        }
        checkNoHomeFlip.configure { dependsOn(task) }
    }
}

val lastFmFile = rootProject.file("app/keystores/lastfm.properties")
val noLastFm = providers.gradleProperty("noLastFm").isPresent
val lastFmHex = Regex("[0-9a-f]{32}")

val checkLastFmKey = tasks.register("checkLastFmKey") {
    val file = lastFmFile
    val skip = noLastFm
    val hex = lastFmHex
    doLast {
        if (skip) return@doLast
        check(file.exists()) { "app/keystores/lastfm.properties missing: add lastfm.key and lastfm.secret or pass -PnoLastFm" }
        val p = Properties().apply { file.inputStream().use { load(it) } }
        for (name in listOf("lastfm.key", "lastfm.secret")) {
            check(hex.matches(p.getProperty(name)?.trim().orEmpty())) { "$name in app/keystores/lastfm.properties is not 32 lowercase hex" }
        }
    }
}

tasks.matching { t -> t.name == "pre${flavor.replaceFirstChar { it.uppercase() }}ReleaseBuild" }.configureEach { dependsOn(checkLastFmKey) }

val checkNoKeyLeak = tasks.register("checkNoKeyLeak") {
    val root = rootProject.projectDir
    val keys = mapOf(keystoreFile to listOf("storePassword", "keyPassword"), lastFmFile to listOf("lastfm.key", "lastfm.secret"))
    doLast {
        val present = keys.filterKeys { it.exists() }
        if (present.isEmpty()) {
            logger.lifecycle("no key file, scan skipped")
            return@doLast
        }
        val values = present.flatMap { (file, names) ->
            val p = Properties().apply { file.inputStream().use { load(it) } }
            names.mapNotNull { p.getProperty(it)?.trim()?.takeIf { v -> v.isNotEmpty() } }
        }
        val needles = values.flatMap { listOf(it, URLEncoder.encode(it, "UTF-8"), it.uppercase(), it.lowercase()) }.distinct()
        fun scanned(rel: List<String>): Boolean {
            if (rel.isEmpty()) return true
            if (rel.any { it in setOf(".git", ".gradle", ".kotlin", ".cxx") }) return false
            if (rel.take(2) == listOf("app", "keystores")) return false
            val b = rel.indexOf("build")
            return b < 0 || b == rel.lastIndex || rel[b + 1] == "reports"
        }
        val hits = root.walkTopDown()
            .onEnter { scanned(it.relativeTo(root).invariantSeparatorsPath.split('/').filter { s -> s.isNotEmpty() }) }
            .filter { it.isFile }
            .filter { f ->
                val rel = f.relativeTo(root).invariantSeparatorsPath.split('/')
                val b = rel.indexOf("build")
                b < 0 || b < rel.lastIndex - 1
            }
            .filter { f ->
                val text = String(f.readBytes(), Charsets.ISO_8859_1)
                needles.any { text.contains(it) }
            }
            .map { it.relativeTo(root).invariantSeparatorsPath }
            .toList()
        check(hits.isEmpty()) { "key value found in: ${hits.joinToString(", ")}" }
        logger.lifecycle("no key leak in ${root.name}")
    }
}

tasks.named("check") { dependsOn(checkNoGms, checkNoScrape, checkNoFakeRelease, checkHomeAlias, checkKeyguard, checkNoHomeFlip, checkNoUsbAskFlip, checkNoSensitive, checkNoReadRelease, checkNoDrive, checkNoKeyLeak) }
