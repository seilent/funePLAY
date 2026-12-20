package net.seilent.funeplayer.engine

import android.content.SharedPreferences
import android.net.Uri
import android.system.ErrnoException
import android.system.Os
import android.system.OsConstants
import net.seilent.funekit.artist.Accounts
import net.seilent.funekit.artist.AppPair
import net.seilent.funekit.artist.Http
import net.seilent.funekit.artist.HttpUnread
import net.seilent.funekit.artist.LastFm
import net.seilent.funekit.artist.Listen
import net.seilent.funekit.artist.ListenBrainz
import net.seilent.funekit.artist.Scrobbler
import net.seilent.funekit.artist.Sent
import net.seilent.funekit.artist.SignIn
import net.seilent.funekit.api.ScrobbleService
import net.seilent.funekit.api.ScrobbleView
import net.seilent.funekit.core.Host
import net.seilent.funekit.core.Zone
import net.seilent.funeplayer.artist.PlayerHost
import java.io.File
import java.io.IOException

class Scrobbles(
    private val prefs: SharedPreferences,
    dir: File,
    http: Http,
    private val pair: AppPair,
    version: String,
    private val zone: () -> Zone = { Host.sys.zone() },
    private val now: () -> Long = { System.currentTimeMillis() },
    dirSync: (File) -> Unit = { syncDir(it) },
    private val log: (String) -> Unit = {},
    lastFmBase: String = LastFm.BASE,
    listenBrainzBase: String = ListenBrainz.BASE,
) {
    private val keyRefused = HashSet<String>()
    private var lastFmError = ""
    private var pendingError: Pair<String, String>? = null
    private var listenBrainzNote = ""
    private val scrobbler = Scrobbler(
        dir.path, http, ::accounts, pair, PlayerHost.agent(version), clock = now, reauth = ::expired,
        dirSync = { dirSync(File(it)) }, lastFmBase = lastFmBase, listenBrainzBase = listenBrainzBase, log = log,
    )

    @Volatile
    var view = ScrobbleView()
        private set

    init {
        refresh()
    }

    fun enable(service: ScrobbleService, on: Boolean) {
        val old = accounts()
        val key = name(service)
        prefs.edit().putBoolean(key, on).commit()
        if (on && key !in old.enabled) attempt { scrobbler.enable(key) }
        attempt { note(scrobbler.flush(null)) }
        refresh()
    }

    fun lastFmStart(): String? {
        if (pair.empty && !accounts().own) return null.also { refresh() }
        pending()?.let { return auth(it).also { refresh() } }
        val t = try {
            if (accounts().lastFmSession.isNotBlank()) null else token()
        } catch (e: IOException) {
            log("lastfm token: ${code(e)}")
            lastFmError = LastFm.signIn(e, false).row
            null
        }
        if (t == null) return null.also { refresh() }
        prefs.edit().putString(PENDING, t).putLong(PENDING_AT, now()).commit()
        lastFmError = ""
        pendingError = null
        refresh()
        return auth(t)
    }

    fun lastFmFinish() {
        val t = pending() ?: return refresh()
        val (name, key) = try {
            scrobbler.lastFmSession(t, null)
        } catch (e: IOException) {
            log("lastfm session: ${code(e)}")
            val r = LastFm.signIn(e, true)
            if (r.keeps) {
                pendingError = t to r.row
            } else {
                dropPending()
                lastFmError = r.row
            }
            return refresh()
        }
        store(accounts().copy(lastFmUser = name, lastFmSession = key))
        dropPending()
        keyRefused -= Accounts.LAST_FM
        lastFmError = ""
        attempt { note(scrobbler.flush(null)) }
        refresh()
    }

    fun listenBrainzToken(token: String): Boolean {
        val user = try {
            scrobbler.listenBrainzUser(token, null)
        } catch (e: IOException) {
            log("listenbrainz token: $e")
            listenBrainzNote = ListenBrainz.signIn(e).row
            refresh()
            return false
        }
        if (user == null) {
            listenBrainzNote = INVALID
            refresh()
            return false
        }
        store(accounts().copy(token = token.trim(), listenBrainzUser = user))
        listenBrainzNote = ""
        attempt { note(scrobbler.flush(null)) }
        refresh()
        return true
    }

    fun signOut(service: ScrobbleService) {
        val e = prefs.edit()
        if (service == ScrobbleService.LastFm) {
            listOf(LAST_FM_USER, LAST_FM_SESSION, API_KEY, SECRET, PENDING, PENDING_AT).forEach { e.remove(it) }
            lastFmError = ""
            pendingError = null
        } else {
            listOf(TOKEN, LISTEN_BRAINZ_USER).forEach { e.remove(it) }
            listenBrainzNote = ""
        }
        e.commit()
        keyRefused -= name(service)
        refresh()
    }

    enum class Drained { Done, More, Failed }

    fun drain(read: (Long, Long) -> Plays): Drained {
        val id = prefs.getLong(PLAY_LOG, 0)
        val p = read(id, scrobbler.queue.logSeq(id) ?: 0)
        if (p.log != id) prefs.edit().putLong(PLAY_LOG, p.log).commit()
        if (p.entries.isNotEmpty()) {
            try {
                if (accounts().enabled.isEmpty()) {
                    scrobbler.queue.seen(p.log, p.entries.maxOf { it.seq })
                } else {
                    scrobbler.addLog(p.log, p.entries, zone())
                }
            } catch (e: IOException) {
                log("scrobble drain: $e")
                refresh()
                return Drained.Failed
            }
            attempt { note(scrobbler.flush(null)) }
        }
        refresh()
        return if (p.more) Drained.More else Drained.Done
    }

    fun nowPlaying(l: Listen) = attempt { scrobbler.nowPlaying(l, null) }

    fun flush() {
        attempt { note(scrobbler.flush(null)) }
        refresh()
    }

    fun accounts(): Accounts = accountsOf(prefs)

    private fun token(): String {
        val a = accounts()
        if (a.apiKey.isNotEmpty() || a.secret.isNotEmpty()) store(a.copy(apiKey = "", secret = ""))
        return scrobbler.lastFmToken(null)
    }

    private fun auth(token: String): String = Uri.Builder().scheme("https").authority("www.last.fm").path("/api/auth/")
        .appendQueryParameter("api_key", pair.key).appendQueryParameter("token", token).build().toString()

    private fun expired(service: String) {
        signOut(if (service == Accounts.LAST_FM) ScrobbleService.LastFm else ScrobbleService.ListenBrainz)
        log("scrobble $service credentials refused")
    }

    private fun note(r: Map<String, Sent>) {
        for ((service, sent) in r) {
            if (sent == Sent.KEY) keyRefused += service
            if (sent == Sent.OK) keyRefused -= service
        }
    }

    private fun code(e: IOException) = (e as? LastFm.Failed)?.let { "error ${it.code ?: "none"}" } ?: (e as? HttpUnread)?.let { "http ${it.code}" } ?: "io"

    private fun pending(): String? {
        val t = prefs.getString(PENDING, null) ?: return null
        if (now() - prefs.getLong(PENDING_AT, 0) in 0 until PENDING_MS) return t
        dropPending()
        return null
    }

    private fun dropPending() {
        prefs.edit().remove(PENDING).remove(PENDING_AT).commit()
        pendingError = null
    }

    private fun store(a: Accounts) {
        prefs.edit()
            .putBoolean(Accounts.LAST_FM, a.lastFm)
            .putString(API_KEY, a.apiKey)
            .putString(SECRET, a.secret)
            .putString(LAST_FM_USER, a.lastFmUser)
            .putString(LAST_FM_SESSION, a.lastFmSession)
            .putBoolean(Accounts.LISTEN_BRAINZ, a.listenBrainz)
            .putString(TOKEN, a.token)
            .putString(LISTEN_BRAINZ_USER, a.listenBrainzUser)
            .commit()
    }

    private fun attempt(block: () -> Unit) {
        try {
            block()
        } catch (e: IOException) {
            log("scrobble: $e")
        }
    }

    private fun refresh() {
        val a = accounts()
        val queued = try {
            scrobbler.pending()
        } catch (e: IOException) {
            log("scrobble: $e")
            view.queued
        }
        val t = pending()
        val note = when {
            t != null -> pendingError?.takeIf { it.first == t }?.second.orEmpty()
            lastFmError.isNotEmpty() -> lastFmError
            Accounts.LAST_FM in keyRefused -> SignIn.KEY.row
            else -> ""
        }
        val brainz = listenBrainzNote.ifEmpty { if (Accounts.LISTEN_BRAINZ in keyRefused) SignIn.KEY.row else "" }
        view = ScrobbleView(a.lastFm, a.lastFmUser, a.listenBrainz, a.listenBrainzUser, queued, note, brainz, t != null, !pair.empty || a.own)
    }

    companion object {
        const val PREFS = "scrobble"
        const val INVALID = "invalid"
        private const val API_KEY = "apiKey"
        private const val SECRET = "secret"
        private const val LAST_FM_USER = "lastfmUser"
        private const val LAST_FM_SESSION = "lastfmSession"
        private const val TOKEN = "token"
        private const val LISTEN_BRAINZ_USER = "listenbrainzUser"
        private const val PENDING = "pendingToken"
        private const val PENDING_AT = "pendingAt"
        private const val PLAY_LOG = "playLog"
        private const val PENDING_MS = 60 * 60 * 1000L

        fun accountsOf(prefs: SharedPreferences): Accounts = Accounts(
            prefs.getBoolean(Accounts.LAST_FM, false),
            prefs.getString(API_KEY, "") ?: "",
            prefs.getString(SECRET, "") ?: "",
            prefs.getString(LAST_FM_USER, "") ?: "",
            prefs.getString(LAST_FM_SESSION, "") ?: "",
            prefs.getBoolean(Accounts.LISTEN_BRAINZ, false),
            prefs.getString(TOKEN, "") ?: "",
            prefs.getString(LISTEN_BRAINZ_USER, "") ?: "",
        )

        fun stored(prefs: SharedPreferences, pair: AppPair): ScrobbleView {
            val a = accountsOf(prefs)
            return ScrobbleView(a.lastFm, a.lastFmUser, a.listenBrainz, a.listenBrainzUser, appKey = !pair.empty || a.own)
        }

        fun name(service: ScrobbleService) = when (service) {
            ScrobbleService.LastFm -> Accounts.LAST_FM
            ScrobbleService.ListenBrainz -> Accounts.LISTEN_BRAINZ
        }

        fun syncDir(d: File) {
            try {
                val fd = Os.open(d.path, OsConstants.O_RDONLY, 0)
                try {
                    Os.fsync(fd)
                } finally {
                    Os.close(fd)
                }
            } catch (e: ErrnoException) {
                throw IOException("fsync ${d.name}", e)
            }
        }
    }
}
