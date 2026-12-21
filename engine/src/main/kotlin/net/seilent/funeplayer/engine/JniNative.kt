package net.seilent.funeplayer.engine

import android.Manifest
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothManager
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.media.AudioAttributes
import android.media.AudioDeviceCallback
import android.media.AudioDeviceInfo
import android.media.AudioManager
import android.media.AudioRouting
import android.net.Uri
import android.os.Build
import android.os.Handler
import android.os.HandlerThread
import android.os.Looper
import android.os.ParcelFileDescriptor
import android.os.Process
import android.util.Log
import androidx.core.content.ContextCompat
import net.seilent.funekit.api.ArtRef
import net.seilent.funekit.api.Expired
import net.seilent.funekit.api.PlayerState
import net.seilent.funekit.api.engine.Output
import net.seilent.funeplayer.wire.Answer
import net.seilent.funeplayer.wire.Call
import net.seilent.funeplayer.wire.Item
import net.seilent.funeplayer.wire.Query
import java.io.File
import java.io.IOException
import java.util.concurrent.TimeUnit

private const val LRC_OK = 0
internal const val ROOT_ADDED = 0
internal const val ROOT_UNWRITTEN = 1

internal fun rootAdd(tree: SafTree, uri: String): ByteArray = CoreCodec.encode {
    try {
        tree.add(Uri.parse(uri))
        int(ROOT_ADDED)
        text("")
    } catch (e: IOException) {
        int(ROOT_UNWRITTEN)
        text("roots not written: ${e.message ?: e.javaClass.name}")
    }
}

class JniNative(private val context: Context, leaseMs: Long, gates: OfferGates) : Native, OutputFacts {
    private val cuts = ThreadLocal<(() -> Boolean)?>()
    private val handle: Long
    private val dac: UsbDac
    private val audio: AudioManager
    private val perfect: BitPerfect
    private var usbOut = false
    private var playing = false
    private var bonds = false

    @Volatile
    var onUsb: () -> Unit = {}

    @Volatile
    var onFetched: (String, Int, Int, () -> Boolean) -> ArtScale.Shot = { _, _, _, _ -> ArtScale.Shot(PhotoRes.None) }

    init {
        System.loadLibrary(LIBRARY)
        val dir = File(context.filesDir, CORE)
        val tree = SafTree(context, context.filesDir)
        audio = context.getSystemService(AudioManager::class.java)
        perfect = BitPerfect(AndroidMixers(audio), gates.bitPerfect) { Log.i(LOG, it) }
        dac = UsbDac(AndroidUsbPort(context), AndroidWake(context), gates.usbDirect) { Log.i(LOG, it) }
        dac.start()
        handle = JniCore.open(dir.path, context.cacheDir.path, TREE, leaseMs, Host(tree, perfect, dac, audio, cuts) { id, w, h, c -> onFetched(id, w, h, c) }, gates.mask())
        check(handle != 0L) { "native core did not start" }
        dac.onAttached = { name, granted ->
            JniCore.usbAttached(handle, name)
            if (granted) JniCore.usbGranted(handle, name, true)
            onUsb()
        }
        dac.onGone = {
            JniCore.usbGone(handle, it)
            onUsb()
        }
        for (name in dac.names()) {
            JniCore.usbAttached(handle, name)
            if (dac.granted(name)) JniCore.usbGranted(handle, name, false)
        }
        sinks()
        AndroidUsbPort.register(context, dac)
        stopping(WAKE).scheduleWithFixedDelay({ dac.refresh() }, UsbDac.REFRESH_MS, UsbDac.REFRESH_MS, TimeUnit.MILLISECONDS)
        audio.registerAudioDeviceCallback(Added(), null)
        val media = IntentFilter().apply {
            addAction(Intent.ACTION_MEDIA_EJECT)
            addAction(Intent.ACTION_MEDIA_MOUNTED)
            addDataScheme(FILE)
        }
        context.registerReceiver(Media(tree), media)
        val volume = IntentFilter().apply {
            addAction(VOLUME_CHANGED)
            addAction(STREAM_DEVICES_CHANGED)
            addAction(STREAM_MUTE_CHANGED)
        }
        val level = Level()
        ContextCompat.registerReceiver(context, level, volume, null, null, ContextCompat.RECEIVER_NOT_EXPORTED)
        level.push()
    }

    override fun listen(sink: (NativeEvent) -> Unit) {
        val t = Thread({
            while (true) {
                val bytes = JniCore.take(handle) ?: break
                val e = CoreCodec.nativeOf(bytes)
                seen(e)
                sink(e)
            }
        }, EVENTS)
        t.isDaemon = true
        t.start()
    }

    override fun post(id: Long, call: Call) = JniCore.post(handle, id, CoreCodec.callBytes(call))

    private fun seen(e: NativeEvent) {
        when (e) {
            is NativeEvent.State -> playing = e.state.playing
            is NativeEvent.Change -> (e.item as? Item.SoundState)?.let { usbOut = it.sound.output == Output.Usb }
            else -> return
        }
        dac.session(playing, usbOut)
    }

    override fun bitPerfect(): Boolean = perfect.offered()

    override fun usb(): UsbView = dac.view()

    override fun releaseDac() {
        JniCore.releaseDac(handle, RELEASE_WAIT_MS)
        dac.stop()
    }

    override fun usbGranted(name: String) {
        if (dac.granted(name)) JniCore.usbGranted(handle, name, true)
    }

    override fun bluetoothGranted() {
        Handler(Looper.getMainLooper()).post { sinks() }
    }

    private fun sinks() {
        val outs = audio.getDevices(AudioManager.GET_DEVICES_OUTPUTS)
        val bt = outs.filter { it.type in BLUETOOTH }.maxByOrNull { it.id }
        val addrs = Build.VERSION.SDK_INT >= Build.VERSION_CODES.P
        val addr = if (bt != null && addrs) bt.address else ""
        val heads = outs.filter { it.type in BLUETOOTH || it.type == AudioDeviceInfo.TYPE_HEARING_AID }
        val listed = CoreCodec.encode {
            int(heads.size)
            for (h in heads) {
                int(h.id)
                text(if (addrs) h.address else "")
                text(h.productName?.toString().orEmpty())
            }
        }
        JniCore.sinks(handle, bt != null, bt?.id ?: -1, addr, outs.any { it.type in WIRED }, listed, bonded())
    }

    private fun bonded(): ByteArray? {
        val held = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            Manifest.permission.BLUETOOTH_CONNECT
        } else {
            Manifest.permission.BLUETOOTH
        }
        if (ContextCompat.checkSelfPermission(context, held) != PackageManager.PERMISSION_GRANTED) return null
        listenBonds()
        val adapter = context.getSystemService(BluetoothManager::class.java)?.adapter ?: return null
        return try {
            if (!adapter.isEnabled) return null
            val addrs = adapter.bondedDevices.orEmpty().map { it.address }
            if (!adapter.isEnabled) return null
            CoreCodec.encode {
                int(addrs.size)
                for (a in addrs) text(a)
            }
        } catch (e: SecurityException) {
            null
        }
    }

    @Synchronized
    private fun listenBonds() {
        if (bonds) return
        bonds = true
        context.registerReceiver(Bonds(), IntentFilter(BluetoothDevice.ACTION_BOND_STATE_CHANGED))
    }

    fun pushOffers(mask: Int): Boolean = JniCore.offers(handle, mask, OFFERS_WAIT_MS)

    fun plays(log: Long, after: Long): Plays = CoreCodec.playsOf(JniCore.plays(handle, log, after))

    fun lyricPut(track: Long, text: String): Boolean = JniCore.lyricPut(handle, track, text.toByteArray(Charsets.UTF_8)) == LRC_OK

    fun lyricDel(track: Long): Boolean = JniCore.lyricDel(handle, track) == LRC_OK

    fun lyricPick(track: Long, text: String): Int = JniCore.lyricPick(handle, track, text.toByteArray(Charsets.UTF_8))

    fun lyricPicked(track: Long): Boolean = JniCore.lyricPicked(handle, track)

    override fun photoArtists(generation: Long, track: Long): PhotoArtists {
        val bytes = JniCore.photoArtists(handle, generation, track, null) ?: throw Expired(generation)
        return CoreCodec.photoArtistsOf(bytes)
    }

    override fun photoKept(id: String, crc: Long, w: Int, h: Int): ArtFile? = fileOf(JniCore.photoKept(handle, id, crc, w, h), 0)

    override fun photoFile(id: String, crc: Long, w: Int, h: Int, cut: () -> Boolean): PhotoFile {
        cuts.set(cut)
        val r = try {
            JniCore.photoFile(handle, id, crc, w, h)
        } finally {
            cuts.remove()
        }
        val file = fileOf(r, 2)
        val res = try {
            PhotoRes.entries[r[0].toInt()]
        } catch (t: Throwable) {
            file?.close()
            throw t
        }
        return PhotoFile(res, r[1] != 0L, file)
    }

    override fun photoCredits(): CardCredits = CoreCodec.photoCreditsOf(JniCore.photoCredits(handle))

    private fun fileOf(r: LongArray, at: Int): ArtFile? =
        if (r[at] < 0) null else ArtFile(r[at].toInt(), r[at + 1], r[at + 2])

    override fun duck(on: Boolean) = JniCore.duck(handle, on)

    override fun clearPreference() = JniCore.clearPreference(handle)

    override fun state(): PlayerState = CoreCodec.stateOf(JniCore.state(handle))

    override fun items(): List<Item> = CoreCodec.itemsOf(JniCore.items(handle))

    override fun query(generation: Long, query: Query): Answer {
        val bytes = JniCore.query(handle, generation, CoreCodec.queryBytes(query)) ?: throw Expired(generation)
        return CoreCodec.answerOf(bytes)
    }

    override fun art(generation: Long, ref: ArtRef, maxSide: Int): ArtFile? {
        val r = JniCore.art(handle, generation, CoreCodec.artBytes(ref), maxSide) ?: throw Expired(generation)
        if (r[0] < 0) return null
        return ArtFile(r[0].toInt(), r[1], r[2])
    }

    private inner class Added : AudioDeviceCallback() {
        private var first = true

        override fun onAudioDevicesAdded(addedDevices: Array<out AudioDeviceInfo>?) {
            if (first) {
                first = false
                sinks()
                return
            }
            if (addedDevices.orEmpty().any { it.isSink }) JniCore.added(handle)
            sinks()
            onUsb()
        }

        override fun onAudioDevicesRemoved(removedDevices: Array<out AudioDeviceInfo>?) {
            sinks()
            onUsb()
        }
    }

    private inner class Media(private val tree: SafTree) : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            val volume = SafTree.volumeOf(intent) ?: return
            when (intent.action) {
                Intent.ACTION_MEDIA_EJECT -> {
                    JniCore.ejected(handle, tree.eject(volume))
                    tree.cancel(volume)
                }
                Intent.ACTION_MEDIA_MOUNTED -> JniCore.mounted(handle, tree.mount(volume))
            }
        }
    }

    private inner class Bonds : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) = sinks()
    }

    private inner class Level : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            if (intent.getIntExtra(STREAM_TYPE, -1) == AudioManager.STREAM_MUSIC) push()
        }

        @Synchronized
        fun push() = JniCore.level(handle, audio.getStreamVolume(AudioManager.STREAM_MUSIC))
    }

    private class Host(
        private val tree: SafTree,
        private val bitPerfect: BitPerfect,
        private val dac: UsbDac,
        private val audio: AudioManager,
        private val cuts: ThreadLocal<(() -> Boolean)?>,
        private val fetched: (String, Int, Int, () -> Boolean) -> ArtScale.Shot,
    ) : JniHost {
        private val routes = HashMap<Long, AudioRouting.OnRoutingChangedListener>()
        private val routeHandler by lazy { Handler(HandlerThread(ROUTE).apply { start() }.looper) }

        override fun route(route: Int, rate: Int, bits: Int, channels: Int): ByteArray? = bitPerfect.request(rate, bits, channels)?.let { HostBytes.routeBytes(it) }

        override fun clearRoute() = bitPerfect.clear()

        override fun roots(fresh: Boolean): ByteArray = CoreCodec.encode {
            val list = tree.list()
            int(list.size)
            for (r in list) {
                int(r.id)
                text(r.uri.toString())
                flag(tree.state(r.id, fresh).err == SafErr.Ok)
            }
        }

        override fun add(uri: String): ByteArray = rootAdd(tree, uri)

        override fun remove(uri: String): Boolean = tree.list().firstOrNull { it.uri.toString() == uri }?.let { tree.remove(it.id) } ?: false

        override fun safRoots(): IntArray = tree.roots()

        override fun safState(root: Int, fresh: Boolean): ByteArray {
            val s = tree.state(root, fresh)
            return CoreCodec.encode {
                int(s.err.ordinal)
                text(s.tree)
            }
        }

        override fun safDoc(root: Int, id: String): ByteArray = docs(tree.doc(root, id))

        override fun safChildren(root: Int, id: String): ByteArray = docs(tree.children(root, id))

        override fun safOpen(root: Int, id: String): Int {
            val f = tree.open(root, id)
            val fd = f.fd
            if (f.err != SafErr.Ok || fd == null) return -1 - f.err.ordinal
            return fd.detachFd()
        }

        override fun safAccess(root: Int): Int = tree.access(root).ordinal

        override fun safDelete(root: Int, id: String): Int = tree.delete(root, id).ordinal

        override fun safCreate(root: Int, parent: String, name: String, dir: Boolean): ByteArray =
            made(tree.create(root, parent, name, dir))

        override fun safWrite(root: Int, id: String): Int {
            val f = tree.open(root, id, "wt")
            val fd = f.fd
            if (f.err != SafErr.Ok || fd == null) return -1 - f.err.ordinal
            return fd.detachFd()
        }

        override fun safRename(root: Int, id: String, name: String): ByteArray = made(tree.rename(root, id, name))

        private fun made(m: SafMade): ByteArray = CoreCodec.encode {
            int(m.err.ordinal)
            text(m.id)
        }

        override fun safRelease() = tree.release()

        override fun scale(fd: Int, offset: Long, length: Long, side: Int): ByteArray? =
            runCatching { ArtScale.copy(ParcelFileDescriptor.fromFd(fd), offset, length, side) }.onFailure { Log.i(LOG, "art scale: $it") }.getOrThrow()

        override fun photoCard(fd: Int, size: Long, crc: Long, fx: Int, fy: Int, w: Int, h: Int, whole: Boolean): ByteArray {
            val was = Process.getThreadPriority(Process.myTid())
            Process.setThreadPriority(Process.THREAD_PRIORITY_BACKGROUND)
            val shot = try {
                val stop = cuts.get()
                ArtScale.photo(ParcelFileDescriptor.fromFd(fd), size, crc, fx, fy, w, h, whole) { stop?.invoke() == true }
            } catch (e: IOException) {
                ArtScale.Shot(PhotoRes.Io, error = e)
            } finally {
                Process.setThreadPriority(was)
            }
            shot.error?.let { Log.i(LOG, "photo card: $it") }
            return shotBytes(shot)
        }

        override fun photoFetched(id: String, w: Int, h: Int): ByteArray {
            val was = Process.getThreadPriority(Process.myTid())
            Process.setThreadPriority(Process.THREAD_PRIORITY_BACKGROUND)
            val shot = try {
                val stop = cuts.get()
                fetched(id, w, h) { stop?.invoke() == true }
            } finally {
                Process.setThreadPriority(was)
            }
            shot.error?.let { Log.i(LOG, "photo fetched: $it") }
            return shotBytes(shot)
        }

        private fun shotBytes(shot: ArtScale.Shot): ByteArray = CoreCodec.encode {
            int(shot.res.ordinal)
            raw(shot.bytes)
        }

        override fun usbProbe(name: String): ByteArray = HostBytes.dacBytes(dac.probe(name))

        override fun usbHold(name: String, refused: Array<String>): ByteArray = HostBytes.dacBytes(dac.hold(name, refused.toList()))

        override fun usbRelease(name: String): Int = dac.release(name)

        override fun usbClosed(name: String) = dac.closed(name)

        override fun usbLeaked(name: String) = dac.leaked(name)

        override fun streamAtMost(pct: Int, opened: Int) {
            if (opened >= 0 && Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                val music = audio.getAudioDevicesForAttributes(MUSIC).firstOrNull()
                val routed = music?.let { m -> audio.getDevices(AudioManager.GET_DEVICES_OUTPUTS).firstOrNull { it.type == m.type && it.address == m.address }?.id } ?: -1
                if (routed != opened) {
                    Log.i(LOG, "stream cap skipped, opened $opened, routed $routed")
                    return
                }
            }
            val max = audio.getStreamMaxVolume(AudioManager.STREAM_MUSIC)
            val at = pct.coerceIn(0, PERCENT) * max / PERCENT
            if (audio.getStreamVolume(AudioManager.STREAM_MUSIC) > at) audio.setStreamVolume(AudioManager.STREAM_MUSIC, at, 0)
        }

        override fun streamSet(pct: Int) {
            val max = audio.getStreamMaxVolume(AudioManager.STREAM_MUSIC)
            audio.setStreamVolume(AudioManager.STREAM_MUSIC, (pct.coerceIn(0, PERCENT) * max + PERCENT / 2) / PERCENT, 0)
        }

        override fun usbReattach(): ByteArray = CoreCodec.encode {
            val (name, id) = dac.reattach()
            text(name)
            int(id)
        }

        override fun routeTrack(routing: AudioRouting, device: Int): Int {
            val outs = if (device > 0) audio.getDevices(AudioManager.GET_DEVICES_OUTPUTS) else emptyArray()
            val named = outs.firstOrNull { it.id == device }
            if (device > 0 && named == null) return TRACK_REFUSED
            if (!routing.setPreferredDevice(named)) return TRACK_REFUSED
            return routing.routedDevice?.id ?: 0
        }

        override fun armTrack(routing: AudioRouting, handle: Long, gen: Int): Int {
            val l = AudioRouting.OnRoutingChangedListener { JniCore.trackRouted(handle, gen, it.routedDevice?.id ?: 0) }
            synchronized(routes) { routes[handle] = l }
            routing.addOnRoutingChangedListener(l, routeHandler)
            return routing.routedDevice?.id ?: 0
        }

        override fun disarmTrack(routing: AudioRouting, handle: Long) {
            synchronized(routes) { routes.remove(handle) }?.let { routing.removeOnRoutingChangedListener(it) }
        }

        private fun docs(l: SafList): ByteArray = CoreCodec.encode {
            int(l.err.ordinal)
            int(l.docs.size)
            for (d in l.docs) {
                text(d.id)
                text(d.name)
                text(d.mime)
                long(d.size)
                long(d.modifiedMs)
                int(d.flags)
            }
        }
    }

    companion object {
        const val CORE = "core"
        private const val LIBRARY = "funeplayer"
        private const val TREE = "saf:"
        private const val EVENTS = "fp-events"
        private const val FILE = "file"
        private const val VOLUME_CHANGED = "android.media.VOLUME_CHANGED_ACTION"
        private const val STREAM_DEVICES_CHANGED = "android.media.STREAM_DEVICES_CHANGED_ACTION"
        private const val STREAM_MUTE_CHANGED = "android.media.STREAM_MUTE_CHANGED_ACTION"
        private const val STREAM_TYPE = "android.media.EXTRA_VOLUME_STREAM_TYPE"
        private const val LOG = "fp-player"
        private const val WAKE = "fp-wake"
        private const val ROUTE = "fp-route"
        private const val TRACK_REFUSED = -1
        private const val RELEASE_WAIT_MS = 2_500L
        private const val OFFERS_WAIT_MS = 2_500L
        private const val PERCENT = 100
        private val MUSIC = AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build()
        private val BLUETOOTH = setOf(
            AudioDeviceInfo.TYPE_BLUETOOTH_A2DP,
            AudioDeviceInfo.TYPE_BLE_HEADSET,
            AudioDeviceInfo.TYPE_BLE_SPEAKER,
            AudioDeviceInfo.TYPE_BLE_BROADCAST,
        )
        private val WIRED = setOf(AudioDeviceInfo.TYPE_WIRED_HEADSET, AudioDeviceInfo.TYPE_WIRED_HEADPHONES, AudioDeviceInfo.TYPE_LINE_ANALOG)
    }
}

interface JniHost {
    fun route(route: Int, rate: Int, bits: Int, channels: Int): ByteArray?

    fun clearRoute()

    fun roots(fresh: Boolean): ByteArray

    fun add(uri: String): ByteArray

    fun remove(uri: String): Boolean

    fun safRoots(): IntArray

    fun safState(root: Int, fresh: Boolean): ByteArray

    fun safDoc(root: Int, id: String): ByteArray

    fun safChildren(root: Int, id: String): ByteArray

    fun safOpen(root: Int, id: String): Int

    fun safAccess(root: Int): Int

    fun safDelete(root: Int, id: String): Int

    fun safCreate(root: Int, parent: String, name: String, dir: Boolean): ByteArray

    fun safWrite(root: Int, id: String): Int

    fun safRename(root: Int, id: String, name: String): ByteArray

    fun safRelease()

    fun scale(fd: Int, offset: Long, length: Long, side: Int): ByteArray?

    fun photoCard(fd: Int, size: Long, crc: Long, fx: Int, fy: Int, w: Int, h: Int, whole: Boolean): ByteArray

    fun photoFetched(id: String, w: Int, h: Int): ByteArray

    fun usbProbe(name: String): ByteArray

    fun usbHold(name: String, refused: Array<String>): ByteArray

    fun usbRelease(name: String): Int

    fun usbClosed(name: String)

    fun usbLeaked(name: String)

    fun usbReattach(): ByteArray

    fun streamAtMost(pct: Int, opened: Int)

    fun streamSet(pct: Int)

    fun routeTrack(routing: AudioRouting, device: Int): Int

    fun armTrack(routing: AudioRouting, handle: Long, gen: Int): Int

    fun disarmTrack(routing: AudioRouting, handle: Long)
}

object JniCore {
    @JvmStatic
    external fun open(files: String, cache: String, tree: String, leaseMs: Long, host: JniHost, offers: Int): Long

    @JvmStatic
    external fun take(handle: Long): ByteArray?

    @JvmStatic
    external fun post(handle: Long, id: Long, call: ByteArray)

    @JvmStatic
    external fun duck(handle: Long, on: Boolean)

    @JvmStatic
    external fun level(handle: Long, index: Int)

    @JvmStatic
    external fun state(handle: Long): ByteArray

    @JvmStatic
    external fun items(handle: Long): ByteArray

    @JvmStatic
    external fun query(handle: Long, generation: Long, query: ByteArray): ByteArray?

    @JvmStatic
    external fun art(handle: Long, generation: Long, ref: ByteArray, maxSide: Int): LongArray?

    @JvmStatic
    external fun added(handle: Long)

    @JvmStatic
    external fun clearPreference(handle: Long)

    @JvmStatic
    external fun usbGone(handle: Long, name: String)

    @JvmStatic
    external fun usbAttached(handle: Long, name: String)

    @JvmStatic
    external fun usbGranted(handle: Long, name: String, take: Boolean)

    @JvmStatic
    external fun sinks(
        handle: Long,
        bt: Boolean,
        btId: Int,
        btAddr: String,
        wired: Boolean,
        btOuts: ByteArray,
        bonds: ByteArray?,
    )

    @JvmStatic
    external fun releaseDac(handle: Long, waitMs: Long): Boolean

    @JvmStatic
    external fun offers(handle: Long, offers: Int, waitMs: Long): Boolean

    @JvmStatic
    external fun ejected(handle: Long, roots: IntArray)

    @JvmStatic
    external fun mounted(handle: Long, roots: IntArray)

    @JvmStatic
    external fun plays(handle: Long, log: Long, after: Long): ByteArray

    @JvmStatic
    external fun lyricPut(handle: Long, track: Long, text: ByteArray): Int

    @JvmStatic
    external fun lyricDel(handle: Long, track: Long): Int

    @JvmStatic
    external fun lyricPick(handle: Long, track: Long, text: ByteArray): Int

    @JvmStatic
    external fun lyricPicked(handle: Long, track: Long): Boolean

    @JvmStatic
    external fun photoArtists(handle: Long, generation: Long, track: Long, text: ByteArray?): ByteArray?

    @JvmStatic
    external fun photoKept(handle: Long, id: String, crc: Long, w: Int, h: Int): LongArray

    @JvmStatic
    external fun photoFile(handle: Long, id: String, crc: Long, w: Int, h: Int): LongArray

    @JvmStatic
    external fun photoCredits(handle: Long): ByteArray

    @JvmStatic
    external fun trackRouted(handle: Long, gen: Int, id: Int)
}
