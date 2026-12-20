package net.seilent.funeplayer.settings

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.hardware.usb.UsbConstants
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbEndpoint
import android.hardware.usb.UsbManager
import android.os.Build
import android.os.SystemClock
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.core.content.ContextCompat
import androidx.lifecycle.compose.LifecycleResumeEffect
import net.seilent.funekit.api.Settings
import net.seilent.funekit.api.engine.Output
import net.seilent.funekit.api.engine.Outputs
import net.seilent.funekit.api.engine.Sound
import net.seilent.funeplayer.ui.settings.AppOffers

private const val ASK = "net.seilent.funeplayer.USB_ASK"
private const val NOT_EXPORTED = ContextCompat.RECEIVER_NOT_EXPORTED
private const val PREFS = "usb_ask"
private const val WARNED = "dop warned "
private const val DENIED = "denied "
private const val ASK_MS = 60_000L
private const val STREAMING = 2
private const val FEEDBACK = 1
private const val IMPLICIT = 2

data class DacInfo(val name: String, val vendor: Int, val product: Int, val productName: String?, val records: Boolean, val permission: Boolean) {
    val id: String get() = "%04x:%04x".format(vendor, product)
}

enum class AskStep { Update, Usb, None }

fun askStep(dac: DacInfo?, denied: Boolean, auto: Boolean, askedThisAttach: Boolean): AskStep = when {
    dac == null -> if (auto) AskStep.None else AskStep.Update
    auto -> if (denied || askedThisAttach) AskStep.None else AskStep.Usb
    else -> AskStep.Usb
}

fun dacOf(dacs: List<DacInfo>, product: String?): DacInfo? = dacs.firstOrNull { it.productName != null && it.productName == product } ?: dacs.lastOrNull()

interface UsbAsker {
    fun dacs(): List<DacInfo>

    fun usb(name: String)
}

private fun streams(d: UsbDevice, dir: Int): Boolean = (0 until d.interfaceCount).map { d.getInterface(it) }.any { i ->
    i.interfaceClass == UsbConstants.USB_CLASS_AUDIO && i.interfaceSubclass == STREAMING &&
        (0 until i.endpointCount).map { i.getEndpoint(it) }.any { it.type == UsbConstants.USB_ENDPOINT_XFER_ISOC && it.direction == dir }
}

private fun usage(e: UsbEndpoint): Int = e.attributes shr 4 and 3

private fun captures(d: UsbDevice): Boolean = (0 until d.interfaceCount).map { d.getInterface(it) }.any { i ->
    val iso = (0 until i.endpointCount).map { i.getEndpoint(it) }.filter { it.type == UsbConstants.USB_ENDPOINT_XFER_ISOC }
    val data = iso.firstOrNull { it.direction == UsbConstants.USB_DIR_OUT && usage(it) != FEEDBACK && usage(it) != IMPLICIT } ?: iso.firstOrNull { usage(it) != FEEDBACK }
    i.interfaceClass == UsbConstants.USB_CLASS_AUDIO && i.interfaceSubclass == STREAMING && data?.direction == UsbConstants.USB_DIR_IN
}

fun deviceOf(intent: Intent): UsbDevice? =
    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
        intent.getParcelableExtra(UsbManager.EXTRA_DEVICE, UsbDevice::class.java)
    } else {
        @Suppress("DEPRECATION")
        intent.getParcelableExtra(UsbManager.EXTRA_DEVICE)
    }

class AndroidUsbAsker(private val context: Context) : UsbAsker {
    private val manager: UsbManager? = context.getSystemService(UsbManager::class.java)

    private fun devices(): List<UsbDevice> = manager?.deviceList?.values.orEmpty().filter { streams(it, UsbConstants.USB_DIR_OUT) }

    override fun dacs(): List<DacInfo> = devices().map { d ->
        DacInfo(d.deviceName, d.vendorId, d.productId, d.productName, captures(d), manager?.hasPermission(d) == true)
    }

    override fun usb(name: String) {
        val d = devices().firstOrNull { it.deviceName == name } ?: return
        val flags = PendingIntent.FLAG_UPDATE_CURRENT or if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) PendingIntent.FLAG_MUTABLE else 0
        manager?.requestPermission(d, PendingIntent.getBroadcast(context, 0, Intent(ASK).setPackage(context.packageName), flags))
    }
}

fun dopWarned(context: Context, dac: String): Boolean = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).getBoolean(WARNED + dac, false)

fun markDopWarned(context: Context, dac: String) {
    context.getSharedPreferences(PREFS, Context.MODE_PRIVATE).edit().putBoolean(WARNED + dac, true).apply()
}

class UsbAsks(
    private val context: Context,
    private val asker: UsbAsker,
    private val update: (Sound) -> Unit,
    private val clock: () -> Long = SystemClock::uptimeMillis,
) {
    var micOff by mutableStateOf(false)
        private set
    private var pending: Sound? = null
    private var pendingAt = 0L
    private var target: String? = null
    private var asked: String? = null
    private val prefs get() = context.getSharedPreferences(PREFS, Context.MODE_PRIVATE)

    fun dac(outputs: Outputs): DacInfo? = dacOf(asker.dacs(), outputs.dac)

    fun tap(then: Sound, outputs: Outputs) = ask(then, outputs, false)

    fun resume(sound: Sound, outputs: Outputs) {
        if (sound.output == Output.Usb && outputs.asks && AppOffers.offered.usb) ask(sound, outputs, true)
    }

    private fun ask(then: Sound, outputs: Outputs, auto: Boolean) {
        if (pending != null && clock() - pendingAt < ASK_MS && asker.dacs().any { it.name == target }) return
        pending = null
        val d = dac(outputs)
        val p = prefs
        val denied = d != null && p.getBoolean(DENIED + d.id, false)
        val step = askStep(d, denied, auto, d != null && d.name == asked)
        if (d == null || step == AskStep.None) {
            if (step == AskStep.Update) update(then)
            return
        }
        if (!auto) p.edit().remove(DENIED + d.id).apply()
        pending = then
        pendingAt = clock()
        target = d.name
        askUsb(d.name)
    }

    private fun askUsb(name: String) {
        asked = name
        asker.usb(name)
    }

    fun answered(name: String?, granted: Boolean) {
        if (name == null || name != target) return
        val then = pending
        pending = null
        val d = asker.dacs().firstOrNull { it.name == name }
        val has = d?.permission == true
        micOff = granted && !has && d?.records == true
        if (!granted && d != null) prefs.edit().putBoolean(DENIED + d.id, true).apply()
        if (granted && has && then != null) update(then)
    }

    fun receiver(): BroadcastReceiver = object : BroadcastReceiver() {
        override fun onReceive(c: Context, intent: Intent) {
            answered(deviceOf(intent)?.deviceName, intent.getBooleanExtra(UsbManager.EXTRA_PERMISSION_GRANTED, false))
        }
    }
}

@Composable
fun rememberUsbAsks(settings: Settings?, offered: Boolean, asker: UsbAsker? = null, log: (String) -> Unit = {}, run: (suspend () -> Unit) -> Unit): UsbAsks? {
    val context = LocalContext.current
    val st by rememberUpdatedState(settings)
    val runNow by rememberUpdatedState(run)
    val logNow by rememberUpdatedState(log)
    val asks = remember(context, offered, asker) {
        if (!offered) {
            null
        } else {
            UsbAsks(context, asker ?: AndroidUsbAsker(context), { s -> runNow { whenOffered(logNow, "usb output") { st?.update(s) } } })
        }
    }
    DisposableEffect(asks) {
        val r = asks?.receiver()
        if (r != null) ContextCompat.registerReceiver(context, r, IntentFilter(ASK), NOT_EXPORTED)
        onDispose { if (r != null) context.unregisterReceiver(r) }
    }
    LifecycleResumeEffect(asks, settings) {
        val s = st
        if (asks != null && s != null) asks.resume(s.sound.value, s.outputs.value)
        onPauseOrDispose {}
    }
    return asks
}
