package net.seilent.funeplayer.engine

import net.seilent.funekit.artist.ArtPicks
import net.seilent.funekit.artist.Listen
import net.seilent.funekit.artist.Lrclib
import net.seilent.funekit.artist.LyricSources
import net.seilent.funekit.artist.LyricsFileException
import net.seilent.funekit.core.Lrc
import net.seilent.funekit.api.ArtRef
import net.seilent.funekit.api.EngineEvent
import net.seilent.funekit.api.Listing
import net.seilent.funekit.api.PlayerState
import net.seilent.funekit.api.Row
import net.seilent.funekit.api.ScrobbleView
import net.seilent.funekit.api.engine.Output
import net.seilent.funekit.api.engine.Outputs
import net.seilent.funeplayer.wire.Answer
import net.seilent.funeplayer.wire.ArtUse
import net.seilent.funeplayer.wire.Call
import net.seilent.funeplayer.wire.Fault
import net.seilent.funeplayer.wire.HandHit
import net.seilent.funeplayer.wire.HandRound
import net.seilent.funeplayer.wire.Item
import net.seilent.funeplayer.wire.PhotoCredit
import net.seilent.funeplayer.wire.PhotoRef
import net.seilent.funeplayer.wire.Query
import net.seilent.funeplayer.wire.Reply
import java.io.IOException
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.RejectedExecutionException
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.Semaphore
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicLong

class Features(
    private val inner: Native,
    private val plays: (Long, Long) -> Plays,
    private val scrobblesOf: () -> Scrobbles,
    private val stored: () -> ScrobbleView,
    store: (Long, String) -> Boolean,
    del: (Long) -> Boolean,
    hand: (Long, String) -> Int,
    private val handed: (Long) -> Boolean,
    private val search: (String, String) -> List<Lrclib.Hit>?,
    private val fetchAtStart: () -> Boolean,
    private val keepFetch: (Boolean) -> Unit,
    chain: (PlayerLyrics.Ask) -> PlayerLyrics.Found,
    private val breakers: LyricBreakers,
    private val scrobbleExec: ScheduledExecutorService,
    private val lyricsExec: ScheduledExecutorService,
    private val now: () -> Long,
    private val wallMs: () -> Long,
    private val log: (String) -> Unit = {},
    private val facts: OutputFacts = NoOutputs,
    photoAtStart: () -> Boolean = { true },
    private val keepPhoto: (Boolean) -> Unit = {},
    private val photos: Photos? = null,
    private val choice: SourceChoice? = null,
    private val second: SecondLyrics? = null,
    offered: OfferSet = OfferSet(true, true, true),
) : Native {
    private val lock = Any()
    private val updates = ConcurrentHashMap.newKeySet<Long>()
    private var dac = inner.items().filterIsInstance<Item.DacState>().firstOrNull() ?: Item.DacState(false, null)
    private var made: Scrobbles? = null
    private var sink: (NativeEvent) -> Unit = {}
    private var announced: Long? = null
    private var again = false
    private var failures = 0
    private var retryAt = 0L
    private var waiting = false
    private var checked: Pair<Long, Long>? = null

    @Volatile
    private var view = ScrobbleView()

    @Volatile
    private var state: PlayerState = inner.state()

    @Volatile
    private var generation = inner.items().filterIsInstance<Item.Generation>().firstOrNull()?.value ?: 0L

    @Volatile
    private var offered = offered

    private var looked = look()

    @Volatile
    private var outputs = outputsOf(dac)

    @Volatile
    private var output = inner.items().filterIsInstance<Item.SoundState>().firstOrNull()?.sound?.output ?: Output.System

    @Volatile
    private var photoOn = photoAtStart()

    private val photoRev = AtomicLong()
    private val lane = Semaphore(1)

    init {
        photos?.onLanded = { photoChanged() }
        photos?.onBrowse = { b -> synchronized(lock) { sink(NativeEvent.Change(b)) } }
    }

    val lyrics = PlayerLyrics(store, del, hand, ::onLyrics, chain, { onLyrics(::poked) }, false, log, ::unmark)

    override fun listen(sink: (NativeEvent) -> Unit) {
        synchronized(lock) { this.sink = sink }
        inner.listen { e ->
            val now = if (folds(e)) look() else null
            synchronized(lock) {
                if (now != null) looked = now
                pass(e)
            }
            seen(e)
        }
        onScrobbles(::drain)
        onLyrics {
            lyrics.setFetch(fetchAtStart() && offered.fetch)
            tick()
        }
    }

    override fun post(id: Long, call: Call) {
        when (call) {
            is Call.ScrobbleOn, Call.LastFmStart, Call.LastFmFinish, is Call.ListenBrainzToken, is Call.SignOut ->
                if (!onScrobbles { answer(id, { scrobble(call) }) { scrobbleItem() } }) refuse(id)
            is Call.LyricsFetch -> if (!onLyrics { answer(id, { fetch(call.on) }) { lyricsItem() } }) refuse(id)
            is Call.LyricSource, is Call.LyricMove -> if (!onLyrics { answer(id, { source(call) }) { lyricsItem() } }) refuse(id)
            is Call.LyricPick -> answer(id, { lyrics.pick(call.track, call.hit.text) }) { lyricsItem() }
            is Call.ArtistPhoto -> answer(id, { photoSwitch(call.on) }) { photoItem() }
            is Call.ArtBlock, is Call.ArtUnblock, is Call.ArtSources, is Call.ArtKey, is Call.ArtClear, is Call.ArtBrowse, is Call.ArtStop, is Call.ArtPick,
            is Call.ArtUndoPick, is Call.ArtTryAgain -> act(id, call)
            is Call.ArtOffer -> offer(id, call)
            is Call.Update -> {
                val now = look()
                val offered = synchronized(lock) {
                    looked = now
                    pushOutputs()
                    outputs.offered
                }
                if (call.sound.output != output && call.sound.output !in offered) {
                    synchronized(lock) { sink(NativeEvent.Done(id, Reply.Failed(Fault.Argument, NOT_OFFERED))) }
                    return
                }
                updates += id
                inner.post(id, call)
            }
            else -> inner.post(id, call)
        }
    }

    fun usbChanged() {
        val now = look()
        synchronized(lock) {
            looked = now
            pushOutputs()
        }
    }

    fun offersChanged(s: OfferSet) {
        val was = offered
        offered = s
        usbChanged()
        if (s.fetch == was.fetch) return
        onLyrics { lyrics.setFetch(fetchAtStart() && s.fetch) }
        if (s.fetch) {
            photos?.retry()
            photoChanged()
        } else {
            photos?.stop()
        }
    }

    private class Looked(val usb: UsbView, val bitPerfect: Boolean)

    private fun look() = Looked(facts.usb(), facts.bitPerfect())

    private fun folds(e: NativeEvent): Boolean {
        val item = (e as? NativeEvent.Change)?.item
        return item is Item.DacState || item is Item.SoundState || (e is NativeEvent.Done && e.id in updates)
    }

    private fun pass(e: NativeEvent) {
        val item = (e as? NativeEvent.Change)?.item
        if (item is Item.DacState) {
            dac = item
            pushOutputs()
            return
        }
        if (e is NativeEvent.Done && updates.remove(e.id)) pushOutputs()
        if (item is Item.SoundState) output = item.sound.output
        sink(e)
        if (item is Item.SoundState) pushOutputs()
    }

    private fun pushOutputs() {
        val o = outputsOf(dac)
        if (o == outputs) return
        outputs = o
        sink(NativeEvent.Change(Item.OutputsState(o)))
    }

    private fun outputsOf(d: Item.DacState): Outputs {
        val usb = if (offered.usb) looked.usb else looked.usb.copy(attached = false, permission = false)
        val outs = listOf(Output.System) + listOfNotNull(Output.BitPerfect.takeIf { looked.bitPerfect }, Output.Usb.takeIf { usb.attached })
        val asks = usb.attached && !usb.permission
        return Outputs(outs, usb.dac, d.held, asks, if (asks) UsbDac.NO_PERMISSION else d.why, d.dop)
    }

    override fun duck(on: Boolean) = inner.duck(on)

    override fun clearPreference() = inner.clearPreference()

    override fun releaseDac() = inner.releaseDac()

    override fun usbGranted(name: String) = inner.usbGranted(name)

    override fun bluetoothGranted() = inner.bluetoothGranted()

    override fun state(): PlayerState = inner.state()

    override fun items(): List<Item> =
        inner.items().filter { it !is Item.DacState } + Item.OutputsState(outputs) + Item.ScrobbleState(view) + lyricsItem() + photoItem() +
            listOfNotNull(photos?.state())

    override fun query(generation: Long, query: Query): Answer = when (query) {
        is Query.Photo -> Answer.Photo(photoRef(generation, query.track))
        is Query.Credits -> credits(query.offset, query.count)
        Query.ArtLists -> photos?.lists() ?: Answer.ArtLists(emptyList(), emptyList())
        Query.ArtUsage -> photos?.usage() ?: Answer.ArtUsage(ArtUse(0, 0), emptyMap())
        is Query.Browse -> photos?.tiles(query.session, query.from) ?: Answer.Browse(emptyList(), emptyList(), true)
        is Query.PickFor -> pickFor(generation, query)
        is Query.LyricSearch -> handSearch(query)
        else -> inner.query(generation, query)
    }

    private fun handOn(): Boolean = lyrics.fetch && (choice?.now ?: LyricSources()).lrclib

    private fun handSearch(q: Query.LyricSearch): Answer.LyricHits {
        if (!handOn()) return Answer.LyricHits(emptyList(), HandRound.Done)
        val found = try {
            search(q.title, q.artist) ?: return Answer.LyricHits(emptyList(), HandRound.Done)
        } catch (e: IOException) {
            log("lyric search: ${e.javaClass.simpleName}")
            return Answer.LyricHits(emptyList(), HandRound.Offline)
        }
        val hits = found.filter { PlayerLyrics.storable(it.text) }.distinctBy { it.id }.map { HandHit(it.id.toString(), it.title, it.artist, it.durationMs, it.text) }
        log("lyric search: ${found.size} found, ${hits.size} kept")
        return Answer.LyricHits(hits, HandRound.Done)
    }

    override fun art(generation: Long, ref: ArtRef, maxSide: Int): ArtFile? = inner.art(generation, ref, maxSide)

    override fun pickPreview(tile: Boolean, id: Long, n: Int): ByteArray? = photos?.preview(tile, id, n)

    override fun photo(generation: Long, id: String, crc: Long, w: Int, h: Int, cut: () -> Boolean): ArtFile? {
        if (!photoOn) return null
        photos?.window(w, h)
        inner.photoKept(id, crc, w, h)?.let { return it }
        while (!lane.tryAcquire(LANE_MS, TimeUnit.MILLISECONDS)) if (cut()) return null
        try {
            if (cut()) return null
            val t0 = now()
            val r = inner.photoFile(id, crc, w, h, cut) ?: return null
            try {
                val parts = id.split(' ')
                val hex = parts.getOrNull(CARD_HEX) ?: id
                val fetched = id.startsWith(Photos.FETCHED)
                when {
                    fetched && r.res == PhotoRes.Ok -> log("photo fetched ${photos?.source(id).orEmpty()} ${w}x$h ${now() - t0} ms")
                    fetched -> log("photo fetched ${r.res.name.lowercase()}")
                    r.res == PhotoRes.Ok -> log("photo card $hex ${parts.getOrNull(CARD_TIER).orEmpty()} ${w}x$h ${now() - t0} ms")
                    else -> log("photo card $hex ${r.res.name.lowercase()}")
                }
                if (r.marked || r.res == PhotoRes.Stale) photoChanged()
            } catch (t: Throwable) {
                r.file?.close()
                throw t
            }
            return r.file
        } finally {
            lane.release()
        }
    }

    private fun photoRef(generation: Long, track: Long): PhotoRef? {
        if (!photoOn) return null
        val found = inner.photoArtists(generation, track) ?: return null
        for (s in found.stores) log("photo store r${s.root}: ${s.word}")
        for (a in found.artists) if (a.skipped.isNotEmpty()) log("photo card ${hex(a.key)} source skipped: ${a.skipped}")
        val p = photos
        for (a in found.artists) {
            val mbid = a.mbid.ifEmpty { null }
            val kind = p?.picked(a.name, mbid)
            if (kind == ArtPicks.NONE) continue
            if (p != null && kind == ArtPicks.IMAGE) {
                val ref = p.ref(a.name, mbid) ?: continue
                p.shown(Photos.Want(a.name, mbid))
                return ref
            }
            a.card?.let { return cardRef(a.key, it) }
            val ref = p?.ref(a.name, mbid) ?: continue
            p.shown(Photos.Want(a.name, mbid))
            return ref
        }
        log("photo none ${found.artists.size} artists")
        photos?.want(found.artists.map { Photos.Want(it.name, it.mbid.ifEmpty { null }) })
        return null
    }

    private fun pickFor(generation: Long, q: Query.PickFor): Answer.PickFor {
        val found = inner.photoArtists(generation, q.track) ?: return Answer.PickFor(emptyList(), emptyList())
        val named = found.artists.filter { it.name.isNotBlank() && it.name.trim().lowercase() !in Photos.PLACEHOLDERS }
        return Answer.PickFor(named.map { it.name }, named.map { it.mbid })
    }

    private fun credits(offset: Int, count: Int): Answer.Credits {
        val card = inner.photoCredits()
        for (s in card?.stores.orEmpty()) log("photo store r${s.root}: ${s.word}")
        val rows = (card?.rows.orEmpty().map { PhotoCredit(it.name, it.source, it.credit, "", "") } + photos?.credits().orEmpty())
            .sortedWith(compareBy(String.CASE_INSENSITIVE_ORDER) { it.name })
        val from = offset.coerceIn(0, rows.size)
        val to = (from.toLong() + count.coerceAtLeast(0)).coerceAtMost(rows.size.toLong()).toInt()
        return Answer.Credits(from, rows.size, rows.subList(from, to))
    }

    private fun cardRef(key: Long, c: CardPhoto): PhotoRef =
        PhotoRef("card r${c.root} ${c.tier.name.lowercase()} ${hex(key)} ${c.size} ${c.mtime} ${c.fx} ${c.fy}", c.crc, c.name, c.source, c.credit, "", card = true)

    private fun hex(key: Long) = "%016x".format(key)

    private fun photoItem() = Item.PhotoState(photoOn, photoRev.get())

    private fun photoChanged() {
        photoRev.incrementAndGet()
        synchronized(lock) { sink(NativeEvent.Change(photoItem())) }
    }

    private fun photoSwitch(on: Boolean): Reply {
        keepPhoto(on)
        photoOn = on
        photoRev.incrementAndGet()
        if (!on) {
            photos?.stop()
            log("photo off")
        }
        return Reply.Done
    }

    private fun act(id: Long, call: Call) {
        val p = photos
        if (p == null || !p.act { answer(id, { artCall(p, call) }) { p.state() } }) refuse(id)
    }

    private fun offer(id: Long, c: Call.ArtOffer) {
        if (c.file == null && !offered.fetch) {
            synchronized(lock) { sink(NativeEvent.Done(id, Reply.Failed(Fault.Refused, FETCH_NOT_OFFERED))) }
            return
        }
        val p = photos
        if (p == null || !p.act { if (!p.offer(c) { r -> synchronized(lock) { sink(NativeEvent.Done(id, r)) } }) refuse(id) }) refuse(id)
    }

    private fun artCall(p: Photos, c: Call): Reply {
        val r = when (c) {
            is Call.ArtBrowse -> return if (offered.fetch) Reply.Id(p.browse(c.name, c.mbid, c.px, c.query)) else Reply.Failed(Fault.Refused, FETCH_NOT_OFFERED)
            is Call.ArtStop -> {
                p.cancel(c.id)
                return Reply.Done
            }
            is Call.ArtPick -> if (p.pick(c)) Reply.Done else return Reply.Failed(Fault.State, NO_OFFER)
            is Call.ArtUndoPick -> {
                p.undoPick(c.key, c.at)
                Reply.Done
            }
            is Call.ArtTryAgain -> {
                p.tryAgain(c.key, c.at)
                Reply.Done
            }
            is Call.ArtBlock -> Reply.Text(p.block(c.id, c.wrong))
            is Call.ArtUnblock -> {
                p.unblock(c.key, c.at, c.wrong)
                Reply.Done
            }
            is Call.ArtSources -> {
                p.setSources(c.order, c.on)
                Reply.Done
            }
            is Call.ArtKey -> {
                p.setKey(c.key)
                Reply.Done
            }
            is Call.ArtClear -> Reply.Number(p.clear(c.source))
            else -> return Reply.Failed(Fault.Argument, "call")
        }
        photoChanged()
        return r
    }

    fun online() {
        onScrobbles {
            scrobbles()?.flush()
            changed()
        }
        breakers.network()
        lyrics.retry()
        photos?.retry()
    }

    private fun seen(e: NativeEvent) {
        when (e) {
            is NativeEvent.State -> {
                state = e.state
                onLyrics(::tick)
            }
            is NativeEvent.Change -> when (val i = e.item) {
                is Item.Generation -> {
                    generation = i.value
                    photoChanged()
                }
                is Item.Roots -> photoChanged()
                is Item.QuickplayRevision -> onScrobbles(::drain)
                else -> {}
            }
            is NativeEvent.Event -> when (val ev = e.event) {
                is EngineEvent.Started -> onScrobbles { announce(ev.track) }
                is EngineEvent.Ended -> onScrobbles { if (announced == ev.track) announced = null }
                else -> {}
            }
            is NativeEvent.Done -> {}
        }
    }

    private fun scrobbles(): Scrobbles? = made ?: try {
        scrobblesOf().also { made = it }
    } catch (e: IOException) {
        log("scrobble store: $e")
        view = stored()
        null
    }

    private fun scrobble(c: Call): Reply {
        val s = scrobbles() ?: return Reply.Failed(Fault.Refused, NOT_READABLE)
        return when (c) {
            is Call.ScrobbleOn -> {
                s.enable(c.service, c.on)
                Reply.Done
            }
            Call.LastFmStart -> Reply.Text(s.lastFmStart())
            Call.LastFmFinish -> {
                s.lastFmFinish()
                Reply.Done
            }
            is Call.ListenBrainzToken -> Reply.Flag(s.listenBrainzToken(c.token))
            is Call.SignOut -> {
                s.signOut(c.service)
                Reply.Done
            }
            else -> Reply.Failed(Fault.Argument, "call")
        }
    }

    private fun source(c: Call): Reply {
        val s = choice ?: return Reply.Failed(Fault.Refused, NO_SOURCES)
        when (c) {
            is Call.LyricSource -> {
                require(c.id in LyricSources.ORDER) { "source ${c.id}" }
                s.set(c.id, c.on)
                lyrics.sources(if (c.on) null else c.id)
            }
            is Call.LyricMove -> {
                require(c.id in LyricSources.ORDER) { "source ${c.id}" }
                s.move(c.id, c.by)
                lyrics.sources(null)
            }
            else -> return Reply.Failed(Fault.Argument, "call")
        }
        return Reply.Done
    }

    private fun fetch(on: Boolean): Reply {
        keepFetch(on)
        lyrics.setFetch(on && offered.fetch)
        return Reply.Done
    }

    private fun answer(id: Long, run: () -> Reply, item: () -> Item) {
        val r = try {
            run()
        } catch (e: Exception) {
            log("features call $id: $e")
            Reply.Failed(if (e is IllegalArgumentException) Fault.Argument else Fault.Internal, e.message ?: e.javaClass.name)
        }
        synchronized(lock) {
            sink(NativeEvent.Change(item()))
            sink(NativeEvent.Done(id, r))
        }
    }

    private fun refuse(id: Long) = synchronized(lock) { sink(NativeEvent.Done(id, Reply.Failed(Fault.Refused, "stopped"))) }

    private fun scrobbleItem(): Item {
        made?.let { view = it.view }
        return Item.ScrobbleState(view)
    }

    private fun changed() {
        val item = scrobbleItem()
        synchronized(lock) { sink(NativeEvent.Change(item)) }
    }

    private fun lyricsItem() =
        Item.LyricsState(lyrics.fetch, lyrics.revision, choice?.now?.let { s -> s.order.map { it to s.on(it) } }.orEmpty(), handOn())

    private fun drain() {
        if (now() < retryAt) return later(retryAt - now())
        val d = scrobbles()?.drain(plays) ?: Scrobbles.Drained.Failed
        changed()
        when (d) {
            Scrobbles.Drained.Done -> failures = 0
            Scrobbles.Drained.More -> {
                failures = 0
                later(DRAIN_AGAIN_MS)
            }
            Scrobbles.Drained.Failed -> {
                val wait = minOf(RETRY_MS shl minOf(failures, RETRY_STEPS), RETRY_MAX_MS)
                failures++
                retryAt = now() + wait
                later(wait)
            }
        }
    }

    private fun later(ms: Long) {
        if (again) return
        again = true
        schedule(scrobbleExec, ms) {
            again = false
            drain()
        }
    }

    private fun announce(track: Long) {
        if (announced == track) return
        val s = state
        val r = current(track) ?: return
        announced = track
        if (r.book || (s.track == track && s.book)) return
        val dur = r.durationMs ?: return
        val artist = r.sub.trim()
        val title = r.title.trim()
        if (dur <= FLOOR_MS || artist.isEmpty() || title.isEmpty()) return
        scrobbles()?.nowPlaying(Listen(wallMs() / MS, artist, title, r.album?.trim()?.ifEmpty { null }, dur / MS))
    }

    private fun tick() {
        val wait = lyrics.see(state.track, now())
        if (wait != null) {
            if (!waiting) {
                waiting = true
                schedule(lyricsExec, wait) {
                    waiting = false
                    tick()
                }
            }
            return
        }
        val t = lyrics.settled ?: return
        val s = state
        if (!lyrics.fetch || checked == t to s.queueRevision) return
        val r = current(t) ?: return
        checked = t to s.queueRevision
        val ahead = (inner.query(generation, Query.Rows(Listing.Queue, s.index + 1, AHEAD)) as? Answer.Paged)?.page?.rows.orEmpty()
        val asks = (listOf(r) + ahead).mapNotNull(::askOf)
        val marked = marked(asks)
        marked.firstOrNull { it.track == t }?.let { lyrics.replace(it) }
        lyrics.want(asks.filter { it !in marked && !synced(it.track) }, marked.filter { it.track != t })
    }

    private fun marked(asks: List<PlayerLyrics.Ask>): List<PlayerLyrics.Ask> {
        val n = second ?: return emptyList()
        return try {
            asks.filter { !handed(it.track) && n.marked(it.query.key) != null }
        } catch (e: LyricsFileException) {
            log("nemix marker: $e")
            emptyList()
        }
    }

    private fun unmark(a: PlayerLyrics.Ask) {
        try {
            second?.unmark(listOf(a.query.key))
        } catch (e: LyricsFileException) {
            log("nemix marker: $e")
        }
    }

    private fun askOf(r: Row): PlayerLyrics.Ask? {
        if (r.title.isBlank() || r.sub.isBlank()) return null
        return PlayerLyrics.Ask(r.id, r.durationMs ?: 0, r.title.trim(), r.sub.trim(), r.album?.trim()?.ifEmpty { null })
    }

    private fun synced(track: Long): Boolean = local(track)?.let { Lrc.parse(it.toByteArray(Charsets.UTF_8)).have == Lrc.Have.Synced } == true

    private fun poked() {
        checked = null
        synchronized(lock) { sink(NativeEvent.Change(lyricsItem())) }
        tick()
    }

    private fun current(track: Long): Row? {
        val s = state
        if (s.track != track || s.index < 0) return null
        val a = inner.query(generation, Query.Rows(Listing.Queue, s.index, 1))
        return (a as? Answer.Paged)?.page?.rows?.firstOrNull()?.takeIf { it.id == track }
    }

    private fun local(track: Long): String? = (inner.query(generation, Query.LyricText(track)) as? Answer.Text)?.text

    private fun onScrobbles(block: () -> Unit): Boolean = on(scrobbleExec, block)

    private fun onLyrics(block: () -> Unit): Boolean = on(lyricsExec, block)

    private fun on(exec: ScheduledExecutorService, block: () -> Unit): Boolean {
        if (exec.isShutdown) return false
        return try {
            exec.execute(Runnable { block() })
            true
        } catch (e: RejectedExecutionException) {
            false
        }
    }

    private fun schedule(exec: ScheduledExecutorService, ms: Long, block: () -> Unit) {
        try {
            exec.schedule(Runnable { block() }, ms, TimeUnit.MILLISECONDS)
        } catch (e: RejectedExecutionException) {
            log("features stopped: $e")
        }
    }

    private companion object {
        const val FLOOR_MS = 30_000L
        const val DRAIN_AGAIN_MS = 1_000L
        const val RETRY_MS = 30_000L
        const val RETRY_MAX_MS = 600_000L
        const val RETRY_STEPS = 5
        const val MS = 1000L
        const val NOT_OFFERED = "output not offered"
        const val NO_OFFER = "offer gone"
        const val NOT_READABLE = "scrobbles not readable"
        const val LANE_MS = 50L
        const val CARD_TIER = 2
        const val CARD_HEX = 3
        const val AHEAD = 5
        const val FETCH_NOT_OFFERED = "fetch not offered"
        const val NO_SOURCES = "no second source"
    }
}

interface OutputFacts {
    fun bitPerfect(): Boolean
    fun usb(): UsbView
}

object NoOutputs : OutputFacts {
    override fun bitPerfect(): Boolean = false

    override fun usb(): UsbView = UsbView()
}
