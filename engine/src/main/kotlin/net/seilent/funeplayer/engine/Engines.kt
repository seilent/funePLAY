package net.seilent.funeplayer.engine

import android.content.Context
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.os.Build
import android.os.SystemClock
import android.util.Log
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.asCoroutineDispatcher
import net.seilent.funekit.artist.AppPair
import net.seilent.funekit.artist.ArtExtension
import net.seilent.funekit.artist.Clock
import net.seilent.funekit.artist.Http
import net.seilent.funekit.artist.Lrclib
import net.seilent.funekit.artist.LyricSources
import net.seilent.funekit.artist.UrlHttp
import net.seilent.funeplayer.artist.PlayerHost
import net.seilent.funeplayer.wire.Wire
import java.io.File
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean

object Engines {
    private const val LEASE_MS = 60_000L
    private const val TAG = "fp-player"
    private const val LYRICS = "lyrics"
    private const val FETCH = "fetch"
    private const val FETCH_DEFAULT = true
    private const val ORDER = "order"
    private const val NEMIX = "nemix"
    private const val PHOTO = "photo"
    private const val ARTIST_PHOTO = "artistPhoto"
    private const val PHONE_TARGET = "phoneTarget"
    private const val SLEEP = "player-sleep"

    @Volatile
    private var engine: FuneEngine? = null

    @Volatile
    private var binder: FuneBinder? = null

    @Volatile
    var second: ((File, Http, String, () -> Boolean, (String) -> Unit) -> SecondLyrics)? = null

    @Volatile
    var extensions: (((String) -> Unit) -> List<ArtExtension>)? = null

    @Volatile
    var offers: Offers = Offers.All

    private val seam = OfferSeam { offers }

    private val built = Built<FuneEngine>()

    fun of(context: Context): FuneEngine {
        engine?.let { return it }
        var made = false
        val e = seam.build { engine ?: build(context.applicationContext).also { engine = it; made = true } }
        if (made) built.set(e)
        return e
    }

    fun binder(context: Context): FuneBinder {
        of(context)
        return checkNotNull(binder)
    }

    fun onBuilt(f: (FuneEngine) -> Unit) = built.on(f)

    fun current(): FuneEngine? = built.get()

    fun offersChanged() = seam.changed()

    private fun build(context: Context): FuneEngine {
        val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
        val clock = { SystemClock.elapsedRealtimeNanos() }
        val boot = BootId.read(File(BootId.PATH)) { Log.i(TAG, it) }
        val starts = Starts(context.filesDir, { Log.w(TAG, it) })
        val start = starts.next()
        val gates = seam.open(context.resources.getBoolean(R.bool.bit_perfect_offered), UrlHttp()) { Log.i(TAG, it) }
        val opened = Natives.of(context, scope, clock, LEASE_MS, gates)
        starts.opened()
        val native = if (opened is JniNative) features(context, opened, gates) else opened
        val sleep = SyncedFile(context.filesDir, SLEEP)
        val e = FuneEngine(native, scope, clock, { SystemClock.uptimeMillis() }, thread("fp-cmd"), thread("fp-pub"), LEASE_MS, start.id, boot, sleep, log = { Log.i(TAG, it) })
        binder = FuneBinder(e)
        return e
    }

    private fun features(context: Context, jni: JniNative, gates: OfferGates): Features {
        val http = gates.fetch
        val version by lazy { runCatching { context.packageManager.getPackageInfo(context.packageName, 0).versionName }.getOrNull() ?: "0" }
        val log: (String) -> Unit = { Log.i(TAG, it) }
        val prefs by lazy { context.getSharedPreferences(LYRICS, Context.MODE_PRIVATE) }
        val scrobblePrefs by lazy { context.getSharedPreferences(Scrobbles.PREFS, Context.MODE_PRIVATE) }
        val photoPrefs by lazy { context.getSharedPreferences(PHOTO, Context.MODE_PRIVATE) }
        val pair = AppPair(BuildConfig.LASTFM_KEY, BuildConfig.LASTFM_SECRET)
        val dir = File(context.filesDir, "lrclib")
        val lrclib by lazy { Lrclib(dir, http, PlayerHost.agent(version), { prefs.getBoolean(FETCH, FETCH_DEFAULT) }) }
        val offer = second
        val choice = offer?.let {
            SourceChoice(LyricSources(prefs.getBoolean(LyricSources.LRCLIB, true), prefs.getBoolean(LyricSources.NETEASE, true), LyricSources.order(prefs.getString(ORDER, null)))) { s ->
                prefs.edit().putBoolean(LyricSources.LRCLIB, s.lrclib).putBoolean(LyricSources.NETEASE, s.netease).putString(ORDER, s.order.joinToString(",")).apply()
            }
        }
        val netease = offer?.invoke(dir, http, PlayerHost.agent(version).userAgent, { choice?.now?.netease == true }, log)
        val sources = { choice?.now ?: LyricSources() }
        val lyricsExec = stopping("fp-lyrics")
        if (netease != null && prefs.getInt(NEMIX, 0) < netease.version) {
            lyricsExec.execute { if (netease.sweep()) prefs.edit().putInt(NEMIX, netease.version).apply() }
        }
        val scrobbles = {
            Scrobbles(scrobblePrefs, File(context.filesDir, "scrobble"), gates.plain, pair, version, log = log)
        }
        val net = context.getSystemService(ConnectivityManager::class.java)
        val up = AtomicBoolean(net.activeNetwork != null)
        val unmetered = AtomicBoolean(net.getNetworkCapabilities(net.activeNetwork)?.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED) == true)
        val photos = Photos(
            http, BitmapCodec(log), context.filesDir, { PlayerHost.agent(version) }, photoPrefs, Clock.SYSTEM, System::currentTimeMillis,
            up::get, unmetered::get, stopping("fp-photo"), stopping("fp-artblock"), { photoPrefs.getString(PHONE_TARGET, null) },
            { photoPrefs.edit().putString(PHONE_TARGET, it).apply() }, log, pickin = File(context.cacheDir, Wire.PICKIN),
            extensions = extensions?.invoke(log).orEmpty(), fetching = gates.fetching,
        )
        val breakers = LyricBreakers()
        val f = Features(
            jni, jni::plays, scrobbles, { Scrobbles.stored(scrobblePrefs, pair) }, jni::lyricPut, jni::lyricDel, jni::lyricPick, jni::lyricPicked,
            { t, a -> lrclib.search(t, a, null) }, { prefs.getBoolean(FETCH, FETCH_DEFAULT) },
            { prefs.edit().putBoolean(FETCH, it).commit() },
            { PlayerLyrics.ask(it, sources(), { q -> lrclib.get(q, run = null) }, netease?.let { n -> { q: Lrclib.Query -> n.get(q, null) } }, breakers::open, breakers::result, log) },
            breakers,
            stopping("fp-scrobble"), lyricsExec, { SystemClock.uptimeMillis() }, { System.currentTimeMillis() }, log, jni,
            { photoPrefs.getBoolean(ARTIST_PHOTO, true) }, { photoPrefs.edit().putBoolean(ARTIST_PHOTO, it).apply() }, photos, choice, netease, gates.now,
        )
        jni.onUsb = f::usbChanged
        jni.onFetched = photos::render
        net.registerDefaultNetworkCallback(object : ConnectivityManager.NetworkCallback() {
            override fun onAvailable(network: Network) {
                up.set(true)
                f.online()
                if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) meter(net.getNetworkCapabilities(network))
            }

            override fun onCapabilitiesChanged(network: Network, caps: NetworkCapabilities) = meter(caps)

            private fun meter(caps: NetworkCapabilities?) {
                val now = caps?.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED) == true
                if (!unmetered.getAndSet(now) && now) photos.onUnmetered()
            }

            override fun onLost(network: Network) {
                up.set(net.activeNetwork != null)
                unmetered.set(false)
            }
        })
        seam.bind(jni::pushOffers, f::offersChanged)
        return f
    }

    private fun thread(name: String) = Executors.newSingleThreadExecutor { Thread(it, name) }.asCoroutineDispatcher()
}
