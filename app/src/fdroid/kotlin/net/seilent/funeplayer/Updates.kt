package net.seilent.funeplayer

import android.Manifest
import android.app.AlarmManager
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageInfo
import android.content.pm.PackageInstaller
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.provider.Settings
import android.util.Log
import androidx.core.app.NotificationChannelCompat
import androidx.core.app.NotificationCompat
import androidx.core.app.NotificationManagerCompat
import androidx.core.content.ContextCompat
import androidx.core.content.IntentCompat
import androidx.core.content.pm.PackageInfoCompat
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import net.seilent.funekit.artist.Http
import net.seilent.funekit.artist.HttpRun
import net.seilent.funekit.artist.UrlHttp
import net.seilent.funekit.gen.Tok
import net.seilent.funeplayer.AppUpdate.Companion.TAG
import net.seilent.funeplayer.ui.settings.BUSY
import net.seilent.funeplayer.ui.settings.CHECKING
import net.seilent.funeplayer.ui.settings.CHECKING_FILE
import net.seilent.funeplayer.ui.settings.INSTALLING
import net.seilent.funeplayer.ui.settings.NOT_INSTALLED
import net.seilent.funeplayer.ui.settings.UPDATE
import net.seilent.funeplayer.ui.settings.UPDATE_APP
import net.seilent.funeplayer.ui.settings.UpdateNote
import net.seilent.funeplayer.ui.settings.UpdateView
import java.io.File
import java.io.IOException
import java.util.UUID
import java.util.concurrent.Executors

class UpdateStatus : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        ((context.applicationContext as? FuneApp)?.update as? Updates)?.status(intent)
    }
}

class Updates(private val app: FuneApp, http: Http?) : AppUpdate {
    private val exec = Executors.newSingleThreadExecutor { Thread(it, "update").apply { isDaemon = true } }
    private val main = Handler(Looper.getMainLooper())
    private val installed = BuildConfig.VERSION_NAME
    private val feed = AppReleases(File(app.cacheDir, DIR), http ?: UrlHttp(timeoutMs = TIMEOUT_MS), installed)
    private val prefs = app.getSharedPreferences(PREFS, Context.MODE_PRIVATE)
    @Volatile private var release: Release? = null
    private var run: HttpRun? = null
    @Volatile private var session = -1
    private var confirm: Intent? = null
    private var asked = false
    override var front: ((Intent) -> Boolean)? = null
    override var askNotify: (() -> Boolean)? = null
    @Volatile private var onToast: ((String, String) -> Unit)? = null
    @Volatile private var result: String? = null
    @Volatile private var noticed: String? = null
    @Volatile private var asking: String? = null
    private var postedAt = 0L
    private val state = MutableStateFlow(UpdateView())
    override val view: StateFlow<UpdateView> = state

    private val timer = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            due()
            arm()
        }
    }

    init {
        exec.execute {
            UpdateNotice.clearProgress(app)
            val tag = prefs.getString(NOTIFIED, null) ?: return@execute
            if (Releases.newer(tag, installed) == false) UpdateNotice.clear(app)
        }
        if (BuildConfig.UPDATE_ON) {
            ContextCompat.registerReceiver(app, timer, IntentFilter(ACTION_CHECK), ContextCompat.RECEIVER_NOT_EXPORTED)
            arm()
        }
    }

    private fun arm() {
        val alarm = PendingIntent.getBroadcast(app, 0, Intent(ACTION_CHECK).setPackage(app.packageName), PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
        app.getSystemService(AlarmManager::class.java)?.set(AlarmManager.ELAPSED_REALTIME, SystemClock.elapsedRealtime() + TIMER_MS, alarm)
    }

    private fun set(f: (UpdateView) -> UpdateView) {
        synchronized(this) {
            val was = state.value
            state.value = f(was).let { if (it.info != was.info && it.note == was.note) it.copy(note = null) else it }
        }
        repost()
    }

    private fun clause(): String? {
        val v = state.value
        return when {
            v.downloading -> "$UPDATE ${if (v.size > 0) (v.got * 100 / v.size).coerceIn(0, 99) else 0}%"
            v.verifying -> "$UPDATE $CHECKING_FILE"
            v.installing -> "$UPDATE $INSTALLING"
            else -> null
        } ?: result
    }

    private fun repost() {
        if (!BuildConfig.UPDATE_ON) return
        synchronized(this) {
            val n = if (onToast == null) clause() else null
            if (n == noticed) return
            val now = SystemClock.elapsedRealtime()
            if (n != null && noticed != null && state.value.downloading && now - postedAt < NOTICE_MS) return
            val was = noticed
            noticed = n
            val version = state.value.version
            if (n != null && version != null) {
                postedAt = now
                UpdateNotice.progress(app, version, n, nonce())
            } else if (was != null) {
                UpdateNotice.clear(app)
            }
        }
    }

    override fun shown(toast: (String, String) -> Unit) {
        synchronized(this) {
            onToast = toast
            result = null
        }
        repost()
    }

    override fun left() {
        synchronized(this) { onToast = null }
        repost()
    }

    private fun end(why: String) {
        if (why.isNotEmpty()) Log.w(TAG, "update refused: $why")
        val title = listOfNotNull(UPDATE, state.value.version, NOT_INSTALLED).joinToString(" ")
        val toast = synchronized(this) {
            onToast.also { t -> if (why.isNotEmpty()) result = if (t == null) "$NOT_INSTALLED, $why" else null }
        }
        set { it.copy(downloading = false, download = "", got = 0, verifying = false, installing = false, info = why) }
        if (why.isNotEmpty()) toast?.invoke(title, why)
    }

    override fun due() {
        if (!BuildConfig.UPDATE_ON) return
        exec.execute {
            if (state.value.busy || !take()) return@execute
            check(background = true)
        }
    }

    override fun check(): Boolean {
        val v = state.value
        if (v.holds || v.status == CHECKING) return true
        if (held() != null) {
            set { it.copy(status = "", info = BUSY, note = UpdateNote.RateLimited) }
            return false
        }
        set { it.copy(status = CHECKING, info = "") }
        exec.execute { check(background = false) }
        return true
    }

    private fun check(background: Boolean) {
        var why = ""
        val r = try {
            request { feed.app(installed) }
        } catch (e: Exception) {
            Log.w(TAG, "update check: $e ${(e as? ReleaseRefused)?.step.orEmpty()}")
            why = AppReleases.failure(e)
            null
        }
        val failed = r == null || r is AppReleases.Check.RateLimited
        if (r is AppReleases.Check.Found) {
            release = r.release
            if (r.newer != true) UpdateNotice.clear(app) else if (background) notice(r.release.tag)
        } else if (!failed) {
            release = null
        }
        if (failed && background) return
        set {
            val done = if (background && it.status == CHECKING) CHECKING else ""
            when (r) {
                null -> it.copy(status = why)
                is AppReleases.Check.Found -> it.copy(status = done, info = if (it.note == UpdateNote.RateLimited) "" else it.info, tag = r.release.tag, size = r.release.asset.size, newer = r.newer)
                is AppReleases.Check.RateLimited -> it.copy(status = "", info = BUSY, note = UpdateNote.RateLimited)
                else -> it.copy(status = done, info = NO_RELEASE, tag = null, newer = null)
            }
        }
    }

    private fun take(): Boolean {
        if (held() != null) return false
        val now = System.currentTimeMillis()
        val last = prefs.getLong(STAMP, 0)
        if (now >= last && now - last < FLOOR_MS) return false
        ran()
        return true
    }

    private fun request(get: () -> AppReleases.Check): AppReleases.Check {
        held()?.let { return it }
        ran()
        return get().also { if (it is AppReleases.Check.RateLimited) limit(it.until) }
    }

    private fun ran() = prefs.edit().putLong(STAMP, System.currentTimeMillis()).apply()

    private fun held(): AppReleases.Check.RateLimited? {
        val until = prefs.getLong(RESET, 0)
        val now = System.currentTimeMillis()
        return if (now < until && until - now <= AppReleases.HOUR_MS) AppReleases.Check.RateLimited(until) else null
    }

    private fun limit(until: Long) {
        val now = System.currentTimeMillis()
        prefs.edit().putLong(RESET, until.coerceIn(now, now + AppReleases.HOUR_MS)).apply()
    }

    private fun notice(tag: String) {
        if (!BuildConfig.UPDATE_ON || prefs.getString(NOTIFIED, null) == tag) return
        if (asks()) {
            main.post { if (asking == null && askNotify?.invoke() == true) asking = tag }
            return
        }
        if (UpdateNotice.post(app, tag.removePrefix("v"), nonce())) prefs.edit().putString(NOTIFIED, tag).apply()
    }

    private fun asks(): Boolean = Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU &&
        ContextCompat.checkSelfPermission(app, Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED &&
        !prefs.getBoolean(NOTIFY_ASKED, false)

    private fun nonce(): String = prefs.getString(NONCE, null) ?: UUID.randomUUID().toString().also { prefs.edit().putString(NONCE, it).apply() }

    override fun take(nonce: String?): Boolean {
        if (nonce == null || nonce != prefs.getString(NONCE, null)) return false
        prefs.edit().remove(NONCE).apply()
        return true
    }

    override fun notifyAnswered(granted: Boolean) {
        prefs.edit().putBoolean(NOTIFY_ASKED, true).apply()
        val tag = asking ?: return
        asking = null
        if (granted) exec.execute { notice(tag) }
    }

    private fun allow() = set { it.copy(info = ALLOW, note = UpdateNote.NotAllowed) }

    override fun install() {
        if (!installsAllowed(app)) {
            allow()
            val ask = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:${app.packageName}"))
            } else {
                Intent(Settings.ACTION_SECURITY_SETTINGS)
            }
            if (front?.invoke(ask) != true) {
                Log.w(TAG, "update install: confirm not started")
                end(INSTALL_FAILED)
            }
            return
        }
        val rel = release ?: return
        val v = state.value
        if (v.busy || v.installing) return
        val r = HttpRun()
        run = r
        result = null
        set { it.copy(downloading = true, download = percent(0, rel.asset.size), got = 0, info = "") }
        exec.execute {
            var wrote = 0L
            val why = try {
                File(app.cacheDir, DIR).listFiles()?.forEach { if (it.isDirectory && it.name != rel.tag) it.deleteRecursively() }
                val apk = feed.download(rel, r) { have, size ->
                    val t = percent(have, size)
                    val now = SystemClock.elapsedRealtime()
                    val at = state.value
                    if (t != at.download || have >= size || (have / MB_STEP != at.got / MB_STEP && now - wrote >= Tok.motion_progress.toLong())) {
                        wrote = now
                        set { it.copy(download = t, got = have) }
                    }
                }
                if (r.cancelled) throw IOException("cancelled")
                set { it.copy(downloading = false, download = "", got = 0, verifying = true) }
                refusal(archive(apk), mine()) ?: commit(apk)
            } catch (e: ReleaseRefused) {
                Log.w(TAG, "update download: $e ${e.step.orEmpty()}")
                e.message ?: DOWNLOAD_FAILED
            } catch (e: Exception) {
                Log.w(TAG, "update download: $e")
                if (r.cancelled) "" else DOWNLOAD_FAILED
            } finally {
                feed.clear(rel)
            }
            if (run === r) run = null
            if (why == null) set { if (it.verifying) it.copy(verifying = false, installing = true, info = "") else it } else end(why)
        }
    }

    override fun cancel() {
        run?.cancel()
    }

    @Suppress("DEPRECATION")
    private fun archive(apk: File): PackageInfo? = app.packageManager.getPackageArchiveInfo(
        apk.path,
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) PackageManager.GET_SIGNING_CERTIFICATES else PackageManager.GET_SIGNATURES or PackageManager.GET_SIGNING_CERTIFICATES,
    )

    @Suppress("DEPRECATION")
    private fun mine(): PackageInfo? = app.packageManager.getPackageInfo(
        app.packageName,
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) PackageManager.GET_SIGNING_CERTIFICATES else PackageManager.GET_SIGNATURES or PackageManager.GET_SIGNING_CERTIFICATES,
    )

    @Suppress("DEPRECATION")
    private fun signers(p: PackageInfo?): List<String>? {
        if (p == null) return null
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            val s = p.signingInfo ?: return null
            if (s.hasMultipleSigners()) return null
            return s.signingCertificateHistory?.map { AppReleases.sha256(it.toByteArray()) }?.takeIf { it.isNotEmpty() }
        }
        return p.signatures?.singleOrNull()?.let { listOf(AppReleases.sha256(it.toByteArray())) }
    }

    private fun refusal(apk: PackageInfo?, mine: PackageInfo?): String? {
        if (apk == null) return DAMAGED_PACKAGE
        if (mine == null || apk.packageName != mine.packageName) return WRONG_FILE
        val have = signers(apk)
        if (have == null || have != signers(mine)) return UNKNOWN_KEY
        return if (PackageInfoCompat.getLongVersionCode(apk) <= PackageInfoCompat.getLongVersionCode(mine)) OLDER else null
    }

    private fun commit(apk: File): String? {
        val pi = app.packageManager.packageInstaller
        val params = PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL).apply {
            setAppPackageName(app.packageName)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_REQUIRED)
        }
        var id = -1
        return try {
            pi.mySessions.forEach { runCatching { pi.abandonSession(it.sessionId) } }
            id = pi.createSession(params)
            session = id
            pi.openSession(id).use { s ->
                s.openWrite(APK, 0, apk.length()).use { out ->
                    apk.inputStream().use { it.copyTo(out) }
                    s.fsync(out)
                }
                val done = Intent(app, UpdateStatus::class.java).setAction(ACTION_STATUS)
                s.commit(PendingIntent.getBroadcast(app, REQUEST, done, PendingIntent.FLAG_MUTABLE or PendingIntent.FLAG_UPDATE_CURRENT).intentSender)
            }
            null
        } catch (e: Exception) {
            Log.w(TAG, "update install: $e")
            if (id >= 0) runCatching { pi.abandonSession(id) }
            session = -1
            INSTALL_FAILED
        }
    }

    fun status(i: Intent) {
        if (i.getIntExtra(PackageInstaller.EXTRA_SESSION_ID, -1) != session) return
        asked = false
        when (i.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE)) {
            PackageInstaller.STATUS_PENDING_USER_ACTION -> {
                val ask = IntentCompat.getParcelableExtra(i, Intent.EXTRA_INTENT, Intent::class.java)
                if (ask == null) {
                    end(INSTALL_FAILED)
                } else {
                    confirm = ask
                    show()
                }
            }
            PackageInstaller.STATUS_SUCCESS -> set { it.copy(installing = false) }
            PackageInstaller.STATUS_FAILURE_ABORTED -> end(INSTALL_CANCELLED)
            else -> {
                Log.w(TAG, "update install: ${i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE)}")
                end(INSTALL_FAILED)
            }
        }
    }

    override fun resumed(canInstall: Boolean) {
        if (canInstall && state.value.note == UpdateNote.NotAllowed) set { it.copy(info = "") }
        if (asked) set { it.copy(installing = false) }
        asked = false
        show()
    }

    private fun show() {
        val f = front ?: return
        val i = confirm ?: return
        confirm = null
        asked = true
        if (f(i)) return
        asked = false
        Log.w(TAG, "update install: confirm not started")
        end(INSTALL_FAILED)
    }

    companion object {
        private const val PREFS = "update"
        private const val STAMP = "updateCheck"
        private const val RESET = "checkReset"
        private const val NOTIFIED = "updateNotified"
        private const val NOTIFY_ASKED = "notifyAsked"
        private const val NONCE = "nonce"
        private const val DIR = "update"
        private const val APK = "funeplayer.apk"
        private const val REQUEST = 1
        private const val ACTION_STATUS = "net.seilent.funeplayer.UPDATE_STATUS"
        private const val ACTION_CHECK = "net.seilent.funeplayer.CHECK"
        private const val TIMER_MS = 30L * 60 * 1000
        private const val FLOOR_MS = 10L * 60 * 1000
        private const val TIMEOUT_MS = 30_000
        private const val NOTICE_MS = 1000L
        private const val MB_STEP = 100_000L
        private const val NO_RELEASE = "no release"
        private const val ALLOW = "not allowed"
        private const val DOWNLOAD_FAILED = "download failed"
        private const val INSTALL_FAILED = "install failed"
        private const val INSTALL_CANCELLED = "install cancelled"
        private const val DAMAGED_PACKAGE = "damaged package"
        private const val WRONG_FILE = "wrong file"
        private const val UNKNOWN_KEY = "unknown key"
        private const val OLDER = "older than installed"

        private fun percent(have: Long, size: Long) = "${if (size > 0) (have * 100 / size).coerceIn(0, 100) else 0}%"
    }
}

private object UpdateNotice {
    const val CHANNEL = "update"
    const val ID = 5
    private const val REQUEST = 3

    fun post(c: Context, version: String, nonce: String): Boolean {
        val nm = manager(c) ?: return false
        nm.notify(ID, notice(c, version, UPDATE_APP, nonce).build())
        return true
    }

    fun progress(c: Context, version: String, text: String, nonce: String) {
        val nm = manager(c) ?: return
        val n = notice(c, version, text, nonce).setGroup(CHANNEL)
        nm.notify(ID, n.setGroupAlertBehavior(NotificationCompat.GROUP_ALERT_SUMMARY).build())
    }

    fun clear(c: Context) {
        c.getSystemService(NotificationManager::class.java)?.cancel(ID)
    }

    fun clearProgress(c: Context) {
        val nm = c.getSystemService(NotificationManager::class.java) ?: return
        if (nm.activeNotifications.any { it.id == ID && it.notification.group == CHANNEL }) nm.cancel(ID)
    }

    private fun manager(c: Context): NotificationManager? {
        val nm = c.getSystemService(NotificationManager::class.java) ?: return null
        val compat = NotificationManagerCompat.from(c)
        val channel = NotificationChannelCompat.Builder(CHANNEL, NotificationManagerCompat.IMPORTANCE_DEFAULT)
        compat.createNotificationChannel(channel.setName("App update").build())
        val off = compat.getNotificationChannelCompat(CHANNEL)?.importance == NotificationManagerCompat.IMPORTANCE_NONE
        if (!compat.areNotificationsEnabled() || off) return null
        return nm
    }

    private fun notice(c: Context, title: String, text: String, nonce: String): NotificationCompat.Builder {
        val intent = Intent(c, MainActivity::class.java).setAction(AppUpdate.ACTION_UPDATE).putExtra(AppUpdate.EXTRA_NONCE, nonce)
        val open = PendingIntent.getActivity(c, REQUEST, intent, PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT)
        return NotificationCompat.Builder(c, CHANNEL)
            .setSmallIcon(android.R.drawable.stat_sys_download_done)
            .setContentTitle(title)
            .setContentText(text)
            .setContentIntent(open)
            .setAutoCancel(true)
    }
}
