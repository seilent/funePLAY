package net.seilent.funeplayer.client

import android.content.BroadcastReceiver
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.ServiceConnection
import android.content.res.AssetFileDescriptor
import android.net.Uri
import android.os.CancellationSignal
import android.os.IBinder
import android.os.RemoteException
import android.os.SystemClock
import android.os.TransactionTooLargeException
import android.util.Log
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.awaitCancellation
import kotlinx.coroutines.channels.BufferOverflow
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import net.seilent.funekit.api.Anchor
import net.seilent.funekit.api.ArtRef
import net.seilent.funekit.api.BookSpot
import net.seilent.funekit.api.Busy
import net.seilent.funekit.api.Disconnected
import net.seilent.funekit.api.Down
import net.seilent.funekit.api.EngineEvent
import net.seilent.funekit.api.Eq
import net.seilent.funekit.api.EqResult
import net.seilent.funekit.api.Expired
import net.seilent.funekit.api.FailFast
import net.seilent.funekit.api.Favorites
import net.seilent.funekit.api.Kind
import net.seilent.funekit.api.Library
import net.seilent.funekit.api.LibraryState
import net.seilent.funekit.api.LibraryView
import net.seilent.funekit.api.Listing
import net.seilent.funekit.api.LyricFind
import net.seilent.funekit.api.LyricHit
import net.seilent.funekit.api.LyricPicked
import net.seilent.funekit.api.LyricRound
import net.seilent.funekit.api.LyricSearch
import net.seilent.funekit.api.Lyrics
import net.seilent.funekit.api.NoCard
import net.seilent.funekit.api.NoSpace
import net.seilent.funekit.api.Page
import net.seilent.funekit.api.PlayRequest
import net.seilent.funekit.api.Player
import net.seilent.funekit.api.PlayModes
import net.seilent.funekit.api.PlayPrefs
import net.seilent.funekit.api.PlayerCaps
import net.seilent.funekit.api.PlayerState
import net.seilent.funekit.api.Playlists
import net.seilent.funekit.api.Quickplay
import net.seilent.funekit.api.Refused
import net.seilent.funekit.api.Renamed
import net.seilent.funekit.api.Repeat
import net.seilent.funekit.api.Row
import net.seilent.funekit.api.ScanProgress
import net.seilent.funekit.api.ScrobbleService
import net.seilent.funekit.api.ScrobbleView
import net.seilent.funekit.api.Scrobbling
import net.seilent.funekit.api.Settings
import net.seilent.funekit.api.Stale
import net.seilent.funekit.api.TrackIds
import net.seilent.funekit.api.TrackInfo
import net.seilent.funekit.api.TrackSet
import net.seilent.funekit.api.engine.Crossfeed
import net.seilent.funekit.api.engine.EqFilter
import net.seilent.funekit.api.engine.EqPart
import net.seilent.funekit.api.engine.EqView
import net.seilent.funekit.api.engine.Output
import net.seilent.funekit.api.engine.Outputs
import net.seilent.funekit.api.engine.ReplayGain
import net.seilent.funekit.api.engine.Root
import net.seilent.funekit.api.engine.Sound
import net.seilent.funekit.api.engine.Tube
import net.seilent.funeplayer.wire.Answer
import net.seilent.funeplayer.wire.ArtRow
import net.seilent.funeplayer.wire.ArtView
import net.seilent.funeplayer.wire.Call
import net.seilent.funeplayer.wire.CallP
import net.seilent.funeplayer.wire.DeleteOffer
import net.seilent.funeplayer.wire.EventP
import net.seilent.funeplayer.wire.Fault
import net.seilent.funeplayer.wire.HandHit
import net.seilent.funeplayer.wire.HandPick
import net.seilent.funeplayer.wire.HandRound
import net.seilent.funeplayer.wire.IFune
import net.seilent.funeplayer.wire.IFuneListener
import net.seilent.funeplayer.wire.Item
import net.seilent.funeplayer.wire.ItemP
import net.seilent.funeplayer.wire.PhotoCredit
import net.seilent.funeplayer.wire.PhotoRef
import net.seilent.funeplayer.wire.PickWindow
import net.seilent.funeplayer.wire.Query
import net.seilent.funeplayer.wire.Reply
import net.seilent.funeplayer.wire.ReplyP
import net.seilent.funeplayer.wire.StateP
import net.seilent.funeplayer.wire.Wire
import net.seilent.funeplayer.wire.readAnswer
import java.io.ByteArrayOutputStream
import java.io.DataInputStream
import java.io.FileInputStream
import java.io.FileNotFoundException
import java.io.IOException
import java.io.InterruptedIOException
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicLong
import kotlin.coroutines.coroutineContext

class FuneClient(
    private val context: Context,
    private val io: CoroutineDispatcher,
    private val authority: String = context.packageName + Wire.LIBRARY,
    private val rescan: Boolean = true,
    private val clock: () -> Long = SystemClock::elapsedRealtimeNanos,
    private val log: (String) -> Unit = { Log.w(TAG, it) },
    private val wrap: (IBinder) -> IBinder = { it },
) {
    private class Link(val serial: Long, val binder: IBinder, val watch: IBinder.DeathRecipient, val fune: IFune, val listener: IFuneListener) {
        var live = false
        var ready = false
        var scanSeen = false
        var base = 0
        var zero: Int? = null
    }

    private class Jumps {
        val seq = AtomicLong()
        val lock = Mutex()
    }

    private class ArtRead(val signal: CancellationSignal) {
        @Volatile
        var file: AssetFileDescriptor? = null

        @Volatile
        var cut = false
    }

    private val lock = Any()
    private val calls = ConcurrentHashMap<Long, CompletableDeferred<Reply>>()
    private val reads: MutableSet<ArtRead> = ConcurrentHashMap.newKeySet()
    private val ids = AtomicLong()
    private val serials = AtomicLong()
    private val floor = AtomicLong()
    private val up = MutableStateFlow(0L)
    private val scanLink = MutableStateFlow(0L)
    private val _state = MutableStateFlow(PlayerState())
    private val _events = MutableSharedFlow<EngineEvent>(extraBufferCapacity = EVENTS, onBufferOverflow = BufferOverflow.DROP_OLDEST)
    private val _generation = MutableStateFlow(0L)
    private val _roots = MutableStateFlow<List<Root>>(emptyList())
    private val _scan = MutableStateFlow(ScanProgress(false, 0, false))
    private val _libState = MutableStateFlow(LibraryState())
    private val _quickplay = MutableStateFlow(0L)
    private val _favorites = MutableStateFlow(0L)
    private val _playlists = MutableStateFlow(0L)
    private val _sound = MutableStateFlow(Sound(true, 0, ReplayGain.Off, 0f, Crossfeed.Off, WIDTH_OFF, Tube.Off, Output.System, null, null, null))
    private val _outputs = MutableStateFlow(Outputs())
    private val _eq = MutableStateFlow(EqView())
    private val _correction = MutableStateFlow(EqView())
    private val _bluetoothEq = MutableStateFlow(EqView())
    private val _bluetoothCorrection = MutableStateFlow(EqView())
    private val _scrobble = MutableStateFlow(ScrobbleView())
    private val _fetch = MutableStateFlow(false)
    private val _lyrics = MutableStateFlow(0L)
    private val _sources = MutableStateFlow(emptyList<Pair<String, Boolean>>())
    private val _search = MutableStateFlow(false)
    private val _photoOn = MutableStateFlow(false)
    private val _photoRev = MutableStateFlow(0L)
    private val _art = MutableStateFlow(ArtView())
    private val _browse = MutableStateFlow(Item.BrowseState(0, 0))
    private val _play = MutableStateFlow(PlayPrefs())
    private val _artists = MutableStateFlow(true)

    @Volatile
    private var playSeen = false

    @Volatile
    private var booksOn = false
    private var link: Link? = null
    private var switchFrom = 0L
    private var eject: Eject? = null
    private val scanned = AtomicBoolean(!rescan)
    private var last: View? = null

    @Volatile
    private var resync = true

    @Volatile
    private var expected = 0L

    val connection: ServiceConnection = Connection()
    val player: Player = ClientPlayer()
    val library: Library = ClientLibrary()
    val quickplay: Quickplay = ClientQuickplay()
    val favorites: Favorites = ClientFavorites()
    val playlists: Playlists = ClientPlaylists()
    val settings: Settings = ClientSettings()
    val eq: Eq = ClientEq(false, 0)
    val correction: Eq = ClientEq(true, 0)
    val bluetoothEq: Eq = ClientEq(false, 1)
    val bluetoothCorrection: Eq = ClientEq(true, 1)
    val lyrics: Lyrics = ClientLyrics()
    val scrobbling: Scrobbling = ClientScrobbling()
    val photos: Photos = ClientPhotos()
    val scans: Scans = ClientScans()
    val artists: Artists = ClientArtists()
    val deletes: Deletes = ClientDeletes()
    val modes: PlayModes = ClientModes()
    val lyricFetch: LyricFetch = ClientFetch()

    fun bind() {
        synchronized(lock) {
            if (eject == null) {
                val e = Eject()
                context.registerReceiver(e, IntentFilter(Intent.ACTION_MEDIA_EJECT).apply { addDataScheme(FILE) })
                eject = e
            }
        }
        context.bindService(Intent().setClassName(context, Wire.SERVICE), connection, Context.BIND_AUTO_CREATE)
    }

    fun unbind() {
        synchronized(lock) { eject?.also { eject = null } }?.let { context.unregisterReceiver(it) }
        synchronized(lock) { link?.binder }?.let { gone(it) }
        context.unbindService(connection)
    }

    fun switching() {
        synchronized(lock) {
            switchFrom = serials.get()
            _libState.update { it.copy(switching = true) }
        }
    }

    fun cutArt() {
        for (r in reads) {
            r.cut = true
            r.signal.cancel()
            r.file?.let { f ->
                try {
                    f.close()
                } catch (e: IOException) {
                    log("art close: $e")
                }
            }
        }
    }

    suspend fun lyricPick(track: Long, hit: HandHit): LyricPicked {
        val r = call(Call.LyricPick(track, hit)) as Reply.LyricPicked
        return when (r.answer) {
            HandPick.Done -> LyricPicked.Done
            HandPick.Empty -> LyricPicked.Empty
            HandPick.Offline -> LyricPicked.Offline
            HandPick.Toast -> LyricPicked.Toast(r.line.orEmpty())
        }
    }

    private inner class Eject : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) = cutArt()
    }

    private fun connected(binder: IBinder) {
        synchronized(lock) { link?.binder }?.let { gone(it) }
        val f = IFune.Stub.asInterface(binder)
        val serial = serials.incrementAndGet()
        val listener = IFuneListener.Stub.asInterface(wrap(Listener(serial)))
        val watch = IBinder.DeathRecipient { gone(binder) }
        try {
            binder.linkToDeath(watch, 0)
        } catch (e: RemoteException) {
            return
        }
        val l = Link(serial, binder, watch, f, listener)
        synchronized(lock) {
            l.base = _state.value.starts
            link = l
            resync = true
        }
        try {
            f.attach(listener)
        } catch (e: RemoteException) {
            gone(binder)
            return
        }
        synchronized(lock) {
            if (link === l) {
                l.live = true
                promote(l)
            }
        }
    }

    private fun promote(l: Link) {
        if (l.live && l.ready) up.value = l.serial
        if (l.scanSeen && up.value == l.serial) scanLink.value = l.serial
        if (_libState.value.switching && scanLink.value == l.serial && l.serial > switchFrom) _libState.update { it.copy(switching = false) }
    }

    private fun gone(binder: IBinder) {
        synchronized(lock) {
            val l = link ?: return
            if (l.binder !== binder) return
            link = null
            switchFrom = l.serial
            _libState.update { it.copy(switching = true, down = Down.None) }
            up.value = 0
            scanLink.value = 0
            binder.unlinkToDeath(l.watch, 0)
            playSeen = false
            booksOn = false
            _state.update { it.copy(playing = false, anchor = frozen(it.anchor)) }
        }
        for (c in calls.values) c.completeExceptionally(Disconnected())
    }

    private fun frozen(a: Anchor): Anchor {
        if (!a.running || a.rate <= 0) return a
        val ms = a.ms(clock())
        return Anchor((ms * a.rate + MILLI_UP) / MILLIS, a.rate, clock(), false, a.durationMs, a.speedPct)
    }

    private fun current(serial: Long): Link? = link?.takeIf { it.serial == serial }

    private fun startOf(g: Long): Long = g ushr START_SHIFT

    private fun newer(g: Long, above: Long): Boolean = g > 0 && (startOf(g) != startOf(above) || g >= above)

    private fun raise(g: Long) {
        if (startOf(g) == startOf(_generation.value)) floor.accumulateAndGet(g + 1) { a, b -> maxOf(a, b) }
    }

    private suspend fun call(c: Call): Reply {
        val l = synchronized(lock) { link?.takeIf { up.value == it.serial } } ?: throw Disconnected()
        val id = ids.incrementAndGet()
        val reply = CompletableDeferred<Reply>()
        calls[id] = reply
        try {
            if (up.value != l.serial) throw Disconnected()
            try {
                l.fune.call(l.listener, id, CallP(c))
            } catch (e: TransactionTooLargeException) {
                throw IllegalArgumentException(e.message, e)
            } catch (e: RemoteException) {
                throw Disconnected()
            }
            return when (val r = reply.await()) {
                is Reply.Expired -> {
                    raise(r.generation)
                    throw Expired(r.generation)
                }
                is Reply.Stale -> throw Stale(r.revision)
                is Reply.Failed -> throw when (r.fault) {
                    Fault.Argument -> IllegalArgumentException(r.message)
                    Fault.State -> IllegalStateException(r.message)
                    Fault.Busy -> Busy(r.message)
                    Fault.Refused -> Refused(r.message, r.title)
                    Fault.NoCard -> NoCard()
                    Fault.NoSpace -> NoSpace()
                    Fault.Internal -> RuntimeException(r.message)
                }
                else -> r
            }
        } finally {
            calls.remove(id)
        }
    }

    private fun post(id: Long, c: Call): Long {
        val l = synchronized(lock) { link?.takeIf { up.value == it.serial } } ?: return 0L
        return try {
            l.fune.call(l.listener, id, CallP(c))
            id
        } catch (e: RemoteException) {
            0L
        }
    }

    private suspend fun <T> read(block: suspend () -> T): T {
        if (coroutineContext[FailFast] != null) {
            if (up.value == 0L) throw Disconnected()
            return block()
        }
        var n = up.first { it != 0L }
        var now = true
        var next = true
        while (true) {
            try {
                return block()
            } catch (e: Disconnected) {
                when {
                    now && up.value == n -> now = false
                    next -> {
                        now = false
                        next = false
                        n = up.first { it > n }
                    }
                    else -> throw e
                }
            }
        }
    }

    private suspend fun done(c: Call) {
        call(c)
    }

    private suspend fun flag(c: Call): Boolean = (call(c) as Reply.Flag).value

    private suspend fun number(c: Call): Long = (call(c) as Reply.Id).value

    private suspend fun eqResult(c: Call): EqResult = (call(c) as Reply.Eq).let { EqResult(it.answer, it.name, it.log, it.text) }

    private suspend fun ask(generation: Long, query: Query): Answer = read { answer(generation, query) }

    private suspend fun live(query: Query): Answer = read { answer(_generation.value, query) }

    private suspend fun answer(generation: Long, query: Query): Answer {
        return withContext(io) {
            val provider = context.contentResolver.acquireUnstableContentProviderClient(authority) ?: throw Disconnected()
            try {
                val uri = Wire.pages(authority, generation)
                val args = arrayOf(Wire.queryArg(query))
                val cursor = provider.query(uri, null, Wire.QUERY, args, null, null) ?: throw Disconnected()
                cursor.use { c ->
                    if (c.extras.containsKey(Wire.EXPIRED)) throw Expired(c.extras.getLong(Wire.EXPIRED))
                    if (c.extras.containsKey(Wire.BUSY)) throw Busy(c.extras.getString(Wire.BUSY).orEmpty())
                    if (!c.moveToFirst()) throw Disconnected()
                    Wire.read(c.getBlob(0)) { readAnswer() }
                }
            } catch (e: TransactionTooLargeException) {
                throw IllegalArgumentException(e.message, e)
            } catch (e: RemoteException) {
                throw Disconnected()
            } finally {
                provider.close()
            }
        }
    }

    private suspend fun fetch(generation: Long, ref: ArtRef, maxSide: Int): ByteArray? =
        read { artBytes(Wire.art(authority, generation, ref, maxSide)) }

    private suspend fun artBytes(uri: Uri): ByteArray? {
        return withContext(io) {
            val provider = context.contentResolver.acquireUnstableContentProviderClient(authority) ?: throw Disconnected()
            val read = ArtRead(CancellationSignal())
            reads += read
            val done = AtomicBoolean(false)
            val watch = launch(start = CoroutineStart.UNDISPATCHED) {
                try {
                    awaitCancellation()
                } finally {
                    if (!done.get()) read.signal.cancel()
                }
            }
            try {
                val file = try {
                    provider.openAssetFile(uri, READ, read.signal)
                } catch (e: FileNotFoundException) {
                    Wire.expiredOf(e.message)?.let { throw Expired(it) }
                    Wire.busyOf(e.message)?.let { throw Busy(it) }
                    null
                } finally {
                    done.set(true)
                    watch.cancel()
                }
                read.file = file
                if (read.cut) {
                    file?.close()
                    throw InterruptedIOException(EJECTED)
                }
                file?.use { it.capped() }
            } catch (e: TransactionTooLargeException) {
                throw IllegalArgumentException(e.message, e)
            } catch (e: RemoteException) {
                throw Disconnected()
            } catch (e: Exception) {
                if (read.cut && e !is Expired) throw InterruptedIOException(EJECTED)
                throw e
            } finally {
                reads -= read
                provider.close()
            }
        }
    }

    private fun AssetFileDescriptor.capped(): ByteArray? {
        val input = FileInputStream(fileDescriptor)
        input.channel.position(startOffset)
        if (length != AssetFileDescriptor.UNKNOWN_LENGTH) {
            if (length > ART_CAP) return null
            return ByteArray(length.toInt()).also { DataInputStream(input).readFully(it) }
        }
        val out = ByteArrayOutputStream()
        val buf = ByteArray(CHUNK)
        while (true) {
            val n = input.read(buf)
            if (n < 0) return out.toByteArray()
            if (out.size() + n > ART_CAP) return null
            out.write(buf, 0, n)
        }
    }

    private inline fun <T> expiring(block: () -> T): T = try {
        block()
    } catch (e: Expired) {
        raise(e.generation)
        throw e
    }

    private suspend fun rows(generation: Long, listing: Listing, offset: Int, count: Int): Page {
        while (true) {
            val first = chunk(generation, listing, offset, minOf(count, PAGE_ROWS))
            return finish(generation, listing, first, count) ?: continue
        }
    }

    private suspend fun finish(generation: Long, listing: Listing, first: Page, count: Int): Page? {
        val end = minOf(first.offset.toLong() + count.coerceAtLeast(0), first.total.toLong()).toInt()
        val rows = first.rows.toMutableList()
        while (first.offset + rows.size < end) {
            val next = chunk(generation, listing, first.offset + rows.size, minOf(end - first.offset - rows.size, PAGE_ROWS))
            if (next.revision != first.revision || next.total != first.total) return null
            if (next.rows.isEmpty()) break
            rows += next.rows
        }
        return if (rows.size == first.rows.size) first else first.copy(rows = rows)
    }

    private suspend fun chunk(generation: Long, listing: Listing, offset: Int, count: Int): Page =
        checkNotNull((ask(generation, Query.Rows(listing, offset, count)) as Answer.Paged).page)

    private inner class View(val above: Long, val made: Long) : LibraryView {
        private val jumps = ConcurrentHashMap<Listing, Jumps>()

        @Volatile
        private var fixed = made

        override val generation: Long get() = fixed.takeIf { it > 0 } ?: above

        private suspend fun at(): Long {
            val f = fixed
            if (coroutineContext[FailFast] != null) {
                if (up.value == 0L) throw Disconnected()
                if (f > 0) return f
                val g = _generation.value
                if (!newer(g, above)) throw Disconnected()
                fixed = g
                return g
            }
            if (f > 0) return f
            val g = combine(up, _generation) { u, v -> if (u != 0L) v else 0L }.first { newer(it, above) }
            fixed = g
            return g
        }

        override suspend fun page(listing: Listing, offset: Int, count: Int): Page = expiring { rows(at(), listing, offset, count) }

        override suspend fun sections(listing: Listing): ByteArray = expiring { (ask(at(), Query.Sections(listing)) as Answer.Bytes).bytes }

        override suspend fun jump(listing: Listing, letter: Int, count: Int): Page? = expiring {
            val j = jumps.getOrPut(listing) { Jumps() }
            val mine = j.seq.incrementAndGet()
            j.lock.withLock {
                if (mine != j.seq.get()) return@withLock null
                val g = at()
                val page = (ask(g, Query.Jump(listing, letter, count)) as Answer.Paged).page ?: return@withLock null
                val whole = finish(g, listing, page, count) ?: rows(g, listing, page.offset, count)
                if (mine != j.seq.get()) null else whole
            }
        }

        override suspend fun indexOf(listing: Listing, kind: Kind, id: Long): Int? =
            expiring { (ask(at(), Query.IndexOf(listing, kind, id)) as Answer.Index).index }

        override suspend fun trackInfo(track: Long): TrackInfo? = expiring { (ask(at(), Query.Info(track)) as Answer.Info).info }

        override suspend fun trackIds(track: Long): TrackIds? = expiring { (ask(at(), Query.Ids(track)) as Answer.Ids).ids }

        override suspend fun artist(id: Long): Row? = expiring { (ask(at(), Query.Artist(id)) as Answer.Artist).row }

        override suspend fun pinned(kind: Kind, id: Long): Boolean = expiring { (ask(at(), Query.Pinned(kind, id)) as Answer.Flag).value }

        override suspend fun artRef(track: Long): ArtRef? = expiring { (ask(at(), Query.ArtOf(track)) as Answer.Art).ref }

        override suspend fun art(ref: ArtRef, maxSide: Int): ByteArray? = expiring {
            val g = at()
            val own = if (ref is ArtRef.Track) (ask(g, Query.ArtOf(ref.track)) as Answer.Art).ref else ref
            own?.let { fetch(g, it, maxSide) }
        }
    }

    private inner class ClientPlayer : Player {
        override val state: StateFlow<PlayerState> = _state.asStateFlow()
        override val events: SharedFlow<EngineEvent> = _events.asSharedFlow()
        override val caps: PlayerCaps get() = PlayerCaps(sleep = true, speeds = if (booksOn) SPEEDS else emptyList())

        override suspend fun play(ids: List<Long>, index: Int, posMs: Long) = done(Call.Play(ids, index, posMs))

        override suspend fun play(listing: Listing, generation: Long, index: Int, posMs: Long, shuffle: Boolean) =
            done(Call.PlayListing(listing, generation, index, posMs, shuffle))

        override suspend fun toggle() = done(Call.Toggle)

        override suspend fun pause() = done(Call.Pause)

        override suspend fun resume() = done(Call.Resume)

        override suspend fun next() = done(Call.Next)

        override suspend fun prev() = done(Call.Prev)

        override suspend fun seek(ms: Long) = done(Call.Seek(ms))

        override suspend fun stop() = done(Call.Stop)

        override suspend fun enqueue(ids: List<Long>) = number(Call.Enqueue(ids)).toInt()

        override suspend fun enqueue(listing: Listing, generation: Long) = number(Call.EnqueueListing(listing, generation)).toInt()

        override suspend fun playNext(ids: List<Long>) = number(Call.PlayNext(ids)).toInt()

        override suspend fun playNext(listing: Listing, generation: Long) = number(Call.PlayNextListing(listing, generation)).toInt()

        override suspend fun move(from: Int, to: Int, revision: Long) = done(Call.Move(from, to, revision))

        override suspend fun remove(index: Int, revision: Long) = done(Call.Remove(index, revision))

        override suspend fun playAt(index: Int, revision: Long) = done(Call.PlayAt(index, revision))

        override suspend fun playNextAt(slot: Int, revision: Long) = done(Call.PlayNextAt(slot, revision))

        override suspend fun clear() = done(Call.Clear)

        override suspend fun shuffle(on: Boolean) = done(Call.Shuffle(on))

        override suspend fun repeat(mode: Repeat) = done(Call.SetRepeat(mode))

        override suspend fun sleep(minutes: Int) = done(Call.Sleep(minutes))

        override suspend fun skip(ms: Long) {
            if (!booksOn) throw UnsupportedOperationException()
            done(Call.Skip(ms))
        }

        override suspend fun speed(pct: Int) {
            if (!booksOn) throw UnsupportedOperationException()
            done(Call.Speed(pct))
        }

        override suspend fun spot(album: Long): BookSpot? {
            if (!booksOn) throw UnsupportedOperationException()
            return (call(Call.Spot(album)) as? Reply.Spot)?.let { BookSpot(it.track, it.ms, it.speed) }
        }

        override suspend fun request(tracks: TrackSet, index: Int, shuffle: Boolean): PlayRequest? =
            (call(Call.Request(tracks, index, shuffle)) as? Reply.Requested)?.let { PlayRequest(it.id, it.track) }

        override suspend fun commit(request: Long): Boolean = flag(Call.Commit(request))

        override suspend fun veto(request: Long) = done(Call.Veto(request))
    }

    private inner class ClientLibrary : Library {
        override val generation: StateFlow<Long> = _generation.asStateFlow()
        override val roots: StateFlow<List<Root>> = _roots.asStateFlow()
        override val scan: StateFlow<ScanProgress> = _scan.asStateFlow()
        override val state: StateFlow<LibraryState> = _libState.asStateFlow()

        override fun view(): LibraryView = synchronized(lock) {
            val above = floor.get()
            val g = _generation.value.takeIf { newer(it, above) } ?: 0
            last?.takeIf { it.made == g && it.above == above } ?: View(above, g).also { last = it }
        }

        override fun view(generation: Long): LibraryView = View(0, generation)

        override suspend fun addRoot(treeUri: String) = done(Call.AddRoot(treeUri))

        override suspend fun removeRoot(treeUri: String) = done(Call.RemoveRoot(treeUri))

        override suspend fun rescan() = done(Call.Rescan)
    }

    private inner class ClientQuickplay : Quickplay {
        override val revision: StateFlow<Long> = _quickplay.asStateFlow()

        override suspend fun pin(kind: Kind, id: Long) = done(Call.Pin(kind, id))

        override suspend fun unpin(kind: Kind, id: Long) = done(Call.Unpin(kind, id))
    }

    private inner class ClientFavorites : Favorites {
        override val revision: StateFlow<Long> = _favorites.asStateFlow()

        override suspend fun has(track: Long): Boolean = (live(Query.Favorite(track)) as Answer.Flag).value

        override suspend fun toggle(track: Long): Boolean = flag(Call.ToggleFavorite(track))

        override suspend fun add(tracks: TrackSet): Int = number(Call.FavoritesAdd(tracks)).toInt()

        override suspend fun remove(index: Int, revision: Long) = done(Call.FavoritesRemove(index, revision))

        override suspend fun move(from: Int, to: Int, revision: Long) = done(Call.FavoritesMove(from, to, revision))
    }

    private inner class ClientPlaylists : Playlists {
        override val revision: StateFlow<Long> = _playlists.asStateFlow()

        override val renames: Boolean get() = true

        override suspend fun create(tracks: TrackSet): Long? = (call(Call.CreatePlaylist(tracks)) as? Reply.Id)?.value

        override suspend fun add(id: Long, tracks: TrackSet) = done(Call.PlaylistAdd(id, tracks))

        override suspend fun remove(id: Long, index: Int, revision: Long) = done(Call.PlaylistRemove(id, index, revision))

        override suspend fun move(id: Long, from: Int, to: Int, revision: Long) = done(Call.PlaylistMove(id, from, to, revision))

        override suspend fun delete(id: Long) = done(Call.DeletePlaylist(id))

        override suspend fun rename(id: Long, name: String): Renamed = (call(Call.PlaylistRename(id, name)) as Reply.Renamed).answer
    }

    private inner class ClientSettings : Settings {
        override val sound: StateFlow<Sound> = _sound.asStateFlow()

        override val outputs: StateFlow<Outputs> = _outputs.asStateFlow()

        override suspend fun update(sound: Sound) = done(Call.Update(sound))

        override suspend fun setVolume(volume: Int) = done(Call.SetVolume(volume))

        override suspend fun setVolumePercent(pct: Int) = done(Call.SetVolumePercent(pct))

        override suspend fun stepVolume(detents: Int) = done(Call.StepVolume(detents))

        override suspend fun setDop(on: Boolean) = done(Call.SetDop(on))
    }

    private inner class ClientEq(private val correction: Boolean, private val out: Int) : Eq {
        override val view: StateFlow<EqView> = when {
            out == 1 && correction -> _bluetoothCorrection
            out == 1 -> _bluetoothEq
            correction -> _correction
            else -> _eq
        }.asStateFlow()

        override suspend fun on(on: Boolean): EqResult = eqResult(Call.EqOn(on, correction, out))

        override suspend fun pick(key: String): EqResult = eqResult(Call.EqPick(key, correction, out))

        override suspend fun preamp(preamp10: Int): EqResult = eqResult(Call.EqPreamp(preamp10, correction, out))

        override suspend fun filter(index: Int, part: EqPart, value: Int): EqResult =
            eqResult(Call.EqFilterSet(index, part, value, correction, out))

        override suspend fun add(filter: EqFilter): EqResult = eqResult(Call.EqAdd(filter, correction, out))

        override suspend fun remove(): EqResult = eqResult(Call.EqRemove(correction, out))

        override suspend fun save(): EqResult = eqResult(Call.EqSave(correction, out))

        override suspend fun resetCustom(): EqResult = eqResult(Call.EqReset(correction, out))

        override suspend fun delete(key: String): EqResult = eqResult(Call.EqDelete(key))

        override suspend fun import(name: String, text: String): EqResult =
            eqResult(Call.EqImport(name, text, correction, out))

        override suspend fun update(name: String): EqResult = eqResult(Call.EqUpdate(name, correction, out))

        override suspend fun export(key: String): EqResult = eqResult(Call.EqExport(key))

        override suspend fun rename(key: String, name: String): EqResult = eqResult(Call.EqRename(key, name))

        override fun snapshot(): Long = ids.incrementAndGet().let { post(it, Call.EqMark(it, correction, out)) }

        override suspend fun restore(snapshot: Long): EqResult = eqResult(Call.EqRestore(snapshot, correction, out))
    }

    private inner class ClientModes : PlayModes {
        override val prefs: StateFlow<PlayPrefs> = _play.asStateFlow()

        override suspend fun set(prefs: PlayPrefs) {
            if (!playSeen) throw Disconnected()
            done(Call.SetPlay(prefs))
        }
    }

    private inner class ClientArtists : Artists {
        override val byAlbum: StateFlow<Boolean> = _artists.asStateFlow()

        override suspend fun setByAlbum(byAlbum: Boolean) = done(Call.SetArtists(byAlbum))
    }

    private inner class ClientLyrics : Lyrics {
        private val own: MutableSet<Long> = ConcurrentHashMap.newKeySet()

        override val fetch: StateFlow<Boolean> = _fetch.asStateFlow()

        override val revision: StateFlow<Long> = _lyrics.asStateFlow()

        override suspend fun setFetch(on: Boolean) = done(Call.LyricsFetch(on))

        override suspend fun lyrics(track: Long): String? {
            val a = live(Query.LyricText(track)) as Answer.Text
            if (a.own) own += track else own -= track
            return a.text
        }

        override suspend fun offsetMs(track: Long): Int = (live(Query.Offset(track)) as Answer.Number).value

        override suspend fun setOffset(track: Long, ms: Int) = done(Call.SetOffset(track, ms))

        override fun search(track: Long): LyricSearch? = if (_search.value && track !in own) HandSearch(track) else null
    }

    private inner class HandSearch(private val track: Long) : LyricSearch {
        @Volatile
        private var held: Map<String, HandHit> = emptyMap()

        override fun search(title: String, artist: String): Flow<LyricFind> = flow {
            emit(LyricFind(emptyList(), LyricRound.Loading))
            val a = live(Query.LyricSearch(track, title, artist)) as Answer.LyricHits
            held = a.hits.associateBy { it.key }
            if (a.round == HandRound.Gone) throw Disconnected()
            emit(LyricFind(a.hits.map { LyricHit(it.title, it.artist, it.durationMs, it.key) }, if (a.round == HandRound.Offline) LyricRound.Offline else LyricRound.Done))
        }

        override suspend fun store(hit: LyricHit): LyricPicked {
            val h = held[hit.key] ?: return LyricPicked.Empty
            return lyricPick(track, h)
        }
    }

    private inner class ClientFetch : LyricFetch {
        override val sources: StateFlow<List<Pair<String, Boolean>>> = _sources.asStateFlow()

        override suspend fun setSource(id: String, on: Boolean) = done(Call.LyricSource(id, on))

        override suspend fun moveSource(id: String, by: Int) = done(Call.LyricMove(id, by))
    }

    private inner class ClientScrobbling : Scrobbling {
        override val view: StateFlow<ScrobbleView> = _scrobble.asStateFlow()

        override suspend fun enable(service: ScrobbleService, on: Boolean) = done(Call.ScrobbleOn(service, on))

        override suspend fun lastFmStart(): String? = (call(Call.LastFmStart) as Reply.Text).value

        override suspend fun lastFmFinish() = done(Call.LastFmFinish)

        override suspend fun listenBrainzToken(token: String): Boolean = flag(Call.ListenBrainzToken(token))

        override suspend fun signOut(service: ScrobbleService) = done(Call.SignOut(service))
    }

    private inner class ClientDeletes : Deletes {
        override suspend fun offer(album: Long, generation: Long): DeleteOffer? =
            expiring { (ask(generation, Query.DeleteOffer(album)) as Answer.Offer).offer }

        override suspend fun chapterOffer(track: Long, generation: Long): DeleteOffer? =
            expiring { (ask(generation, Query.ChapterOffer(track)) as Answer.Offer).offer }

        override suspend fun deleting(kind: Kind, id: Long, generation: Long): Boolean =
            expiring { (ask(generation, Query.Deleting(kind, id)) as Answer.Flag).value }

        override suspend fun delete(kind: Kind, id: Long, generation: Long, songs: Int): Reply.Deleted =
            call(Call.Delete(kind, id, generation, songs)) as Reply.Deleted
    }

    private inner class ClientScans : Scans {
        override val link: StateFlow<Long> = scanLink.asStateFlow()

        override suspend fun rescan(): Long = number(Call.Rescan)

        override suspend fun rebuild(): Long = number(Call.Rebuild)
    }

    private inner class ClientPhotos : Photos {
        override val on: StateFlow<Boolean> = _photoOn.asStateFlow()

        override val revision: StateFlow<Long> = _photoRev.asStateFlow()

        override val art: StateFlow<ArtView> = _art.asStateFlow()

        override val browsing: StateFlow<Item.BrowseState> = _browse.asStateFlow()

        override suspend fun ref(track: Long): PhotoRef? = expiring { (live(Query.Photo(track)) as Answer.Photo).ref }

        override suspend fun bytes(ref: PhotoRef, w: Int, h: Int): ByteArray? {
            var g = _generation.value
            while (true) {
                try {
                    return read { artBytes(Wire.photo(authority, g, ref, w, h)) }
                } catch (e: Expired) {
                    raise(e.generation)
                    g = combine(up, _generation) { u, v -> if (u != 0L) v else 0L }.first { newer(it, e.generation + 1) }
                }
            }
        }

        override suspend fun credits(): List<PhotoCredit> = expiring {
            val rows = ArrayList<PhotoCredit>()
            while (true) {
                val a = live(Query.Credits(rows.size, PAGE_ROWS)) as Answer.Credits
                rows += a.rows
                if (a.rows.isEmpty() || rows.size >= a.total) break
            }
            rows
        }

        override suspend fun setOn(on: Boolean) = done(Call.ArtistPhoto(on))

        override suspend fun block(ref: PhotoRef, wrong: Boolean): String? = (call(Call.ArtBlock(ref.id, ref.crc, wrong)) as Reply.Text).value

        override suspend fun unblock(row: ArtRow) = done(Call.ArtUnblock(row.key, row.at, row.wrong))

        override suspend fun lists(): Answer.ArtLists = expiring { live(Query.ArtLists) as Answer.ArtLists }

        override suspend fun setSources(order: List<String>, on: List<String>) = done(Call.ArtSources(order, on))

        override suspend fun setKey(key: String) = done(Call.ArtKey(key))

        override suspend fun clear(source: String?): Int = (call(Call.ArtClear(source)) as Reply.Number).value

        override suspend fun usage(): Answer.ArtUsage = expiring { live(Query.ArtUsage) as Answer.ArtUsage }

        override suspend fun pickFor(track: Long): Answer.PickFor = expiring { live(Query.PickFor(track)) as Answer.PickFor }

        override suspend fun browse(name: String, mbid: String?, px: Int, query: String): Long = number(Call.ArtBrowse(name, mbid, px, query))

        override suspend fun tiles(session: Long, from: Int): Answer.Browse = expiring { live(Query.Browse(session, from)) as Answer.Browse }

        override suspend fun tile(session: Long, n: Int): ByteArray? = read { artBytes(Wire.tile(authority, session, n)) }

        override suspend fun offer(session: Long, tile: Int, name: String): Reply.Offers = call(Call.ArtOffer(session, tile, null, null, name)) as Reply.Offers

        override suspend fun gallery(file: String, name: String): Reply.Offers = call(Call.ArtOffer(0, NO_TILE, file, null, name)) as Reply.Offers

        override suspend fun link(text: String, name: String): Reply.Offers = call(Call.ArtOffer(0, NO_TILE, null, text, name)) as Reply.Offers

        override suspend fun preview(offer: Long, n: Int): ByteArray? = read { artBytes(Wire.offer(authority, offer, n)) }

        override suspend fun stop(id: Long) = done(Call.ArtStop(id))

        override suspend fun pick(offer: Long, n: Int, window: PickWindow?, name: String, mbid: String?) =
            done(Call.ArtPick(offer, n, window, name, mbid))

        override suspend fun undoPick(row: ArtRow) = done(Call.ArtUndoPick(row.key, row.at))

        override suspend fun tryAgain(row: ArtRow) = done(Call.ArtTryAgain(row.key, row.at))
    }

    private inner class Listener(private val serial: Long) : IFuneListener.Stub() {
        override fun attached(seq: Long) {
            val rescanOn = synchronized(lock) {
                val l = current(serial) ?: return
                expected = seq + 1
                resync = false
                if (scanned.compareAndSet(false, true)) l.takeIf { it.ready && !_scan.value.running } else null
            }
            rescanOn?.let {
                try {
                    it.fune.call(it.listener, ids.incrementAndGet(), CallP(Call.Rescan))
                } catch (e: RemoteException) {
                    log("start rescan: $e")
                    if (it.binder.isBinderAlive) scanned.set(false)
                }
            }
        }

        override fun reply(id: Long, reply: ReplyP?) {
            if (reply != null && synchronized(lock) { current(serial) } != null) calls[id]?.complete(reply.value)
        }

        override fun state(state: StateP?) {
            if (state == null) return
            synchronized(lock) {
                val l = current(serial) ?: return
                val s = state.value
                val z = l.zero ?: s.starts.also { l.zero = it }
                _state.value = s.copy(starts = l.base + s.starts - z)
            }
        }

        override fun event(seq: Long, event: EventP?) {
            val l = synchronized(lock) { current(serial) } ?: return
            if (!resync && seq != expected) {
                resync = true
                try {
                    l.fune.attach(l.listener)
                } catch (e: RemoteException) {
                    log("attach: $e")
                    if (l.binder.isBinderAlive) resync = false
                }
            }
            expected = seq + 1
            if (event != null) _events.tryEmit(event.value)
        }

        override fun flow(item: ItemP?) {
            val i = item?.value ?: return
            synchronized(lock) {
                val l = current(serial) ?: return
                when (i) {
                    is Item.Generation -> if (i.ready) ready(l, i.value)
                    is Item.Roots -> _roots.value = i.roots
                    is Item.ScanState -> {
                        _scan.value = i.progress
                        l.scanSeen = true
                        promote(l)
                    }
                    is Item.QuickplayRevision -> _quickplay.value = i.revision
                    is Item.FavoritesRevision -> _favorites.value = i.revision
                    is Item.PlaylistsRevision -> _playlists.value = i.revision
                    is Item.SoundState -> _sound.value = i.sound
                    is Item.EqState -> {
                        _eq.value = i.view
                        _correction.value = i.correction
                        _bluetoothEq.value = i.bluetooth
                        _bluetoothCorrection.value = i.bluetoothCorrection
                    }
                    is Item.ScrobbleState -> _scrobble.value = i.view
                    is Item.LyricsState -> {
                        _fetch.value = i.fetch
                        _lyrics.value = i.revision
                        _sources.value = i.sources
                        _search.value = i.search
                    }
                    is Item.OutputsState -> _outputs.value = i.outputs
                    is Item.PhotoState -> {
                        _photoOn.value = i.on
                        _photoRev.value = i.revision
                    }
                    is Item.PlayState -> {
                        _play.value = i.prefs
                        playSeen = true
                    }
                    is Item.ArtState -> _art.value = i.view
                    is Item.BrowseState -> _browse.value = i
                    is Item.Books -> booksOn = i.on
                    is Item.ArtistsState -> _artists.value = i.byAlbum
                    is Item.DownState -> _libState.update { it.copy(down = i.down) }
                    is Item.DacState -> {}
                }
            }
        }

        private fun ready(l: Link, g: Long) {
            if (startOf(g) != startOf(_generation.value)) floor.set(startOf(g) shl START_SHIFT)
            _generation.value = g
            l.ready = true
            promote(l)
        }
    }

    private inner class Connection : ServiceConnection {
        override fun onServiceConnected(name: ComponentName?, service: IBinder?) {
            if (service != null) connected(service)
        }

        override fun onServiceDisconnected(name: ComponentName?) {
            synchronized(lock) { link?.binder }?.let { gone(it) }
        }

        override fun onBindingDied(name: ComponentName?) {
            synchronized(lock) { link?.binder }?.let { gone(it) }
            context.unbindService(this)
            bind()
        }
    }

    companion object {
        const val PAGE_ROWS = 500
        private const val TAG = "fp-player"
        private val SPEEDS = listOf(75, 100, 125, 150, 175, 200)
        private const val EVENTS = 64
        private const val WIDTH_OFF = 100
        private const val READ = "r"
        private const val FILE = "file"
        private const val EJECTED = "ejected"
        private const val ART_CAP = 16 shl 20
        private const val CHUNK = 64 shl 10
        private const val START_SHIFT = 32
        private const val MILLIS = 1000L
        private const val MILLI_UP = 999L
        private const val NO_TILE = -1
    }
}
