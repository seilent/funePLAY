package net.seilent.funeplayer

import android.content.Intent
import android.media.AudioManager
import android.os.Build
import android.os.Bundle
import android.os.PowerManager
import android.os.SystemClock
import android.util.Log
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.OnBackPressedCallback
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalView
import androidx.core.view.ViewCompat
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.lifecycleScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.stateIn
import net.seilent.funekit.FuneTheme
import net.seilent.funekit.Platform
import net.seilent.funekit.Surface
import net.seilent.funekit.kit.hostGround
import net.seilent.funekit.navMode
import net.seilent.funekit.scale
import net.seilent.funekit.screens.host.rememberNpFeeds
import net.seilent.funekit.screens.lock.LockScreen
import net.seilent.funekit.screens.lock.LockState
import net.seilent.funeplayer.launcher.AudioVolume
import net.seilent.funeplayer.launcher.Prefs
import net.seilent.funeplayer.launcher.ui.BackdropInputs
import net.seilent.funeplayer.launcher.ui.PadVolume
import net.seilent.funeplayer.launcher.ui.VolumeKeys
import net.seilent.funeplayer.launcher.ui.artistBackdrop
import net.seilent.funeplayer.launcher.ui.clockText
import net.seilent.funeplayer.launcher.ui.noPhone
import net.seilent.funeplayer.launcher.ui.pageScaleKey
import net.seilent.funeplayer.launcher.ui.watchInsets
import net.seilent.funeplayer.ui.music.VolumeSource
import net.seilent.funeplayer.ui.settings.Look

private const val TAG = "fp-lock"

internal fun lockLog(line: String) {
    Log.w(TAG, line)
}

class LockActivity : ComponentActivity() {
    private val state = LockState()
    private val keys = VolumeKeys()
    private val keyguard by lazy { Keyguard.of(this) }
    private val now: () -> Long = { SystemClock.uptimeMillis() }
    private val pad = PadVolume(lifecycleScope, now, true) { d -> if (normal()) state.volume(d) }
    internal var under by mutableStateOf(false)
        private set
    internal var pending = false
        private set
    private var slept = false
    private var shown = false
    private var took = true
    private var early = KeyEvent.KEYCODE_UNKNOWN
    private val back = object : OnBackPressedCallback(true) {
        override fun handleOnBackPressed() = Unit
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O_MR1) showWhenLocked()
        lockLog("lock: created")
        if (savedInstanceState == null && late()) return
        keys.press = { d -> took = state.volume(d) }
        Platform.edgeToEdge(this)
        Platform.systemBars(this, false)
        onBackPressedDispatcher.addCallback(this, back)
        setContent { Lock() }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        if (late()) return
        screenOff()
    }

    override fun onStart() {
        super.onStart()
        (application as FuneApp).started++
    }

    override fun onResume() {
        super.onResume()
        if (isFinishing) return
        (application as FuneApp).resumed = Resumed.Lock
        Platform.systemBars(this, false)
        pending = false
        val k = keyguard
        under = k.locked
        if (!interactive()) return
        if (!shown) {
            shown = true
            lockLog("lock: shown")
        }
        if (k.locked && !k.secure) dismiss(k, false)
    }

    override fun onPause() {
        slept = !interactive()
        super.onPause()
    }

    override fun onStop() {
        super.onStop()
        if (isFinishing) return
        if (slept) screenOff() else if (!pending) close()
    }

    override fun onDestroy() {
        pad.dispose()
        keyguard.cancel()
        super.onDestroy()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (!hasFocus) pad.stop()
        if (hasFocus && Build.VERSION.SDK_INT <= Build.VERSION_CODES.Q) Platform.systemBars(this, false)
        keyguard.focused(hasFocus)
    }

    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean =
        volumeKey(event) || pad.key(event) || super.onKeyDown(keyCode, event)

    override fun onKeyUp(keyCode: Int, event: KeyEvent): Boolean =
        volumeKey(event) || pad.key(event) || super.onKeyUp(keyCode, event)

    override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
        if (ev.actionMasked == MotionEvent.ACTION_DOWN) pad.stop()
        return super.dispatchTouchEvent(ev)
    }

    internal fun clock(): String = clockText(System.currentTimeMillis(), Look.of(Prefs.of(this).values.value).clock)

    internal fun refresh() {
        under = keyguard.locked
    }

    internal fun opened() {
        lockLog("lock: opened")
        val k = keyguard
        val locked = k.locked
        under = locked
        val system = locked && !k.asks && k.secure
        if (system) lockLog("lock: secure, to the system keyguard")
        if (locked && !system) dismiss(k, true) else close()
    }

    private fun late(): Boolean {
        if (!interactive() || keyguard.locked) return false
        lockLog("lock: late")
        close()
        return true
    }

    private fun screenOff() {
        keyguard.cancel()
        pending = false
        shown = false
        state.screenOff()
    }

    private fun dismiss(k: Keyguard, end: Boolean) {
        val secure = k.secure
        pending = true
        k.dismiss(this) { dismissed(it, end, secure) }
    }

    private fun dismissed(r: Dismissal, end: Boolean, secure: Boolean) {
        pending = false
        refresh()
        lockLog(
            when (r) {
                Dismissal.Done -> "lock: keyguard dismissed"
                Dismissal.Failed -> "lock: dismiss failed"
                Dismissal.Cancelled -> "lock: dismiss cancelled"
            },
        )
        if (!end) return
        if (r == Dismissal.Done || !secure || (r == Dismissal.Failed && !under)) close() else state.rest()
    }

    private fun close() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) overrideActivityTransition(OVERRIDE_TRANSITION_CLOSE, 0, 0)
        finish()
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.UPSIDE_DOWN_CAKE) noTransition()
    }

    @Suppress("DEPRECATION")
    private fun noTransition() = overridePendingTransition(0, 0)

    @Suppress("DEPRECATION")
    private fun showWhenLocked() = window.addFlags(WindowManager.LayoutParams.FLAG_SHOW_WHEN_LOCKED)

    private fun interactive(): Boolean = getSystemService(PowerManager::class.java).isInteractive

    private fun normal(): Boolean = getSystemService(AudioManager::class.java)?.mode == AudioManager.MODE_NORMAL

    private fun volumeKey(e: KeyEvent): Boolean {
        if (!normal()) return false
        if (e.keyCode == early) {
            if (e.action == KeyEvent.ACTION_UP) early = KeyEvent.KEYCODE_UNKNOWN
            return false
        }
        took = true
        if (!keys.key(e)) return false
        if (took) return true
        lockLog("lock: key early")
        early = e.keyCode
        return false
    }

    @Composable
    private fun Lock() {
        val view = LocalView.current
        val config = LocalConfiguration.current
        val density = LocalDensity.current
        watchInsets(density)
        val insets = ViewCompat.getRootWindowInsets(view)
        if (insets == null) {
            Box(Modifier.fillMaxSize().hostGround())
            return
        }
        val dpi = remember(config) { Platform.dpi(this) }
        val w = Platform.window(this, insets, dpi)
        val nav = navMode(w)
        val s = remember(pageScaleKey(w, nav, config.screenWidthDp, config.screenHeightDp, dpi)) { scale(w, nav, Surface.Saver) }
        val scope = rememberCoroutineScope()
        val lifecycle = LocalLifecycleOwner.current.lifecycle
        val music = remember { PlayerLink.music(this) }
        val photos = remember { PlayerLink.of(this).photos }
        val inputs = remember { MutableStateFlow(BackdropInputs(null, null, 0, 0, false)) }
        val artist = remember(lifecycle) { artistBackdrop(lifecycle, scope, inputs, ::lockLog) }
        SideEffect { inputs.value = BackdropInputs(photos, music.player.state, s.widthPx, s.heightPx, false) }
        val track by remember(music, scope) { music.player.state.map { it.track }.stateIn(scope, SharingStarted.Eagerly, music.player.state.value.track) }.collectAsState()
        val feeds = rememberNpFeeds(music, noPhone, artist.picture, s, Dispatchers.Default, ::lockLog, now, true, cover = { !artist.wanted(track) })
        val volume = remember(music) { VolumeSource(music.settings, AudioVolume(this)) }
        FuneTheme(s) {
            LockScreen(state, feeds, s, ::clock, volume, under, ::refresh, ::opened, ::lockLog, now, System::currentTimeMillis)
        }
    }
}
