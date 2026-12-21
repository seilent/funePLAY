package net.seilent.funeplayer.launcher.ui

import android.Manifest
import android.app.ActivityOptions
import android.content.ActivityNotFoundException
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.graphics.Rect
import android.media.AudioManager
import android.os.BatteryManager
import android.os.Build
import android.os.SystemClock
import android.util.Log
import android.view.View
import androidx.activity.ComponentActivity
import androidx.activity.compose.LocalActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.ime
import androidx.compose.foundation.layout.navigationBarsIgnoringVisibility
import androidx.compose.foundation.layout.systemBarsIgnoringVisibility
import androidx.compose.foundation.layout.systemGestures
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.NonRestartableComposable
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.snapshotFlow
import androidx.compose.runtime.withFrameMillis
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalFontFamilyResolver
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.IntRect
import androidx.core.content.ContextCompat
import androidx.core.graphics.Insets
import androidx.core.view.WindowInsetsCompat
import androidx.lifecycle.ViewModel
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import net.seilent.funekit.screens.saver.KeepOn
import net.seilent.funekit.screens.saver.SaverGate
import net.seilent.funekit.screens.saver.SaverMode
import net.seilent.funekit.screens.saver.rememberScreenOffAfter
import net.seilent.funeplayer.Bars
import net.seilent.funeplayer.BuildConfig
import net.seilent.funeplayer.FuneApp
import java.util.Calendar
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.filterNotNull
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import net.seilent.funekit.Dpi
import net.seilent.funekit.Nav
import net.seilent.funekit.Platform
import net.seilent.funekit.Roles
import net.seilent.funekit.Scale
import net.seilent.funekit.Surface
import net.seilent.funekit.Window
import net.seilent.funekit.gen.Tok
import net.seilent.funekit.kept
import net.seilent.funekit.kit.Accent
import net.seilent.funekit.kit.Chrome
import net.seilent.funekit.kit.Edges
import net.seilent.funekit.kit.Ink
import net.seilent.funekit.kit.Menu
import net.seilent.funekit.kit.MenuForm
import net.seilent.funekit.kit.Play
import net.seilent.funekit.kit.RowInk
import net.seilent.funekit.kit.Rows
import net.seilent.funekit.kit.Scheme
import net.seilent.funekit.kit.StatusState
import net.seilent.funekit.kit.Toast
import net.seilent.funekit.kit.groundBands
import net.seilent.funekit.kit.home.HomeInk
import net.seilent.funekit.kit.hostGround
import net.seilent.funekit.kit.motion.MoveForms
import net.seilent.funekit.kit.motion.MoveKind
import net.seilent.funekit.kit.motion.OverKind
import net.seilent.funekit.kit.motion.Overlay
import net.seilent.funekit.kit.motion.PageMove
import net.seilent.funekit.kit.overlay.VolumeHud
import net.seilent.funekit.kit.pen64
import net.seilent.funekit.kit.proj.matrix
import net.seilent.funekit.kit.pxSize
import net.seilent.funekit.kit.quickplay.QuickplayState
import net.seilent.funekit.kit.rememberChrome
import net.seilent.funekit.kit.rememberCovers
import net.seilent.funekit.kit.roleStyle
import net.seilent.funekit.kit.stack.InputGate
import net.seilent.funekit.kit.stack.MovePaint
import net.seilent.funekit.kit.stack.PadPress
import net.seilent.funekit.kit.stack.PageKind
import net.seilent.funekit.kit.stack.PageStack
import net.seilent.funekit.kit.stack.Phase
import net.seilent.funekit.kit.stack.PlayOpen
import net.seilent.funekit.kit.stack.Turn
import net.seilent.funekit.kit.stack.press
import net.seilent.funekit.kit.stack.watchHeld
import net.seilent.funekit.kit.textWidth
import net.seilent.funekit.kit.touch.Arbiter
import net.seilent.funekit.kit.touch.Gesture
import net.seilent.funekit.kit.touch.Kind
import net.seilent.funekit.kit.touch.ListTouch
import net.seilent.funekit.kit.touch.Swipe
import net.seilent.funekit.kit.touch.Swipes
import net.seilent.funekit.kit.touch.arbiter
import net.seilent.funekit.kit.touch.rememberListTouch
import net.seilent.funekit.kit.touch.rememberPlatformFling
import net.seilent.funekit.navMode
import net.seilent.funekit.scale
import net.seilent.funeplayer.R
import net.seilent.funekit.api.Busy
import net.seilent.funekit.api.Disconnected
import net.seilent.funekit.api.FailFast
import net.seilent.funekit.api.Refused
import net.seilent.funekit.artist.PickLink
import net.seilent.funekit.api.Listing
import net.seilent.funekit.api.engine.EqView
import net.seilent.funekit.api.engine.Root
import net.seilent.funekit.api.engine.Sound
import net.seilent.funeplayer.client.Artists
import net.seilent.funeplayer.client.Deletes
import net.seilent.funeplayer.client.LyricFetch
import net.seilent.funeplayer.client.Photos
import net.seilent.funeplayer.client.Scans
import net.seilent.funeplayer.engine.BluetoothGranted
import net.seilent.funeplayer.launcher.AppActs
import net.seilent.funeplayer.launcher.AppEntry
import net.seilent.funeplayer.launcher.AppHome
import net.seilent.funeplayer.launcher.appHomes
import net.seilent.funeplayer.launcher.AppRow
import net.seilent.funeplayer.launcher.Apps
import net.seilent.funeplayer.launcher.AudioVolume
import net.seilent.funeplayer.launcher.Prefs
import net.seilent.funeplayer.madeUp
import net.seilent.funeplayer.settings.GalleryRead
import net.seilent.funeplayer.settings.PlayerRows
import net.seilent.funeplayer.settings.SettingsActs
import net.seilent.funeplayer.settings.UsbAsker
import net.seilent.funeplayer.settings.eqFile
import net.seilent.funeplayer.settings.eqTypes
import net.seilent.funeplayer.settings.rememberSettingsActs
import net.seilent.funeplayer.settings.rememberSettingsInfo
import net.seilent.funeplayer.settings.rememberUsbAsks
import net.seilent.funeplayer.settings.writeEq
import kotlinx.coroutines.flow.StateFlow
import net.seilent.funekit.screens.eq.EqId
import net.seilent.funekit.screens.eq.EqModel
import net.seilent.funekit.screens.eq.EqPage
import net.seilent.funekit.screens.eq.EqRowsPane
import net.seilent.funekit.screens.eq.EqScreen
import net.seilent.funekit.screens.host.Bleed
import net.seilent.funekit.screens.host.HomeLayer
import net.seilent.funekit.screens.host.HomeState
import net.seilent.funekit.screens.host.HostBox
import net.seilent.funekit.screens.host.IdleClock
import net.seilent.funekit.screens.host.LocalBleed
import net.seilent.funekit.screens.host.MenuHost
import net.seilent.funekit.screens.host.MusicApp
import net.seilent.funekit.screens.host.MusicEnv
import net.seilent.funekit.screens.host.MusicHost
import net.seilent.funekit.screens.host.MusicModels
import net.seilent.funekit.screens.host.PhoneSession
import net.seilent.funekit.screens.host.QpSource
import net.seilent.funekit.screens.host.Shown
import net.seilent.funekit.screens.host.VolumeLevel
import net.seilent.funekit.screens.host.canvas
import net.seilent.funekit.screens.host.npHasTrack
import net.seilent.funekit.screens.host.playOf
import net.seilent.funekit.screens.host.rememberHomeState
import net.seilent.funekit.screens.host.rememberMusicHost
import net.seilent.funekit.screens.music.MusicPage
import net.seilent.funekit.screens.music.MusicSource
import net.seilent.funekit.screens.music.PageId
import net.seilent.funekit.screens.music.PageModels
import net.seilent.funekit.screens.music.hub.HubGrid
import net.seilent.funeplayer.ui.eq.BLUETOOTH
import net.seilent.funeplayer.ui.eq.CORRECTION_HEADER
import net.seilent.funeplayer.ui.eq.EQ_HEADER
import net.seilent.funeplayer.ui.eq.EngineEq
import net.seilent.funeplayer.ui.eq.EqOutput
import net.seilent.funeplayer.ui.eq.HEADPHONES
import net.seilent.funeplayer.ui.music.VolumeSource
import net.seilent.funekit.screens.music.nowplaying.LyricsStyle
import net.seilent.funekit.screens.music.nowplaying.NoSynced
import net.seilent.funekit.screens.music.nowplaying.NpPicture
import net.seilent.funekit.screens.music.nowplaying.NpSplit
import net.seilent.funekit.screens.music.nowplaying.OffsetEdit
import net.seilent.funekit.screens.music.overlay.SheetDelete
import net.seilent.funekit.screens.music.overlay.SheetTarget
import net.seilent.funekit.screens.music.pivotBy
import net.seilent.funekit.screens.music.pivotPan
import net.seilent.funekit.screens.music.pivotSwitch
import net.seilent.funeplayer.ui.pageModel
import net.seilent.funekit.screens.host.MusicEntry
import net.seilent.funekit.screens.host.NpKeyVerb
import net.seilent.funekit.screens.host.isNp
import net.seilent.funekit.screens.host.musicPopKind
import net.seilent.funekit.screens.host.npOpenForm
import net.seilent.funekit.screens.host.pageModels
import net.seilent.funekit.screens.settings.ArtBrowseId
import net.seilent.funekit.screens.settings.ArtBrowseScreen
import net.seilent.funekit.screens.settings.ArtPickId
import net.seilent.funekit.screens.settings.ArtPickScreen
import net.seilent.funekit.screens.settings.HeaderLook
import net.seilent.funekit.screens.settings.PickView
import net.seilent.funekit.screens.settings.RescanId
import net.seilent.funekit.screens.settings.RescanScreen
import net.seilent.funekit.screens.settings.SETTINGS
import net.seilent.funekit.screens.settings.SettingsId
import net.seilent.funekit.screens.settings.SettingsModel
import net.seilent.funekit.screens.settings.SettingsPage
import net.seilent.funekit.screens.settings.SettingsScreen
import net.seilent.funeplayer.ui.settings.ActSheet
import net.seilent.funeplayer.ui.settings.AppOffers
import net.seilent.funeplayer.ui.settings.ArtTarget
import net.seilent.funeplayer.ui.settings.Clock
import net.seilent.funeplayer.ui.settings.Look
import net.seilent.funeplayer.ui.settings.SettingKey
import net.seilent.funeplayer.ui.settings.SettingsAct
import net.seilent.funeplayer.ui.settings.SettingsApp
import net.seilent.funeplayer.ui.settings.SettingsHome
import net.seilent.funeplayer.ui.settings.SYSTEM
import net.seilent.funeplayer.ui.settings.settingRows
import net.seilent.funeplayer.useMadeUp
import net.seilent.funeplayer.windowCarry
import net.seilent.funeplayer.wire.PickWindow

private const val PERCENT = 100
private const val TEN = 10
private const val HOUR_SHIFT = 11
private const val HOURS_12 = 12
private const val TAG = "fp-player"
private const val EQ_TYPE = "text/plain"
private const val EXPORTED = "exported"
private const val CARD_GONE = "card not available"
private const val PARAMETRIC = " ParametricEQ.txt"
private const val BT_ASK = "bt_ask"
private const val BT_ASKED = "asked"
private const val VOLUME_CHANGED = "android.media.VOLUME_CHANGED_ACTION"
private const val STREAM_DEVICES_CHANGED = "android.media.STREAM_DEVICES_CHANGED_ACTION"
private const val STREAM_TYPE = "android.media.EXTRA_VOLUME_STREAM_TYPE"
private const val ICON_PX = 432
private val ICON_TYPES = arrayOf("image/*")

private val noSound = MutableStateFlow<Sound?>(null)

sealed interface Screen {
    data object Drawer : Screen

    sealed interface Paged : Screen {
        val entry: Long
        val page: PageId
    }

    data class Music(val music: MusicEntry) : Paged {
        override val entry: Long get() = music.entry
        override val page: MusicPage get() = music.page
    }

    data class Settings(override val entry: Long, override val page: SettingsId = SettingsId(SETTINGS), val pivot: String? = null) : Paged

    data class Eq(override val entry: Long, override val page: EqId = EqId(EQ_HEADER), val pivot: String? = null) : Paged

    data class Rescan(override val entry: Long, val ticket: Long, val link: Long, override val page: RescanId = RescanId()) : Paged

    data class ArtBrowse(override val entry: Long, val target: ArtTarget, override val page: ArtBrowseId = ArtBrowseId(target.name)) : Paged

    data class ArtPick(override val entry: Long, val target: ArtTarget, val offer: Long, val views: List<PickView>, val browse: Boolean) : Paged {
        override val page: PageId get() = ArtPickId
    }
}

data class Layers(
    val pages: Map<Screen, Shown>,
    val painter: Boolean,
    val grid: Boolean,
    val menu: Boolean = false,
    val volume: Boolean = false,
)

fun layersShown(phase: Phase, top: Screen?, turn: Turn<Screen>?, grid: Boolean, jumpSettled: Boolean, over: OverKind? = null): Layers {
    val rest = phase == Phase.Rest
    val modal = over == OverKind.Sheet || over == OverKind.Dlg || over == OverKind.Keyboard
    val pages = listOfNotNull(top, turn?.from, turn?.to).distinct().associateWith { p ->
        val visible = rest && p == top && !jumpSettled
        Shown(visible, !visible || modal)
    }
    return Layers(
        pages = pages,
        painter = !rest && turn != null,
        grid = grid,
        menu = modal,
        volume = over == OverKind.Volume,
    )
}

fun popKindOf(t: Turn<Screen>, fromItem: Boolean, keys: List<HomeKey>, models: PageModels): MoveKind {
    return musicPopKind(t, { (it as? Screen.Music)?.music }, models) { w -> keys.any { it.word == w } } ?: if (fromItem) MoveKind.T4h else MoveKind.T4n
}

internal fun thumbsAtTurn(
    t: Turn<Screen>,
    drawer: Drawer?,
    rows: Int,
    drawerPx: Int,
    poke: () -> Unit,
) {
    for (sc in listOfNotNull(t.from, t.to).distinct()) {
        when (sc) {
            Screen.Drawer -> drawer?.let {
                it.fade.track(it.thumbAt(rows, drawerPx) != null, false, t.at)
                poke()
            }
            is Screen.Music, is Screen.Settings, is Screen.Eq, is Screen.Rescan, is Screen.ArtBrowse, is Screen.ArtPick -> Unit
        }
    }
}

internal fun thumbAtSwap(
    top: Screen,
    at: Long,
    drawer: Drawer?,
    poke: () -> Unit,
) {
    when (top) {
        Screen.Drawer -> drawer?.let {
            it.fade.show(at)
            poke()
        }
        is Screen.Music, is Screen.Settings, is Screen.Eq, is Screen.Rescan, is Screen.ArtBrowse, is Screen.ArtPick -> Unit
    }
}

class LauncherModels : ViewModel() {
    val music = MusicModels()
    val pages = pageModels { entry, page -> pageModel(entry, page, music.hub) }
    var npHandled = 0L
    var otherHandled = 0L
    var updateHandled = 0L

    override fun onCleared() = pages.retain(emptySet())
}

fun clockText(ms: Long, clock: Clock): String {
    val c = Calendar.getInstance().apply { timeInMillis = ms }
    if (clock == Clock.Off || c.get(Calendar.YEAR) < Tok.settings_clockYearMin) return ""
    val h = c.get(Calendar.HOUR_OF_DAY).let { if (clock == Clock.H12) (it + HOUR_SHIFT) % HOURS_12 + 1 else it }
    val m = c.get(Calendar.MINUTE)
    return "$h:${if (m < TEN) "0" else ""}$m"
}

internal fun plugged(i: Intent?): Int = i?.getIntExtra(BatteryManager.EXTRA_PLUGGED, 0) ?: 0

internal fun saverGate(look: Look, plugged: Int, offAfterMs: Long): SaverGate =
    SaverGate(look.saver, plugged, offAfterMs, KeepOn(look.keepCharge, look.keepPlaying), look.saverBlur, look.saverLyrics)

private fun level(i: Intent?): Int {
    val l = i?.getIntExtra(BatteryManager.EXTRA_LEVEL, -1) ?: -1
    val s = i?.getIntExtra(BatteryManager.EXTRA_SCALE, -1) ?: -1
    return if (l < 0 || s <= 0) -1 else l * PERCENT / s
}

@Composable
fun rememberStatus(play: Play, look: Look, plate: Boolean, volume: VolumeLevel, sound: StateFlow<Sound?>, onPlug: (Int) -> Unit = {}): StatusState {
    val context = LocalContext.current
    var tick by remember { mutableIntStateOf(0) }
    var battery by remember { mutableIntStateOf(-1) }
    val plug by rememberUpdatedState(onPlug)
    DisposableEffect(context) {
        val r = object : BroadcastReceiver() {
            override fun onReceive(c: Context, i: Intent) {
                if (i.action == Intent.ACTION_BATTERY_CHANGED) {
                    battery = level(i)
                    plug(plugged(i))
                } else {
                    tick++
                }
            }
        }
        val f = IntentFilter().apply {
            addAction(Intent.ACTION_BATTERY_CHANGED)
            addAction(Intent.ACTION_TIME_TICK)
            addAction(Intent.ACTION_TIME_CHANGED)
            addAction(Intent.ACTION_TIMEZONE_CHANGED)
        }
        val sticky = ContextCompat.registerReceiver(context, r, f, ContextCompat.RECEIVER_NOT_EXPORTED)
        battery = level(sticky)
        plug(plugged(sticky))
        onDispose { context.unregisterReceiver(r) }
    }
    val reading = look.volume && !plate
    val vol = if (reading) {
        var pct by remember(volume) { mutableIntStateOf(volume.percent()) }
        DisposableEffect(context, volume) {
            val r = object : BroadcastReceiver() {
                override fun onReceive(c: Context, i: Intent) {
                    if (i.getIntExtra(STREAM_TYPE, -1) == AudioManager.STREAM_MUSIC) pct = volume.percent()
                }
            }
            val f = IntentFilter().apply {
                addAction(VOLUME_CHANGED)
                addAction(STREAM_DEVICES_CHANGED)
            }
            ContextCompat.registerReceiver(context, r, f, ContextCompat.RECEIVER_NOT_EXPORTED)
            onDispose { context.unregisterReceiver(r) }
        }
        LaunchedEffect(volume, sound) { sound.collect { pct = volume.percent() } }
        pct
    } else {
        -1
    }
    val clock = remember(tick, look.clock) { clockText(System.currentTimeMillis(), look.clock) }
    return remember(clock, battery, look.percent, play, vol) { StatusState(clock, battery, look.percent, play, false, -1, vol) }
}

fun pageScaleKey(w: Window, nav: Nav, widthDp: Int, heightDp: Int, dpi: Dpi): List<Any> = listOf(
    w.widthPx, w.heightPx, w.statusBars.top, w.navigationBars.left, w.navigationBars.right, w.navigationBars.bottom,
    w.cutout.left, w.cutout.right, w.cutout.top, w.systemGestures.left, w.systemGestures.right, nav,
    widthDp, heightDp,
    dpi.x, dpi.y, dpi.stable, dpi.modeW, dpi.modeH, dpi.modeSizes, dpi.logicalW, dpi.logicalH,
)

@OptIn(ExperimentalLayoutApi::class)
@Composable
@NonRestartableComposable
fun watchInsets(density: Density) {
    val dir = LocalLayoutDirection.current
    WindowInsets.systemBarsIgnoringVisibility.getBottom(density)
    val nav = WindowInsets.navigationBarsIgnoringVisibility
    nav.getLeft(density, dir)
    nav.getRight(density, dir)
    nav.getBottom(density)
    val gestures = WindowInsets.systemGestures
    gestures.getLeft(density, dir)
    gestures.getRight(density, dir)
}

fun rowOn(row: Boolean, raw: Nav): Boolean = row || raw != Nav.Buttons

fun navHidden(row: Boolean, inMultiWindow: Boolean): Boolean = !row && !inMultiWindow

fun laidNav(raw: Nav, hidden: Boolean): Nav = if (hidden && raw == Nav.Buttons) Nav.None else raw

class LaidScales(val home: Scale, val page: Scale, val np: Scale, val raw: Nav, val laid: Nav)

class LaidBars(val raw: Nav, val row: Boolean, val hidden: Boolean, val nav: Nav, val bottomBar: Boolean)

fun laidBars(insets: WindowInsetsCompat, rowLaid: Boolean, inMultiWindow: Boolean): LaidBars {
    val w = Platform.window(0, 0, Build.VERSION.SDK_INT, insets)
    val raw = navMode(w)
    val row = rowOn(rowLaid, raw)
    val hidden = navHidden(row, inMultiWindow)
    return LaidBars(raw, row, hidden, laidNav(raw, hidden), w.navigationBars.bottom > 0)
}

fun laidInsets(read: () -> WindowInsetsCompat?, hidden: Boolean): () -> Bleed = {
    read()?.let {
        val cutout = it.getInsets(WindowInsetsCompat.Type.displayCutout())
        val caption = it.getInsetsIgnoringVisibility(WindowInsetsCompat.Type.captionBar())
        val kept = Insets.max(cutout, caption)
        val e = if (hidden) kept else Insets.max(kept, it.getInsetsIgnoringVisibility(WindowInsetsCompat.Type.navigationBars()))
        Bleed(e.left, e.top, e.right, e.bottom)
    } ?: Bleed()
}

internal class LauncherParts(
    val arbiter: Arbiter,
    val stack: PageStack<Screen>,
    val gate: InputGate,
    val music: MusicHost<Screen>,
    val home: HomeState,
    val menu: Menu,
    val idle: IdleClock?,
    val view: View,
    val artists: () -> Boolean?,
    val photo: () -> Boolean?,
    val padFocus: () -> Boolean,
    val drawerFocus: () -> String?,
    val padKeys: PadKeys?,
    val made: () -> String?,
)

internal class LauncherSeam(
    val read: (View) -> WindowInsetsCompat?,
    val built: (LaidScales) -> Unit = {},
    val stack: (PageStack<Screen>) -> Unit = {},
    val menu: (Menu) -> Unit = {},
    val parts: (LauncherParts) -> () -> Unit = { {} },
) {
    companion object {
        val Root = LauncherSeam({ Platform.hostInsets(it) })
    }
}

@Composable
internal fun Launcher(
    apps: Apps?,
    homes: Int,
    safe: Boolean,
    quickplay: (CoroutineScope) -> QpSource?,
    music: (suspend () -> MusicSource)? = null,
    photos: (suspend () -> Photos)? = null,
    deletes: (suspend () -> Deletes)? = null,
    scans: (suspend () -> Scans)? = null,
    lyricFetch: (suspend () -> LyricFetch)? = null,
    artists: (suspend () -> Artists)? = null,
    cover: Boolean = false,
    npAsk: Long = 0L,
    onNpTop: (Boolean) -> Unit = {},
    lyricsOther: Long = 0L,
    onOther: (Boolean) -> Unit = {},
    updateAsk: Long = 0L,
    started: Int = 0,
    gate: InputGate? = null,
    volumeKeys: VolumeKeys? = null,
    idle: IdleClock? = null,
    saverKeys: SaverKeys? = null,
    padKeys: PadKeys? = null,
    playKeys: PlayKeys? = null,
    inputDowns: InputDowns? = null,
    inMultiWindow: Boolean = false,
    onToast: (Toast) -> Unit = {},
    onBars: (Bars) -> Unit = {},
    seam: LauncherSeam = LauncherSeam.Root,
    onRetry: () -> Unit,
) {
    val activity = LocalActivity.current as ComponentActivity
    val view = LocalView.current
    var rowLaid by remember { mutableStateOf(Look.of(Prefs.of(activity).values.value).navBar) }
    val insets = seam.read(view)
    if (insets == null) {
        Box(Modifier.fillMaxSize().hostGround())
        return
    }
    val bars = laidBars(insets, rowLaid, inMultiWindow)
    val edges = remember(seam, view, bars.hidden) { laidInsets({ seam.read(view) }, bars.hidden) }
    val scene = remember(seam, view, cover, bars.hidden) { if (cover) edges else laidInsets({ seam.read(view) }, true) }
    HostBox(edges = edges, scene = scene) { fits, _, split ->
        val home = fits.home.scale
        val page = fits.page.scale
        val npScale = fits.np.scale
        val homeScales = remember(fits) {
            val w = fits.window
            listOf(home, scale(canvas(w.heightPx, w.widthPx, w.dpi), Nav.None, Surface.Home, wide = true))
        }
        SideEffect { seam.built(LaidScales(home, page, npScale, bars.raw, bars.nav)) }
        Box(Modifier.pxSize(page.widthPx, page.heightPx)) {
            LauncherPages(
                apps, quickplay, home, page, homes, safe, onRetry, music = music, photos = photos, deletes = deletes, scans = scans,
                lyricFetch = lyricFetch, artists = artists, npScale = npScale, box = fits.boxPage.scale,
                npSplit = split, cover = cover, npAsk = npAsk, onNpTop = onNpTop, lyricsOther = lyricsOther, onOther = onOther, updateAsk = updateAsk, started = started, gate = gate,
                volumeKeys = volumeKeys, idle = idle, saverKeys = saverKeys, padKeys = padKeys, playKeys = playKeys,
                inputDowns = inputDowns, raw = bars.raw, laid = bars.nav, rowLaid = bars.row, onLaid = { rowLaid = it },
                onToast = onToast, onBars = onBars,
                bottomBar = bars.bottomBar, onMenu = seam.menu, onStack = seam.stack, onParts = seam.parts, homeScales = homeScales,
            )
        }
    }
}

private fun launcherLog(line: String) {
    Log.w(TAG, line)
}

internal fun moveStart(t: Turn<Screen>, drawer: ListTouch?) {
    drawer?.land()
    when (t.from) {
        Screen.Drawer -> drawer?.cancel()
        null, is Screen.Settings, is Screen.Music, is Screen.Eq, is Screen.Rescan, is Screen.ArtBrowse, is Screen.ArtPick -> Unit
    }
}

internal fun jumpPage(stack: PageStack<Screen>, jump: Overlay): Float =
    if (stack.overlay === jump && !stack.jumpSettled) jump.jumpLook(stack.clock).page else 1f

internal fun isNp(s: Screen): Boolean = s is Screen.Music && isNp(s.music)

internal fun npDestination(stack: PageStack<Screen>, open: PlayOpen? = null): Boolean {
    if (stack.armed && open?.state == PlayOpen.State.Armed) return false
    val t = stack.turn
    val dest = if (stack.phase != Phase.Rest && t != null) t.to else stack.top
    return dest?.let(::isNp) == true
}

internal fun cardReturned(was: List<Root>, now: List<Root>): Boolean =
    now.any { r -> r.available && was.any { it.id == r.id && !it.available } }

internal fun cutShown(stack: PageStack<Screen>, o: Overlay?) {
    if (o != null && stack.overlay === o) stack.cutOverlay(o)
}

@Composable
fun WarmHome(homes: Int, stack: PageStack<Screen>, kind: (Turn<Screen>) -> MoveKind, leave: (() -> Unit) -> Unit, onHome: () -> Unit) {
    LaunchedEffect(homes) {
        if (homes > 0) {
            leave {
                onHome()
                stack.home(kind)
            }
        }
    }
}

internal class DrawerSet(
    val apps: Apps,
    val appRows: List<AppRow>,
    val state: DrawerState,
    val drawer: Drawer,
    val rows: List<DrawerRow>,
    val touch: ListTouch,
    val hidden: List<AppEntry>,
    val home: List<AppHome>,
)

@Composable
private fun rememberDrawer(apps: Apps, page: Scale): DrawerSet {
    val context = LocalContext.current
    val all by apps.list.collectAsStateWithLifecycle()
    val appRows = remember(all) { all.rows.filter { it.app.pkg != context.packageName } }
    val chrome = rememberChrome(page, DRAWER, emptyList())
    val state = remember { DrawerState() }
    val drawer = remember(page, chrome) { Drawer(page, chrome, state) }
    val rows = remember(all) { drawerRows(appRows, all.top.filter { it.app.pkg != context.packageName }) }
    val hidden = remember(all) { all.hidden.filter { it.pkg != context.packageName } }
    val home = remember(all) { all.home.filter { it.app.pkg != context.packageName } }
    val touch = rememberListTouch(Kind.List, page, rows = drawer.geo.spec, fling = rememberPlatformFling())
    val counted = remember { arrayOfNulls<List<DrawerRow>>(1) }
    SideEffect {
        apps.iconPx = Rows.appTile(page, 0, true).w
        touch.onScroll = { drawer.afterScroll(rows, touch.px, it) }
        if (counted[0] !== rows) {
            touch.count(rows.size, drawerAnchor(counted[0], rows, touch.first))
            counted[0] = rows
            state.follow?.let { (k, name) ->
                val i = rows.indexOfFirst { drawerKey(it) == k }
                if (i >= 0 && rows[i].app?.name != name) return@let
                state.follow = null
                if (i >= 0) touch.toPx(drawerInto(touch.topOf(i), touch.topOf(i + 1), touch.px, drawer.geo.bottom - drawer.geo.top))
            }
        }
    }
    return remember(apps, appRows, drawer, rows, touch, hidden, home) { DrawerSet(apps, appRows, state, drawer, rows, touch, hidden, home) }
}

@Composable
internal fun LauncherPages(
    apps: Apps?,
    quickplay: (CoroutineScope) -> QpSource?,
    home: Scale,
    page: Scale,
    homes: Int,
    safe: Boolean,
    onRetry: () -> Unit,
    onLists: ((drawer: ListTouch, state: DrawerState, openDrawer: (Boolean) -> Unit) -> Unit)? = null,
    music: (suspend () -> MusicSource)? = null,
    photos: (suspend () -> Photos)? = null,
    deletes: (suspend () -> Deletes)? = null,
    scans: (suspend () -> Scans)? = null,
    lyricFetch: (suspend () -> LyricFetch)? = null,
    artists: (suspend () -> Artists)? = null,
    npScale: Scale = page,
    box: Scale,
    npSplit: NpSplit? = null,
    cover: Boolean = false,
    npAsk: Long = 0L,
    onNpTop: (Boolean) -> Unit = {},
    lyricsOther: Long = 0L,
    onOther: (Boolean) -> Unit = {},
    updateAsk: Long = 0L,
    started: Int = 0,
    gate: InputGate? = null,
    volumeKeys: VolumeKeys? = null,
    onMove: (MovePaint) -> Unit = {},
    onInks: (HomeInk, Chrome) -> Unit = { _, _ -> },
    onQuickplay: (QuickplayState) -> Unit = {},
    usbAsker: UsbAsker? = null,
    onMenu: (Menu) -> Unit = {},
    onVolume: (VolumeHud) -> Unit = {},
    onToast: (Toast) -> Unit = {},
    launch: ((AppEntry, Rect?) -> Unit)? = null,
    onSettingsChromes: (Map<SettingsId, Chrome>) -> Unit = {},
    prefs: Prefs = Prefs.of(LocalContext.current),
    idle: IdleClock? = null,
    saverKeys: SaverKeys? = null,
    padKeys: PadKeys? = null,
    playKeys: PlayKeys? = null,
    inputDowns: InputDowns? = null,
    raw: Nav,
    laid: Nav,
    rowLaid: Boolean = true,
    onLaid: (Boolean) -> Unit = {},
    onBars: (Bars) -> Unit = {},
    bottomBar: Boolean = false,
    onStatus: (StatusState) -> Unit = {},
    onStack: (PageStack<Screen>) -> Unit = {},
    onParts: (LauncherParts) -> () -> Unit = { {} },
    homeScales: List<Scale> = listOf(home),
) {
    val context = LocalContext.current
    val owner = LocalActivity.current as ComponentActivity
    val holder = remember(owner) { ViewModelProvider(owner)[LauncherModels::class.java] }
    val models = holder.pages
    val np = holder.music.np
    val view = LocalView.current
    val density = LocalDensity.current
    val fonts = LocalFontFamilyResolver.current
    val m = rememberTextMeasurer()
    val ds = if (apps != null) rememberDrawer(apps, page) else null
    val stored by prefs.values.collectAsStateWithLifecycle()
    val offered = AppOffers.offered
    val look = remember(stored, offered) { Look.of(stored, if (BuildConfig.SAVER_ON) SaverMode.On else SaverMode.Off).offered(offered) }
    val accentOff = look.accentOff
    val accent = Accent.color(look.accentHue, accentOff)
    val scope = rememberCoroutineScope()
    val inputGate = remember(gate) { gate ?: InputGate() }
    val source = remember(safe) { if (safe) null else quickplay(scope) }
    val musicSource by produceState<MusicSource?>(null, music, safe) { value = if (safe) null else music?.invoke() }
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    val photoSource by produceState<Photos?>(null, photos, safe) { value = if (safe) null else photos?.invoke() }
    val deleteSource by produceState<Deletes?>(null, deletes, safe) { value = if (safe) null else deletes?.invoke() }
    val scanSource by produceState<Scans?>(null, scans, safe) { value = if (safe) null else scans?.invoke() }
    val artistSource by produceState<Artists?>(null, artists, safe) { value = if (safe) null else artists?.invoke() }
    val fetchSource by produceState<LyricFetch?>(null, lyricFetch, safe) { value = if (safe) null else lyricFetch?.invoke() }
    val backdropIn = remember { MutableStateFlow(BackdropInputs(null, null, 0, 0, safe)) }
    val artistPhoto = remember(context, lifecycle) { artistBackdrop(lifecycle, scope, backdropIn, ::launcherLog) }
    SideEffect { backdropIn.value = BackdropInputs(photoSource, musicSource?.player?.state, npScale.widthPx, npScale.heightPx, safe) }

    var booksShown by remember { mutableStateOf(false) }
    var booksLast by remember { mutableStateOf<Int?>(null) }
    val keys = remember(safe, cover, booksShown) { homeKeys(safe, cover, booksShown) }
    val items = remember(keys, ds?.home, cover) { if (cover) keys else homeList(keys, ds?.home.orEmpty(), ::launcherLog) }
    val homeFits = remember(homeScales, density, fonts) {
        val checks = homeScales.map { itemWidth64(fonts, it, density) to homeItemMax64(it) }
        val f: (String) -> Boolean = { t -> checks.all { (width, room) -> width(t) <= room } }
        f
    }
    val appRows = ds?.appRows
    val sub = remember(appRows, home, density, fonts) {
        appRows?.let { appsSub(appsNames(it, context.packageName), appsSubMax64(home), subWidth64(m, fonts, home, density)) } ?: ""
    }
    val listsN by produceState<Int?>(null, musicSource) {
        val src = musicSource ?: return@produceState
        combine(src.playlists.revision, src.library.generation) { r, g -> r to g }.collectLatest {
            try {
                value = src.viewed { v -> v.page(Listing.Playlists, 0, 0).total }
            } catch (e: Disconnected) {
                launcherLog("lists: ${e.message}")
            } catch (e: Busy) {
                launcherLog("lists: ${e.message}")
            }
        }
    }
    val booksN by produceState<Int?>(null, musicSource) {
        value = null
        val src = musicSource ?: return@produceState
        src.library.generation.collectLatest {
            try {
                value = src.viewed { v -> v.page(Listing.Books, 0, 0).total }
            } catch (e: Disconnected) {
                value = null
                launcherLog("books: ${e.message}")
            } catch (e: Busy) {
                launcherLog("books: ${e.message}")
            }
        }
    }
    val covers = rememberCovers()

    val bands = remember(page.heightPx, page.headerDrop, accentOff) { groundBands(page.heightPx, accentOff, page.headerDrop) }
    val jumpOverlay = remember { Overlay(OverKind.Jump) }
    val grid = remember(box) { box.kept() }
    val a = remember(page.touchPpu) { Arbiter(page) }
    val now: () -> Long = { SystemClock.uptimeMillis() }
    val usbOffered = remember(context) { context.resources.getBoolean(R.bool.usb_ask_offered) }
    val usbAsks = rememberUsbAsks(musicSource?.settings, usbOffered && !cover, usbAsker, ::launcherLog) { b -> scope.launch(FailFast) { b() } }
    var made by remember { mutableStateOf(madeUp(context)) }
    var noBrowser by remember { mutableStateOf(false) }
    val hiddenApps = remember(ds?.hidden) { ds?.hidden?.map { SettingsApp(it.key, it.name) }.orEmpty() }
    val homeEntries = remember(stored) { appHomes(stored).map { SettingsHome(it.first, it.second) } }
    val update = remember(owner) { (owner.application as? FuneApp)?.update }
    val settingsInfo = rememberSettingsInfo(musicSource, usbAsks, made, noBrowser, ::launcherLog, photoSource, look, raw == Nav.Buttons, fetchSource, raw != Nav.Gesture, hiddenApps, homeEntries, offered = offered, update = update, artists = artistSource)
    val settingsPivots = rememberUpdatedState(remember(settingsInfo) { settingRows(settingsInfo) })
    val sheetActs = remember { arrayOfNulls<SettingsActs>(1) }
    val actSheet = remember { arrayOfNulls<Overlay>(1) }
    val rebuildDlg = remember { arrayOfNulls<Overlay>(1) }
    val settingsPage = remember { SettingsPage(SettingsId(SETTINGS), PlayerRows(settingsPivots) { sheetActs[0] }, HeaderLook.Settings) }

    var frame by remember { mutableLongStateOf(0L) }
    val wake = remember { Channel<Unit>(Channel.CONFLATED) }
    val poke: () -> Unit = { wake.trySend(Unit) }
    LaunchedEffect(ds?.touch) {
        val t = ds?.touch ?: return@LaunchedEffect
        snapshotFlow { t.px to t.moving }
            .collect { wake.trySend(Unit) }
    }

    val keep = rememberSaveable(saver = StackSaver) { StackKeep(null) }
    var fromItem by rememberSaveable { mutableStateOf(false) }
    val move = remember { PageMove() }
    val movePaint = remember { MovePaint(move) }
    val toast = remember { Toast() }
    val eqView = remember(musicSource) { musicSource?.eq?.view ?: MutableStateFlow(EqView()) }.collectAsStateWithLifecycle()
    val correctionView = remember(musicSource) { musicSource?.correction?.view ?: MutableStateFlow(EqView()) }.collectAsStateWithLifecycle()
    val btEqView = remember(musicSource) { musicSource?.bluetoothEq?.view ?: MutableStateFlow(EqView()) }
        .collectAsStateWithLifecycle()
    val btCorrectionView = remember(musicSource) {
        musicSource?.bluetoothCorrection?.view ?: MutableStateFlow(EqView())
    }.collectAsStateWithLifecycle()
    val bluetooth = remember(context) { context.packageManager.hasSystemFeature(PackageManager.FEATURE_BLUETOOTH) }
    val eqPivot: (EqView) -> String = { v -> if (bluetooth && v.playing) BLUETOOTH else HEADPHONES }
    val eqRun: (suspend () -> Unit) -> Unit = { b -> scope.launch(FailFast) { b() } }
    val eqRows = remember { HashMap<Boolean, EngineEq>() }
    var eqAsker by rememberSaveable { mutableStateOf(false) }
    var eqSlot by rememberSaveable { mutableStateOf(HEADPHONES) }
    val eqPick = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        val e = eqRows[eqAsker]
        val slot = eqSlot
        if (uri != null && e != null) eqRun {
            val (name, text) = withContext(Dispatchers.IO) { eqFile(context, uri, ::launcherLog) }
            e.imported(slot, name, text)
        }
    }
    var eqExport by rememberSaveable { mutableStateOf<String?>(null) }
    val eqSave = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument(EQ_TYPE)) { uri ->
        val text = eqExport
        eqExport = null
        if (uri != null && text != null) eqRun {
            val name = withContext(Dispatchers.IO) { writeEq(context, uri, text, ::launcherLog) }
            if (name == null) toast.show(now(), CARD_GONE, "") else toast.show(now(), EXPORTED, name.removeSuffix(PARAMETRIC))
        }
    }
    val saveFile: (String, String) -> Unit = { name, text ->
        eqExport = text
        eqSave.launch(name)
    }
    val hosts = remember { arrayOfNulls<MusicHost<Screen>>(1) }
    var iconFor by rememberSaveable { mutableStateOf<String?>(null) }
    val iconActs = remember { arrayOfNulls<AppActs>(1) }
    val iconPick = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        val key = iconFor
        iconFor = null
        if (uri != null && key != null) iconActs[0]?.iconPicked(key, uri)
    }
    val appActs = remember(apps) {
        apps?.let { a ->
            AppActs(
                a,
                { sh, pick -> hosts[0]?.openSheet(sh, pick) },
                { hosts[0]?.typed(it) != null },
                { t, own -> homeRefusal(t, appHomes(prefs.values.value).filter { it.first != own }.map { it.second }, homeFits) },
                { app ->
                    iconFor = app.key
                    try {
                        iconPick.launch(ICON_TYPES)
                        true
                    } catch (e: ActivityNotFoundException) {
                        iconFor = null
                        false
                    }
                },
                { uri -> withContext(Dispatchers.IO) { GalleryRead.icon(context, uri, ICON_PX, ::launcherLog) } },
                { t, n -> toast.show(now(), t, n) },
                { b -> scope.launch(FailFast) { b() } },
                { Look.of(prefs.values.value).quickplay },
                { toast.show(now(), it, "", typed = true) },
                ::launcherLog,
            )
        }.also { iconActs[0] = it }
    }
    val eqPage = remember {
        val outs = listOfNotNull(
            EqOutput(HEADPHONES, { musicSource?.eq }, eqView),
            EqOutput(BLUETOOTH, { musicSource?.bluetoothEq }, btEqView).takeIf { bluetooth },
        )
        val rows = EngineEq(false, outs, eqRun, { slot ->
            eqAsker = false
            eqSlot = slot
            eqPick.launch(eqTypes)
        }, saveFile, { a, b -> toast.show(now(), a, b) }, ::launcherLog) { hosts[0]?.typed(it) != null }
        eqRows[false] = rows
        EqPage(EqId(EQ_HEADER), EqRowsPane(EQ_HEADER, rows))
    }
    val correctionPage = remember {
        val outs = listOfNotNull(
            EqOutput(HEADPHONES, { musicSource?.correction }, correctionView),
            EqOutput(BLUETOOTH, { musicSource?.bluetoothCorrection }, btCorrectionView).takeIf { bluetooth },
        )
        val rows = EngineEq(true, outs, eqRun, { slot ->
            eqAsker = true
            eqSlot = slot
            eqPick.launch(eqTypes)
        }, saveFile, { a, b -> toast.show(now(), a, b) }, ::launcherLog) { hosts[0]?.typed(it) != null }
        eqRows[true] = rows
        EqPage(EqId(CORRECTION_HEADER), EqRowsPane(CORRECTION_HEADER, rows))
    }
    val homeState = rememberHomeState(
        items,
        remember(sub, listsN, booksLast, home, density, fonts) {
            val width = subWidth64(m, fonts, home, density)
            val room = appsSubMax64(home)
            homeSub(sub, listsN, booksLast) { subWords(it, room, width) }
        },
        home, source, look.quickplay, now, poke, toast, covers, m, fonts, density, ::launcherLog,
    )
    LaunchedEffect(homeState, ds) {
        val d = ds
        while (true) {
            withFrameMillis { t ->
                d?.drawer?.press?.look(t)
                homeState.tick(t)
                frame = t
                if (d != null) d.drawer.tick(t, d.drawer.thumbAt(d.rows.size, d.touch.px) != null, d.touch.moving || d.touch.scroll.dragging)
            }
            val drawerBusy = d != null && (d.drawer.animating(frame, d.touch.px) || d.touch.moving || d.touch.scroll.dragging)
            val busy = homeState.animating(frame) || drawerBusy
            if (busy) continue
            val at = listOfNotNull(homeState.wakeAt(frame), d?.drawer?.wakeAt(frame)).minOrNull()
            if (at == null) wake.receive() else withTimeoutOrNull(at - frame) { wake.receive() }
        }
    }
    val menuHost = remember { MenuHost() }
    val volume = remember(musicSource) { VolumeSource(musicSource?.settings, AudioVolume(context)) }
    val drawerNow by rememberUpdatedState(ds)
    val offsetWant = remember { Channel<Pair<Long, Int>>(Channel.CONFLATED) }
    val browses = remember { HashMap<Long, BrowseRun>() }
    val pickArt = remember { arrayOfNulls<(Screen.ArtPick, Int, IntRect?) -> Unit>(1) }
    val picked = remember { HashSet<Long>() }
    fun stopOffer(id: Long) {
        val ph = photoSource ?: return
        scope.launch(FailFast) {
            try {
                ph.stop(id)
            } catch (e: Disconnected) {
                launcherLog("pick stop: ${e.message}")
            } catch (e: Refused) {
                launcherLog("pick stop: ${e.message}")
            }
        }
    }
    val armBand = raw == Nav.Buttons && laid == Nav.None
    val adapter = object : MusicApp<Screen> {
        override fun music(s: Screen): MusicEntry? = (s as? Screen.Music)?.music

        override fun screen(e: MusicEntry): Screen = Screen.Music(e)

        override fun homeHas(word: String): Boolean = homeState.has(word)

        override fun homeItem(word: String): Int = homeState.item(word)

        override fun homeBusy(now: Long): Boolean = homeState.panning(now)

        override fun homeLand() = homeState.land()

        override fun homeFront(): Boolean = homeState.front

        override fun homePad(p: PadPress, now: Long): Boolean = homeState.pad(p, now)

        override val padFocus: Boolean get() = !cover

        override fun pagePad(s: Screen, p: PadPress, now: Long): Boolean =
            s == Screen.Drawer && hosts[0]?.stack?.phase == Phase.Rest && drawerNow?.state?.pad?.invoke(p, now) == true

        override val bottomBand: Boolean get() = (armBand && bottomBar) || look.gestures

        override val lyricsStyle: LyricsStyle get() = look.lyricsStyle

        override val noSynced: NoSynced get() = look.noSynced

        override val idleReturn: Boolean get() = look.npWhenIdle

        override val mvOffered: Boolean get() = offered.mv

        override fun cancel(top: Screen?) {
            when (top) {
                null -> homeState.cancel()
                Screen.Drawer -> drawerNow?.touch?.let { t ->
                    t.aim?.let { t.toPx(it.to) }
                    t.endDrag()
                }
                is Screen.Settings, is Screen.Music, is Screen.Eq, is Screen.Rescan, is Screen.ArtBrowse, is Screen.ArtPick -> Unit
            }
        }

        override fun log(line: String) = launcherLog(line)

        override fun settings(s: Screen): SettingsScreen? = (s as? Screen.Settings)?.let { SettingsScreen(it.entry, it.page, it.pivot) }

        override val settingsPages: List<SettingsPage> = listOf(settingsPage)

        override fun eq(s: Screen): EqScreen? = (s as? Screen.Eq)?.let { EqScreen(it.entry, it.page, it.pivot) }

        override val eqPages: List<EqPage> = listOf(eqPage, correctionPage)

        override fun rescan(s: Screen): RescanScreen? = (s as? Screen.Rescan)?.let { RescanScreen(it.entry, it.ticket, it.page) }

        override fun artBrowse(s: Screen): ArtBrowseScreen? = (s as? Screen.ArtBrowse)?.let { b ->
            browses[b.entry]?.let { r ->
                ArtBrowseScreen(b.entry, b.page, r.view, { n -> r.tileOf(n)?.let { sheetActs[0]?.tile(r.target, r.session, it) } }) { q ->
                    if (PickLink.isLink(q)) sheetActs[0]?.link(r.target, q.trim(), true) else r.search(q)
                }
            }
        }

        override fun artPick(s: Screen): ArtPickScreen? = (s as? Screen.ArtPick)?.let { p -> ArtPickScreen(p.entry, p.views) { n, w -> pickArt[0]?.invoke(p, n, w) } }

        override val phone: StateFlow<PhoneSession?> = noPhone

        override val backdrop: StateFlow<NpPicture?> = artistPhoto.picture

        override fun backdropCurrent(track: Long?, shown: NpPicture): Boolean = artistPhoto.current(shown)

        override fun backdropWanted(track: Long?): Boolean = artistPhoto.wanted(track)

        override fun npArtHold(): Boolean = !artistPhoto.settled() ||
            sheetActs[0]?.held(artistPhoto.ref(), artistPhoto.track(), np.shown.artist) == true

        override fun npKeyArt(): List<NpKeyVerb> = sheetActs[0]?.keyArt(artistPhoto.ref()).orEmpty()

        override val lyricsView: Boolean = true

        override val lyricsMode: Boolean get() = prefs.lyricsMode

        override fun lyricsModeChanged(on: Boolean) {
            prefs.setLyricsMode(on)
        }

        override fun offset(track: Long): OffsetEdit =
            LyricsOffset(track, np.lyrics.offsetMs, { t, ms -> offsetWant.trySend(t to ms) }) { hosts[0]?.typed(it) != null }

        override suspend fun sheetDelete(t: SheetTarget): SheetDelete? = deleteSource?.let { sheetDeleteOf(t, it) }

        override suspend fun deleting(t: SheetTarget): Boolean = deleteSource?.let { sheetDeletingOf(t, it) } == true
    }
    LaunchedEffect(musicSource) {
        val l = musicSource?.lyrics ?: return@LaunchedEffect
        for ((t, ms) in offsetWant) {
            try {
                l.setOffset(t, ms)
            } catch (e: Disconnected) {
                launcherLog("lyrics offset: ${e.message}")
            }
        }
    }
    val musicHost = rememberMusicHost(
        adapter, holder.music, models, MusicEnv(page, npScale, m, fonts, density, covers, bands, accent, accentOff, a, now, poke, grid, box),
        musicSource, npSplit, volume, toast, jumpOverlay, menuHost, movePaint, idle,
    )
    val feed = musicHost.feed
    val ringLit = feed != null
    fun rowInk(d: Drawer): (DrawerRow) -> RowInk = { d.ink(m, fonts, density, it, accentOff, covers) }
    val sides = launcherSides(
        home,
        page,
        homeState.paint(ringLit),
        homeState::off,
        ds?.let { DrawerPagePaint(it.drawer, it.rows, it.touch, bands, accent, accentOff, rowInk(it.drawer), homeState.ink.keys.indexOf(HomeKey.Apps)) },
        npScale,
        { sc -> musicHost.side(sc) },
    ) { sm -> musicHost.side(sm) }
    val sidesNow by rememberUpdatedState(sides)
    val keysNow by rememberUpdatedState(keys)
    val popKind = musicHost.popKind
    val stack = remember {
        PageStack<Screen>(
            MoveForms.board(page.board),
            { musicHost.kind(it) ?: PageKind.Plain },
            pageBack = { sc, _ -> musicHost.pageBack(sc) },
            retargets = musicHost::retargets,
            move = move,
            ready = { sc -> musicHost.ready(sc) ?: true },
            enter = musicHost::enter,
            drop = { sc ->
                (sc as? Screen.ArtBrowse)?.let { browses.remove(it.entry)?.stop() }
                offerLeft(picked, sc)?.let(::stopOffer)
                musicHost.drop(sc)
            },
            started = {
                musicHost.started(it)
                thumbsAtTurn(it, drawerNow?.drawer, drawerNow?.rows?.size ?: 0, drawerNow?.touch?.px ?: 0, poke)
                if (it.kind == MoveKind.T8) it.to?.let { under -> thumbAtSwap(under, it.at, drawerNow?.drawer, poke) }
            },
            starting = {
                homeState.starting(it)
                moveStart(it, drawerNow?.touch)
                musicHost.starting(it)
            },
            swapped = { top, at ->
                musicHost.swapped(top, at)
                thumbAtSwap(top, at, drawerNow?.drawer, poke)
            },
            closing = { o, _ -> musicHost.closing(o) },
            dropped = { top, at ->
                musicHost.dropped(top, at)
                thumbAtSwap(top, at, drawerNow?.drawer, poke)
            },
            landed = movePaint::landed,
            isNp = musicHost::isNp,
            gate = inputGate,
            albumOf = musicHost::albumOf,
            found = musicHost::found,
            gone = { o, _ -> musicHost.gone(o) },
        ) { t ->
            val sd = sidesNow
            movePaint.ends(t, sd.home(), sd.side(t.from), sd.side(t.to), sd.forms)
        }.also {
            musicHost.stack = it
            restoreStack(it, keep.restored, models) { ds?.let { d -> d.state.reset(d.rows) } }
            if (holder.music.searchQuery.isEmpty()) restoredSearch(it, models)?.let { q -> holder.music.searchQuery = q }
        }
    }
    SideEffect {
        stack.forms = MoveForms.board(page.board)
        keep.save = { savedStack(stack, models) }
        onMove(movePaint)
        onInks(homeState.ink, musicHost.chromes.hub)
        onQuickplay(homeState.quickplay)
        onStack(stack)
        onSettingsChromes(musicHost.settingsChromes)
        musicHost.applied()
    }
    DisposableEffect(a, stack, inputGate, musicHost, homeState, idle, view, padKeys) {
        val drawerFocus = {
            drawerNow?.takeIf { stack.top == Screen.Drawer }?.state?.let { drawerIds(it.rows).getOrNull(it.focus.row) }
        }
        val parts = LauncherParts(
            a, stack, inputGate, musicHost, homeState, menuHost.menu, idle, view, { artistSource?.byAlbum?.value },
            { photoSource?.on?.value }, { adapter.padFocus }, drawerFocus, padKeys,
        ) { made }
        val off = onParts(parts)
        onDispose { off() }
    }
    LaunchedEffect(musicSource, musicHost) {
        val roots = musicSource?.library?.roots ?: return@LaunchedEffect
        var was = roots.value
        roots.collect { next ->
            if (cardReturned(was, next)) {
                musicHost.closeLibrarySheets(newCard = true)
                cutShown(stack, actSheet[0])
            }
            if (next != was) cutShown(stack, rebuildDlg[0])
            was = next
        }
    }
    val rescanLink = remember { longArrayOf(0L) }
    LaunchedEffect(scanSource, musicHost) {
        val link = scanSource?.link ?: return@LaunchedEffect
        link.collect { l ->
            if (l != rescanLink[0]) {
                musicHost.forgetRescan()
                rescanLink[0] = 0L
            }
        }
    }
    DisposableEffect(stack) { onDispose { inputGate.dispose() } }
    musicHost.StackClock { t -> popKindOf(t, fromItem, keysNow, models) }
    fun openSheet(sh: ActSheet, unprompted: Boolean): Overlay? {
        val o = musicHost.openSheet(sh, unprompted) { i -> sheetActs[0]?.picked(sh, i) ?: true }
        if (o != null) actSheet[0] = o.takeIf { sh.form == MenuForm.Sheet }
        if (o != null) rebuildDlg[0] = o.takeIf { SettingsAct.Rebuild in sh.acts }
        return o
    }
    val cardFits = remember(page, fonts, density, covers) {
        val title = textWidth(Roles.dialogItem, roleStyle(Roles.dialogItem, page, density, Ink.white), fonts, density, covers, page.board.fontHanMinPx)
        val value = textWidth(Roles.settingsValue, roleStyle(Roles.settingsValue, page, density, Ink.white), fonts, density, covers, page.board.fontHanMinPx)
        val edge = pen64(Tok.edge, page.ppu)
        val gutter = pen64(Tok.gutter, page.ppu)
        val right = pen64(page.widthPx.toFloat()) - edge
        val fits: (String, String) -> Boolean = { t, v -> edge + pen64(title(t)) + gutter + pen64(value(v)) <= right }
        fits
    }
    val settingsActs = rememberSettingsActs(
        scope, musicSource, settingsInfo, { sh, u -> openSheet(sh, u) }, usbAsks,
        onMadeUp = {
            useMadeUp(context, it)
            made = madeUp(context)
        },
        onNoBrowser = { noBrowser = it },
        onEq = { stack.push(Screen.Eq(stack.entry(), pivot = eqPivot(btEqView.value)), MoveKind.T3) },
        onCorrection = {
            stack.push(Screen.Eq(stack.entry(), EqId(CORRECTION_HEADER), eqPivot(btCorrectionView.value)), MoveKind.T3)
        },
        scans = scanSource,
        toast = { a, b -> toast.show(now(), a, b) },
        onRescan = { n, link ->
            rescanLink[0] = link
            stack.pushAtRest(Screen.Rescan(stack.entry(), n, link), MoveKind.T3) { scanSource?.link?.value == link && stack.top is Screen.Settings }
        },
        log = ::launcherLog,
        photos = photoSource,
        fetch = fetchSource,
        onLook = { prefs.write(it) },
        reopen = { o, sh, pick -> musicHost.reopenSheet(o, sh, pick) },
        fits = cardFits,
        onBrowseArt = { t ->
            photoSource?.let { ph ->
                val e = stack.entry()
                browses[e] = BrowseRun(ph, scope, t, HubGrid(page).tile, ::launcherLog).also { it.start("") }
                stack.pushAtRest(Screen.ArtBrowse(e, t), MoveKind.T3)
            }
        },
        offered = { o, t, r, browse ->
            val views = try {
                r?.takeIf { it.offers.isNotEmpty() }?.let { offers -> photoSource?.let { pickViews(it, offers) } }
            } catch (e: Disconnected) {
                launcherLog("pick image: ${e.message}")
                null
            }
            offerUnshown(r, views)?.let(::stopOffer)
            stack.cutOverlay(o) {
                if (r != null && views != null) stack.push(Screen.ArtPick(stack.entry(), t, r.id, views, browse), MoveKind.T3) else refusal(r, views)?.let { toast.show(now(), it, t.name) }
            }
        },
        typed = { hosts[0]?.typed(it) != null },
        onShowApp = { apps?.show(it) },
        onEditEntry = { appActs?.editEntry(it) == true },
        onMoveEntry = { k, by -> appActs?.moveEntry(k, by) },
        onRemoveEntry = { appActs?.removeEntry(it) },
        overlay = { stack.overlay },
        update = update,
        artists = artistSource,
    )
    SideEffect {
        pickArt[0] = { p, n, w ->
            picked += p.entry
            stack.leave(pickLeaves(stack.pages, p)::contains, popKind)
            photoSource?.let { ph ->
                scope.launch(FailFast) {
                    try {
                        ph.pick(p.offer, n, w?.let { PickWindow(it.left, it.top, it.width, it.height) }, p.target.name, p.target.mbid)
                    } catch (e: Disconnected) {
                        launcherLog("pick: ${e.message}")
                    } catch (e: Refused) {
                        launcherLog("pick: ${e.message}")
                    } catch (e: IllegalStateException) {
                        launcherLog("pick: ${e.message}")
                    }
                }
            }
        }
    }
    SideEffect {
        sheetActs[0] = settingsActs
        hosts[0] = musicHost
        onMenu(menuHost.menu)
        onVolume(musicHost.hud)
        onToast(toast)
    }

    fun openDrawer(item: Boolean) {
        val d = ds ?: return
        fromItem = item
        homeState.land()
        d.touch.halt()
        d.touch.toRow(0)
        d.state.reset(d.rows)
        poke()
        stack.push(Screen.Drawer, if (item) MoveKind.T2 else MoveKind.T2w)
    }
    if (onLists != null && ds != null) SideEffect { onLists(ds.touch, ds.state, ::openDrawer) }

    fun openSettings(pivot: String? = null) {
        homeState.land()
        poke()
        stack.push(Screen.Settings(stack.entry(), pivot = pivot), MoveKind.T2)
    }

    DisposableEffect(volumeKeys) {
        volumeKeys?.press = { d -> if (!musicHost.fieldKey(d)) musicHost.volPress(d) }
        onDispose { volumeKeys?.press = null }
    }
    DisposableEffect(playKeys, musicHost) {
        playKeys?.held = musicHost::openNpKeys
        onDispose { playKeys?.held = null }
    }
    DisposableEffect(saverKeys, musicHost) {
        saverKeys?.onKey = { musicHost.saverKey(it.press()) }
        saverKeys?.onLand = musicHost::saverLand
        saverKeys?.onOff = musicHost::screenOff
        onDispose {
            saverKeys?.onKey = null
            saverKeys?.onLand = null
            saverKeys?.onOff = null
        }
    }
    DisposableEffect(padKeys, musicHost) {
        padKeys?.onKey = musicHost::pad
        onDispose { padKeys?.onKey = null }
    }

    val atHome = stack.top == null
    val rest = stack.phase == Phase.Rest
    val btAsk = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
        context.getSharedPreferences(BT_ASK, Context.MODE_PRIVATE).edit().putBoolean(BT_ASKED, true).apply()
        if (granted) context.sendBroadcast(Intent(context, BluetoothGranted::class.java))
    }
    val btPivot = (stack.top as? Screen.Eq)?.takeIf { it.page == EqId(CORRECTION_HEADER) }
        ?.let { models[it.entry] as? EqModel }?.let { it.names.getOrNull(it.pivot) == BLUETOOTH } == true
    val btHeadset = rest && btPivot && btCorrectionView.value.defaultKey != null
    LaunchedEffect(btHeadset) {
        if (!btHeadset || Build.VERSION.SDK_INT < Build.VERSION_CODES.S) return@LaunchedEffect
        val want = Manifest.permission.BLUETOOTH_CONNECT
        val held = ContextCompat.checkSelfPermission(context, want) == PackageManager.PERMISSION_GRANTED
        if (!held && !context.getSharedPreferences(BT_ASK, Context.MODE_PRIVATE).getBoolean(BT_ASKED, false)) {
            btAsk.launch(want)
        }
    }
    LaunchedEffect(booksN, rest) {
        val n = booksN ?: 0
        if (n > 0) booksLast = n
        if (stack.phase == Phase.Rest) booksShown = n > 0
    }
    val turn = stack.turn
    val still = rest && stack.overlay == null && !stack.moving
    val navSheet = (stack.top as? Screen.Settings)?.let { models[it.entry] as? SettingsModel }?.editing ==
        SettingKey.NavBar.name
    val laidNow = rest && (stack.overlay == null || navSheet) && !stack.moving
    LaunchedEffect(look.navBar, laidNow) { if (laidNow && look.navBar != rowLaid) onLaid(look.navBar) }
    LaunchedEffect(look.black, still, musicHost.saverShown) { if (still && !musicHost.saverShown) Ink.scheme = if (look.black) Scheme.Black else Scheme.Dark }
    val ime = WindowInsets.ime
    LaunchedEffect(rowLaid, musicHost.sceneShown, ime) {
        snapshotFlow { ime.getBottom(density) > 0 }.collect { onBars(Bars(rowLaid, musicHost.sceneShown, it)) }
    }
    val edges = raw != Nav.Gesture && look.gestures
    WarmHome(homes, stack, musicHost.homeKind, musicHost::leaveEntry) {
        musicHost.home()
        fromItem = false
        if (stack.top == null) homeState.leave() else homeState.cut()
    }
    var downs by remember { mutableIntStateOf(0) }
    LaunchedEffect(npAsk) {
        val stamp = npAsk
        if (stamp <= holder.npHandled) return@LaunchedEffect
        if (safe || music == null) {
            holder.npHandled = stamp
            return@LaunchedEffect
        }
        if (stack.moving && !stack.armed) stack.touch()
        val left = CompletableDeferred<Int?>()
        musicHost.leaveEntry({
            if (stack.overlay != null) stack.close()
            left.complete(downs)
        }) { left.complete(null) }
        val start = left.await()
        if (start == null) {
            holder.npHandled = stamp
            return@LaunchedEffect
        }
        val src = snapshotFlow { musicSource }.filterNotNull().first()
        val gen = src.library.generation
        val state = src.player.state
        val waits = gen.value <= 0 || state.value.track != null
        val open = waits && combine(gen, state, snapshotFlow { (downs != start) to (stack.phase == Phase.Rest && stack.overlay == null && npHasTrack(np)) }) { g, st, (touched, ready) ->
            when {
                touched -> false
                st.track == null && g > 0 -> false
                st.track != null && ready -> true
                else -> null
            }
        }.filterNotNull().first()
        if (open) {
            while (stack.top == null && homeState.pan.moving(now())) withFrameMillis { }
            if (downs == start) musicHost.openNp(npOpenForm(stack.top == null, homeState.front))
        }
        holder.npHandled = stamp
    }
    LaunchedEffect(updateAsk) {
        val stamp = updateAsk
        if (stamp <= holder.updateHandled) return@LaunchedEffect
        holder.updateHandled = stamp
        if (safe || settingsActs.updateHeld(stack.overlay)) return@LaunchedEffect
        val left = CompletableDeferred<Int?>()
        musicHost.leaveEntry({
            if (stack.top != null || stack.overlay != null) {
                musicHost.home()
                fromItem = false
                if (stack.top == null) homeState.leave() else homeState.cut()
                stack.home(musicHost.homeKind)
            }
            left.complete(downs)
        }) { left.complete(null) }
        val start = left.await() ?: return@LaunchedEffect
        snapshotFlow { downs != start || (stack.top == null && stack.phase == Phase.Rest && stack.overlay == null) }.first { it }
        if (downs != start) return@LaunchedEffect
        openSettings(SYSTEM)
        snapshotFlow { downs != start || (stack.top is Screen.Settings && stack.phase == Phase.Rest) }.first { it }
        if (downs == start) settingsActs.act(SettingsAct.Update, unprompted = true)
    }
    LaunchedEffect(lyricsOther) {
        if (lyricsOther <= holder.otherHandled) return@LaunchedEffect
        holder.otherHandled = lyricsOther
        musicHost.takeOther(true)
    }
    val life = LocalLifecycleOwner.current.lifecycle
    LaunchedEffect(started, musicHost) {
        val app = owner.application as? FuneApp ?: return@LaunchedEffect
        if (started == 0) return@LaunchedEffect
        snapshotFlow { app.started }.first { it != started }
        life.currentStateFlow.first { !it.isAtLeast(Lifecycle.State.STARTED) }
        musicHost.mvDrop()
    }
    val npDest = npDestination(stack, musicHost.opened)
    val other = musicHost.lyricsOther
    SideEffect {
        onNpTop(npDest)
        onOther(other)
    }
    val homePan = remember(stack, homeState) { homeState.homePan(stack) }
    val heldTarget by rememberUpdatedState { o: Offset, at: Long ->
        fun inBox(b: Edges?) = b != null && o.x >= b.x0 && o.x < b.x1 && o.y >= b.y0 && o.y < b.y1
        val ov = stack.overlay
        val from = stack.turn?.from
        when {
            ov != null && (ov.kind == OverKind.Sheet || ov.kind == OverKind.Dlg) -> menuHost.menu.backTarget(o.x, o.y, ov, at, page.heightPx)
            ov != null || stack.phase != Phase.Exit -> false
            from == Screen.Drawer -> inBox(ds?.drawer?.chrome?.headerBox())
            else -> musicHost.heldTarget(from, o) ?: false
        }
    }
    val heldBand by rememberUpdatedState { x: Float, width: Int -> if (edges) a.edgeAt(x, width) else Gesture.Edge.None }
    val heldSlop by rememberUpdatedState(a.slop)
    val origin = LocalBleed.current
    SideEffect {
        inputGate.carry = { x, y -> windowCarry(origin.left, origin.top, movePaint.carry(x - origin.left, y - origin.top, stack.clock)?.matrix()) }
        inputGate.holds = { ev -> stack.hold(ev.eventTime, heldTarget(Offset(ev.x - origin.left, ev.y - origin.top), ev.eventTime), heldBand(ev.x - origin.left, page.widthPx)) }
    }
    DisposableEffect(inputGate) {
        onDispose {
            inputGate.carry = null
            inputGate.holds = null
        }
    }
    val over = stack.overlay
    val shown = layersShown(stack.phase, stack.top, turn, over === jumpOverlay, stack.jumpSettled, over?.kind)
    var plugged by remember { mutableIntStateOf(0) }
    val status = rememberStatus(playOf(feed), look, shown.volume, volume, musicSource?.settings?.sound ?: noSound) { plugged = it }
    val offAfterMs = rememberScreenOffAfter()
    val saverGate = rememberUpdatedState(saverGate(look, plugged, offAfterMs))
    SideEffect { onStatus(status) }
    SideEffect { ds?.state?.composed = Screen.Drawer in shown.pages }
    val swipes = if (atHome) {
        val backs = over?.kind.let { it == OverKind.Sheet || it == OverKind.Dlg || it == OverKind.Jump }
        Swipes(
            edges = edges && backs,
            bottom = armBand && bottomBar,
            turn = true,
            acts = { a.gesture.backs(it) || homeState.acts(it) || (!homeState.front && it == Swipe.Left && !cover) },
            onSwipe = { s, e ->
                if ((e == Gesture.Edge.Left && s == Swipe.Right) || (e == Gesture.Edge.Right && s == Swipe.Left)) {
                    stack.edgeBack(popKind)
                } else if (s == Swipe.Left && !homeState.front) {
                    openDrawer(false)
                }
            },
            pan = homePan,
        )
    } else {
        val pivotTop = musicHost.pivot(stack.top)
        val npOn = stack.top?.let(musicHost::isNp) == true
        val reveal = armBand && bottomBar
        val npUp = npOn && look.gestures && !musicHost.npLyricsShown
        Swipes(
            edges = edges,
            bottom = reveal || npUp,
            turn = pivotTop != null || npOn,
            acts = { s ->
                (s == Swipe.Up && npUp && !reveal) ||
                    ((s == Swipe.Left || s == Swipe.Right) &&
                        (a.gesture.edge != Gesture.Edge.None || pivotTop == null || pivotTop.first.canSwitch(pivotBy(s))))
            },
            pan = if (npOn) {
                musicHost.npPan
            } else {
                pivotTop?.let { (m, c) -> pivotPan(m, c, now) { stack.phase == Phase.Rest && stack.overlay == null && a.gesture.edge == Gesture.Edge.None } }
            },
            onSwipe = { s, e ->
                if ((e == Gesture.Edge.Left && s == Swipe.Right) || (e == Gesture.Edge.Right && s == Swipe.Left)) {
                    stack.edgeBack(popKind)
                } else if (pivotTop != null && rest && pivotBy(s) != 0 && pivotTop.first.canSwitch(pivotBy(s))) {
                    pivotSwitch(pivotTop.first, pivotTop.second, pivotTop.first.pivot + pivotBy(s), now())
                } else if (npOn && rest) {
                    musicHost.skip(s)
                }
            },
        )
    }
    Box(
        Modifier.pxSize(page.widthPx, page.heightPx)
            .pointerInput(stack, homeState) {
                awaitEachGesture {
                    val d = awaitFirstDown(requireUnconsumed = false, pass = PointerEventPass.Initial)
                    downs++
                    homeState.downBefore()
                    musicHost.down()
                    homeState.downAfter(d.position)
                    val moving = stack.moving
                    var up: Long? = null
                    var upX: Float? = null
                    try {
                        if (moving || stack.heldTap(d.uptimeMillis)) watchHeld(stack, d, heldSlop, heldTarget(d.position, d.uptimeMillis), heldBand(d.position.x, size.width), popKind)
                        var e = currentEvent
                        while (e.changes.any { it.pressed }) e = awaitPointerEvent(PointerEventPass.Initial)
                        up = e.changes.maxOfOrNull { it.uptimeMillis }
                        upX = e.changes.firstOrNull()?.position?.x
                    } finally {
                        val t = up ?: now()
                        musicHost.up(t, upX)
                        drawerNow?.state?.fade?.release(t)
                        drawerNow?.state?.jump?.fade?.release(t)
                    }
                }
            }
            .arbiter(a, swipes),
    ) {
        HomeLayer(
            homeState, musicHost, holder.music, musicSource, page, a,
            onEntry = { k ->
                when (k) {
                    HomeKey.Apps -> openDrawer(true)
                    HomeKey.Music -> musicHost.openPage(MusicPage.Hub)
                    HomeKey.Books -> musicHost.openPage(MusicPage.Books)
                    HomeKey.Playlists -> musicHost.openPage(MusicPage.Playlists)
                    HomeKey.History -> musicHost.openPage(MusicPage.History)
                    HomeKey.Settings -> openSettings()
                    HomeKey.Retry -> onRetry()
                    is AppHome -> {
                        val hook = launch
                        if (hook != null) hook(k.app, null) else apps?.launch(k.app, null, null)
                    }
                    else -> Unit
                }
            },
        )
        Box(Modifier.matchParentSize().graphicsLayer { alpha = jumpPage(stack, jumpOverlay) }) {
            musicHost.SettingsPages(shown.pages)
            musicHost.EqPages(shown.pages)
            musicHost.RescanPages(shown.pages)
            musicHost.ArtBrowsePages(shown.pages)
            musicHost.ArtPickPages(shown.pages)
            musicHost.MusicPages(shown.pages, status)
            if (ds != null) shown.pages[Screen.Drawer]?.let { d ->
                DrawerLayer(
                    ds.drawer, ds.rows, rowInk(ds.drawer), bands, ds.apps, a, ds.touch, { frame }, now, accent, accentOff,
                    live = !atHome && rest, visible = d.visible, poke = poke,
                    onBack = { stack.back(popKind) },
                    onJump = { letter ->
                        ds.drawer.jump.open(drawerLetters(ds.rows), letter, grid.stdContentBottom)
                        musicHost.openJump(Screen.Drawer)
                    },
                    onLaunch = { app, b ->
                        val opts = b?.let { ActivityOptions.makeClipRevealAnimation(view, it.left, it.top, it.width(), it.height()).toBundle() }
                        val hook = launch
                        if (hook != null) hook(app, b) else ds.apps.launch(app, b, opts)
                    },
                    frozen = d.frozen,
                    leavesLit = { stack.moving },
                    onHold = { r, b -> r.app?.let { app -> appActs?.held(app, b, r.top) { name -> ds.state.follow = drawerKey(r) to name } } == true },
                    onKeyHold = { r, b, focused ->
                        val asked = inputDowns?.base
                        val stays = {
                            stack.top == Screen.Drawer && !stack.moving && !stack.taken && inputDowns?.count == asked &&
                                lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)
                        }
                        r.app?.let { app ->
                            appActs?.keyHeld(app, b, r.top, { focused() && stays() }) { name ->
                                ds.state.follow = drawerKey(r) to name
                            }
                        }
                    },
                    onArm = { r -> r.app?.let { appActs?.armed(it) } },
                )
            }
        }
        val painting = shown.painter && turn != null
        musicHost.MoveCanvas(painting)
        musicHost.JumpHost({ sc -> if (sc == Screen.Drawer) ds?.drawer?.jump else null }) { sc, l ->
            if (sc == Screen.Drawer && ds != null) {
                ds.drawer.jumpTo(ds.rows, ds.touch, l, now())
                poke()
            }
        }
        musicHost.MenuOverlayHost()
        musicHost.EntryHost()
        if (cover) musicHost.MvHost(saverGate) else musicHost.SaverHost(saverGate)
        musicHost.ToastHost(shown.volume)
        musicHost.VolumeHost()
        musicHost.SaverInput()
    }
}
