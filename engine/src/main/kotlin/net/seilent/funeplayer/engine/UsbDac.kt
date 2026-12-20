package net.seilent.funeplayer.engine

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.hardware.usb.UsbConstants
import android.media.AudioDeviceInfo
import android.media.AudioManager
import android.hardware.usb.UsbDevice
import android.hardware.usb.UsbDeviceConnection
import android.hardware.usb.UsbManager
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.PowerManager
import androidx.core.content.ContextCompat
import java.util.concurrent.ConcurrentHashMap

class UsbIf(val number: Int, val cls: Int, val subclass: Int, val isoOut: Boolean)

class UsbDev(val name: String, val vendor: Int, val product: Int, val productName: String?, val ifaces: List<UsbIf>)

data class UsbView(val attached: Boolean = false, val dac: String? = null, val permission: Boolean = false)

interface UsbConn {
    val fd: Int
    fun raw(): ByteArray?
    fun serial(): String
    fun claim(iface: Int, force: Boolean): Boolean
    fun release(iface: Int): Boolean
    fun close()
}

interface UsbPort {
    fun devices(): List<UsbDev>
    fun hasPermission(name: String): Boolean
    fun open(name: String): UsbConn?
    fun outputOf(product: String?): Int = -1
}

interface Wake {
    fun acquire(timeoutMs: Long)
    fun release()
}

object UsbClaim {
    @Volatile
    var on = false
}

class DacAnswer(
    val why: String,
    val name: String = "",
    val vendor: Int = 0,
    val product: Int = 0,
    val serial: String = "",
    val fd: Int = -1,
    val desc: ByteArray = ByteArray(0),
    val ifaces: IntArray = IntArray(0),
)

class UsbDac(private val port: UsbPort, private val power: Wake, private val offered: () -> Boolean = { true }, private val log: (String) -> Unit = {}) {
    private val lock = Any()
    private val attached = ArrayList<UsbDev>()
    private val wakeLock = Any()
    private var waking = false
    private var playingUsb = false

    private class Held(val conn: UsbConn, val claimed: List<UsbIf>, val product: String?) {
        @Volatile
        var leaked = false
    }

    private val held = ConcurrentHashMap<String, Held>()

    @Volatile
    var onAttached: (String, Boolean) -> Unit = { _, _ -> }

    @Volatile
    var onGone: (String) -> Unit = {}

    fun start() {
        val now = port.devices().filter(::isDac)
        synchronized(lock) {
            attached.clear()
            attached += now
        }
    }

    fun attach(dev: UsbDev) {
        if (!isDac(dev)) return
        synchronized(lock) {
            attached.removeAll { it.name == dev.name }
            attached += dev
        }
        onAttached(dev.name, port.hasPermission(dev.name))
    }

    fun detach(name: String) {
        val had = synchronized(lock) { attached.removeAll { it.name == name } }
        if (had) onGone(name)
    }

    fun names(): List<String> = synchronized(lock) { attached.map { it.name } }

    fun granted(name: String): Boolean = synchronized(lock) { attached.any { it.name == name } } && port.hasPermission(name)

    private fun newest(): UsbDev? = synchronized(lock) { attached.lastOrNull() }

    private fun named(name: String): UsbDev? = if (name.isEmpty()) newest() else synchronized(lock) { attached.firstOrNull { it.name == name } }

    fun view(): UsbView {
        val dev = newest() ?: return UsbView()
        return UsbView(true, dev.productName, port.hasPermission(dev.name))
    }

    fun probe(name: String): DacAnswer {
        if (!offered()) {
            log("usb probe refused, $NOT_OFFERED")
            return DacAnswer(NOT_OFFERED)
        }
        val dev = named(name) ?: return DacAnswer(NO_DAC)
        if (!port.hasPermission(dev.name)) return DacAnswer(NO_PERMISSION, dev.name)
        val c = port.open(dev.name) ?: return DacAnswer(NO_DAC, dev.name)
        try {
            val raw = c.raw() ?: return DacAnswer(DAC_ERROR, dev.name)
            return DacAnswer("", dev.name, dev.vendor, dev.product, c.serial(), -1, raw)
        } finally {
            c.close()
        }
    }

    fun hold(name: String, refused: List<String> = emptyList()): DacAnswer {
        if (!offered()) {
            log("usb hold refused, $NOT_OFFERED")
            return DacAnswer(NOT_OFFERED)
        }
        val dev = named(name) ?: return DacAnswer(NO_DAC)
        if (dev.name in refused || held.containsKey(dev.name)) return DacAnswer(DAC_ERROR, dev.name)
        if (!port.hasPermission(dev.name)) return DacAnswer(NO_PERMISSION, dev.name)
        UsbClaim.on = true
        val c = port.open(dev.name)
        if (c == null) {
            claimFlag()
            return DacAnswer(NO_DAC, dev.name)
        }
        val done = ArrayList<UsbIf>()
        fun unwind(): DacAnswer {
            for (r in releaseOrder(done)) runCatching { c.release(r.number) }
            runCatching { c.close() }
            claimFlag()
            return DacAnswer(DAC_ERROR, dev.name)
        }
        try {
            for (i in claimOrder(dev)) {
                if (!c.claim(i.number, true)) {
                    log("usb claim of interface ${i.number} refused")
                    return unwind()
                }
                done += i
            }
            val raw = c.raw() ?: return unwind()
            val answer = DacAnswer("", dev.name, dev.vendor, dev.product, c.serial(), c.fd, raw, IntArray(done.size) { done[it].number })
            held[dev.name] = Held(c, done, dev.productName)
            wakeCheck()
            return answer
        } catch (e: Exception) {
            log("usb hold of ${dev.name} failed: ${e.message}")
            return unwind()
        }
    }

    fun release(name: String): Int {
        val product = held[name]?.product
        drop(name, false)
        return port.outputOf(product)
    }

    fun closed(name: String) = drop(name, true)

    fun leaked(name: String) {
        held[name]?.leaked = true
        log("usb $name leaked natively, its connection kept")
        claimFlag()
        wakeCheck()
    }

    private fun drop(name: String, quiet: Boolean) {
        val h = held.remove(name) ?: return
        for (i in releaseOrder(h.claimed)) {
            val ok = runCatching { h.conn.release(i.number) }.getOrDefault(false)
            if (!ok && !quiet) log("usb release of interface ${i.number} on $name refused")
        }
        runCatching { h.conn.close() }
        claimFlag()
        wakeCheck()
    }

    private fun live(): Boolean = held.values.any { !it.leaked }

    private fun claimFlag() {
        UsbClaim.on = live()
    }

    fun reattach(): Pair<String, Int> {
        val devs = synchronized(lock) { attached.toList() }
        var back: UsbDev? = null
        for (dev in devs) {
            if (!port.hasPermission(dev.name)) continue
            val ac = dev.ifaces.firstOrNull { it.cls == UsbConstants.USB_CLASS_AUDIO && it.subclass == SUBCLASS_CONTROL } ?: continue
            val c = port.open(dev.name) ?: continue
            if (c.claim(ac.number, false)) {
                c.release(ac.number)
                log("usb ${dev.name} had no driver, handed back")
                if (back == null) back = dev
            }
            c.close()
        }
        return back?.let { it.name to port.outputOf(it.productName) } ?: ("" to -1)
    }

    fun session(playing: Boolean, usb: Boolean) {
        synchronized(wakeLock) { playingUsb = playing && usb }
        wakeCheck()
    }

    fun refresh() {
        synchronized(wakeLock) {
            if (waking) power.acquire(WAKE_MS)
        }
    }

    fun stop() {
        synchronized(wakeLock) {
            if (waking) power.release()
            waking = false
        }
    }

    private fun wakeCheck() {
        synchronized(wakeLock) {
            val want = playingUsb || live()
            if (want == waking) return
            waking = want
            if (want) power.acquire(WAKE_MS) else power.release()
        }
    }

    companion object {
        const val NO_DAC = "no dac"
        const val NO_PERMISSION = "no permission"
        const val DAC_ERROR = "dac error"
        const val NOT_OFFERED = "usb direct not offered"
        const val WAKE_MS = 600_000L
        const val REFRESH_MS = 60_000L
        private const val SUBCLASS_CONTROL = 1
        private const val SUBCLASS_STREAMING = 2

        fun isDac(dev: UsbDev): Boolean = dev.ifaces.any { it.cls == UsbConstants.USB_CLASS_AUDIO && it.subclass == SUBCLASS_STREAMING && it.isoOut }

        fun claimOrder(dev: UsbDev): List<UsbIf> {
            val audio = dev.ifaces.filter { it.cls == UsbConstants.USB_CLASS_AUDIO }.distinctBy { it.number }
            return audio.filter { it.subclass == SUBCLASS_CONTROL } + audio.filter { it.subclass != SUBCLASS_CONTROL }.sortedBy { it.number }
        }

        fun releaseOrder(ifaces: List<UsbIf>): List<UsbIf> =
            ifaces.filter { it.subclass != SUBCLASS_CONTROL }.sortedByDescending { it.number } + ifaces.filter { it.subclass == SUBCLASS_CONTROL }
    }
}

class AndroidUsbPort(context: Context) : UsbPort {
    private val usb: UsbManager? = context.getSystemService(UsbManager::class.java)
    private val audio: AudioManager? = context.getSystemService(AudioManager::class.java)

    override fun devices(): List<UsbDev> = usb?.deviceList?.values?.map { devOf(it) }.orEmpty()

    override fun hasPermission(name: String): Boolean {
        val u = usb ?: return false
        return u.deviceList[name]?.let { u.hasPermission(it) } ?: false
    }

    override fun outputOf(product: String?): Int {
        val usb = audio?.getDevices(AudioManager.GET_DEVICES_OUTPUTS).orEmpty()
            .filter { it.type == AudioDeviceInfo.TYPE_USB_DEVICE || it.type == AudioDeviceInfo.TYPE_USB_HEADSET }
        val named = usb.filter { !product.isNullOrEmpty() && it.productName?.toString()?.contains(product) == true }
        return (named.singleOrNull() ?: usb.singleOrNull())?.id ?: -1
    }

    override fun open(name: String): UsbConn? {
        val u = usb ?: return null
        val d = u.deviceList[name] ?: return null
        val c = runCatching { u.openDevice(d) }.getOrNull() ?: return null
        return Conn(d, c)
    }

    private class Conn(private val d: UsbDevice, private val c: UsbDeviceConnection) : UsbConn {
        override val fd: Int get() = c.fileDescriptor

        override fun raw(): ByteArray? = c.rawDescriptors

        override fun serial(): String = runCatching { c.serial ?: d.serialNumber }.getOrNull().orEmpty()

        override fun claim(iface: Int, force: Boolean): Boolean = find(iface)?.let { c.claimInterface(it, force) } ?: false

        override fun release(iface: Int): Boolean = find(iface)?.let { c.releaseInterface(it) } ?: false

        override fun close() = c.close()

        private fun find(n: Int) = (0 until d.interfaceCount).map { d.getInterface(it) }.firstOrNull { it.id == n && it.alternateSetting == 0 }
    }

    companion object {
        fun devOf(d: UsbDevice): UsbDev {
            val ifaces = (0 until d.interfaceCount).map { d.getInterface(it) }.map { i ->
                val out = (0 until i.endpointCount).map { i.getEndpoint(it) }
                    .any { it.type == UsbConstants.USB_ENDPOINT_XFER_ISOC && it.direction == UsbConstants.USB_DIR_OUT }
                UsbIf(i.id, i.interfaceClass, i.interfaceSubclass, out)
            }
            val merged = ifaces.groupBy { it.number }.map { (n, alts) -> UsbIf(n, alts[0].cls, alts[0].subclass, alts.any { it.isoOut }) }
            return UsbDev(d.deviceName, d.vendorId, d.productId, runCatching { d.productName }.getOrNull(), merged)
        }

        fun register(context: Context, dac: UsbDac): HandlerThread {
            val t = HandlerThread(CTL).apply { start() }
            val receiver = object : BroadcastReceiver() {
                override fun onReceive(c: Context, intent: Intent) {
                    val d = device(intent) ?: return
                    when (intent.action) {
                        UsbManager.ACTION_USB_DEVICE_ATTACHED -> dac.attach(devOf(d))
                        UsbManager.ACTION_USB_DEVICE_DETACHED -> dac.detach(d.deviceName)
                    }
                }
            }
            val filter = IntentFilter().apply {
                addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED)
                addAction(UsbManager.ACTION_USB_DEVICE_DETACHED)
            }
            val on = Handler(t.looper)
            ContextCompat.registerReceiver(context, receiver, filter, null, on, ContextCompat.RECEIVER_NOT_EXPORTED)
            return t
        }

        private fun device(intent: Intent): UsbDevice? =
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                intent.getParcelableExtra(UsbManager.EXTRA_DEVICE, UsbDevice::class.java)
            } else {
                @Suppress("DEPRECATION")
                intent.getParcelableExtra(UsbManager.EXTRA_DEVICE)
            }

        private const val CTL = "fp-usbctl"
    }
}

class AndroidWake(context: Context) : Wake {
    private val lock = context.getSystemService(PowerManager::class.java).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, TAG).apply {
        setReferenceCounted(false)
    }

    override fun acquire(timeoutMs: Long) = lock.acquire(timeoutMs)

    override fun release() {
        if (lock.isHeld) lock.release()
    }

    private companion object {
        const val TAG = "funeplayer:usb"
    }
}
