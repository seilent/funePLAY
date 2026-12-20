import net.seilent.funeplayer.logic.GenResTask

plugins {
    alias(libs.plugins.android.library)
    alias(libs.plugins.kotlin.compose)
    id("funeplayer.gen")
    id("funekit.syntax")
}

android {
    namespace = "net.seilent.funeplayer.ui"
    compileSdk = 36

    defaultConfig {
        minSdk = 24
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    buildFeatures {
        compose = true
    }
}

androidComponents {
    onVariants { v ->
        v.sources.res!!.addGeneratedSourceDirectory(tasks.named<GenResTask>("genRes"), GenResTask::out)
    }
}

funekitSyntax {
    val repoDir = rootProject.layout.projectDirectory
    repo.set(repoDir)
    roots.set(listOf("ui/src/main/kotlin", "app/src/main/kotlin/net/seilent/funeplayer/launcher/ui", "app/src/main/kotlin/net/seilent/funeplayer/widget"))
    optional.set(listOf("app/src/main/kotlin/net/seilent/funeplayer/SaverDream.kt"))
    literals.set(layout.projectDirectory.file("literals.txt"))
    fallbacks.set(layout.projectDirectory.file("fallbacks.txt"))
    cites.set(layout.projectDirectory.file("CITES"))
    source.set(repoDir.dir("kit/tokens/funeos"))
}

dependencies {
    api("net.seilent.funekit:screens")
    api("net.seilent.funekit:kit")
    implementation("net.seilent.funekit:core")
    implementation(platform(libs.compose.bom))
    implementation(libs.compose.ui)
    implementation(libs.compose.foundation)
    implementation(libs.activity.compose)
    implementation(libs.androidx.core)
    add("funePsi", libs.kotlin.compiler.embeddable)
}
