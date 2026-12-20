package net.seilent.funeplayer

import android.Manifest
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.res.Configuration
import android.media.AudioManager
import android.os.Build
import android.os.Bundle
import android.os.PowerManager
import android.os.SystemClock
import android.view.KeyEvent
import android.view.Window
import androidx.activity.ComponentActivity
import androidx.activity.OnBackPressedCallback
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.core.content.ContextCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.ViewModelProvider
import kotlinx.coroutines.CoroutineScope
import net.seilent.funekit.Platform
import net.seilent.funekit.kit.Toast
import net.seilent.funekit.kit.stack.InputGate
import net.seilent.funekit.kit.stack.KeyCode
import net.seilent.funekit.kit.stack.PadKey
import net.seilent.funekit.kit.stack.padKeyOf
import net.seilent.funekit.screens.host.IdleClock
import net.seilent.funeplayer.client.Artists
import net.seilent.funeplayer.client.Deletes
import net.seilent.funeplayer.client.LyricFetch
import net.seilent.funeplayer.client.Photos
import net.seilent.funeplayer.client.Scans
import net.seilent.funeplayer.launcher.AppQuickplay
import net.seilent.funeplayer.launcher.Apps
import net.seilent.funeplayer.launcher.ui.InputDowns
import net.seilent.funeplayer.launcher.ui.Launcher
import net.seilent.funeplayer.launcher.ui.LauncherModels
import net.seilent.funeplayer.launcher.ui.PadKeys
import net.seilent.funeplayer.launcher.ui.PlayKeys
import net.seilent.funeplayer.launcher.ui.SaverKeys
import net.seilent.funeplayer.launcher.ui.VolumeKeys
import net.seilent.funekit.screens.music.MusicSource
import net.seilent.funeplayer.widget.CoverLaunch

class MainActivity : ComponentActivity() {
    private var homes by mutableIntStateOf(0)
    private var safe by mutableStateOf(false)
    private var homeTask = false
    private var npAsk by mutableLongStateOf(0L)
    private var npTop = false
    private var otherAsk by mutableLongStateOf(0L)
    private var other = false
    private var updateAsk by mutableLongStateOf(0L)
    private var started by mutableIntStateOf(0)
    private var shownOn = 0
    private var marked = false
    private var forwarded = false
    private val gate = InputGate().apply {
        backCodes += (KeyCode.BUTTON_A..KeyCode.BUTTON_MODE).filter { padKeyOf(it) == PadKey.Back }
    }
    internal val idle: IdleClock get() = (application as FuneApp).idle
    private val volumeKeys = VolumeKeys()
    internal val saverKeys = SaverKeys()
    private val padKeys = PadKeys()
    private val inputDowns = InputDowns()
    private val playKeys = PlayKeys()
    internal val bars = WindowBars()
    private var multi by mutableStateOf(false)
    private var input: Window.Callback? = null
    private var screens: BroadcastReceiver? = null
    private var toast: Toast? = null
    private val update: AppUpdate? get() = (application as FuneApp).update
    private val notifyAsk = registerForActivityResult(ActivityResultContracts.RequestPermission()) { update?.notifyAnswered(it) }
    private val root = object : OnBackPressedCallback(true) {
        override fun handleOnBackPressed() {
            idle.stamp(SystemClock.uptimeMillis())
            if (homeTask && HomeRole.held(this@MainActivity)) return
            moveTaskToBack(true)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        val app = application as FuneApp
        val forwards = CoverLaunch.forwards(intent)
        if (forwards && CoverLaunch.onCover(this) && CoverLaunch.lit(this)) {
            super.onCreate(null)
            startActivity(CoverLaunch.cover(this, false), CoverLaunch.options(CoverLaunch.displayId(this)).toBundle())
            finish()
            return
        }
        app.resumed = Resumed.Main
        shownOn = CoverLaunch.displayId(this)
        if (forwards && CoverLaunch.onCover(this)) marked = true
        if (CoverLaunch.asked(intent, savedInstanceState != null)) npAsk = CoverLaunch.clock()
        if (CoverLaunch.other(intent, savedInstanceState != null)) otherAsk = CoverLaunch.clock()
        if (updating(intent, savedInstanceState != null)) updateAsk = CoverLaunch.clock()
        val start = SafeHome.start(this)
        val cold = !app.launched
        app.launched = true
        val restore = savedInstanceState != null && !start.safe && !(cold && home(intent))
        super.onCreate(if (restore) savedInstanceState else null)
        input = window.callback
        window.callback = gated(window.callback, gate, idle, saverKeys, inputDowns)
        watchScreen()
        coreExtra(this, intent)
        safe = start.safe
        homeTask = home(intent)
        Platform.hostWindow(this)
        bars.created(this)
        Platform.systemBars(this, bars.shown)
        multi = isInMultiWindowMode
        onBackPressedDispatcher.addCallback(this, root)
        rootState()
        if (start.settings) HomeRole.settings(this)
        setContent {
            val quickplay = remember { { scope: CoroutineScope -> AppQuickplay(PlayerLink.quickplay(this), Apps.get(this), scope) } }
            val music: suspend () -> MusicSource = remember { { PlayerLink.music(this) } }
            val photos: suspend () -> Photos = remember { { PlayerLink.of(this).photos } }
            val deletes: suspend () -> Deletes = remember { { PlayerLink.of(this).deletes } }
            val scans: suspend () -> Scans = remember { { PlayerLink.of(this).scans } }
            val artists: suspend () -> Artists = remember { { PlayerLink.of(this).artists } }
            val lyricFetch: suspend () -> LyricFetch = remember { { PlayerLink.of(this).lyricFetch } }
            val seam = remember { launcherSeam(this) }
            Launcher(
                remember { Apps.get(this) }, homes, safe, quickplay, music, photos, deletes, scans, lyricFetch,
                artists = artists, npAsk = npAsk, onNpTop = { npTop = it }, lyricsOther = otherAsk,
                onOther = { other = it }, updateAsk = updateAsk, started = started, gate = gate,
                volumeKeys = volumeKeys, idle = idle, saverKeys = saverKeys, padKeys = padKeys, playKeys = playKeys,
                inputDowns = inputDowns, inMultiWindow = multi, onToast = { toast = it }, seam = seam, onBars = {
                    if (bars.take(it)) Platform.systemBars(this, bars.shown)
                },
            ) {
                SafeHome.retry(this)
                safe = false
            }
        }
        window.setBackgroundDrawable(null)
    }

    private fun watchScreen() {
        val r = object : BroadcastReceiver() {
            override fun onReceive(context: Context, intent: Intent) {
                if (intent.action == Intent.ACTION_DREAMING_STARTED) {
                    land()
                    return
                }
                idle.screen(intent.action == Intent.ACTION_SCREEN_ON, SystemClock.uptimeMillis())
                if (intent.action == Intent.ACTION_SCREEN_ON) update?.due()
                if (intent.action == Intent.ACTION_SCREEN_OFF) {
                    saverKeys.off()
                    land()
                }
            }
        }
        val f = IntentFilter(Intent.ACTION_SCREEN_OFF).apply {
            addAction(Intent.ACTION_SCREEN_ON)
            addAction(Intent.ACTION_DREAMING_STARTED)
        }
        ContextCompat.registerReceiver(this, r, f, ContextCompat.RECEIVER_NOT_EXPORTED)
        screens = r
        idle.screen(getSystemService(PowerManager::class.java).isInteractive, SystemClock.uptimeMillis())
    }

    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean =
        volumeKeys.key(event) || padKeys.key(event) ||
            playKeys.down(event, resources.configuration.navigation, npTop) || super.onKeyDown(keyCode, event)

    override fun onKeyLongPress(keyCode: Int, event: KeyEvent): Boolean = playKeys.long(event) || super.onKeyLongPress(keyCode, event)

    override fun onKeyUp(keyCode: Int, event: KeyEvent): Boolean =
        volumeKeys.key(event) || padKeys.key(event) ||
            playKeys.up(event) { getSystemService(AudioManager::class.java)?.dispatchMediaKeyEvent(it) } ||
            super.onKeyUp(keyCode, event)

    override fun onDestroy() {
        idle.resumed(false, SystemClock.uptimeMillis())
        idle.focus(false, SystemClock.uptimeMillis())
        input?.let { window.callback = it }
        screens?.let { unregisterReceiver(it) }
        gate.dispose()
        super.onDestroy()
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        idle.stamp(SystemClock.uptimeMillis())
        coreExtra(this, intent)
        if (intent.action == CoverLaunch.NOW_PLAYING) npAsk = CoverLaunch.clock()
        if (CoverLaunch.other(intent, false)) otherAsk = CoverLaunch.clock()
        if (updating(intent, false)) updateAsk = CoverLaunch.clock()
        if (CoverLaunch.forwards(intent) && CoverLaunch.onCover(this)) {
            forwarded = false
            mark()
        }
        if (!home(intent)) return
        homeTask = true
        rootState()
        homes++
    }

    override fun onStart() {
        super.onStart()
        val app = application as FuneApp
        app.started++
        started = app.started
        expire()
        check()
        update?.let { u ->
            u.due()
            u.shown { a, b -> runOnUiThread { toast?.show(SystemClock.uptimeMillis(), a, b) } }
        }
    }

    override fun onResume() {
        super.onResume()
        idle.resumed(true, SystemClock.uptimeMillis())
        (application as FuneApp).resumed = Resumed.Main
        rootState()
        Platform.systemBars(this, bars.shown)
        expire()
        check()
        update?.let { u ->
            u.front = { open(it) }
            u.askNotify = { lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED) && !bars.scene && askNotice() }
            u.resumed(packageManager.canRequestPackageInstalls())
        }
    }

    override fun onPause() {
        idle.resumed(false, SystemClock.uptimeMillis())
        land()
        update?.let { u ->
            u.front = null
            u.askNotify = null
        }
        super.onPause()
    }

    override fun onStop() {
        super.onStop()
        update?.left()
    }

    private fun askNotice(): Boolean {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU) return false
        notifyAsk.launch(Manifest.permission.POST_NOTIFICATIONS)
        return true
    }

    private fun land() {
        saverKeys.land()
        bars.landed()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        idle.focus(hasFocus, SystemClock.uptimeMillis())
        if (hasFocus && Build.VERSION.SDK_INT <= Build.VERSION_CODES.Q) Platform.systemBars(this, bars.shown)
        if (hasFocus) check()
    }

    override fun onMultiWindowModeChanged(isInMultiWindowMode: Boolean, newConfig: Configuration) {
        super.onMultiWindowModeChanged(isInMultiWindowMode, newConfig)
        multi = isInMultiWindowMode
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        val was = shownOn
        shownOn = CoverLaunch.displayId(this)
        if (!CoverLaunch.onCover(this)) {
            marked = false
            forwarded = false
        } else if (shownOn != was) {
            mark()
        }
    }

    private fun expire() {
        if (CoverLaunch.stale(npAsk, CoverLaunch.clock())) npAsk = 0L
    }

    private fun mark() {
        marked = true
        if (lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)) check()
    }

    private fun check() {
        if (!marked || forwarded || isFinishing || !CoverLaunch.lit(this)) return
        forwarded = true
        marked = false
        val carry = npTop || npAsk > ViewModelProvider(this)[LauncherModels::class.java].npHandled
        startActivity(CoverLaunch.cover(this, carry, other), CoverLaunch.options(CoverLaunch.displayId(this)).toBundle())
        if (homeTask) moveTaskToBack(true) else finishAndRemoveTask()
    }

    private fun rootState() {
        root.isEnabled = Build.VERSION.SDK_INT < Build.VERSION_CODES.S || homeTask
    }

    private fun home(i: Intent?): Boolean = i?.action == Intent.ACTION_MAIN && i.hasCategory(Intent.CATEGORY_HOME)

    private fun updating(i: Intent?, saved: Boolean): Boolean =
        !saved && i?.action == AppUpdate.ACTION_UPDATE && i.flags and Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY == 0 &&
            update?.take(i.getStringExtra(AppUpdate.EXTRA_NONCE)) == true
}
