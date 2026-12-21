package net.seilent.funeplayer.ui.settings

import net.seilent.funekit.core.SleepLeft
import net.seilent.funekit.gen.Tok
import net.seilent.funekit.kit.Accent
import net.seilent.funekit.kit.Ink
import net.seilent.funekit.kit.MenuForm
import net.seilent.funekit.api.Listing
import net.seilent.funekit.api.PlayPrefs
import net.seilent.funekit.api.PlayThrough
import net.seilent.funekit.api.PlayerState
import net.seilent.funekit.api.ResumeMode
import net.seilent.funekit.api.Row
import net.seilent.funekit.api.ScrobbleService
import net.seilent.funekit.api.ScrobbleView
import net.seilent.funekit.api.engine.Crossfeed
import net.seilent.funekit.api.engine.EqView
import net.seilent.funekit.api.engine.Format
import net.seilent.funekit.api.engine.Output
import net.seilent.funekit.api.engine.Outputs
import net.seilent.funekit.api.engine.Priority
import net.seilent.funekit.api.engine.ReplayGain
import net.seilent.funekit.api.engine.Sound
import net.seilent.funekit.api.engine.Tube
import net.seilent.funekit.screens.host.rowKey
import net.seilent.funekit.screens.music.hub.FAVORITES
import net.seilent.funekit.screens.music.hub.songsLabel
import net.seilent.funekit.screens.music.nowplaying.LyricsStyle
import net.seilent.funekit.screens.music.nowplaying.NoSynced
import net.seilent.funekit.screens.music.overlay.SheetKind
import net.seilent.funekit.screens.music.overlay.word
import net.seilent.funekit.screens.saver.KeepCharge
import net.seilent.funekit.screens.saver.SaverMode
import net.seilent.funekit.screens.settings.SettingFlag
import net.seilent.funekit.screens.settings.SettingKind
import net.seilent.funekit.screens.settings.SettingPivot
import net.seilent.funekit.screens.settings.SettingRow
import net.seilent.funekit.screens.settings.SettingSheet
import net.seilent.funeplayer.ui.eq.eqProfileText
import java.util.Locale
import java.util.concurrent.TimeUnit
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.roundToInt

const val OUTPUT = "output"
const val EFFECTS = "effects"
const val LIBRARY = "library"
const val DISPLAY = "display"
const val SCREENS = "screens"
const val SYSTEM = "system"
const val POWER = "power"
const val MADE_OFF = "off"
const val MADE_MAIN = "main"
const val MADE_HUGE = "huge"
const val MADE_DOWN = "down"
const val PASTE_LINK = "paste link"
const val NO_OUTPUT = "no audio output"

private val PIVOT_NAMES = listOf(OUTPUT, EFFECTS, LIBRARY, DISPLAY, SCREENS, POWER, "connect", SYSTEM)
private const val ON = "on"
private const val OFF = "off"
private const val SCANNING = "scanning"
private const val NOT_READ = "not read"
private const val NONE = "none"
private const val SIGN_IN = "sign in"
private const val SIGN_OUT = "sign out"
private const val ART_CREDITS = "art credits"
private const val NO_CREDITS = "no credits"
private const val BLOCK_PHOTO = "block photo"
private const val WRONG_ARTIST = "wrong artist"
private const val BLOCKED = "blocked"
private const val NO_BLOCKED = "no blocked photos"
private const val UNBLOCK = "unblock"
private const val PICK_PHOTO = "pick photo"
private const val UNDO_PICK = "undo pick"
private const val TRY_AGAIN = "try again"
private const val PICKED = "picked"
private const val NO_PICKED = "no picked photos"
private const val BROWSE = "browse"
private const val FROM_GALLERY = "from gallery"
private const val CANCEL = "cancel"
private const val CLEAR_CACHE = "clear cache"
private const val KEEP_CACHE = "keep cache"
private const val CLEAR_PHOTOS = "clear photos"
private const val KEEP_PHOTOS = "keep photos"
private const val NO_PHOTOS = "no photos"
private const val NO_KEY = "no key"
private const val KEY = "key"
private const val KEY_SET = "set"
private const val KEY_NOT_SET = "not set"
private const val CLEAR_KEY = "clear key"
private const val SOURCE_UP = "move up"
private const val SOURCE_DOWN = "move down"
private const val HIDDEN_APPS = "hidden apps"
private const val SHOW_ASK = "show app?"
private const val YES = "yes"
private const val NO = "no"
private const val HOME_ENTRIES = "home entries"
private const val EDIT_TEXT = "edit text"
private const val REMOVE_ENTRY_ASK = "remove entry?"
private const val LYRICS_STYLE = "lyrics style"
private const val HELD = "opens with the unlock"
private const val MV_HELD = "static mv opens with the unlock"
private const val ON_HELD = "on opens with the unlock"
private const val PICK_HELD = "paste link and browse open with the unlock"
private const val TRY_HELD = "try again opens with the unlock"
private const val USB_HELD = "usb direct opens with the unlock"
private const val HTTPS = "https://"
private const val MIN = "min"
private const val SLEEP = "sleep timer"
private const val PLAYLIST = "playlist"
private const val LAST = "last"
private const val CENTER = "center"
private const val LOADING = "loading"
private const val BITS16 = 16
private const val BITS24 = 24
private const val CARD = "card"
private const val MIB = 1048576L
private const val MB = 1000000L
private const val MB_HALF = 500000L
private const val GB_MB = 1000L
private const val TENTH = 100000000L
private const val TENTH_HALF = 50000000L
private const val TENTHS = 10L
private const val WIDTH_OFF = 100
private const val WIDTH_50 = 50
private const val WIDTH_75 = 75
private const val WIDTH_125 = 125
private const val WIDTH_150 = 150
private const val WIDTH_200 = 200

private val WIDTHS = listOf(WIDTH_OFF, WIDTH_50, WIDTH_75, WIDTH_125, WIDTH_150, WIDTH_200)
private val CROSSFEEDS = listOf(Crossfeed.Off to OFF, Crossfeed.Default to "default", Crossfeed.ChuMoy to "chu moy", Crossfeed.JanMeier to "jan meier")
private val TUBES = listOf(Tube.Off to OFF, Tube.Low to "low", Tube.Mid to "mid", Tube.High to "high")
private val GAINS = listOf(ReplayGain.Off to OFF, ReplayGain.Track to "track", ReplayGain.Album to "album")
private val OUTPUTS = listOf(Output.System to "android", Output.BitPerfect to "bit perfect", Output.Usb to "usb direct")
private val PRIORITIES = listOf(Priority.Newest to "newest", Priority.Usb to "usb dac", Priority.Bluetooth to "bluetooth")
private val MADE_UP = listOf(MADE_OFF, MADE_MAIN, MADE_HUGE, MADE_DOWN)
private val DOP_WORDS = listOf("dop", "pcm")
private val FETCH_WORDS = listOf(OFF, ON)
private val SOURCE_SHOWS = listOf(OFF, ON, NO_KEY)
private val SAVER_WORDS = SaverMode.entries.map { Look.word(it) }

private fun chargeWords(dock: Boolean): List<String> = KeepCharge.entries.filter { dock || it != KeepCharge.Dock }.map { Look.word(it) }
private val CLOCK_WORDS = Clock.entries.map { it.word }
private val STYLES = listOf(LyricsStyle.Text to "text", LyricsStyle.Mv to "static mv")
private val NO_SYNCED = listOf(NoSynced.Saver to "saver", NoSynced.Text to "text")

val accentHues: List<Int> = (0 until Tok.accent_hueCount.toInt()).map { it * Tok.accent_hueStep.toInt() }
private val ACCENT_WORDS = listOf(OFF) + accentHues.map { it.toString() }
private val THROUGH_WORDS = listOf(OFF, "folders", "albums", PLAYLIST, "library")
private val ARTISTS_WORDS = listOf("album artist", "track artist")
private val RESUME_WORDS = listOf(OFF, "track", "position")

const val MIC_OFF_NOTE = "microphone off"
const val MOVE_UP = "move up"
const val MOVE_DOWN = "move down"
val DOP_WARNING = listOf("a dac that cannot take dsd plays loud noise,", "and its own volume may not apply to dsd.", "tap here to send dsd")

fun tokenSteps(list: String): List<Int> = list.split(',').map { p -> p.trim().takeWhile { it.isDigit() || it == '-' }.toIntOrNull() ?: 0 }

val crossfadeSteps: List<Int> get() = tokenSteps(Tok.settings_crossfadeSteps)

val sleepSteps: List<Int> get() = tokenSteps(Tok.settings_sleepSteps)

val volumeSteps: List<Int> get() = tokenSteps(Tok.settings_volumeSteps)

val maxVolumeSteps: List<Int> get() = tokenSteps(Tok.settings_maxVolumeSteps)

val powerOnSteps: List<Int> get() = tokenSteps(Tok.settings_powerOnSteps)

val balanceLimit: Int get() = (Tok.settings_balanceMax / Tok.settings_balanceStep).roundToInt()

fun balanceText(b: Int): String {
    if (b == 0) return CENTER
    val db = abs(b) * Tok.settings_balanceStep
    val n = if (db.toInt().toFloat() == db) db.toInt().toString() else db.toString()
    return (if (b < 0) "l " else "r ") + n + " db"
}

fun sleepLeftMs(at: Long?, nowNanos: Long): Long = PlayerState(sleepAtNanos = at).sleepLeftMs(nowNanos)

fun sleepLeftMinutes(at: Long?, nowNanos: Long): Int = SleepLeft.minutes(sleepLeftMs(at, nowNanos))

fun sleepLeftWord(minutes: Int): String = "$minutes $MIN left"

fun offOr(v: Int, unit: String): String = if (v <= 0) OFF else "$v $unit"

data class SettingsFolder(val uri: String, val name: String, val available: Boolean)

data class SettingsCredit(val name: String, val value: String, val page: String)

data class CardSpace(val freeMib: Long, val totalMib: Long)

data class SettingsUse(val photos: Int, val bytes: Long)

data class SettingsSource(val id: String, val label: String, val on: Boolean, val key: Boolean? = null, val use: SettingsUse? = null)

data class SettingsBlock(val name: String, val line: String, val key: String, val at: Long, val wrong: Boolean)

data class SettingsPick(val name: String, val line: String, val key: String, val at: Long, val kind: String, val broken: Boolean)

data class ArtTarget(val name: String, val mbid: String?)

data class SettingsApp(val key: String, val name: String)

data class SettingsHome(val key: String, val text: String)

data class SettingsInfo(
    val folders: List<SettingsFolder> = emptyList(),
    val scanning: Boolean = false,
    val songs: Int = -1,
    val version: String = "",
    val homeHeld: Boolean = false,
    val homeOffered: Boolean = false,
    val output: Format? = null,
    val outputs: Outputs = Outputs(),
    val sound: Sound? = null,
    val usbAsk: Boolean = false,
    val micOff: Boolean = false,
    val eq: String = OFF,
    val scrobble: ScrobbleView = ScrobbleView(),
    val lyrics: Boolean = false,
    val madeUp: String? = null,
    val notRead: Int = 0,
    val photo: Boolean = false,
    val look: Look = Look(),
    val sleepLeft: Int = 0,
    val sleep: Boolean = false,
    val modes: PlayPrefs? = null,
    val correction: String = OFF,
    val lockRow: Boolean = false,
    val dock: Boolean = false,
    val navRow: Boolean = false,
    val sources: List<Pair<String, Boolean>> = emptyList(),
    val gestureRow: Boolean = false,
    val card: CardSpace? = null,
    val photoSources: List<SettingsSource> = emptyList(),
    val blocked: Int = 0,
    val cache: SettingsUse? = null,
    val picked: Int = 0,
    val noOutput: Boolean = false,
    val dreamRow: Boolean = false,
    val hidden: List<SettingsApp> = emptyList(),
    val homeEntries: List<SettingsHome> = emptyList(),
    val offered: Offered = Offered(),
    val update: UpdateView? = null,
    val artists: Boolean? = null,
)

enum class SettingKey {
    Output,
    UsbDac,
    Priority,
    VolumeStep,
    MaxVolume,
    PowerOnVolume,
    Balance,
    DsdOutput,
    SampleRate,
    Correction,
    Eq,
    Crossfeed,
    Tube,
    Width,
    ReplayGain,
    XFade,
    Folders,
    Rescan,
    DefaultHome,
    LastFm,
    ListenBrainz,
    LyricsOnline,
    MadeUp,
    About,
    ArtistPhoto,
    ArtCredits,
    Accent,
    Clock,
    BatteryPercent,
    StatusVolume,
    Quickplay,
    ScreenLock,
    Saver,
    OnWhileCharging,
    OnWhilePlaying,
    Sleep,
    PlayThrough,
    Resume,
    NavBar,
    LyricsSource1,
    LyricsSource2,
    Gestures,
    Background,
    PhotoCommons,
    PhotoDeezer,
    PhotoFanartTv,
    PhotoYouTube,
    ArtBlocked,
    ClearCache,
    ArtPicked,
    SaverBlur,
    SaverLyricsScene,
    ScreenSaver,
    LyricsStyle,
    NoSynced,
    HiddenApps,
    HomeEntries,
    NowPlayingWhenIdle,
    Artists,
}

val SOURCE_KEYS = listOf(SettingKey.LyricsSource1, SettingKey.LyricsSource2)

fun sourceWords(at: Int, size: Int): List<String> = listOf(OFF, ON) + listOfNotNull(MOVE_UP.takeIf { at > 0 }, MOVE_DOWN.takeIf { at < size - 1 })

sealed interface SettingsAct {
    data object Folders : SettingsAct

    data object About : SettingsAct

    data object AddFolder : SettingsAct

    data class AskRemove(val folder: SettingsFolder) : SettingsAct

    data object RemoveFolders : SettingsAct

    data class RemoveFolder(val uri: String) : SettingsAct

    data object Rescan : SettingsAct

    data object Rebuild : SettingsAct

    data object HomeRole : SettingsAct

    data object ScreenSaver : SettingsAct

    data object Donate : SettingsAct

    data class Value(val key: SettingKey) : SettingsAct

    data class Pick(val key: SettingKey, val i: Int) : SettingsAct

    data object UsbAsk : SettingsAct

    data object OpenEq : SettingsAct

    data object OpenCorrection : SettingsAct

    data class SignIn(val service: ScrobbleService) : SettingsAct

    data class SignOut(val service: ScrobbleService) : SettingsAct

    data object SendDsd : SettingsAct

    data object Credits : SettingsAct

    data class Page(val url: String) : SettingsAct

    data object Line : SettingsAct

    data class Sleep(val minutes: Int) : SettingsAct

    data class ThroughList(val list: Listing) : SettingsAct

    data class Source(val id: String) : SettingsAct

    data class SourceOn(val id: String, val on: Boolean) : SettingsAct

    data class MoveSource(val id: String, val by: Int) : SettingsAct

    data class ClearAsk(val source: String?) : SettingsAct

    data class Clear(val source: String?) : SettingsAct

    data object Blocked : SettingsAct

    data class AskUnblock(val block: SettingsBlock) : SettingsAct

    data class Unblock(val block: SettingsBlock) : SettingsAct

    data class Block(val wrong: Boolean) : SettingsAct

    data object PickImage : SettingsAct

    data object UndoPick : SettingsAct

    data class PickArtist(val i: Int) : SettingsAct

    data object BrowseArt : SettingsAct

    data object GalleryArt : SettingsAct

    data object CancelPick : SettingsAct

    data object Picked : SettingsAct

    data class AskPicked(val pick: SettingsPick) : SettingsAct

    data class UndoRow(val pick: SettingsPick) : SettingsAct

    data class TryAgain(val pick: SettingsPick) : SettingsAct

    data object PasteLink : SettingsAct

    data class AskKey(val title: String) : SettingsAct

    data object ClearKey : SettingsAct

    data object HiddenApps : SettingsAct

    data class AskShow(val app: SettingsApp) : SettingsAct

    data class ShowApp(val key: String) : SettingsAct

    data object HomeEntries : SettingsAct

    data class EntrySheet(val entry: SettingsHome) : SettingsAct

    data class EditEntry(val key: String) : SettingsAct

    data class MoveEntry(val key: String, val by: Int) : SettingsAct

    data class AskRemoveEntry(val entry: SettingsHome) : SettingsAct

    data class RemoveEntry(val key: String) : SettingsAct

    data object Withheld : SettingsAct

    data class Word(val key: SettingKey, val word: String) : SettingsAct

    data object Update : SettingsAct

    data object UpdateCheck : SettingsAct

    data object UpdateAsk : SettingsAct

    data object UpdateInstall : SettingsAct

    data object UpdateCancel : SettingsAct
}

private val PHOTO_KEYS = mapOf(
    "commons" to SettingKey.PhotoCommons,
    "deezer" to SettingKey.PhotoDeezer,
    "fanarttv" to SettingKey.PhotoFanartTv,
    "youtube" to SettingKey.PhotoYouTube,
)

private val SAVER_KEYS = setOf(SettingKey.Saver, SettingKey.SaverLyricsScene, SettingKey.SaverBlur, SettingKey.ScreenSaver)

fun withheldRows(info: SettingsInfo): Set<SettingKey> {
    val o = info.offered
    return (if (o.saver) emptySet() else SAVER_KEYS) + listOfNotNull(SettingKey.LyricsOnline.takeIf { !o.fetch }, SettingKey.UsbDac.takeIf { !o.usb })
}

private fun markedRows(info: SettingsInfo): Set<SettingKey> {
    val rows = withheldRows(info)
    return if (info.offered.fetch) rows else rows + SOURCE_KEYS + PHOTO_KEYS.values
}

fun photoKey(id: String): SettingKey? = PHOTO_KEYS[id]

fun sizeText(bytes: Long): String = String.format(Locale.ROOT, "%.1f mb", bytes.toDouble() / MB)

private fun photosText(u: SettingsUse): String = "${u.photos} ${if (u.photos == 1) "photo" else "photos"}, ${sizeText(u.bytes)}"

private fun sourceValue(s: SettingsSource): String = when {
    !s.on -> OFF
    s.key == false -> NO_KEY
    else -> ON
}

private fun photoRows(info: SettingsInfo): List<SettingRow> {
    if (!info.photo) return emptyList()
    val sources = info.photoSources.mapNotNull { s -> photoKey(s.id)?.let { SettingRow(it.name, s.label, sourceValue(s), SettingKind.Choice, shows = SOURCE_SHOWS) } }
    return sources + listOfNotNull(
        SettingRow(SettingKey.ArtPicked.name, PICKED, "${info.picked}", SettingKind.Action).takeIf { info.picked > 0 },
        SettingRow(SettingKey.ArtBlocked.name, BLOCKED, "${info.blocked}", SettingKind.Action).takeIf { info.blocked > 0 },
    )
}

private fun toggle(on: Boolean) = if (on) ON else OFF

fun eqValue(v: EqView): String = if (v.on) eqProfileText(v) else OFF

private fun unread(info: SettingsInfo): String = "${info.notRead} $NOT_READ"

fun rescanValue(info: SettingsInfo): String = when {
    info.scanning -> SCANNING
    info.notRead > 0 -> unread(info)
    info.songs < 0 -> ""
    else -> songsLabel(info.songs)
}

private val INSTANT_KEYS = setOf(SettingKey.Priority, SettingKey.MaxVolume, SettingKey.DsdOutput, SettingKey.Crossfeed, SettingKey.Tube, SettingKey.Width, SettingKey.ReplayGain, SettingKey.PlayThrough, SettingKey.Background, SettingKey.Artists)
private val PREVIEW_KEYS = setOf(
    SettingKey.VolumeStep, SettingKey.PowerOnVolume, SettingKey.XFade, SettingKey.Resume, SettingKey.Clock,
    SettingKey.BatteryPercent, SettingKey.StatusVolume, SettingKey.Saver, SettingKey.ScreenLock,
    SettingKey.SaverLyricsScene, SettingKey.SaverBlur, SettingKey.NowPlayingWhenIdle, SettingKey.Quickplay,
    SettingKey.ArtistPhoto, SettingKey.NavBar, SettingKey.Gestures, SettingKey.LyricsStyle, SettingKey.NoSynced,
)

private fun choice(key: SettingKey, title: String, words: List<String>, at: Int, value: String = words.getOrElse(at) { "" }, sub: String? = null): SettingRow =
    SettingRow(
        key.name, title, value, SettingKind.Choice, sub, words, words, at = at, focus = max(0, at),
        instant = key in INSTANT_KEYS, preview = key in PREVIEW_KEYS,
    )

private fun <T> choice(key: SettingKey, title: String, pairs: List<Pair<T, String>>, cur: T, sub: String? = null): SettingRow =
    choice(key, title, pairs.map { it.second }, pairs.indexOfFirst { it.first == cur }, sub = sub)

fun offeredOutputs(info: SettingsInfo): List<Output> = OUTPUTS.map { it.first }.filter { it in info.outputs.offered && (info.usbAsk || it != Output.Usb) && (info.offered.usb || it != Output.Usb) }

fun outputRow(info: SettingsInfo, sound: Sound): SettingRow {
    val items = offeredOutputs(info)
    val words = items.map { o -> OUTPUTS.first { it.first == o }.second }
    val at = items.indexOf(sound.output)
    return choice(SettingKey.Output, "output", words, at, OUTPUTS.first { it.first == sound.output }.second)
}

fun usbDacSub(info: SettingsInfo): String? {
    val notes = listOfNotNull(info.outputs.usbWhy, MIC_OFF_NOTE.takeIf { info.micOff })
    return notes.takeIf { it.isNotEmpty() }?.joinToString(", ")
}

private fun stepWord(n: Int): String = "$n%"

private fun powerWord(n: Int): String = if (n <= 0) LAST else n.toString()

fun volumeStepRow(sound: Sound): SettingRow {
    val words = volumeSteps.map(::stepWord)
    val i = volumeSteps.indexOf(sound.volumeStep)
    return SettingRow(
        SettingKey.VolumeStep.name, "volume step", stepWord(sound.volumeStep), SettingKind.Steps,
        null, words, words, at = i, focus = max(0, i), preview = SettingKey.VolumeStep in PREVIEW_KEYS,
    )
}

fun powerOnRow(sound: Sound): SettingRow {
    val words = powerOnSteps.map(::powerWord)
    val i = powerOnSteps.indexOf(sound.powerOnVolume)
    return SettingRow(
        SettingKey.PowerOnVolume.name, "power on volume", powerWord(sound.powerOnVolume), SettingKind.Steps,
        null, words, words, at = i, focus = max(0, i), preview = SettingKey.PowerOnVolume in PREVIEW_KEYS,
    )
}

fun balanceRow(sound: Sound): SettingRow {
    val lim = balanceLimit
    return SettingRow(SettingKey.Balance.name, "balance", balanceText(sound.balance), SettingKind.Range, min = -lim, max = lim, step = 1, level = sound.balance)
}

fun crossfadeRow(sound: Sound): SettingRow {
    val steps = crossfadeSteps
    val s = TimeUnit.MILLISECONDS.toSeconds(sound.crossfadeMs.toLong()).toInt()
    val exact = TimeUnit.SECONDS.toMillis(s.toLong()) == sound.crossfadeMs.toLong()
    val words = steps.map { offOr(it, "s") }
    val i = steps.indexOf(s).takeIf { exact && it >= 0 }
    val near = steps.indexOf(steps.minByOrNull { abs(it - s) } ?: 0)
    return SettingRow(
        SettingKey.XFade.name, "crossfade", offOr(s, "s"), SettingKind.Steps,
        null, words, words, at = i ?: -1, focus = i ?: near, preview = SettingKey.XFade in PREVIEW_KEYS,
    )
}

private fun widthWord(w: Int): String = if (w == WIDTH_OFF) OFF else "$w%"

fun accentRow(look: Look): SettingRow {
    val at = if (look.accentOff) 0 else 1 + accentHues.indexOf(Accent.onGrid(look.accentHue))
    return SettingRow(
        SettingKey.Accent.name, "accent", "", SettingKind.Range, values = ACCENT_WORDS, words = ACCENT_WORDS, at = at, focus = at,
        swatch = Accent.color(look.accentHue, look.accentOff), swatches = listOf(Ink.white) + accentHues.map(Accent::forHue),
    )
}

private fun sourceRows(info: SettingsInfo): List<SettingRow> = info.sources.zip(SOURCE_KEYS).mapIndexed { at, (s, key) ->
    val words = sourceWords(at, info.sources.size)
    val i = if (s.second) 1 else 0
    SettingRow(key.name, s.first, toggle(s.second), SettingKind.Choice, null, words, words, at = i, focus = i)
}

fun widthRow(sound: Sound): SettingRow = choice(
    SettingKey.Width,
    "stereo width",
    WIDTHS.map(::widthWord),
    WIDTHS.indexOf(sound.width),
    widthWord(sound.width),
    "widens or narrows stereo on headphones",
)

fun sleepRow(info: SettingsInfo): SettingRow {
    val words = sleepSteps.map { offOr(it, MIN) }
    return SettingRow(SettingKey.Sleep.name, SLEEP, if (info.sleepLeft > 0) sleepLeftWord(info.sleepLeft) else OFF, SettingKind.Draft, null, words, words)
}

private fun scrobbleRow(key: SettingKey, title: String, on: Boolean, user: String, note: String): SettingRow =
    SettingRow(key.name, title, if (!on) OFF else user.ifEmpty { SIGN_IN }, SettingKind.Choice, note.ifEmpty { null }, shows = listOf(OFF, SIGN_IN), flags = if (on && user.isNotEmpty()) setOf(SettingFlag.Account) else emptySet())

fun settingRows(info: SettingsInfo): List<SettingPivot> {
    val sound = info.sound
    val outputs = info.outputs
    val output = listOfNotNull(
        sound?.let { outputRow(info, it) },
        if (info.usbAsk) SettingRow(SettingKey.UsbDac.name, "usb dac", outputs.dac ?: NONE, SettingKind.Action, usbDacSub(info)) else null,
        sound?.takeIf { info.usbAsk && info.offered.usb }?.let { choice(SettingKey.Priority, "priority", PRIORITIES, it.priority, "usb dac or bluetooth when both connect") },
        sound?.let(::volumeStepRow),
        sound?.let { choice(SettingKey.MaxVolume, "max volume", maxVolumeSteps.map { s -> s.toString() }, maxVolumeSteps.indexOf(it.maxVolume), it.maxVolume.toString()) },
        sound?.let(::powerOnRow),
        sound?.let(::balanceRow),
        outputs.dop?.let { choice(SettingKey.DsdOutput, "dsd output", DOP_WORDS, if (it) 0 else 1, sub = "DoP skips EQ, crossfeed, tube, width") },
        SettingRow(SettingKey.SampleRate.name, "sample rate", if (info.noOutput) NO_OUTPUT else info.output?.let { "auto ${it.rate}" } ?: "auto"),
    )
    val effects = if (sound == null) {
        emptyList()
    } else {
        listOf(
            SettingRow(SettingKey.Correction.name, "correction eq", info.correction, sub = "headphone correction before EQ", tall = true),
            SettingRow(SettingKey.Eq.name, "eq", info.eq),
            choice(
                SettingKey.Crossfeed,
                "crossfeed",
                CROSSFEEDS,
                sound.crossfeed,
                "blends left and right on headphones",
            ),
            choice(SettingKey.Tube, "tube", TUBES, sound.tube, "adds tube harmonics on headphones"),
            widthRow(sound),
            choice(SettingKey.ReplayGain, "replaygain", GAINS, sound.replayGain, "plays at the ReplayGain tag level"),
            crossfadeRow(sound),
        )
    }
    val modes = info.modes
    val library = listOfNotNull(
        SettingRow(SettingKey.Folders.name, "library folders", ""),
        SettingRow(SettingKey.Rescan.name, "rescan library", rescanValue(info), SettingKind.Action, shows = listOfNotNull(SCANNING, unread(info).takeIf { info.notRead > 0 })),
        info.artists?.let { choice(SettingKey.Artists, "artists", ARTISTS_WORDS, if (it) 0 else 1, sub = "who the artists list shows") },
        modes?.let { choice(SettingKey.PlayThrough, "play through", THROUGH_WORDS, it.through.ordinal, sub = "what plays when the queue ends") },
        modes?.let { choice(SettingKey.Resume, "resume", RESUME_WORDS, it.resume.ordinal, sub = "restores the queue at power on") },
    )
    val look = info.look
    val display = listOf(
        choice(SettingKey.Background, "background", Look.BACKGROUNDS, if (look.black) 1 else 0),
        accentRow(look),
        choice(SettingKey.Clock, "clock", CLOCK_WORDS, look.clock.ordinal),
        choice(SettingKey.BatteryPercent, "battery percent", FETCH_WORDS, if (look.percent) 1 else 0),
        choice(SettingKey.StatusVolume, "status volume", FETCH_WORDS, if (look.volume) 1 else 0),
    )
    val screens = listOfNotNull(
        choice(SettingKey.Saver, "saver", SAVER_WORDS, look.saver.ordinal, sub = "CHARGE shows it on external power"),
        choice(SettingKey.ScreenLock, "lockscreen", FETCH_WORDS, if (look.lock) 1 else 0).takeIf { info.lockRow },
        choice(SettingKey.SaverLyricsScene, "lyrics scene", FETCH_WORDS, if (look.saverLyrics) 1 else 0, sub = "lyrics as the saver text"),
        choice(SettingKey.SaverBlur, "saver blur", FETCH_WORDS, if (look.saverBlur) 1 else 0, sub = "blurs the photo behind the saver"),
        SettingRow(SettingKey.ScreenSaver.name, "android screen saver", "", SettingKind.Action, "shows the saver while charging and playing").takeIf { info.dreamRow },
        choice(SettingKey.NowPlayingWhenIdle, "now playing when idle", FETCH_WORDS, if (look.npWhenIdle) 1 else 0, sub = "opens it ${Tok.settings_npReturn.toInt()} s after the last touch or key"),
        choice(SettingKey.Quickplay, "quickplay", FETCH_WORDS, if (look.quickplay) 1 else 0, sub = "the tile panel left of home"),
        choice(SettingKey.ArtistPhoto, "artist photo", FETCH_WORDS, if (info.photo) 1 else 0, sub = "drawn behind now playing"),
        *photoRows(info).toTypedArray(),
        SettingRow(SettingKey.ArtCredits.name, ART_CREDITS, "", SettingKind.Action),
        SettingRow(SettingKey.ClearCache.name, CLEAR_CACHE, info.cache?.let { sizeText(it.bytes) }.orEmpty(), SettingKind.Action).takeIf { info.photo },
        choice(SettingKey.NavBar, "nav bar", FETCH_WORDS, if (look.navBar) 1 else 0).takeIf { info.navRow },
        choice(SettingKey.Gestures, "gestures", FETCH_WORDS, if (look.gestures) 1 else 0).takeIf { info.gestureRow },
        choice(SettingKey.LyricsStyle, LYRICS_STYLE, STYLES, if (info.offered.mv) look.lyricsStyle else LyricsStyle.Text, sub = "the look of lyrics mode"),
        choice(SettingKey.NoSynced, "no synced lyrics", NO_SYNCED, look.noSynced, sub = "lyrics mode with no synced lyrics").takeIf { info.offered.mv && look.lyricsStyle == LyricsStyle.Mv },
        SettingRow(SettingKey.HomeEntries.name, HOME_ENTRIES, "${info.homeEntries.size}", SettingKind.Action).takeIf { info.homeEntries.isNotEmpty() },
        SettingRow(SettingKey.HiddenApps.name, HIDDEN_APPS, "${info.hidden.size}", SettingKind.Action).takeIf { info.hidden.isNotEmpty() },
    )
    val charging = chargeWords(info.dock)
    val power = listOfNotNull(
        sleepRow(info).takeIf { info.sleep },
        choice(SettingKey.OnWhileCharging, "on while charging", charging, charging.indexOf(Look.word(look.keepCharge)).coerceAtLeast(0), sub = "keeps the screen on while plugged in"),
        choice(SettingKey.OnWhilePlaying, "on while playing", FETCH_WORDS, if (look.keepPlaying) 1 else 0, sub = "keeps now playing and lyrics on while music plays"),
    )
    val sc = info.scrobble
    val system = listOfNotNull(
        if (info.homeOffered) SettingRow(SettingKey.DefaultHome.name, "default home", toggle(info.homeHeld), SettingKind.Action, "opens on the home button", shows = listOf(ON, OFF)) else null,
        if (sc.appKey) scrobbleRow(SettingKey.LastFm, "last.fm", sc.lastFm, sc.lastFmUser, sc.lastFmNote) else null,
        scrobbleRow(SettingKey.ListenBrainz, "listenbrainz", sc.listenBrainz, sc.listenBrainzUser, sc.listenBrainzNote),
        choice(SettingKey.LyricsOnline, "lyrics online", FETCH_WORDS, if (info.lyrics) 1 else 0),
        *sourceRows(info).toTypedArray(),
        info.madeUp?.let { choice(SettingKey.MadeUp, "made up library", MADE_UP, MADE_UP.indexOf(it)) },
        SettingRow(SettingKey.About.name, "about", info.version),
    )
    val marked = markedRows(info)
    val all = mapOf(OUTPUT to output, EFFECTS to effects, LIBRARY to library, DISPLAY to display, SCREENS to screens, POWER to power, SYSTEM to system)
    val rows = if (marked.isEmpty()) all else all.mapValues { (_, list) -> list.map { r -> if (SettingKey.valueOf(r.key) in marked) r.copy(sub = r.sub ?: if (r.key == SettingKey.UsbDac.name) USB_HELD else HELD) else r } }
    return PIVOT_NAMES.mapNotNull { n -> rows[n]?.takeIf { it.isNotEmpty() }?.let { SettingPivot(n, it) } }
}

fun actOf(row: SettingRow): SettingsAct? = when (val key = SettingKey.valueOf(row.key)) {
    SettingKey.Folders -> SettingsAct.Folders
    SettingKey.Rescan -> SettingsAct.Rescan
    SettingKey.DefaultHome -> SettingsAct.HomeRole
    SettingKey.ScreenSaver -> SettingsAct.ScreenSaver
    SettingKey.About -> SettingsAct.About
    SettingKey.UsbDac -> SettingsAct.UsbAsk
    SettingKey.Eq -> SettingsAct.OpenEq
    SettingKey.Correction -> SettingsAct.OpenCorrection
    SettingKey.ArtCredits -> SettingsAct.Credits
    SettingKey.ArtBlocked -> SettingsAct.Blocked
    SettingKey.ArtPicked -> SettingsAct.Picked
    SettingKey.ClearCache -> SettingsAct.ClearAsk(null)
    SettingKey.HiddenApps -> SettingsAct.HiddenApps
    SettingKey.HomeEntries -> SettingsAct.HomeEntries
    in PHOTO_KEYS.values -> SettingsAct.Source(PHOTO_KEYS.entries.first { it.value == key }.key)
    SettingKey.LastFm, SettingKey.ListenBrainz, SettingKey.Sleep -> SettingsAct.Value(key)
    else -> null
}

fun Sound.withPick(key: SettingKey, i: Int): Sound? = when (key) {
    SettingKey.Crossfeed -> CROSSFEEDS.getOrNull(i)?.let { copy(crossfeed = it.first) }
    SettingKey.Tube -> TUBES.getOrNull(i)?.let { copy(tube = it.first) }
    SettingKey.ReplayGain -> GAINS.getOrNull(i)?.let { copy(replayGain = it.first) }
    SettingKey.Width -> WIDTHS.getOrNull(i)?.let { copy(width = it) }
    SettingKey.XFade -> crossfadeSteps.reversed().getOrNull(i)?.let { copy(crossfadeMs = TimeUnit.SECONDS.toMillis(it.toLong()).toInt()) }
    SettingKey.Priority -> PRIORITIES.getOrNull(i)?.let { copy(priority = it.first) }
    SettingKey.VolumeStep -> volumeSteps.reversed().getOrNull(i)?.let { copy(volumeStep = it) }
    SettingKey.MaxVolume -> maxVolumeSteps.getOrNull(i)?.let { copy(maxVolume = it) }
    SettingKey.PowerOnVolume -> powerOnSteps.reversed().getOrNull(i)?.let { copy(powerOnVolume = it) }
    else -> null
}

fun pickedOutput(info: SettingsInfo, i: Int): Output? = offeredOutputs(info).getOrNull(i)

fun outputOf(word: String): Output? = OUTPUTS.firstOrNull { it.second == word }?.first

fun pickedOutput(sheet: SettingSheet, i: Int): Output? = sheet.items.getOrNull(i)?.let(::outputOf)

fun pickOf(key: SettingKey, word: String): Int? = when (key) {
    SettingKey.Crossfeed -> CROSSFEEDS.indexOfFirst { it.second == word }
    SettingKey.Tube -> TUBES.indexOfFirst { it.second == word }
    SettingKey.ReplayGain -> GAINS.indexOfFirst { it.second == word }
    SettingKey.Width -> WIDTHS.map(::widthWord).indexOf(word)
    SettingKey.XFade -> crossfadeSteps.reversed().map { offOr(it, "s") }.indexOf(word)
    SettingKey.Priority -> PRIORITIES.indexOfFirst { it.second == word }
    SettingKey.VolumeStep -> volumeSteps.reversed().map(::stepWord).indexOf(word)
    SettingKey.MaxVolume -> maxVolumeSteps.map { it.toString() }.indexOf(word)
    SettingKey.PowerOnVolume -> powerOnSteps.reversed().map(::powerWord).indexOf(word)
    SettingKey.MadeUp -> MADE_UP.indexOf(word)
    SettingKey.DsdOutput -> DOP_WORDS.indexOf(word)
    SettingKey.LyricsOnline, SettingKey.ArtistPhoto, SettingKey.BatteryPercent, SettingKey.StatusVolume, SettingKey.Quickplay, SettingKey.ScreenLock, SettingKey.SaverLyricsScene, SettingKey.SaverBlur, SettingKey.NowPlayingWhenIdle, SettingKey.OnWhilePlaying, SettingKey.NavBar, SettingKey.Gestures -> FETCH_WORDS.indexOf(word)
    SettingKey.Saver -> SAVER_WORDS.indexOf(word)
    SettingKey.OnWhileCharging -> chargeWords(true).indexOf(word)
    SettingKey.Accent -> ACCENT_WORDS.indexOf(word)
    SettingKey.Clock -> CLOCK_WORDS.indexOf(word)
    SettingKey.Background -> Look.BACKGROUNDS.indexOf(word)
    SettingKey.PlayThrough -> THROUGH_WORDS.indexOf(word)
    SettingKey.Artists -> ARTISTS_WORDS.indexOf(word)
    SettingKey.Resume -> RESUME_WORDS.indexOf(word)
    SettingKey.LyricsStyle -> STYLES.indexOfFirst { it.second == word }
    SettingKey.NoSynced -> NO_SYNCED.indexOfFirst { it.second == word }
    else -> -1
}.takeIf { it >= 0 }

fun lookPick(key: SettingKey, i: Int): Map<String, String>? = when (key) {
    SettingKey.Accent -> if (i == 0) mapOf(Look.ACCENT_OFF to ON) else accentHues.getOrNull(i - 1)?.let { mapOf(Look.ACCENT_HUE to it.toString(), Look.ACCENT_OFF to OFF) }
    SettingKey.Clock -> CLOCK_WORDS.getOrNull(i)?.let { mapOf(Look.CLOCK to it) }
    SettingKey.BatteryPercent -> FETCH_WORDS.getOrNull(i)?.let { mapOf(Look.BATTERY_PERCENT to it) }
    SettingKey.StatusVolume -> FETCH_WORDS.getOrNull(i)?.let { mapOf(Look.STATUS_VOLUME to it) }
    SettingKey.Quickplay -> FETCH_WORDS.getOrNull(i)?.let { mapOf(Look.QUICKPLAY to it) }
    SettingKey.ScreenLock -> FETCH_WORDS.getOrNull(i)?.let { mapOf(Look.SCREEN_LOCK to it) }
    SettingKey.Saver -> SAVER_WORDS.getOrNull(i)?.let { mapOf(Look.SAVER_MODE to it) }
    SettingKey.SaverLyricsScene -> FETCH_WORDS.getOrNull(i)?.let { mapOf(Look.SAVER_LYRICS_SCENE to it) }
    SettingKey.SaverBlur -> FETCH_WORDS.getOrNull(i)?.let { mapOf(Look.SAVER_BLUR to it) }
    SettingKey.NowPlayingWhenIdle -> FETCH_WORDS.getOrNull(i)?.let { mapOf(Look.NOW_PLAYING_WHEN_IDLE to it) }
    SettingKey.OnWhileCharging -> chargeWords(true).getOrNull(i)?.let { mapOf(Look.ON_WHILE_CHARGING to it) }
    SettingKey.OnWhilePlaying -> FETCH_WORDS.getOrNull(i)?.let { mapOf(Look.ON_WHILE_PLAYING to it) }
    SettingKey.NavBar -> FETCH_WORDS.getOrNull(i)?.let { mapOf(Look.NAV_BAR to it) }
    SettingKey.Gestures -> FETCH_WORDS.getOrNull(i)?.let { mapOf(Look.GESTURES to it) }
    SettingKey.Background -> Look.BACKGROUNDS.getOrNull(i)?.let { mapOf(Look.BACKGROUND to it) }
    SettingKey.LyricsStyle -> STYLES.getOrNull(i)?.let { mapOf(Look.LYRICS_STYLE to Look.word(it.first)) }
    SettingKey.NoSynced -> NO_SYNCED.getOrNull(i)?.let { mapOf(Look.NO_SYNCED to Look.word(it.first)) }
    else -> null
}

fun pickedMadeUp(i: Int): String? = MADE_UP.getOrNull(i)

fun pickedThrough(i: Int): PlayThrough? = PlayThrough.entries.getOrNull(i)

fun pickedResume(i: Int): ResumeMode? = ResumeMode.entries.getOrNull(i)

class ActSheet(
    form: MenuForm,
    title: String,
    items: List<String>,
    val acts: List<SettingsAct?>,
    values: List<String> = emptyList(),
    mixed: List<Boolean> = emptyList(),
    lead: Int = 0,
    readOnly: Boolean = false,
    mixedRow: Int = -1,
    focus: Int = -1,
    mark: Int = -1,
    wrap: Boolean = false,
    lift: Boolean = false,
    confirm: Boolean = false,
    edit: String? = null,
    mixedTitle: Boolean = false,
    wrapLead: Boolean = false,
    kind: String = "",
    keys: List<String> = emptyList(),
    splits: List<Boolean> = emptyList(),
    rows: Boolean = form == MenuForm.Sheet,
) : SettingSheet(form, title, items, values, mixed, lead, readOnly, mixedRow, focus, mark, wrap, lift, confirm, edit, wrapLead = wrapLead, mixedTitle = mixedTitle, kind = kind, keys = keys, splits = splits, rows = rows)

fun withheldSheet(key: SettingKey, info: SettingsInfo): ActSheet? = when {
    key == SettingKey.LyricsStyle && !info.offered.mv -> {
        val text = 1 + STYLES.indexOfFirst { it.first == LyricsStyle.Text }
        ActSheet(
            MenuForm.Sheet,
            LYRICS_STYLE,
            listOf(MV_HELD) + STYLES.map { it.second },
            listOf(null) + STYLES.mapIndexed { i, s -> if (s.first == LyricsStyle.Mv) SettingsAct.Withheld else SettingsAct.Pick(key, i) },
            lead = 1,
            focus = text,
            mark = text,
            wrap = true,
            lift = true,
            edit = key.name,
        )
    }
    key in SOURCE_KEYS && !info.offered.fetch -> lyricSourceSheet(key, info)
    key == SettingKey.Output && !info.offered.usb && info.usbAsk && info.outputs.dac != null -> info.sound?.let { outputSheet(info, it) }
    else -> null
}

private fun outputSheet(info: SettingsInfo, sound: Sound): ActSheet {
    val items = offeredOutputs(info)
    val at = items.indexOf(sound.output)
    return ActSheet(
        MenuForm.Sheet,
        "output",
        listOf(USB_HELD) + items.map { o -> OUTPUTS.first { it.first == o }.second } + OUTPUTS.first { it.first == Output.Usb }.second,
        listOf(null) + items.indices.map { SettingsAct.Pick(SettingKey.Output, it) } + SettingsAct.Withheld,
        lead = 1,
        focus = 1 + max(0, at),
        mark = if (at >= 0) 1 + at else -1,
        wrap = true,
        lift = true,
        edit = SettingKey.Output.name,
    )
}

private fun lyricSourceSheet(key: SettingKey, info: SettingsInfo): ActSheet? {
    val at = SOURCE_KEYS.indexOf(key)
    val s = info.sources.getOrNull(at) ?: return null
    val words = sourceWords(at, info.sources.size)
    val i = if (s.second) 1 else 0
    return ActSheet(
        MenuForm.Sheet,
        s.first.lowercase(),
        listOf(ON_HELD) + words,
        listOf(null) + words.map { if (it == ON) SettingsAct.Withheld else SettingsAct.Word(key, it) },
        lead = 1,
        focus = 1,
        mark = 1 + i,
        wrap = true,
        lift = true,
        edit = key.name,
    )
}

fun scrobbleSheet(service: ScrobbleService, info: SettingsInfo): ActSheet {
    val v = info.scrobble
    val lastFm = service == ScrobbleService.LastFm
    val on = if (lastFm) v.lastFm else v.listenBrainz
    val user = if (lastFm) v.lastFmUser else v.listenBrainzUser
    val key = if (lastFm) SettingKey.LastFm else SettingKey.ListenBrainz
    val signed = user.isNotEmpty()
    return ActSheet(
        MenuForm.Sheet,
        if (lastFm) "last.fm" else "listenbrainz",
        listOf(OFF, ON, if (signed) SIGN_OUT else SIGN_IN),
        listOf(SettingsAct.Pick(key, 0), SettingsAct.Pick(key, 1), if (signed) SettingsAct.SignOut(service) else SettingsAct.SignIn(service)),
        listOf("", "", user),
        listOf(false, false, false),
        focus = if (on) 1 else 0,
        mark = if (on) 1 else 0,
        lift = true,
        edit = key.name,
    )
}

fun sleepSheet(info: SettingsInfo, first: Boolean): ActSheet {
    val steps = sleepSteps.reversed()
    val left = info.sleepLeft
    val lead = if (left > 0) 1 else 0
    val items = listOfNotNull(sleepLeftWord(left).takeIf { lead > 0 }) + steps.map { offOr(it, MIN) }
    val acts = List<SettingsAct?>(lead) { null } + steps.map { SettingsAct.Sleep(it) }
    val near = steps.indices.minWith(compareBy<Int> { abs(steps[it] - left) }.thenBy { steps[it] })
    val exact = steps.indexOf(left)
    return ActSheet(
        MenuForm.Sheet,
        SLEEP,
        items,
        acts,
        lead = lead,
        focus = if (first) lead + near else -1,
        mark = if (first && exact >= 0) lead + exact else -1,
        wrap = true,
        lift = true,
        edit = SettingKey.Sleep.name,
    )
}

fun throughSheet(lists: List<Row>?, current: Listing?): ActSheet {
    if (lists == null) return ActSheet(MenuForm.Sheet, PLAYLIST, listOf(LOADING), listOf(null), readOnly = true)
    val listings = listOf<Listing>(Listing.Favorites) + lists.map { Listing.PlaylistTracks(it.id) }
    val mark = listings.indexOf(current)
    return ActSheet(
        MenuForm.Sheet,
        PLAYLIST,
        listOf(FAVORITES) + lists.map { it.title },
        listings.map { SettingsAct.ThroughList(it) },
        focus = max(0, mark),
        mark = mark,
        keys = listOf(FAVORITES) + lists.map(::rowKey),
    )
}

fun dopWarning(): ActSheet = ActSheet(MenuForm.Dlg, "dsd output", DOP_WARNING, DOP_WARNING.indices.map { if (it == DOP_WARNING.size - 1) SettingsAct.SendDsd else null }, lead = DOP_WARNING.size - 1)

fun foldersSheet(info: SettingsInfo): ActSheet {
    val f = info.folders
    val lines = f.map(::folderName) + "folders starting with . are left out"
    val rows = listOfNotNull<Pair<String, SettingsAct>>(
        "add folder" to SettingsAct.AddFolder,
        ("remove folder" to SettingsAct.RemoveFolders).takeIf { f.isNotEmpty() },
    )
    return ActSheet(
        MenuForm.Sheet,
        "library folders",
        lines + rows.map { it.first },
        lines.map<String, SettingsAct?> { null } + rows.map { it.second },
        mixed = lines.map { true } + rows.map { false },
        lead = lines.size,
    )
}

fun removeFoldersSheet(info: SettingsInfo): ActSheet =
    ActSheet(MenuForm.Sheet, "remove folder", info.folders.map(::folderName), info.folders.map { SettingsAct.AskRemove(it) }, mixed = info.folders.map { true })

private fun folderName(f: SettingsFolder): String = if (f.available) f.name else "${f.name} (not present)"

private fun outputWord(f: Format): String = "${f.rate} " + when {
    f.bits <= BITS16 -> "S16_LE"
    f.bits <= BITS24 -> "S24_LE"
    else -> "S32_LE"
}

fun cardSizeWord(mib: Long): String {
    val b = mib * MIB
    val mb = (b + MB_HALF) / MB
    if (mb < GB_MB) return "$mb mb"
    val tenths = (b + TENTH_HALF) / TENTH
    return "${tenths / TENTHS}.${tenths % TENTHS} gb"
}

private fun cardWord(c: CardSpace, fits: (String, String) -> Boolean): String {
    val free = "${cardSizeWord(c.freeMib)} free"
    val long = "$free of ${cardSizeWord(c.totalMib)}"
    return if (fits(CARD, long)) long else free
}

fun aboutSheet(info: SettingsInfo, fits: (String, String) -> Boolean = { _, _ -> true }): ActSheet {
    val out = info.output
    val card = info.card?.takeIf { it.totalMib > 0 }?.let { cardWord(it, fits) }
    val lines = listOfNotNull("funePLAY ${info.version}", "seilent", card?.let { CARD }, out?.let { "output" })
    val values = listOfNotNull("", "", card, out?.let(::outputWord))
    val mixed = listOfNotNull(true, true, card?.let { false }, out?.let { false })
    val update = info.update?.let(::updateItem)
    val items = listOfNotNull(update?.first, "donate")
    val acts = listOfNotNull(update?.let { SettingsAct.Update }, SettingsAct.Donate)
    return ActSheet(MenuForm.Sheet, "about", lines + items, lines.map { null } + acts, values + listOfNotNull(update?.second, ""), mixed + items.map { false }, lead = lines.size)
}

fun photoVerbs(block: Boolean, wrong: Boolean, pick: Boolean = false, picked: Boolean = false): List<Pair<String, SettingsAct>> = listOfNotNull(
    (BLOCK_PHOTO to SettingsAct.Block(false)).takeIf { block },
    (WRONG_ARTIST to SettingsAct.Block(true)).takeIf { block && wrong },
    (PICK_PHOTO to SettingsAct.PickImage).takeIf { pick },
    (UNDO_PICK to SettingsAct.UndoPick).takeIf { pick && picked },
    ART_CREDITS to SettingsAct.Credits,
)

fun photoSheet(name: String, source: String, credit: String, block: Boolean = false, wrong: Boolean = false, pick: Boolean = false, picked: Boolean = false): ActSheet {
    val verbs = photoVerbs(block, wrong, pick, picked)
    val items = verbs.map { it.first }
    val acts = verbs.map { it.second }
    if (source.isEmpty()) return ActSheet(MenuForm.Sheet, name, items, acts, mixedTitle = true, kind = SheetKind.Artist.word, rows = false)
    val lead = if (credit.isEmpty()) source else "$source, $credit"
    return ActSheet(MenuForm.Sheet, name, listOf(lead) + items, listOf(null) + acts, mixed = listOf(true) + items.map { false }, lead = 1, mixedTitle = true, kind = SheetKind.Artist.word, rows = false)
}

fun sourceSheet(s: SettingsSource, at: Int, size: Int, withheld: Boolean = false): ActSheet {
    val lead = if (withheld) 1 else 0
    val rows = listOfNotNull(
        Triple(ON_HELD, null, "").takeIf { withheld },
        Triple(OFF, SettingsAct.SourceOn(s.id, false), ""),
        Triple(ON, if (withheld) SettingsAct.Withheld else SettingsAct.SourceOn(s.id, true), ""),
        Triple(SOURCE_UP, SettingsAct.MoveSource(s.id, -1), "").takeIf { at > 0 },
        Triple(SOURCE_DOWN, SettingsAct.MoveSource(s.id, 1), "").takeIf { at < size - 1 },
        Triple(CLEAR_PHOTOS, SettingsAct.ClearAsk(s.id), "").takeIf { (s.use?.photos ?: 0) > 0 },
        Triple(KEY, SettingsAct.AskKey("${s.label} $KEY"), if (s.key == true) KEY_SET else KEY_NOT_SET).takeIf { s.key != null },
        Triple(CLEAR_KEY, SettingsAct.ClearKey, "").takeIf { s.key == true },
    )
    val i = lead + if (s.on) 1 else 0
    return ActSheet(
        MenuForm.Sheet,
        s.label,
        rows.map { it.first },
        rows.map { it.second },
        rows.map { it.third },
        rows.map { false },
        lead = lead,
        focus = if (withheld) lead else i,
        mark = i,
        lift = true,
        edit = photoKey(s.id)?.name,
    )
}

fun clearSheet(source: SettingsSource?, use: SettingsUse?): ActSheet {
    val title = "${if (source == null) CLEAR_CACHE else "clear ${source.label}"}?"
    val keep = if (source == null) KEEP_CACHE else KEEP_PHOTOS
    val u = use?.takeIf { if (source == null) it.bytes > 0 else it.photos > 0 }
        ?: return ActSheet(MenuForm.Dlg, title, listOf(NO_PHOTOS, keep), listOf(null, null), lead = 1, mixedRow = 0)
    val items = listOf(photosText(u), if (source == null) CLEAR_CACHE else CLEAR_PHOTOS, keep)
    return ActSheet(MenuForm.Dlg, title, items, listOf(null, SettingsAct.Clear(source?.id), null), lead = 1, mixedRow = 0, focus = items.lastIndex, confirm = true, wrapLead = true)
}

fun blockedSheet(rows: List<SettingsBlock>): ActSheet {
    if (rows.isEmpty()) return ActSheet(MenuForm.Sheet, BLOCKED, listOf(NO_BLOCKED), listOf(null), readOnly = true)
    return ActSheet(MenuForm.Sheet, BLOCKED, rows.map { it.name }, rows.map { SettingsAct.AskUnblock(it) }, rows.map { it.line }, rows.map { true })
}

fun unblockSheet(b: SettingsBlock): ActSheet = ActSheet(MenuForm.Sheet, b.name, listOf(UNBLOCK), listOf(SettingsAct.Unblock(b)), kind = SheetKind.Artist.word)

fun noPhotoSheet(title: String): ActSheet = ActSheet(MenuForm.Sheet, title, listOf(PICK_PHOTO), listOf(SettingsAct.PickImage), mixedTitle = true, kind = SheetKind.Artist.word, rows = false)

fun artistsSheet(title: String, names: List<String>): ActSheet =
    ActSheet(MenuForm.Sheet, title, names, names.indices.map { SettingsAct.PickArtist(it) }, mixed = names.map { true }, mixedTitle = true, kind = SheetKind.Artist.word, rows = false)

fun pickSheet(name: String, withheld: Boolean = false): ActSheet {
    if (!withheld) return ActSheet(MenuForm.Sheet, name, listOf(PASTE_LINK, BROWSE, FROM_GALLERY), listOf(SettingsAct.PasteLink, SettingsAct.BrowseArt, SettingsAct.GalleryArt), kind = SheetKind.Artist.word, rows = false)
    val items = listOf(PICK_HELD, PASTE_LINK, BROWSE, FROM_GALLERY)
    return ActSheet(
        MenuForm.Sheet,
        name,
        items,
        listOf(null, SettingsAct.Withheld, SettingsAct.Withheld, SettingsAct.GalleryArt),
        mixed = listOf(true, false, false, false),
        lead = 1,
        focus = items.lastIndex,
        wrapLead = true,
        kind = SheetKind.Artist.word,
        rows = false,
    )
}

fun loadingSheet(name: String): ActSheet = ActSheet(MenuForm.Sheet, name, listOf(LOADING, CANCEL), listOf(null, SettingsAct.CancelPick), lead = 1, kind = SheetKind.Artist.word, rows = false)

fun pickedSheet(rows: List<SettingsPick>): ActSheet {
    if (rows.isEmpty()) return ActSheet(MenuForm.Sheet, PICKED, listOf(NO_PICKED), listOf(null), readOnly = true)
    return ActSheet(MenuForm.Sheet, PICKED, rows.map { it.name }, rows.map { SettingsAct.AskPicked(it) }, rows.map { it.line }, rows.map { true })
}

fun pickedRowSheet(p: SettingsPick, withheld: Boolean = false): ActSheet {
    if (withheld && p.broken) {
        return ActSheet(
            MenuForm.Sheet,
            p.name,
            listOf(TRY_HELD, UNDO_PICK, TRY_AGAIN),
            listOf(null, SettingsAct.UndoRow(p), SettingsAct.Withheld),
            mixed = listOf(true, false, false),
            lead = 1,
            focus = 1,
            wrapLead = true,
            kind = SheetKind.Artist.word,
        )
    }
    val rows = listOfNotNull(UNDO_PICK to SettingsAct.UndoRow(p), (TRY_AGAIN to SettingsAct.TryAgain(p)).takeIf { p.broken })
    return ActSheet(MenuForm.Sheet, p.name, rows.map { it.first }, rows.map { it.second }, kind = SheetKind.Artist.word)
}

fun creditsSheet(credits: List<SettingsCredit>): ActSheet {
    if (credits.isEmpty()) return ActSheet(MenuForm.Sheet, ART_CREDITS, listOf(NO_CREDITS), listOf(null), readOnly = true)
    return ActSheet(
        MenuForm.Sheet,
        ART_CREDITS,
        credits.map { it.name },
        credits.map { if (it.page.startsWith(HTTPS)) SettingsAct.Page(it.page) else SettingsAct.Line },
        credits.map { it.value },
        credits.map { true },
    )
}

fun rebuildSheet(): ActSheet =
    ActSheet(MenuForm.Dlg, "read every file again?", listOf("rebuild", "cancel"), listOf(SettingsAct.Rebuild, null), focus = 1, confirm = true)

fun hiddenAppsSheet(apps: List<SettingsApp>): ActSheet =
    ActSheet(MenuForm.Sheet, HIDDEN_APPS, apps.map { it.name }, apps.map { SettingsAct.AskShow(it) }, mixed = apps.map { true })

fun showAppSheet(a: SettingsApp): ActSheet =
    ActSheet(MenuForm.Dlg, SHOW_ASK, listOf(a.name, YES, NO), listOf(null, SettingsAct.ShowApp(a.key), null), lead = 1, mixedRow = 0, confirm = true)

fun homeEntriesSheet(entries: List<SettingsHome>): ActSheet =
    ActSheet(MenuForm.Sheet, HOME_ENTRIES, entries.map { it.text }, entries.map { SettingsAct.EntrySheet(it) }, mixed = entries.map { true })

fun entrySheet(e: SettingsHome, at: Int, size: Int): ActSheet {
    val rows = listOfNotNull<Pair<String, SettingsAct>>(
        EDIT_TEXT to SettingsAct.EditEntry(e.key),
        (MOVE_UP to SettingsAct.MoveEntry(e.key, -1)).takeIf { at > 0 },
        (MOVE_DOWN to SettingsAct.MoveEntry(e.key, 1)).takeIf { at < size - 1 },
        "remove" to SettingsAct.AskRemoveEntry(e),
    )
    return ActSheet(MenuForm.Sheet, e.text, rows.map { it.first }, rows.map { it.second }, mixedTitle = true)
}

fun removeEntrySheet(e: SettingsHome): ActSheet =
    ActSheet(MenuForm.Dlg, REMOVE_ENTRY_ASK, listOf(e.text, YES, NO), listOf(null, SettingsAct.RemoveEntry(e.key), null), lead = 1, mixedRow = 0, confirm = true)

fun removeSheet(f: SettingsFolder): ActSheet =
    ActSheet(MenuForm.Dlg, "remove folder?", listOf(f.name, YES, NO), listOf(null, SettingsAct.RemoveFolder(f.uri), null), lead = 1, mixedRow = 0, confirm = true)
