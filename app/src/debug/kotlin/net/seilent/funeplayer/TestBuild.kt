package net.seilent.funeplayer

import android.app.ActivityManager
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Process
import android.util.Log
import net.seilent.funeplayer.drive.fpDrive
import net.seilent.funeplayer.engine.CoreFile
import net.seilent.funekit.artist.Http
import net.seilent.funekit.artist.HttpRun
import net.seilent.funekit.artist.Response
import net.seilent.funekit.artist.UrlHttp
import net.seilent.funekit.fake.FakeSet
import net.seilent.funekit.fake.SetFile
import net.seilent.funekit.fake.read
import net.seilent.funekit.fake.write
import net.seilent.funeplayer.launcher.ui.LauncherSeam
import net.seilent.funeplayer.ui.settings.MADE_DOWN
import net.seilent.funeplayer.ui.settings.MADE_HUGE
import net.seilent.funeplayer.ui.settings.MADE_MAIN
import net.seilent.funeplayer.ui.settings.MADE_OFF
import java.io.IOException

private const val PLAYER = ":player"
private const val CORE_EXTRA = "core"
private const val UPDATE_PREFS = "updlocal"
private const val UPDATE_BASE = "base"

val coreExtra: (Context, Intent) -> Unit = { context, intent ->
    val core = intent.getStringExtra(CORE_EXTRA)
    intent.removeExtra(CORE_EXTRA)
    if (core == CoreFile.FAKE || core == CoreFile.JNI) useCore(context, core)
}

internal fun launcherSeam(activity: MainActivity): LauncherSeam = LauncherSeam(LauncherSeam.Root.read, parts = { fpDrive(activity, it) })

fun madeUp(context: Context): String? = when {
    !CoreFile.fake(context.filesDir) -> MADE_OFF
    CoreFile.down(context.filesDir) -> MADE_DOWN
    SetFile.read(context.filesDir) == FakeSet.Huge -> MADE_HUGE
    else -> MADE_MAIN
}

fun useMadeUp(context: Context, choice: String) {
    when (choice) {
        MADE_OFF -> CoreFile.write(context.filesDir, CoreFile.JNI)
        MADE_MAIN, MADE_HUGE -> {
            SetFile.write(context.filesDir, if (choice == MADE_HUGE) FakeSet.Huge else FakeSet.Main)
            CoreFile.write(context.filesDir, CoreFile.FAKE)
        }
        MADE_DOWN -> {
            SetFile.write(context.filesDir, FakeSet.Empty)
            CoreFile.write(context.filesDir, CoreFile.DOWN)
        }
        else -> return
    }
    killPlayer(context)
}

private fun useCore(context: Context, core: String) {
    CoreFile.write(context.filesDir, core)
    killPlayer(context)
}

private fun killPlayer(context: Context) {
    PlayerLink.of(context).switching()
    val pid = context.getSystemService(ActivityManager::class.java).runningAppProcesses?.firstOrNull { it.processName == context.packageName + PLAYER }?.pid ?: return
    Process.killProcess(pid)
}

fun updateHttp(context: Context): Http? {
    val b = context.getSharedPreferences(UPDATE_PREFS, Context.MODE_PRIVATE).getString(UPDATE_BASE, null)?.trim()?.removeSuffix("/")?.takeIf { it.isNotEmpty() } ?: return null
    Log.w(AppUpdate.TAG, "update list $b")
    return UpdateLocal(b)
}

private class UpdateLocal(private val base: String) : Http {
    private val http = UrlHttp(timeoutMs = 30_000)
    private val loopback = Regex("http://(127\\.0\\.0\\.1|localhost):[0-9]{1,5}(/[A-Za-z0-9._-]+)*").matches(base)

    private fun local(url: String): String {
        if (!loopback) throw IOException("local list: $base refused")
        return "$base/${Uri.parse(url).lastPathSegment.orEmpty()}"
    }

    override fun get(url: String, headers: Map<String, String>, run: HttpRun?): Response = http.get(local(url), headers, run)

    override fun download(url: String, headers: Map<String, String>, run: HttpRun?, sink: (Int, ByteArray, Int) -> Boolean): Response = http.download(local(url), headers, run, sink)
}
