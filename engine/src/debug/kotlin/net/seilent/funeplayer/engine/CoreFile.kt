package net.seilent.funeplayer.engine

import java.io.File

object CoreFile {
    private const val NAME = "native-core"
    const val FAKE = "fake"
    const val JNI = "jni"
    const val DOWN = "down"

    fun fake(dir: File): Boolean = core(dir).let { it == FAKE || it == DOWN }

    fun down(dir: File): Boolean = core(dir) == DOWN

    fun write(dir: File, core: String) = File(dir, NAME).writeText(core)

    private fun core(dir: File): String? = File(dir, NAME).takeIf { it.isFile }?.readText()?.trim()
}
