plugins {
    alias(libs.plugins.android.library)
}

android {
    namespace = "net.seilent.funeplayer.client"
    compileSdk = 36

    defaultConfig {
        minSdk = 24
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

dependencies {
    api("net.seilent.funekit:api")
    implementation(project(":wire"))
}
