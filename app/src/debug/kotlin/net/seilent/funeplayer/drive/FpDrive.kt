package net.seilent.funeplayer.drive

import android.content.Context
import android.view.KeyEvent
import android.view.View
import androidx.lifecycle.Lifecycle
import net.seilent.funekit.drive.Drive
import net.seilent.funekit.drive.DriveHost
import net.seilent.funekit.drive.DriveNode
import net.seilent.funekit.drive.DriveSheet
import net.seilent.funekit.drive.DriveWindow
import net.seilent.funekit.drive.HostKey
import net.seilent.funekit.drive.screenId
import net.seilent.funekit.kit.Menu
import net.seilent.funekit.kit.stack.InputOrder
import net.seilent.funekit.kit.stack.PageStack
import net.seilent.funekit.kit.stack.padKeyOf
import net.seilent.funekit.kit.touch.Arbiter
import net.seilent.funekit.screens.host.HomeState
import net.seilent.funekit.screens.host.IdleClock
import net.seilent.funekit.screens.host.MusicHost
import net.seilent.funekit.screens.saver.SaverMode
import net.seilent.funeplayer.BuildConfig
import net.seilent.funeplayer.MainActivity
import net.seilent.funeplayer.launcher.Prefs
import net.seilent.funeplayer.launcher.ui.LauncherParts
import net.seilent.funeplayer.launcher.ui.Screen
import net.seilent.funeplayer.ui.settings.AppOffers
import net.seilent.funeplayer.ui.settings.Look

private const val HOME = "home"
private const val DRAWER = "drawer"
private const val ON = "on"
private const val OFF = "off"
private const val NONE = "none"
private const val KEYLOG = "keylog/"
private const val KEYS_KEPT = 64

private var generations = 0L
private var keySeq = 0L

internal fun fpDrive(activity: MainActivity, parts: LauncherParts): () -> Unit {
    generations++
    val host = FpHost(activity.applicationContext, parts, generations)
    val off = Drive.attach(host, FpWindow(activity, parts.view))
    return {
        off()
        host.detach()
    }
}

private class FpWindow(private val activity: MainActivity, override val root: View) : DriveWindow {
    override val resumed: Boolean get() = activity.lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)
}

private class FpHost(private val context: Context, private val parts: LauncherParts, override val generation: Long) : DriveHost {
    override val arbiter: Arbiter get() = parts.arbiter
    override val stack: PageStack<*> get() = parts.stack
    override val gate: InputOrder get() = parts.gate
    override val music: MusicHost<*> get() = parts.music
    override val home: HomeState get() = parts.home
    override val menu: Menu get() = parts.menu
    override val idle: IdleClock? get() = parts.idle
    private val logged = ArrayDeque<DriveNode>()
    private val seen: (KeyEvent, Boolean) -> Unit = { e, took ->
        val seq = ++keySeq
        if (logged.size == KEYS_KEPT) logged.removeFirst()
        logged.addLast(DriveNode(KEYLOG + seq, KeyEvent.keyCodeToString(e.keyCode), null, keyState(e, took, seq), null))
    }

    init {
        parts.padKeys?.seen = seen
    }

    override fun screen(top: Any?): String? = when (top) {
        null -> HOME
        Screen.Drawer -> DRAWER
        is Screen.Paged -> screenId(top.page)
        else -> null
    }

    override fun own(): List<DriveNode> = logged.toList()

    override fun sheet(): DriveSheet? = null

    override fun toast(): List<String> = emptyList()

    override fun settings(): Map<String, String> {
        val look = Look.of(Prefs.of(context).values.value, if (BuildConfig.SAVER_ON) SaverMode.On else SaverMode.Off).offered(AppOffers.offered)
        val made = parts.made()
        val artists = parts.artists()
        val photo = parts.photo()
        return buildMap {
            put("accentHue", look.accentHue.toString())
            put("accentOff", onOff(look.accentOff))
            put("clock", look.clock.word)
            put("percent", onOff(look.percent))
            put("volume", onOff(look.volume))
            put("quickplay", onOff(look.quickplay))
            put("lock", onOff(look.lock))
            put("saver", Look.word(look.saver))
            put("saverLyrics", onOff(look.saverLyrics))
            put("saverBlur", onOff(look.saverBlur))
            put("keepCharge", Look.word(look.keepCharge))
            put("keepPlaying", onOff(look.keepPlaying))
            put("navBar", onOff(look.navBar))
            put("gestures", onOff(look.gestures))
            put("black", onOff(look.black))
            put("lyricsStyle", Look.word(look.lyricsStyle))
            put("noSynced", Look.word(look.noSynced))
            put("npWhenIdle", onOff(look.npWhenIdle))
            if (made != null) put("madeUp", made)
            if (artists != null) put("artists", if (artists) "album" else "track")
            if (photo != null) put("artistPhoto", onOff(photo))
        }
    }

    override fun keys(): Set<HostKey> = if (parts.padFocus()) HostKey.pad else emptySet()

    override fun hostFocus(): String? = parts.drawerFocus()

    fun detach() {
        parts.padKeys?.takeIf { it.seen === seen }?.seen = null
    }
}

private fun keyState(e: KeyEvent, took: Boolean, seq: Long): Map<String, String> = mapOf(
    "seq" to seq.toString(),
    "code" to e.keyCode.toString(),
    "action" to e.action.toString(),
    "repeat" to e.repeatCount.toString(),
    "source" to e.source.toString(),
    "device" to e.deviceId.toString(),
    "time" to e.eventTime.toString(),
    "flags" to e.flags.toString(),
    "taken" to took.toString(),
    "key" to (padKeyOf(e.keyCode)?.name ?: NONE),
)

private fun onOff(b: Boolean): String = if (b) ON else OFF
