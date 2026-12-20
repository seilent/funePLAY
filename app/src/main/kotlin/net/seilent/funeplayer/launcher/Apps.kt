package net.seilent.funeplayer.launcher

import android.app.ActivityManager
import android.content.ActivityNotFoundException
import android.content.BroadcastReceiver
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.LauncherActivityInfo
import android.content.pm.LauncherApps
import android.content.pm.PackageManager
import android.content.pm.ShortcutInfo
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Rect
import android.graphics.drawable.AdaptiveIconDrawable
import android.graphics.drawable.BitmapDrawable
import android.graphics.drawable.Drawable
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.HandlerThread
import android.os.UserHandle
import android.os.UserManager
import android.util.Log
import androidx.core.content.ContextCompat
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.launch
import net.seilent.funekit.Kit
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.concurrent.CompletableFuture
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executor

private const val TAG = "fp-apps"
private const val ICONS = "appicons"

class AppShortcut(val id: String, val label: String)

class Apps internal constructor(private val context: Context, private val handler: Handler) {
    private val launcher = context.getSystemService(LauncherApps::class.java)
    private val users = context.getSystemService(UserManager::class.java)
    private val am = context.getSystemService(ActivityManager::class.java)
    private val prefs = Prefs.of(context)
    private val model = AppModel(::query, appMarks(prefs.values.value))
    private val marks = CoroutineScope(SupervisorJob() + Executor { handler.post(it) }.asCoroutineDispatcher())
    @Volatile
    var iconPx = am.launcherLargeIconSize
    val icons = IconCache(File(context.cacheDir, "icons"), Kit.host.art, { iconPx }, render = ::render)
    private val unkept = ConcurrentHashMap<String, Bitmap>()
    val list: StateFlow<AppList> = model.list

    internal val callback = object : LauncherApps.Callback() {
        override fun onPackageAdded(packageName: String, user: UserHandle) {
            refresh(user, listOf(packageName))
        }

        override fun onPackageChanged(packageName: String, user: UserHandle) {
            refresh(user, listOf(packageName))
        }

        override fun onPackageRemoved(packageName: String, user: UserHandle) {
            drop(user, listOf(packageName))
            val serial = users.getSerialNumberForUser(user)
            forget { it.startsWith(appKey(serial, packageName, "")) }
        }

        override fun onPackagesAvailable(packageNames: Array<out String>, user: UserHandle, replacing: Boolean) {
            refresh(user, packageNames.toList())
        }

        override fun onPackagesUnavailable(packageNames: Array<out String>, user: UserHandle, replacing: Boolean) {
            drop(user, packageNames.toList())
        }
    }

    private val receiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            reload()
            if (intent.action != Intent.ACTION_MANAGED_PROFILE_REMOVED) return
            val live = serials().toSet()
            forget { k -> k.substringBefore('.').toLongOrNull()?.let { it !in live } == true }
        }
    }

    init {
        launcher.registerCallback(callback, handler)
        val filter = IntentFilter()
        for (a in RELOAD) filter.addAction(a)
        ContextCompat.registerReceiver(context, receiver, filter, null, handler, ContextCompat.RECEIVER_NOT_EXPORTED)
        handler.post { reload() }
        marks.launch { prefs.values.map(::appMarks).distinctUntilChanged().collect { marked(it) } }
    }

    fun launch(app: AppEntry, bounds: Rect?, opts: Bundle?): Boolean {
        val user = users.getUserForSerialNumber(app.user) ?: return false
        return try {
            launcher.startMainActivity(ComponentName(app.pkg, app.cls), user, bounds, opts)
            true
        } catch (e: ActivityNotFoundException) {
            false
        } catch (e: SecurityException) {
            false
        }
    }

    fun info(app: AppEntry, bounds: Rect?): Boolean {
        val user = users.getUserForSerialNumber(app.user) ?: return false
        return try {
            launcher.startAppDetailsActivity(ComponentName(app.pkg, app.cls), user, bounds, null)
            true
        } catch (e: ActivityNotFoundException) {
            false
        } catch (e: SecurityException) {
            false
        }
    }

    fun find(key: String): AppEntry? = list.value.rows.firstOrNull { it.app.key == key }?.app

    fun top(): List<String> = list.value.top.map { it.app.key }

    fun pinTop(app: AppEntry, on: Boolean) = pin(PIN_TOP, app, on)

    fun quickplayed(app: AppEntry): Boolean = app.key in appList(prefs.values.value[PIN_QUICKPLAY])

    fun pinQuickplay(app: AppEntry, on: Boolean) = pin(PIN_QUICKPLAY, app, on)

    private fun pin(list: String, app: AppEntry, on: Boolean) {
        prefs.update(list) { v ->
            val l = appList(v)
            appText(if (!on) l - app.key else if (app.key in l) l else l + app.key)
        }
    }

    fun moveTop(app: AppEntry, by: Int) {
        val shown = top()
        val at = shown.indexOf(app.key)
        val to = shown.getOrNull(at + by)
        if (at < 0 || to == null) return
        prefs.update(PIN_TOP) { v ->
            val l = appList(v).toMutableList()
            val i = l.indexOf(app.key)
            val j = l.indexOf(to)
            if (i < 0 || j < 0) return@update v
            l[i] = l[j].also { l[j] = l[i] }
            appText(l)
        }
    }

    fun hide(app: AppEntry) {
        prefs.update { v -> mapOf(APP_HIDDEN + app.key to APP_ON, PIN_TOP to appText(appList(v[PIN_TOP]) - app.key), PIN_QUICKPLAY to appText(appList(v[PIN_QUICKPLAY]) - app.key)) }
    }

    fun show(key: String) {
        prefs.write(mapOf(APP_HIDDEN + key to null))
    }

    fun homes(): List<Pair<String, String>> = appHomes(prefs.values.value)

    fun hasHome(app: AppEntry): Boolean = app.key in appList(prefs.values.value[HOME_ENTRIES])

    fun addHome(app: AppEntry, text: String) {
        prefs.update { v ->
            val l = appList(v[HOME_ENTRIES])
            mapOf(HOME_TEXT + app.key to text, HOME_ENTRIES to appText(if (app.key in l) l else l + app.key))
        }
    }

    fun homeText(key: String, text: String) {
        prefs.write(mapOf(HOME_TEXT + key to text))
    }

    fun moveHome(key: String, by: Int) {
        prefs.update(HOME_ENTRIES) { v ->
            val l = appList(v).toMutableList()
            val i = l.indexOf(key)
            val j = i + by
            if (i < 0 || j !in l.indices) return@update v
            l[i] = l[j].also { l[j] = l[i] }
            appText(l)
        }
    }

    fun removeHome(key: String) {
        prefs.update { v -> mapOf(HOME_TEXT + key to null, HOME_ENTRIES to appText(appList(v[HOME_ENTRIES]) - key)) }
    }

    fun rename(app: AppEntry, name: String) {
        prefs.write(mapOf(APP_NAME + app.key to name.takeIf { it != app.label }))
    }

    @Synchronized
    fun setIcon(key: String, b: Bitmap): Boolean {
        if (prefs.unread) unkept[key] = b else if (!IconCache.png(iconFile(key), b, true)) return false
        prefs.write(mapOf(APP_ICON + key to System.currentTimeMillis().toString()))
        return true
    }

    fun clearIcon(app: AppEntry) {
        prefs.write(mapOf(APP_ICON + app.key to null))
        dropIcon(app.key)
    }

    @Synchronized
    private fun dropIcon(key: String) {
        unkept.remove(key)
        if (!prefs.unread) iconFile(key).delete()
    }

    private fun iconFile(key: String): File = File(File(context.filesDir, ICONS), "${IconCache.sha1(key)}.png")

    private fun marked(next: Map<String, String>) {
        val was = model.shown().associate { it.key to it.icon }
        val now = model.shown(next)
        for ((u, p) in now.filter { was[it.key] != it.icon }.map { it.user to it.pkg }.distinct()) icons.prune(u, p, now.filter { it.user == u && it.pkg == p })
        model.mark(next)
    }

    private fun forget(gone: (String) -> Boolean) {
        val icons = ArrayList<String>()
        prefs.update { v ->
            val change = HashMap<String, String?>()
            for (k in v.keys) {
                val p = APP_KEYED.firstOrNull { k.startsWith(it) } ?: continue
                val key = k.substring(p.length)
                if (!gone(key)) continue
                change[k] = null
                if (p == APP_ICON) icons += key
            }
            for (k in APP_LISTS) if (appList(v[k]).any(gone)) change[k] = appText(appList(v[k]).filterNot(gone))
            change
        }
        icons.forEach(::dropIcon)
    }

    private fun serials(): List<Long> = users.userProfiles.map { users.getSerialNumberForUser(it) }.distinct()

    fun shortcutsLater(app: AppEntry): CompletableFuture<List<AppShortcut>> {
        val f = CompletableFuture<List<AppShortcut>>()
        handler.post { f.complete(shortcuts(app)) }
        return f
    }

    private fun shortcuts(app: AppEntry): List<AppShortcut> {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.N_MR1) return emptyList()
        val user = users.getUserForSerialNumber(app.user) ?: return emptyList()
        val q = LauncherApps.ShortcutQuery().setPackage(app.pkg).setActivity(ComponentName(app.pkg, app.cls))
            .setQueryFlags(LauncherApps.ShortcutQuery.FLAG_MATCH_DYNAMIC or LauncherApps.ShortcutQuery.FLAG_MATCH_MANIFEST)
        val found = try {
            if (!launcher.hasShortcutHostPermission()) return emptyList()
            launcher.getShortcuts(q, user).orEmpty()
        } catch (e: IllegalStateException) {
            return emptyList()
        } catch (e: SecurityException) {
            return emptyList()
        }
        return found.sortedWith(compareBy<ShortcutInfo>({ !it.isDeclaredInManifest }, { it.rank })).mapNotNull { s -> s.shortLabel?.toString()?.let { AppShortcut(s.id, it) } }
    }

    fun startShortcut(app: AppEntry, id: String, bounds: Rect?): Boolean {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.N_MR1) return false
        val user = users.getUserForSerialNumber(app.user) ?: return false
        return try {
            launcher.startShortcut(app.pkg, id, bounds, null, user)
            true
        } catch (e: ActivityNotFoundException) {
            false
        } catch (e: IllegalStateException) {
            false
        } catch (e: SecurityException) {
            false
        }
    }

    private fun reload() {
        val serials = serials()
        model.load(serials)
        icons.sweep(model.shown(), serials)
    }

    private fun refresh(user: UserHandle, pkgs: List<String>) {
        val serial = users.getSerialNumberForUser(user)
        val fresh = model.refresh(serial, pkgs)
        for (p in pkgs) icons.prune(serial, p, fresh.filter { it.pkg == p })
    }

    private fun drop(user: UserHandle, pkgs: List<String>) {
        val serial = users.getSerialNumberForUser(user)
        model.drop(serial, pkgs)
        for (p in pkgs) icons.prune(serial, p, emptyList())
    }

    private fun query(user: Long, pkg: String?): List<AppEntry> {
        val handle = users.getUserForSerialNumber(user) ?: return emptyList()
        val list = try {
            launcher.getActivityList(pkg, handle)
        } catch (e: SecurityException) {
            return emptyList()
        }
        val versions = HashMap<String, Triple<Long, Long, Long>>()
        return list.map { info ->
            val p = info.componentName.packageName
            val (v, t, i) = versions.getOrPut(p) { version(p, info) }
            AppEntry(p, info.componentName.className, user, info.label.toString(), v, t, i)
        }
    }

    @Suppress("DEPRECATION")
    private fun version(pkg: String, info: LauncherActivityInfo): Triple<Long, Long, Long> = try {
        val p = context.packageManager.getPackageInfo(pkg, PackageManager.MATCH_UNINSTALLED_PACKAGES)
        val code = if (Build.VERSION.SDK_INT >= 28) p.longVersionCode else p.versionCode.toLong()
        Triple(code, p.lastUpdateTime, p.firstInstallTime)
    } catch (e: PackageManager.NameNotFoundException) {
        Triple(0L, info.firstInstallTime, info.firstInstallTime)
    }

    fun tileIcon(app: AppEntry, px: Int): ByteArray? {
        val b = render(app, px) ?: return null
        return ByteArrayOutputStream().use { out ->
            b.compress(Bitmap.CompressFormat.PNG, 100, out)
            out.toByteArray()
        }
    }

    private fun render(app: AppEntry, size: Int): Bitmap? {
        val user = users.getUserForSerialNumber(app.user) ?: return null
        val icon = (if (app.icon == 0L) launcherIcon(app, user) else picked(app)) ?: return null
        val b = square(icon, size).apply { density = Bitmap.DENSITY_NONE }
        val d = BitmapDrawable(context.resources, b)
        val badged = context.packageManager.getUserBadgedIcon(d, user)
        return if (badged === d) b else square(badged, size)
    }

    private fun launcherIcon(app: AppEntry, user: UserHandle): Drawable? {
        val main = Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER).setComponent(ComponentName(app.pkg, app.cls))
        return try {
            launcher.resolveActivity(main, user)?.getIcon(am.launcherLargeIconDensity)
        } catch (e: SecurityException) {
            null
        }
    }

    private fun picked(app: AppEntry): Drawable? {
        val f = iconFile(app.key)
        val b = unkept[app.key] ?: BitmapFactory.decodeFile(f.path)
        if (b == null) Log.w(TAG, "app icon: ${f.name} not read")
        return b?.let { BitmapDrawable(context.resources, it) }
    }

    companion object {
        internal fun square(icon: Drawable, size: Int): Bitmap {
            val b = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888)
            val c = Canvas(b)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O && icon is AdaptiveIconDrawable) {
                val viewport = 1f / (1 + 2 * AdaptiveIconDrawable.getExtraInsetFraction())
                val half = (size / (viewport * 2)).toInt()
                val mid = size / 2
                for (layer in listOfNotNull(icon.background, icon.foreground)) {
                    layer.setBounds(mid - half, mid - half, mid + half, mid + half)
                    layer.draw(c)
                }
            } else {
                icon.setBounds(0, 0, size, size)
                icon.draw(c)
            }
            return b
        }

        private val RELOAD = listOf(
            Intent.ACTION_LOCALE_CHANGED,
            Intent.ACTION_MANAGED_PROFILE_ADDED,
            Intent.ACTION_MANAGED_PROFILE_REMOVED,
            Intent.ACTION_MANAGED_PROFILE_AVAILABLE,
            Intent.ACTION_MANAGED_PROFILE_UNAVAILABLE,
            Intent.ACTION_MANAGED_PROFILE_UNLOCKED,
        )
        private var apps: Apps? = null

        @Synchronized
        fun get(context: Context): Apps = apps ?: Apps(context.applicationContext, Handler(HandlerThread("fp-apps").apply { start() }.looper)).also { apps = it }
    }
}
