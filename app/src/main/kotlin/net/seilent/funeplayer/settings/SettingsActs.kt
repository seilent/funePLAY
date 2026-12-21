package net.seilent.funeplayer.settings

import android.content.ActivityNotFoundException
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Process
import android.os.SystemClock
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.ActivityResultLauncher
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.browser.customtabs.CustomTabsIntent
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LifecycleResumeEffect
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.repeatOnLifecycle
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.flowOf
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import net.seilent.funeplayer.AppUpdate
import net.seilent.funeplayer.BuildConfig
import net.seilent.funeplayer.DreamSettings
import net.seilent.funeplayer.HomeRole
import net.seilent.funeplayer.PlayerLink
import net.seilent.funeplayer.R
import net.seilent.funeplayer.client.Artists
import net.seilent.funeplayer.client.LyricFetch
import net.seilent.funeplayer.client.Photos
import net.seilent.funeplayer.client.Scans
import net.seilent.funekit.api.Busy
import net.seilent.funekit.api.Disconnected
import net.seilent.funekit.api.Eq
import net.seilent.funekit.api.Expired
import net.seilent.funekit.api.FailFast
import net.seilent.funekit.api.Library
import net.seilent.funekit.api.Listing
import net.seilent.funekit.api.Lyrics
import net.seilent.funekit.api.PlayModes
import net.seilent.funekit.api.PlayPrefs
import net.seilent.funekit.api.PlayThrough
import net.seilent.funekit.api.Player
import net.seilent.funekit.api.Refused
import net.seilent.funekit.api.Row
import net.seilent.funekit.api.ScanProgress
import net.seilent.funekit.api.ScrobbleService
import net.seilent.funekit.api.ScrobbleView
import net.seilent.funekit.api.Scrobbling
import net.seilent.funekit.api.Settings
import net.seilent.funekit.api.engine.EqView
import net.seilent.funekit.api.engine.Output
import net.seilent.funekit.api.engine.Outputs
import net.seilent.funekit.api.engine.Root
import net.seilent.funekit.api.engine.Sound
import net.seilent.funekit.artist.ArtPicks
import net.seilent.funekit.artist.Names
import net.seilent.funekit.artist.PickLink
import net.seilent.funekit.core.SleepLeft
import net.seilent.funekit.kit.motion.Overlay
import net.seilent.funekit.screens.host.NpKeyVerb
import net.seilent.funekit.screens.host.TypedAsk
import net.seilent.funeplayer.donate
import net.seilent.funeplayer.engine.Photos.Companion.FETCHED
import net.seilent.funeplayer.engine.Photos.Companion.PLACEHOLDERS
import net.seilent.funekit.screens.music.MusicSource
import net.seilent.funeplayer.ui.settings.ActSheet
import net.seilent.funeplayer.ui.settings.AppOffers
import net.seilent.funeplayer.ui.settings.ArtTarget
import net.seilent.funeplayer.ui.settings.CardSpace
import net.seilent.funeplayer.ui.settings.Look
import net.seilent.funeplayer.ui.settings.Offered
import net.seilent.funeplayer.ui.settings.SettingKey
import net.seilent.funeplayer.ui.settings.SettingsAct
import net.seilent.funeplayer.ui.settings.SettingsApp
import net.seilent.funeplayer.ui.settings.SettingsHome
import net.seilent.funeplayer.ui.settings.SettingsBlock
import net.seilent.funeplayer.ui.settings.SettingsCredit
import net.seilent.funeplayer.ui.settings.SettingsFolder
import net.seilent.funeplayer.ui.settings.SettingsInfo
import net.seilent.funeplayer.ui.settings.SettingsPick
import net.seilent.funeplayer.ui.settings.MOVE_DOWN
import net.seilent.funeplayer.ui.settings.MOVE_UP
import net.seilent.funeplayer.ui.settings.PASTE_LINK
import net.seilent.funeplayer.ui.settings.SOURCE_KEYS
import net.seilent.funeplayer.ui.settings.sourceWords
import net.seilent.funeplayer.ui.settings.SettingsSource
import net.seilent.funeplayer.ui.settings.SettingsUse
import net.seilent.funeplayer.ui.settings.BUSY
import net.seilent.funeplayer.ui.settings.UPDATE_APP
import net.seilent.funeplayer.ui.settings.UpdateView
import net.seilent.funeplayer.ui.settings.aboutSheet
import net.seilent.funeplayer.ui.settings.artistsSheet
import net.seilent.funeplayer.ui.settings.blockedSheet
import net.seilent.funeplayer.ui.settings.clearSheet
import net.seilent.funeplayer.ui.settings.creditsSheet
import net.seilent.funeplayer.ui.settings.dopWarning
import net.seilent.funeplayer.ui.settings.downloadSheet
import net.seilent.funeplayer.ui.settings.eqValue
import net.seilent.funeplayer.ui.settings.rebuildSheet
import net.seilent.funeplayer.ui.settings.foldersSheet
import net.seilent.funeplayer.ui.settings.hiddenAppsSheet
import net.seilent.funeplayer.ui.settings.loadingSheet
import net.seilent.funeplayer.ui.settings.lookPick
import net.seilent.funeplayer.ui.settings.noPhotoSheet
import net.seilent.funeplayer.ui.settings.outputOf
import net.seilent.funeplayer.ui.settings.photoSheet
import net.seilent.funeplayer.ui.settings.photoVerbs
import net.seilent.funeplayer.ui.settings.pickOf
import net.seilent.funeplayer.ui.settings.pickSheet
import net.seilent.funeplayer.ui.settings.pickedRowSheet
import net.seilent.funeplayer.ui.settings.pickedSheet
import net.seilent.funeplayer.ui.settings.pickedMadeUp
import net.seilent.funeplayer.ui.settings.pickedOutput
import net.seilent.funeplayer.ui.settings.pickedResume
import net.seilent.funeplayer.ui.settings.pickedThrough
import net.seilent.funeplayer.ui.settings.removeFoldersSheet
import net.seilent.funeplayer.ui.settings.removeSheet
import net.seilent.funeplayer.ui.settings.scrobbleSheet
import net.seilent.funeplayer.ui.settings.showAppSheet
import net.seilent.funeplayer.ui.settings.entrySheet
import net.seilent.funeplayer.ui.settings.homeEntriesSheet
import net.seilent.funeplayer.ui.settings.removeEntrySheet
import net.seilent.funeplayer.ui.settings.sleepLeftMinutes
import net.seilent.funeplayer.ui.settings.sleepLeftMs
import net.seilent.funeplayer.ui.settings.sleepSheet
import net.seilent.funeplayer.ui.settings.sourceSheet
import net.seilent.funeplayer.ui.settings.throughSheet
import net.seilent.funeplayer.ui.settings.unblockSheet
import net.seilent.funeplayer.ui.settings.updateAsk
import net.seilent.funeplayer.ui.settings.updateSheet
import net.seilent.funeplayer.ui.settings.withPick
import net.seilent.funeplayer.ui.settings.withheldRows
import net.seilent.funeplayer.ui.settings.withheldSheet
import net.seilent.funeplayer.wire.Answer
import net.seilent.funeplayer.wire.ArtRow
import net.seilent.funeplayer.wire.ArtUse
import net.seilent.funeplayer.wire.ArtView
import net.seilent.funeplayer.wire.Call
import net.seilent.funeplayer.wire.PhotoCredit
import net.seilent.funeplayer.wire.PhotoRef
import net.seilent.funeplayer.wire.Reply
import java.util.concurrent.atomic.AtomicBoolean

data class SettingsFacts(val home: Boolean, val offered: Boolean, val dream: Boolean)

fun settingsFacts(context: Context): SettingsFacts = SettingsFacts(HomeRole.held(context), HomeRole.offered(context), DreamSettings.offered(context))

fun folderName(uri: String): String = Uri.parse(uri).lastPathSegment?.substringAfterLast(':')?.takeIf { it.isNotEmpty() } ?: uri

fun folders(roots: List<Root>): List<SettingsFolder> = roots.map { SettingsFolder(it.uri, folderName(it.uri), it.available) }

@Composable
fun rememberSettingsFacts(read: (Context) -> SettingsFacts = ::settingsFacts): SettingsFacts {
    val context = LocalContext.current
    var f by remember { mutableStateOf(read(context)) }
    LifecycleResumeEffect(Unit) {
        f = read(context)
        onPauseOrDispose {}
    }
    return f
}

private const val NO_BROWSER = "no browser"
private const val NOT_PRESENT = "folder not present"
private const val LISTS_PAGE = 1000
private const val CARD_MS = 1000L
private const val LINK_MAX = 2048
private const val KEY_MAX = 64
private const val READ_WRITE = Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION

private val noRoots = MutableStateFlow(emptyList<Root>())
private val noScan = MutableStateFlow(ScanProgress(false, 0, false))
private val noGeneration = MutableStateFlow(0L)
private val noSound = MutableStateFlow<Sound?>(null)
private val noOutputs = MutableStateFlow(Outputs())
private val noView = MutableStateFlow(ScrobbleView())
private val noFetch = MutableStateFlow(false)
private val noSources = MutableStateFlow(emptyList<Pair<String, Boolean>>())
private val noEq = MutableStateFlow(EqView())
private val noSleep = MutableStateFlow<Long?>(null)
private val noModes = MutableStateFlow(PlayPrefs())
private val noArtists = MutableStateFlow(true)
private val noArt = MutableStateFlow(ArtView())
private val noUpdate = MutableStateFlow(UpdateView())

private fun playingEq(headphones: Eq?, bluetooth: Eq?): Flow<EqView> =
    combine(headphones?.view ?: noEq, bluetooth?.view ?: noEq) { h, b -> if (b.playing) b else h }

@Composable
private fun sleepLeft(player: Player?): Int {
    val at by remember(player) { player?.state?.map { it.sleepAtNanos }?.distinctUntilChanged() ?: noSleep }.collectAsStateWithLifecycle(null)
    var now by remember { mutableLongStateOf(SystemClock.elapsedRealtimeNanos()) }
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    LaunchedEffect(at) {
        lifecycle.repeatOnLifecycle(Lifecycle.State.STARTED) {
            while (true) {
                now = SystemClock.elapsedRealtimeNanos()
                val left = sleepLeftMs(at, now)
                if (left <= 0) break
                delay(SleepLeft.nextDropMs(left) + 1)
            }
        }
    }
    return sleepLeftMinutes(at, now)
}

@Composable
fun rememberSettingsInfo(
    source: MusicSource?,
    asks: UsbAsks?,
    madeUp: String?,
    noBrowser: Boolean,
    log: (String) -> Unit = {},
    photos: Photos? = null,
    look: Look = Look(),
    navRow: Boolean = false,
    fetch: LyricFetch? = null,
    gestureRow: Boolean = false,
    hidden: List<SettingsApp> = emptyList(),
    homeEntries: List<SettingsHome> = emptyList(),
    offered: Offered = Offered(),
    update: AppUpdate? = null,
    artists: Artists? = null,
): SettingsInfo {
    val context = LocalContext.current
    val facts = rememberSettingsFacts()
    val lib = source?.library
    val roots by (lib?.roots ?: noRoots).collectAsStateWithLifecycle()
    val scanning by remember(lib) { (lib?.scan ?: noScan).map { it.running }.distinctUntilChanged() }.collectAsStateWithLifecycle(false)
    val notRead by remember(lib) { (lib?.scan ?: noScan).map { it.notRead }.distinctUntilChanged() }.collectAsStateWithLifecycle(0)
    val gen by (lib?.generation ?: noGeneration).collectAsStateWithLifecycle()
    val output by remember(source) { source?.player?.state?.map { it.takeIf { st -> st.playing }?.output }?.distinctUntilChanged() ?: flowOf(null) }.collectAsStateWithLifecycle(null)
    val noOutput by remember(source) { source?.player?.state?.map { it.noOutput }?.distinctUntilChanged() ?: flowOf(false) }.collectAsStateWithLifecycle(false)
    val st = source?.settings
    val sound by (st?.sound ?: noSound).collectAsStateWithLifecycle()
    val outputs by (st?.outputs ?: noOutputs).collectAsStateWithLifecycle()
    val eq by remember(source) { playingEq(source?.eq, source?.bluetoothEq).map(::eqValue).distinctUntilChanged() }
        .collectAsStateWithLifecycle(eqValue(EqView()))
    val correction by remember(source) {
        playingEq(source?.correction, source?.bluetoothCorrection).map(::eqValue).distinctUntilChanged()
    }.collectAsStateWithLifecycle(eqValue(EqView()))
    val view by remember(source) { (source?.scrobbling?.view ?: noView).map { shownScrobble(it) }.distinctUntilChanged() }.collectAsStateWithLifecycle(ScrobbleView())
    val lyrics by (source?.lyrics?.fetch ?: noFetch).collectAsStateWithLifecycle()
    val photo by (photos?.on ?: noFetch).collectAsStateWithLifecycle()
    val sources by (fetch?.sources ?: noSources).collectAsStateWithLifecycle()
    val art by (photos?.art ?: noArt).collectAsStateWithLifecycle()
    val photoRev by (photos?.revision ?: noGeneration).collectAsStateWithLifecycle()
    val left = sleepLeft(source?.player)
    val play by (source?.modes?.prefs ?: noModes).collectAsStateWithLifecycle()
    val byAlbum by (artists?.byAlbum ?: noArtists).collectAsStateWithLifecycle()
    val updateView by remember(update) { (update?.view ?: noUpdate).map { it.copy(got = 0) }.distinctUntilChanged() }.collectAsStateWithLifecycle(UpdateView())
    val usbAsk = remember(context) { context.resources.getBoolean(R.bool.usb_ask_offered) }
    val logNow by rememberUpdatedState(log)
    var songs by remember { mutableIntStateOf(-1) }
    LaunchedEffect(lib, gen) {
        val l = lib ?: return@LaunchedEffect
        if (gen <= 0L) return@LaunchedEffect
        try {
            songs = l.view(gen).page(Listing.Songs, 0, 0).total
        } catch (e: Disconnected) {
            logNow("songs: ${e.message}")
        } catch (e: Busy) {
            logNow("songs: ${e.message}")
        } catch (e: Expired) {
            logNow("songs: ${e.message}")
        }
    }
    var usage by remember { mutableStateOf<Answer.ArtUsage?>(null) }
    LaunchedEffect(photos, photo, art.revision, photoRev) {
        val p = photos ?: return@LaunchedEffect
        if (!photo) return@LaunchedEffect
        try {
            usage = p.usage()
        } catch (e: Disconnected) {
            logNow("art usage: ${e.message}")
        } catch (e: Busy) {
            logNow("art usage: ${e.message}")
        } catch (e: Expired) {
            logNow("art usage: ${e.message}")
        }
    }
    val shown = if (noBrowser && view.lastFmNote.isEmpty()) view.copy(lastFmNote = NO_BROWSER) else view
    return SettingsInfo(
        folders(roots),
        scanning,
        songs,
        BuildConfig.VERSION_NAME,
        facts.home,
        facts.offered,
        output,
        outputs,
        sound.takeIf { gen > 0L },
        usbAsk && asks != null,
        asks?.micOff == true,
        eq,
        shown,
        lyrics,
        madeUp,
        notRead,
        photo,
        look,
        left,
        source?.player?.caps?.sleep == true,
        play.takeIf { source?.modes != null },
        correction,
        Build.VERSION.SDK_INT < Build.VERSION_CODES.Q || facts.home,
        Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU,
        navRow,
        sources,
        gestureRow,
        photoSources = art.sources.map { s -> SettingsSource(s.id, s.label, s.on, s.key, usage?.sources?.get(s.id)?.let(::useOf)) },
        blocked = art.blocked,
        cache = usage?.total?.let(::useOf),
        picked = art.picked,
        noOutput = noOutput,
        dreamRow = facts.dream,
        hidden = hidden,
        homeEntries = homeEntries,
        offered = offered,
        update = updateView.takeIf { update != null },
        artists = byAlbum.takeIf { artists != null },
    )
}

fun shownScrobble(v: ScrobbleView): ScrobbleView = v.copy(queued = 0, signingIn = false)

fun creditOf(c: PhotoCredit): SettingsCredit = SettingsCredit(c.name, listOf(c.credit, c.license).filter { it.isNotEmpty() }.joinToString(", "), c.page)

fun useOf(u: ArtUse): SettingsUse = SettingsUse(u.photos, u.bytes)

fun blockOf(r: ArtRow): SettingsBlock = SettingsBlock(r.name, r.line, r.key, r.at, r.wrong)

fun pickRowOf(r: ArtRow): SettingsPick = SettingsPick(r.name, r.line, r.key, r.at, r.kind, r.line == ArtRow.BROKEN)

fun rowOf(p: SettingsPick): ArtRow = ArtRow(p.name, p.line, p.key, p.at, p.kind)

class SettingsActs(
    private val run: (suspend () -> Unit) -> Unit,
    private val lasting: (suspend () -> Unit) -> Unit,
    private val later: (suspend () -> Unit) -> Unit = run,
    private val library: () -> Library?,
    private val info: () -> SettingsInfo,
    private val open: (ActSheet, Boolean) -> Overlay?,
    private val tree: () -> Unit,
    private val grant: (Uri, Boolean) -> Unit,
    private val canWrite: (Uri) -> Boolean = { false },
    private val home: () -> Unit,
    private val dream: () -> Boolean,
    private val donate: () -> Unit,
    private val settings: () -> Settings? = { null },
    private val scrobbling: () -> Scrobbling? = { null },
    private val lyrics: () -> Lyrics? = { null },
    private val photos: () -> Photos? = { null },
    private val fetch: () -> LyricFetch? = { null },
    private val usb: (Sound) -> Unit = {},
    private val warned: (String) -> Boolean = { false },
    private val warn: (String) -> Unit = {},
    private val pushEq: () -> Unit = {},
    private val pushCorrection: () -> Unit = {},
    private val browse: (String) -> Boolean = { false },
    private val noBrowser: (Boolean) -> Unit = {},
    private val clip: () -> String = { "" },
    private val madeUp: (String) -> Unit = {},
    private val look: (Map<String, String>) -> Unit = {},
    private val log: (String) -> Unit = {},
    private val player: () -> Player? = { null },
    private val reopen: (Overlay, ActSheet, (Int) -> Boolean) -> Boolean = { _, _, _ -> false },
    private val modes: () -> PlayModes? = { null },
    private val scans: () -> Scans? = { null },
    private val rescanPage: (Long, Long) -> Unit = { _, _ -> },
    private val toast: (String, String) -> Unit = { _, _ -> },
    private val card: suspend () -> CardSpace? = { null },
    private val fits: (String, String) -> Boolean = { _, _ -> true },
    private val browseArt: (ArtTarget) -> Unit = {},
    private val gallery: suspend () -> GalleryRead.Staged? = { null },
    private val offered: suspend (Overlay, ArtTarget, Reply.Offers?, Boolean) -> Unit = { _, _, _, _ -> },
    private val typed: (TypedAsk) -> Boolean = { false },
    private val showApp: (String) -> Unit = {},
    private val editEntry: (String) -> Boolean = { false },
    private val moveEntry: (String, Int) -> Unit = { _, _ -> },
    private val removeEntry: (String) -> Unit = {},
    private val withheld: () -> Unit = {},
    private val overlay: () -> Overlay? = { null },
    private val update: () -> AppUpdate? = { null },
    private val artists: () -> Artists? = { null },
) {
    private enum class Live { Sleep, Lists, About, Update }

    private val opened = AtomicBoolean(false)
    private var shown = 0
    private var live: Pair<Overlay, Live>? = null
    private var owed: ActSheet? = null
    private var listsOwed = false
    private var heldRef: PhotoRef? = null
    private var heldTrack: Long? = null
    private var heldTitle = ""
    private var targets: List<ArtTarget> = emptyList()
    private var target: ArtTarget? = null
    private var aboutCard: CardSpace? = null

    private fun show(sh: ActSheet, kind: Live? = null, unprompted: Boolean = false) {
        shown++
        val o = open(sh, unprompted)
        live = if (kind != null && o != null) o to kind else null
        owed = null
    }

    private fun gone(o: Overlay): Boolean = o.closing || (o.start > 0L && overlay() !== o)

    private fun relive(o: Overlay, sh: ActSheet) {
        owed = null
        if (reopen(o, sh) { i -> picked(sh, i) }) return
        if (gone(o)) live = null else owed = sh
    }

    fun overlayChanged() {
        val (o, _) = live ?: return
        if (gone(o)) {
            live = null
            owed = null
            return
        }
        owed?.let { relive(o, it) }
    }

    private fun entry(ask: TypedAsk) {
        if (typed(ask)) shown++
    }

    fun sleepChanged() {
        val (o, kind) = live ?: return
        if (kind != Live.Sleep) return
        relive(o, sleepSheet(info(), false))
    }

    fun updateChanged() {
        val (o, kind) = live ?: return
        val sh = when (kind) {
            Live.Update -> info().update?.let(::updateSheet)
            Live.About -> aboutSheet(info().copy(card = aboutCard), fits)
            else -> null
        } ?: return
        relive(o, sh)
    }

    fun updateHeld(up: Overlay?): Boolean {
        val (o, kind) = live ?: return false
        return kind == Live.Update && o === up && !o.closing && info().update?.holds == true
    }

    private fun lists(m: PlayModes) {
        show(throughSheet(null, m.prefs.value.list), Live.Lists)
        readLists(m)
    }

    private fun readLists(m: PlayModes) {
        val l = library() ?: return
        listsOwed = false
        run {
            val rows = try {
                playlists(l)
            } catch (e: Disconnected) {
                listsOwed = true
                return@run log("playlists: ${e.message}")
            } catch (e: Busy) {
                listsOwed = true
                return@run log("playlists: ${e.message}")
            }
            val (o, kind) = live ?: return@run
            if (kind != Live.Lists) return@run
            relive(o, throughSheet(rows, m.prefs.value.list))
        }
    }

    private suspend fun playlists(l: Library): List<Row> {
        while (true) {
            try {
                val v = l.view()
                val first = v.page(Listing.Playlists, 0, LISTS_PAGE)
                val rows = first.rows.toMutableList()
                while (rows.size < first.total) {
                    val more = v.page(Listing.Playlists, rows.size, LISTS_PAGE).rows
                    if (more.isEmpty()) break
                    rows += more
                }
                return rows
            } catch (_: Expired) {
                continue
            }
        }
    }

    private fun about() = run {
        aboutCard = card()
        show(aboutSheet(info().copy(card = aboutCard), fits), Live.About)
        val mine = live?.first ?: return@run
        while (true) {
            delay(CARD_MS)
            if (live?.first !== mine) return@run
            if (gone(mine)) {
                live = null
                return@run
            }
            val next = card()
            if (next == aboutCard) continue
            aboutCard = next
            relive(mine, aboutSheet(info().copy(card = next), fits))
        }
    }

    fun libraryChanged() {
        if (!listsOwed || live?.second != Live.Lists) return
        modes()?.let { readLists(it) }
    }

    private fun through(prefs: (PlayPrefs) -> PlayPrefs) {
        val m = modes() ?: return
        feature("play through") { m.set(prefs(m.prefs.value)) }
    }

    private fun sleep(minutes: Int) {
        val p = player() ?: return
        if (minutes == 0 && info().sleepLeft <= 0) return
        feature("sleep timer") { p.sleep(minutes) }
    }

    private fun rescan() {
        val s = scans() ?: return log("rescan: no player")
        val l = library() ?: return
        val link = s.link.value
        val now = l.scan.value
        if (now.done < now.asked) return pushRescan("rescan", now.asked, link)
        write("rescan") { pushRescan("rescan", s.rescan(), link) }
    }

    fun rebuildAsk() {
        if (!folderOut(info().folders)) show(rebuildSheet())
    }

    private fun rebuild() {
        if (folderOut(info().folders)) return
        val s = scans() ?: return log("rebuild: no player")
        val link = s.link.value
        run {
            try {
                pushRescan("rebuild", s.rebuild(), link)
            } catch (e: Disconnected) {
                log("rebuild: ${e.message}")
            } catch (_: Refused) {
                toast(NOT_PRESENT, folders(library()?.roots?.value.orEmpty()).firstOrNull { !it.available }?.name.orEmpty())
            }
        }
    }

    private fun folderOut(folders: List<SettingsFolder>): Boolean {
        val out = folders.firstOrNull { !it.available } ?: return false
        toast(NOT_PRESENT, out.name)
        return true
    }

    private fun pushRescan(what: String, n: Long, link: Long) {
        if (scans()?.link?.value == link) rescanPage(n, link) else log("$what: player changed")
    }

    private fun write(what: String, block: suspend () -> Unit) = run {
        try {
            block()
        } catch (e: Disconnected) {
            log("$what: ${e.message}")
        }
    }

    private fun offer(what: String, go: (suspend () -> Unit) -> Unit = run, block: suspend () -> Unit) =
        go { whenOffered(log, what, block) }

    private fun feature(what: String, go: (suspend () -> Unit) -> Unit = run, block: suspend () -> Unit) = go {
        try {
            block()
        } catch (e: Disconnected) {
            log("$what: ${e.message}")
        } catch (e: Refused) {
            log("$what: ${e.message}")
        }
    }

    fun act(a: SettingsAct, unprompted: Boolean = false) {
        when (a) {
            SettingsAct.Folders -> show(foldersSheet(info()))
            SettingsAct.About -> about()
            SettingsAct.AddFolder -> tree()
            is SettingsAct.AskRemove -> show(removeSheet(a.folder))
            SettingsAct.RemoveFolders -> show(removeFoldersSheet(info()))
            is SettingsAct.RemoveFolder -> library()?.let { l -> write("remove folder") { l.removeRoot(a.uri) } }
            SettingsAct.Rescan -> rescan()
            SettingsAct.Rebuild -> rebuild()
            SettingsAct.HomeRole -> home()
            SettingsAct.ScreenSaver -> if (!dream()) log("screen saver: no page")
            SettingsAct.Donate -> donate()
            is SettingsAct.Value -> value(a.key)
            is SettingsAct.Pick -> pick(a.key, a.i)
            SettingsAct.UsbAsk -> settings()?.let { st -> if (st.outputs.value.dac != null && st.outputs.value.asks) usb(st.sound.value) }
            SettingsAct.OpenEq -> pushEq()
            SettingsAct.OpenCorrection -> pushCorrection()
            is SettingsAct.SignIn -> signIn(a.service)
            is SettingsAct.SignOut -> scrobbling()?.let { sc -> feature("sign out") { sc.signOut(a.service) } }
            SettingsAct.SendDsd -> settings()?.let { st ->
                warn(st.outputs.value.dac ?: "")
                offer("dsd output") { st.setDop(true) }
            }
            SettingsAct.Credits -> photos()?.let { p -> feature("art credits") { show(creditsSheet(p.credits().map(::creditOf))) } }
            is SettingsAct.Page -> if (!browse(a.url)) log("art credits: no browser")
            SettingsAct.Line -> Unit
            is SettingsAct.Sleep -> sleep(a.minutes)
            is SettingsAct.ThroughList -> through { it.copy(through = PlayThrough.Playlist, list = a.list) }
            is SettingsAct.Source -> info().photoSources.let { all ->
                val at = all.indexOfFirst { it.id == a.id }
                if (at >= 0) show(sourceSheet(all[at], at, all.size, !info().offered.fetch))
            }
            is SettingsAct.SourceOn -> sourceOn(a.id, a.on)
            is SettingsAct.MoveSource -> moveSource(a.id, a.by)
            is SettingsAct.ClearAsk -> clearAsk(a.source)
            is SettingsAct.Clear -> photos()?.let { p -> feature("clear photos") { p.clear(a.source) } }
            SettingsAct.Blocked -> photos()?.let { p -> feature("blocked") { show(blockedSheet(p.lists().blocked.map(::blockOf))) } }
            is SettingsAct.AskUnblock -> show(unblockSheet(a.block))
            is SettingsAct.Unblock -> photos()?.let { p ->
                val b = a.block
                feature("unblock") { p.unblock(ArtRow(b.name, b.line, b.key, b.at, if (b.wrong) ArtRow.REJECT else ArtRow.BLOCK)) }
            }
            is SettingsAct.Block -> block(a.wrong)
            SettingsAct.PickImage -> pickImage()
            SettingsAct.UndoPick -> undoPick()
            is SettingsAct.PickArtist -> targets.getOrNull(a.i)?.let(::pickFor)
            SettingsAct.BrowseArt -> target?.let(browseArt)
            SettingsAct.GalleryArt -> target?.let { t ->
                resolving(t, false) { p ->
                    when (val g = gallery()) {
                        is GalleryRead.Staged.Ok -> p.gallery(g.name, t.name)
                        GalleryRead.Staged.NotImage -> Reply.Offers(0, emptyList(), PickLink.NOT_IMAGE)
                        null -> null
                    }
                }
            }
            SettingsAct.CancelPick -> cancelPick()
            SettingsAct.Picked -> photos()?.let { p -> feature("picked") { show(pickedSheet(p.lists().picked.map(::pickRowOf))) } }
            is SettingsAct.AskPicked -> show(pickedRowSheet(a.pick, !info().offered.fetch))
            is SettingsAct.UndoRow -> photos()?.let { p -> feature("undo pick") { p.undoPick(rowOf(a.pick)) } }
            is SettingsAct.TryAgain -> photos()?.let { p -> feature("try again") { p.tryAgain(rowOf(a.pick)) } }
            SettingsAct.PasteLink -> target?.let { t -> entry(TypedAsk(PASTE_LINK, "", true, "", "", 0, 1, LINK_MAX, { null }, { link(t, it.trim(), false) })) }
            is SettingsAct.AskKey -> photos()?.let { p ->
                entry(TypedAsk(a.title, "", true, "", "", 0, 1, KEY_MAX, { null }, { k -> k.trim().takeIf { it.isNotEmpty() }?.let { t -> feature("photo key") { p.setKey(t) } } }))
            }
            SettingsAct.ClearKey -> photos()?.let { p -> feature("photo key") { p.setKey("") } }
            SettingsAct.HiddenApps -> info().hidden.takeIf { it.isNotEmpty() }?.let { show(hiddenAppsSheet(it)) }
            is SettingsAct.AskShow -> show(showAppSheet(a.app))
            is SettingsAct.ShowApp -> showApp(a.key)
            SettingsAct.HomeEntries -> info().homeEntries.takeIf { it.isNotEmpty() }?.let { show(homeEntriesSheet(it)) }
            is SettingsAct.EntrySheet -> info().homeEntries.let { all ->
                val at = all.indexOfFirst { it.key == a.entry.key }
                if (at >= 0) show(entrySheet(all[at], at, all.size))
            }
            is SettingsAct.EditEntry -> if (editEntry(a.key)) shown++
            is SettingsAct.MoveEntry -> moveEntry(a.key, a.by)
            is SettingsAct.AskRemoveEntry -> show(removeEntrySheet(a.entry))
            is SettingsAct.RemoveEntry -> removeEntry(a.key)
            SettingsAct.Withheld -> withheld()
            is SettingsAct.Word -> set(a.key, a.word)
            SettingsAct.Update -> info().update?.let { v ->
                show(updateSheet(v), Live.Update, unprompted)
                update()?.check()
            }
            SettingsAct.UpdateCheck -> update()?.let { u -> if (!u.check()) toast(UPDATE_APP, BUSY) }
            SettingsAct.UpdateAsk -> info().update?.let { v ->
                if (v.downloading) show(downloadSheet(v)) else if (v.newer == true && !v.holds) show(updateAsk(v))
            }
            SettingsAct.UpdateInstall -> update()?.let { u ->
                u.install()
                show(updateSheet(u.view.value, onRelease = true), Live.Update)
            }
            SettingsAct.UpdateCancel -> update()?.let { u ->
                u.cancel()
                show(updateSheet(u.view.value, onRelease = true), Live.Update)
            }
        }
    }

    fun held(ref: PhotoRef?, track: Long? = null, tagged: String = ""): Boolean {
        val p = photos()
        heldTrack = track
        heldTitle = tagged.trim()
        if (ref != null && ref.crc != 0L && ref.name.isNotBlank()) {
            heldRef = ref
            show(photoSheet(ref.name, ref.source, ref.credit, !ref.card, ref.wrong, p != null && track != null, ref.picked))
            return true
        }
        heldRef = null
        if (p == null || track == null || heldTitle.isEmpty() || heldTitle.lowercase() in PLACEHOLDERS) return false
        feature("pick image") {
            targets = artistTargets(p, track)
            if (targets.isNotEmpty()) show(noPhotoSheet(heldTitle))
        }
        return true
    }

    fun keyArt(ref: PhotoRef?): List<NpKeyVerb> {
        if (ref == null || ref.crc == 0L || ref.name.isBlank() || photos() == null) return emptyList()
        return photoVerbs(!ref.card, ref.wrong).mapNotNull { (word, a) ->
            (a as? SettingsAct.Block)?.let { b ->
                NpKeyVerb(word) {
                    heldRef = ref
                    block(b.wrong)
                }
            }
        }
    }

    fun tile(t: ArtTarget, session: Long, n: Int) = resolving(t, true) { p -> p.offer(session, n, t.name) }

    fun link(t: ArtTarget, text: String, browse: Boolean) = resolving(t, browse) { p -> p.link(text, t.name) }

    private suspend fun artistTargets(p: Photos, track: Long): List<ArtTarget> {
        val a = p.pickFor(track)
        return a.names.mapIndexed { i, n -> ArtTarget(n, a.mbids.getOrNull(i)?.ifEmpty { null }) }
    }

    private fun pickImage() {
        val p = photos() ?: return
        val track = heldTrack ?: return
        val ref = heldRef
        if (ref != null) {
            feature("pick image") {
                pickFor(artistTargets(p, track).firstOrNull { Names.fold(it.name) == Names.fold(ref.name) } ?: ArtTarget(ref.name, null))
            }
            return
        }
        when (targets.size) {
            0 -> Unit
            1 -> pickFor(targets.single())
            else -> show(artistsSheet(heldTitle, targets.map { it.name }))
        }
    }

    private fun pickFor(t: ArtTarget) {
        target = t
        show(pickSheet(t.name, !info().offered.fetch))
    }

    private fun undoPick() {
        val r = heldRef ?: return
        val p = photos() ?: return
        val key = r.id.removePrefix(FETCHED).substringBeforeLast(' ')
        feature("undo pick") { p.lists().picked.firstOrNull { ArtPicks.PREFIX + it.key == key }?.let { p.undoPick(it) } }
    }

    private fun cancelPick() {
        val p = photos() ?: return
        feature("cancel pick") { p.stop(Call.ArtStop.OFFER) }
    }

    private fun resolving(t: ArtTarget, browse: Boolean, get: suspend (Photos) -> Reply.Offers?) {
        val p = photos() ?: return
        shown++
        live = null
        val o = open(loadingSheet(t.name), false) ?: return
        o.back = {
            cancelPick()
            false
        }
        run {
            val r = try {
                get(p)
            } catch (e: Disconnected) {
                log("pick image: ${e.message}")
                null
            } catch (e: Refused) {
                log("pick image: ${e.message}")
                null
            }
            offered(o, t, r, browse)
        }
    }

    private fun block(wrong: Boolean) {
        val r = heldRef ?: return
        val p = photos() ?: return
        feature(if (wrong) "wrong artist" else "block image") { p.block(r, wrong)?.let { toast(it, r.name) } }
    }

    private fun sourceOn(id: String, on: Boolean) {
        val p = photos() ?: return
        val all = info().photoSources
        val s = all.firstOrNull { it.id == id } ?: return
        if (s.on == on) return
        feature("photo source") { p.setSources(all.map { it.id }, all.filter { if (it.id == id) on else it.on }.map { it.id }) }
        if (!on && (s.use?.photos ?: 0) > 0) show(clearSheet(s, s.use))
    }

    private fun moveSource(id: String, by: Int) {
        val p = photos() ?: return
        val all = info().photoSources
        val i = all.indexOfFirst { it.id == id }
        val j = i + by
        if (i < 0 || j !in all.indices) return
        val order = all.map { it.id }.toMutableList().apply { add(j, removeAt(i)) }
        feature("photo source") { p.setSources(order, all.filter { it.on }.map { it.id }) }
    }

    private fun clearAsk(source: String?) {
        val p = photos() ?: return
        val s = source?.let { id -> info().photoSources.firstOrNull { it.id == id } ?: return }
        feature("clear cache") {
            val u = p.usage()
            show(clearSheet(s, (if (s == null) u.total else u.sources[s.id])?.let(::useOf)))
        }
    }

    private fun value(key: SettingKey) {
        val i = info()
        when (key) {
            SettingKey.LastFm -> show(scrobbleSheet(ScrobbleService.LastFm, i))
            SettingKey.ListenBrainz -> show(scrobbleSheet(ScrobbleService.ListenBrainz, i))
            SettingKey.Sleep -> show(sleepSheet(i, true), Live.Sleep)
            else -> Unit
        }
    }

    private fun pick(key: SettingKey, i: Int) {
        when (key) {
            SettingKey.Output -> pickOutput(pickedOutput(info(), i))
            SettingKey.DsdOutput -> {
                val st = settings() ?: return
                if (i != 0) {
                    offer("dsd output") { st.setDop(false) }
                } else if (warned(st.outputs.value.dac ?: "")) {
                    offer("dsd output") { st.setDop(true) }
                } else {
                    show(dopWarning())
                }
            }
            SettingKey.LyricsOnline -> lyrics()?.let { l -> feature("lyrics online") { l.setFetch(i == 1) } }
            SettingKey.ArtistPhoto -> photos()?.let { p -> feature("artist photo", lasting) { p.setOn(i == 1) } }
            SettingKey.LastFm -> scrobbling()?.let { sc -> feature("scrobbling") { sc.enable(ScrobbleService.LastFm, i == 1) } }
            SettingKey.ListenBrainz -> scrobbling()?.let { sc -> feature("scrobbling") { sc.enable(ScrobbleService.ListenBrainz, i == 1) } }
            SettingKey.MadeUp -> pickedMadeUp(i)?.takeIf { it != info().madeUp }?.let(madeUp)
            SettingKey.Accent, SettingKey.Clock, SettingKey.BatteryPercent, SettingKey.StatusVolume, SettingKey.Quickplay, SettingKey.ScreenLock, SettingKey.Saver, SettingKey.SaverLyricsScene, SettingKey.SaverBlur,
            SettingKey.NowPlayingWhenIdle, SettingKey.OnWhileCharging, SettingKey.OnWhilePlaying, SettingKey.NavBar, SettingKey.Gestures, SettingKey.Background,
            SettingKey.LyricsStyle, SettingKey.NoSynced,
            -> lookPick(key, i)?.let(look)
            SettingKey.Artists -> artists()?.let { a -> feature("artists") { a.setByAlbum(i == 0) } }
            SettingKey.PlayThrough -> {
                val t = pickedThrough(i) ?: return
                val m = modes() ?: return
                if (t == PlayThrough.Playlist) lists(m) else through { it.copy(through = t) }
            }
            SettingKey.Resume -> {
                val r = pickedResume(i) ?: return
                val m = modes() ?: return
                feature("resume", lasting) { m.set(m.prefs.value.copy(resume = r)) }
            }
            else -> {
                val st = settings() ?: return
                val go = when (key) {
                    SettingKey.VolumeStep, SettingKey.PowerOnVolume, SettingKey.XFade -> lasting
                    else -> run
                }
                st.sound.value.withPick(key, i)?.let { then -> offer("sound", go) { st.update(then) } }
            }
        }
    }

    fun withheldOpen(key: SettingKey): Boolean {
        val i = info()
        if (key in withheldRows(i)) {
            withheld()
            return true
        }
        show(withheldSheet(key, i) ?: return false)
        return true
    }

    fun set(key: SettingKey, word: String): Boolean {
        if (key in SOURCE_KEYS) return source(key, word)
        if (key == SettingKey.Balance) return balance(word.toIntOrNull() ?: return false)
        if (key == SettingKey.Output) pickOutput(outputOf(word) ?: return false) else pick(key, pickOf(key, word) ?: return false)
        return true
    }

    private fun balance(b: Int): Boolean {
        val st = settings() ?: return false
        offer("balance") { st.update(st.sound.value.copy(balance = b)) }
        return true
    }

    private fun source(key: SettingKey, word: String): Boolean {
        val f = fetch() ?: return false
        val all = info().sources
        val at = SOURCE_KEYS.indexOf(key)
        val id = all.getOrNull(at)?.first ?: return false
        val i = sourceWords(at, all.size).indexOf(word)
        if (i < 0) return false
        feature("lyrics source") {
            when (word) {
                MOVE_UP -> f.moveSource(id, -1)
                MOVE_DOWN -> f.moveSource(id, 1)
                else -> f.setSource(id, i == 1)
            }
        }
        return true
    }

    private fun pickOutput(o: Output?) {
        val st = settings() ?: return
        if (o == null) return
        val now = st.sound.value
        if (o == now.output) return
        val then = now.copy(output = o)
        if (o == Output.Usb && st.outputs.value.asks) usb(then) else offer("output") { st.update(then) }
    }

    private fun signIn(service: ScrobbleService) {
        val sc = scrobbling() ?: return
        if (service == ScrobbleService.ListenBrainz) {
            val token = clip()
            if (token.isBlank()) return
            feature("sign in") { sc.listenBrainzToken(token) }
            return
        }
        feature("sign in") {
            val url = sc.lastFmStart() ?: return@feature
            val ok = browse(url)
            noBrowser(!ok)
            if (ok) opened.set(true)
        }
    }

    fun resumed() {
        val sc = scrobbling() ?: return
        if (opened.getAndSet(false)) feature("sign in") { sc.lastFmFinish() }
    }

    fun picked(sheet: ActSheet, i: Int): Boolean {
        val a = sheet.acts.getOrNull(i)
        if (a == SettingsAct.Line) return false
        if (a == SettingsAct.UpdateCheck) {
            act(a)
            return false
        }
        val before = shown
        if (a is SettingsAct.Pick && a.key == SettingKey.Output) pickOutput(pickedOutput(sheet, i)) else a?.let(::act)
        return shown == before
    }

    fun added(uri: Uri?) {
        if (uri == null) return
        val write = canWrite(uri)
        grant(uri, write)
        log(if (write) "add folder: $uri grant read write" else "add folder: $uri grant read")
        library()?.let { l ->
            later {
                try {
                    addWhenConnected(l, uri.toString())
                } catch (e: Disconnected) {
                    log("add folder: ${e.message}")
                } catch (e: Refused) {
                    log("add folder: ${e.message}")
                }
            }
        }
    }
}

private suspend fun addWhenConnected(l: Library, uri: String) {
    while (true) {
        try {
            l.addRoot(uri)
            return
        } catch (e: Disconnected) {
            connected(l)
        }
    }
}

private suspend fun connected(l: Library) {
    try {
        l.view().page(Listing.Queue, 0, 0)
    } catch (_: Busy) {
    }
}

internal suspend fun whenOffered(log: (String) -> Unit, what: String, block: suspend () -> Unit) {
    try {
        block()
    } catch (e: Disconnected) {
        log("$what: ${e.message}")
    } catch (e: IllegalArgumentException) {
        log("$what: ${e.message}")
    }
}

private fun setHome(context: Context, role: ActivityResultLauncher<Intent>) {
    val i = HomeRole.request(context)
    if (i == null) {
        HomeRole.settings(context)
        return
    }
    try {
        role.launch(i)
    } catch (e: ActivityNotFoundException) {
        HomeRole.settings(context)
    }
}

private fun browseUrl(context: Context, url: String): Boolean = try {
    CustomTabsIntent.Builder().build().launchUrl(context, Uri.parse(url))
    true
} catch (e: ActivityNotFoundException) {
    false
}

private fun clipText(context: Context): String {
    val clip = context.getSystemService(ClipboardManager::class.java)?.primaryClip
    return clip?.takeIf { it.itemCount > 0 }?.getItemAt(0)?.coerceToText(context)?.toString().orEmpty()
}

@Composable
fun rememberSettingsActs(
    scope: CoroutineScope,
    source: MusicSource?,
    info: SettingsInfo,
    open: (ActSheet, Boolean) -> Overlay?,
    asks: UsbAsks?,
    onMadeUp: (String) -> Unit = {},
    onNoBrowser: (Boolean) -> Unit = {},
    onEq: () -> Unit = {},
    onCorrection: () -> Unit = {},
    log: (String) -> Unit = {},
    photos: Photos? = null,
    fetch: LyricFetch? = null,
    onLook: (Map<String, String>) -> Unit = {},
    reopen: (Overlay, ActSheet, (Int) -> Boolean) -> Boolean = { _, _, _ -> false },
    scans: Scans? = null,
    onRescan: (Long, Long) -> Unit = { _, _ -> },
    toast: (String, String) -> Unit = { _, _ -> },
    fits: (String, String) -> Boolean = { _, _ -> true },
    onBrowseArt: (ArtTarget) -> Unit = {},
    offered: suspend (Overlay, ArtTarget, Reply.Offers?, Boolean) -> Unit = { _, _, _, _ -> },
    typed: (TypedAsk) -> Boolean = { false },
    onShowApp: (String) -> Unit = {},
    onEditEntry: (String) -> Boolean = { false },
    onMoveEntry: (String, Int) -> Unit = { _, _ -> },
    onRemoveEntry: (String) -> Unit = {},
    overlay: () -> Overlay? = { null },
    update: AppUpdate? = null,
    artists: Artists? = null,
): SettingsActs {
    val context = LocalContext.current
    val src by rememberUpdatedState(source)
    val now by rememberUpdatedState(info)
    val opener by rememberUpdatedState(open)
    val asker by rememberUpdatedState(asks)
    val made by rememberUpdatedState(onMadeUp)
    val note by rememberUpdatedState(onNoBrowser)
    val eqOpen by rememberUpdatedState(onEq)
    val correctionOpen by rememberUpdatedState(onCorrection)
    val logNow by rememberUpdatedState(log)
    val photoNow by rememberUpdatedState(photos)
    val fetchNow by rememberUpdatedState(fetch)
    val lookNow by rememberUpdatedState(onLook)
    val reopener by rememberUpdatedState(reopen)
    val scansNow by rememberUpdatedState(scans)
    val rescanOpen by rememberUpdatedState(onRescan)
    val toastNow by rememberUpdatedState(toast)
    val fitsNow by rememberUpdatedState(fits)
    val browseNow by rememberUpdatedState(onBrowseArt)
    val offeredNow by rememberUpdatedState(offered)
    val typedNow by rememberUpdatedState(typed)
    val showNow by rememberUpdatedState(onShowApp)
    val editNow by rememberUpdatedState(onEditEntry)
    val moveNow by rememberUpdatedState(onMoveEntry)
    val removeNow by rememberUpdatedState(onRemoveEntry)
    val overlayNow by rememberUpdatedState(overlay)
    val updateNow by rememberUpdatedState(update)
    val artistsNow by rememberUpdatedState(artists)
    val role = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { HomeRole.result(context, it.resultCode) }
    val acts = remember { arrayOfNulls<SettingsActs>(1) }
    val pick = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { acts[0]?.added(it) }
    val media = remember { arrayOfNulls<CompletableDeferred<Uri?>>(1) }
    val galleryPick = rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { media[0]?.complete(it) }
    val built = remember(context, scope) {
        SettingsActs(
            run = { b -> scope.launch(FailFast) { b() } },
            lasting = { b -> PlayerLink.scope.launch(FailFast) { b() } },
            later = { b -> scope.launch { b() } },
            library = { src?.library },
            info = { now },
            open = { sh, u -> opener(sh, u) },
            tree = { pick.launch(null) },
            grant = { uri, write -> context.contentResolver.takePersistableUriPermission(uri, if (write) READ_WRITE else Intent.FLAG_GRANT_READ_URI_PERMISSION) },
            canWrite = { context.checkUriPermission(it, Process.myPid(), Process.myUid(), Intent.FLAG_GRANT_WRITE_URI_PERMISSION) == PackageManager.PERMISSION_GRANTED },
            home = { setHome(context, role) },
            dream = { DreamSettings.open(context) },
            donate = { context.donate() },
            settings = { src?.settings },
            scrobbling = { src?.scrobbling },
            lyrics = { src?.lyrics },
            photos = { photoNow },
            fetch = { fetchNow },
            usb = { then -> src?.settings?.let { st -> asker?.tap(then, st.outputs.value) } },
            warned = { dopWarned(context, it) },
            warn = { markDopWarned(context, it) },
            pushEq = { eqOpen() },
            pushCorrection = { correctionOpen() },
            browse = { browseUrl(context, it) },
            noBrowser = { note(it) },
            clip = { clipText(context) },
            madeUp = { made(it) },
            look = { lookNow(it) },
            log = { logNow(it) },
            player = { src?.player },
            reopen = { o, sh, p -> reopener(o, sh, p) },
            modes = { src?.modes },
            scans = { scansNow },
            rescanPage = { n, link -> rescanOpen(n, link) },
            toast = { a, b -> toastNow(a, b) },
            card = { withContext(Dispatchers.IO) { cardSpace(context) { logNow(it) } } },
            fits = { t, v -> fitsNow(t, v) },
            browseArt = { browseNow(it) },
            gallery = {
                val d = CompletableDeferred<Uri?>()
                media[0]?.complete(null)
                media[0] = d
                try {
                    galleryPick.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly))
                } catch (e: ActivityNotFoundException) {
                    d.complete(null)
                }
                d.await()?.let { uri -> withContext(Dispatchers.IO) { GalleryRead.stage(context, uri) { logNow(it) } } }
            },
            offered = { o, t, r, b -> offeredNow(o, t, r, b) },
            typed = { typedNow(it) },
            showApp = { showNow(it) },
            editEntry = { editNow(it) },
            moveEntry = { k, by -> moveNow(k, by) },
            removeEntry = { removeNow(it) },
            withheld = { AppOffers.onWithheld?.invoke(context) ?: logNow("withheld: no host") },
            overlay = { overlayNow() },
            update = { updateNow },
            artists = { artistsNow },
        ).also { acts[0] = it }
    }
    val top = overlay()
    LaunchedEffect(built, top) { built.overlayChanged() }
    LaunchedEffect(built, info.sleepLeft) { built.sleepChanged() }
    LaunchedEffect(built, info.update) { built.updateChanged() }
    val gen by (source?.library?.generation ?: noGeneration).collectAsStateWithLifecycle()
    val listsRev by (source?.playlists?.revision ?: noGeneration).collectAsStateWithLifecycle()
    LaunchedEffect(built, gen, listsRev) { built.libraryChanged() }
    LifecycleResumeEffect(built) {
        built.resumed()
        onPauseOrDispose {}
    }
    return built
}
