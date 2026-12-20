package net.seilent.funeplayer

import android.content.Intent
import android.content.res.Configuration
import android.os.Build
import android.os.Bundle
import android.os.SystemClock
import android.view.Display
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.Window
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.ViewModelProvider
import androidx.lifecycle.lifecycleScope
import kotlinx.coroutines.CoroutineScope
import net.seilent.funekit.Platform
import net.seilent.funekit.kit.stack.InputGate
import net.seilent.funeplayer.client.Photos
import net.seilent.funeplayer.launcher.ui.Launcher
import net.seilent.funeplayer.launcher.ui.LauncherModels
import net.seilent.funeplayer.launcher.ui.PadVolume
import net.seilent.funeplayer.launcher.ui.SaverKeys
import net.seilent.funeplayer.launcher.ui.VolumeKeys
import net.seilent.funekit.screens.music.MusicSource
import net.seilent.funeplayer.widget.CoverLaunch

class CoverActivity : ComponentActivity() {
    internal var ask by mutableLongStateOf(0L)
        private set
    private var npTop = false
    private var otherAsk by mutableLongStateOf(0L)
    private var other = false
    private var started by mutableIntStateOf(0)
    private var offCover = false
    private val gate = InputGate()
    private val volumeKeys = VolumeKeys()
    private val saverKeys = SaverKeys()
    private val pad = PadVolume(lifecycleScope, { SystemClock.uptimeMillis() }, false) { d ->
        volumeKeys.press?.invoke(d)
    }
    internal val bars = WindowBars()
    private var multi by mutableStateOf(false)
    private var input: Window.Callback? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        input = window.callback
        window.callback = gated(window.callback, gate, null, saverKeys)
        if (CoverLaunch.asked(intent, savedInstanceState != null)) ask = CoverLaunch.clock()
        if (CoverLaunch.other(intent, savedInstanceState != null)) otherAsk = CoverLaunch.clock()
        if (!CoverLaunch.onCover(this)) {
            offCover = true
            return
        }
        (application as FuneApp).resumed = Resumed.Cover
        Platform.hostWindow(this)
        bars.created(this)
        Platform.systemBars(this, bars.shown)
        multi = isInMultiWindowMode
        setContent {
            val quickplay = remember { { _: CoroutineScope -> PlayerLink.quickplay(this) } }
            val music: suspend () -> MusicSource = remember { { PlayerLink.music(this) } }
            val photos: suspend () -> Photos = remember { { PlayerLink.of(this).photos } }
            Launcher(null, 0, false, quickplay, music, photos, cover = true, npAsk = ask, onNpTop = { npTop = it }, lyricsOther = otherAsk, onOther = { other = it }, started = started, gate = gate, volumeKeys = volumeKeys, saverKeys = saverKeys, inMultiWindow = multi, onBars = {
                if (bars.take(it) && !offCover) Platform.systemBars(this, bars.shown)
            }) {}
        }
        window.setBackgroundDrawable(null)
    }

    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean =
        volumeKeys.key(event) || pad.key(event) || super.onKeyDown(keyCode, event)

    override fun onKeyUp(keyCode: Int, event: KeyEvent): Boolean =
        volumeKeys.key(event) || pad.key(event) || super.onKeyUp(keyCode, event)

    override fun dispatchTouchEvent(ev: MotionEvent): Boolean {
        if (ev.actionMasked == MotionEvent.ACTION_DOWN) pad.stop()
        return super.dispatchTouchEvent(ev)
    }

    override fun onDestroy() {
        input?.let { window.callback = it }
        gate.dispose()
        pad.dispose()
        super.onDestroy()
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        if (intent.action == CoverLaunch.NOW_PLAYING) ask = CoverLaunch.clock()
        if (CoverLaunch.other(intent, false)) otherAsk = CoverLaunch.clock()
        mark()
    }

    override fun onMultiWindowModeChanged(isInMultiWindowMode: Boolean, newConfig: Configuration) {
        super.onMultiWindowModeChanged(isInMultiWindowMode, newConfig)
        multi = isInMultiWindowMode
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        mark()
    }

    override fun onStart() {
        super.onStart()
        val app = application as FuneApp
        app.started++
        started = app.started
        expire()
        check()
    }

    override fun onResume() {
        super.onResume()
        if (!offCover) (application as FuneApp).resumed = Resumed.Cover
        expire()
        if (!offCover) Platform.systemBars(this, bars.shown)
        check()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (!hasFocus) {
            pad.stop()
            return
        }
        if (!offCover && Build.VERSION.SDK_INT <= Build.VERSION_CODES.Q) Platform.systemBars(this, bars.shown)
        check()
    }

    private fun expire() {
        if (CoverLaunch.stale(ask, CoverLaunch.clock())) ask = 0L
    }

    private fun mark() {
        if (offCover || CoverLaunch.onCover(this)) return
        offCover = true
        if (lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)) check()
    }

    private fun check() {
        if (!offCover || isFinishing) return
        if (!CoverLaunch.mainLit(this)) return
        val carry = npTop || ask > ViewModelProvider(this)[LauncherModels::class.java].npHandled
        startActivity(CoverLaunch.main(this, carry, other), CoverLaunch.options(Display.DEFAULT_DISPLAY).toBundle())
        finishAndRemoveTask()
    }
}
