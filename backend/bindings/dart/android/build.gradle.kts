plugins {
    id("com.android.library")
}

group = "app.sotto"

android {
    namespace = "app.sotto"
    compileSdk = 36
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    defaultConfig {
        minSdk = 24
        consumerProguardFiles("keep.txt")
    }
}
