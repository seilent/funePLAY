package net.seilent.funeplayer.engine

import android.os.ParcelFileDescriptor
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.last
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import net.seilent.funekit.api.ArtRef
import net.seilent.funekit.api.Busy
import net.seilent.funekit.api.Disconnected
import net.seilent.funekit.api.EngineEvent
import net.seilent.funekit.api.EqResult
import net.seilent.funekit.api.Expired
import net.seilent.funekit.api.Kind
import net.seilent.funekit.api.LyricHit
import net.seilent.funekit.api.LyricPicked
import net.seilent.funekit.api.LyricRound
import net.seilent.funekit.api.NoCard
import net.seilent.funekit.api.NoSpace
import net.seilent.funekit.api.PlayerState
import net.seilent.funekit.api.Refused
import net.seilent.funekit.api.Stale
import net.seilent.funekit.api.engine.Dac
import net.seilent.funekit.api.engine.EqAnswer
import net.seilent.funekit.fake.Fake
import net.seilent.funekit.fake.FakeEq
import net.seilent.funeplayer.wire.Answer
import net.seilent.funeplayer.wire.ArtUse
import net.seilent.funeplayer.wire.Call
import net.seilent.funeplayer.wire.DelAnswer
import net.seilent.funeplayer.wire.DeleteOffer
import net.seilent.funeplayer.wire.Fault
import net.seilent.funeplayer.wire.HandHit
import net.seilent.funeplayer.wire.HandPick
import net.seilent.funeplayer.wire.HandRound
import net.seilent.funeplayer.wire.Item
import net.seilent.funeplayer.wire.Query
import net.seilent.funeplayer.wire.Reply
import java.io.File
import kotlin.reflect.KClass

class FakeNative(private val fake: Fake, private val scope: CoroutineScope, private val dir: File) : Native {
    private sealed interface Work

    private class Run(val id: Long, val call: Call) : Work

    private class Ev(val event: EngineEvent) : Work

    private data object Tick : Work

    private val work = Channel<Work>(Channel.UNLIMITED)
    private val sent = HashMap<KClass<out Item>, Item>()
    private val marks = HashMap<Int, Pair<Long, Long>>()
    private val stages = listOf(fake.eq, fake.bluetoothEq, fake.correction, fake.bluetoothCorrection)
    private val photoState = MutableStateFlow(Item.PhotoState(true, 0))
    private val artistsState = MutableStateFlow(Item.ArtistsState(true))
    private var state: PlayerState? = null

    @Volatile
    private var sink: (NativeEvent) -> Unit = {}

    @Volatile
    var ducked = false
        private set

    @Volatile
    var artSide = 0
        private set

    @Volatile
    var offers: Map<Long, DeleteOffer> = emptyMap()

    @Volatile
    var deleting: Set<Pair<Kind, Long>> = emptySet()

    @Volatile
    var deletes: (Call.Delete) -> Reply = { Reply.Deleted(DelAnswer.Refused, it.songs) }

    @Volatile
    var rebuildRefusal: String? = null

    val rowsBuilt: Long get() = fake.library.rowsBuilt

    val pageLoads: Long get() = fake.library.pageLoads

    init {
        scope.launch(start = CoroutineStart.UNDISPATCHED) { fake.player.events.collect { work.send(Ev(it)) } }
        tick(fake.player.state)
        tick(fake.library.generation)
        tick(fake.library.roots)
        tick(fake.library.scan)
        tick(fake.library.state)
        tick(fake.quickplay.revision)
        tick(fake.favorites.revision)
        tick(fake.playlists.revision)
        tick(fake.settings.sound)
        tick(fake.settings.outputs)
        tick(fake.eq.view)
        tick(fake.correction.view)
        tick(fake.bluetoothEq.view)
        tick(fake.bluetoothCorrection.view)
        tick(fake.scrobbling.view)
        tick(fake.lyrics.fetch)
        tick(fake.lyrics.revision)
        tick(photoState)
        tick(artistsState)
        tick(fake.modes.prefs)
    }

    suspend fun loseOutput() = fake.loseOutput()

    suspend fun routeTimeout() = fake.routeTimeout()

    suspend fun xrun() = fake.xrun()

    suspend fun attachDac(dac: Dac, dop: Boolean = false) = fake.attachDac(dac, dop)

    suspend fun detachDac() = fake.detachDac()

    fun failNextScan() = fake.failNextScan()

    override fun listen(sink: (NativeEvent) -> Unit) {
        this.sink = sink
        scope.launch {
            for (w in work) {
                when (w) {
                    is Run -> {
                        val reply = run(w.call)
                        sync()
                        sink(NativeEvent.Done(w.id, reply))
                    }
                    is Ev -> {
                        sync()
                        sink(NativeEvent.Event(w.event))
                    }
                    Tick -> sync()
                }
            }
        }
    }

    override fun post(id: Long, call: Call) {
        work.trySend(Run(id, call))
    }

    override fun duck(on: Boolean) {
        ducked = on
    }

    override fun state(): PlayerState = fake.player.state.value

    override fun items(): List<Item> = listOf(
        Item.Generation(fake.library.generation.value, true),
        Item.Roots(fake.library.roots.value),
        Item.ScanState(fake.library.scan.value),
        Item.QuickplayRevision(fake.quickplay.revision.value),
        Item.FavoritesRevision(fake.favorites.revision.value),
        Item.PlaylistsRevision(fake.playlists.revision.value),
        Item.SoundState(fake.settings.sound.value),
        Item.OutputsState(fake.settings.outputs.value),
        Item.EqState(
            fake.eq.view.value.copy(playing = true),
            fake.correction.view.value.copy(playing = true),
            fake.bluetoothEq.view.value,
            fake.bluetoothCorrection.view.value,
        ),
        Item.ScrobbleState(fake.scrobbling.view.value),
        Item.LyricsState(fake.lyrics.fetch.value, fake.lyrics.revision.value, search = true),
        photoState.value,
        Item.PlayState(fake.modes.prefs.value),
        Item.Books(fake.player.caps.speeds.isNotEmpty()),
        artistsState.value,
        Item.DownState(fake.library.state.value.down),
    )

    override fun query(generation: Long, query: Query): Answer = runBlocking {
        val view = fake.library.view(generation)
        when (query) {
            is Query.Rows -> Answer.Paged(view.page(query.listing, query.offset, query.count))
            is Query.Sections -> Answer.Bytes(view.sections(query.listing))
            is Query.Jump -> Answer.Paged(view.jump(query.listing, query.letter, query.count))
            is Query.IndexOf -> Answer.Index(view.indexOf(query.listing, query.kind, query.id))
            is Query.Info -> Answer.Info(view.trackInfo(query.track))
            is Query.Ids -> Answer.Ids(view.trackIds(query.track))
            is Query.Pinned -> Answer.Flag(view.pinned(query.kind, query.id))
            is Query.ArtOf -> Answer.Art(view.artRef(query.track))
            is Query.Favorite -> Answer.Flag(fake.favorites.has(query.track))
            is Query.Offset -> Answer.Number(fake.lyrics.offsetMs(query.track))
            is Query.LyricText -> Answer.Text(fake.lyrics.lyrics(query.track), own = false)
            is Query.Photo -> Answer.Photo(null)
            is Query.Credits -> Answer.Credits(0, 0, emptyList())
            Query.ArtLists -> Answer.ArtLists(emptyList(), emptyList())
            Query.ArtUsage -> Answer.ArtUsage(ArtUse(0, 0), emptyMap())
            is Query.Browse -> Answer.Browse(emptyList(), emptyList(), true)
            is Query.PickFor -> Answer.PickFor(emptyList(), emptyList())
            is Query.DeleteOffer -> Answer.Offer(offers[query.album])
            is Query.Deleting -> Answer.Flag((query.kind to query.id) in deleting)
            is Query.Artist -> Answer.Artist(view.artist(query.id))
            is Query.ChapterOffer -> Answer.Offer(null)
            is Query.LyricSearch -> hits(query)
        }
    }

    private suspend fun hits(q: Query.LyricSearch): Answer.LyricHits {
        val s = fake.lyrics.search(q.track) ?: return Answer.LyricHits(emptyList(), HandRound.Done)
        val found = try {
            s.search(q.title, q.artist).last()
        } catch (e: Disconnected) {
            return Answer.LyricHits(emptyList(), HandRound.Gone)
        }
        val round = if (found.round == LyricRound.Offline) HandRound.Offline else HandRound.Done
        return Answer.LyricHits(found.hits.map { HandHit(it.key, it.title, it.artist, it.durationMs, "") }, round)
    }

    override fun art(generation: Long, ref: ArtRef, maxSide: Int): ArtFile? {
        artSide = maxSide
        val bytes = runBlocking { fake.library.view(generation).art(ref, maxSide) } ?: return null
        val file = File.createTempFile(ART, null, dir)
        try {
            file.writeBytes(bytes)
            return ArtFile(ParcelFileDescriptor.open(file, ParcelFileDescriptor.MODE_READ_ONLY).detachFd(), 0, bytes.size.toLong())
        } finally {
            file.delete()
        }
    }

    private fun tick(flow: StateFlow<*>) {
        scope.launch { flow.collect { work.send(Tick) } }
    }

    private fun sync() {
        val s = fake.player.state.value
        if (s != state) {
            state = s
            sink(NativeEvent.State(s))
        }
        for (i in items()) {
            if (sent[i::class] != i) {
                sent[i::class] = i
                sink(NativeEvent.Change(i))
            }
        }
    }

    private suspend fun run(c: Call): Reply = try {
        when (c) {
            is Call.Play -> done { fake.player.play(c.ids, c.index, c.posMs) }
            is Call.PlayListing -> done { fake.player.play(c.listing, c.generation, c.index, c.posMs, c.shuffle) }
            Call.Toggle -> done { fake.player.toggle() }
            Call.Pause -> done { fake.player.pause() }
            Call.Resume -> done { fake.player.resume() }
            Call.Next -> done { fake.player.next() }
            Call.Prev -> done { fake.player.prev() }
            is Call.Seek -> done { fake.player.seek(c.ms) }
            Call.Stop -> done { fake.player.stop() }
            is Call.Enqueue -> Reply.Id(fake.player.enqueue(c.ids).toLong())
            is Call.EnqueueListing -> Reply.Id(fake.player.enqueue(c.listing, c.generation).toLong())
            is Call.PlayNext -> Reply.Id(fake.player.playNext(c.ids).toLong())
            is Call.PlayNextListing -> Reply.Id(fake.player.playNext(c.listing, c.generation).toLong())
            is Call.Move -> done { fake.player.move(c.from, c.to, c.revision) }
            is Call.Remove -> done { fake.player.remove(c.index, c.revision) }
            is Call.PlayAt -> done { fake.player.playAt(c.index, c.revision) }
            is Call.PlayNextAt -> done { fake.player.playNextAt(c.slot, c.revision) }
            Call.Clear -> done { fake.player.clear() }
            is Call.Shuffle -> done { fake.player.shuffle(c.on) }
            is Call.SetRepeat -> done { fake.player.repeat(c.mode) }
            is Call.AddRoot -> done { fake.library.addRoot(c.uri) }
            is Call.RemoveRoot -> done { fake.library.removeRoot(c.uri) }
            Call.Rescan -> Reply.Id(fake.ask())
            Call.Rebuild -> rebuildRefusal?.let { Reply.Failed(Fault.Refused, it) } ?: Reply.Id(fake.ask())
            is Call.Pin -> done { fake.quickplay.pin(c.kind, c.id) }
            is Call.Unpin -> done { fake.quickplay.unpin(c.kind, c.id) }
            is Call.ToggleFavorite -> Reply.Flag(fake.favorites.toggle(c.track))
            is Call.CreatePlaylist -> fake.playlists.create(c.tracks)?.let { Reply.Id(it) } ?: Reply.Flag(false)
            is Call.PlaylistAdd -> done { fake.playlists.add(c.id, c.tracks) }
            is Call.PlaylistRemove -> done { fake.playlists.remove(c.id, c.index, c.revision) }
            is Call.PlaylistMove -> done { fake.playlists.move(c.id, c.from, c.to, c.revision) }
            is Call.DeletePlaylist -> done { fake.playlists.delete(c.id) }
            is Call.FavoritesAdd -> Reply.Id(fake.favorites.add(c.tracks).toLong())
            is Call.FavoritesRemove -> done { fake.favorites.remove(c.index, c.revision) }
            is Call.FavoritesMove -> done { fake.favorites.move(c.from, c.to, c.revision) }
            is Call.Update -> done { fake.settings.update(c.sound) }
            is Call.SetVolume -> done { fake.settings.setVolume(c.volume) }
            is Call.SetVolumePercent -> done { fake.settings.setVolumePercent(c.pct) }
            is Call.StepVolume -> done { fake.settings.stepVolume(c.detents) }
            is Call.SetOffset -> done { fake.lyrics.setOffset(c.track, c.ms) }
            is Call.ScrobbleOn -> done { fake.scrobbling.enable(c.service, c.on) }
            Call.LastFmStart -> Reply.Text(fake.scrobbling.lastFmStart())
            Call.LastFmFinish -> done { fake.scrobbling.lastFmFinish() }
            is Call.ListenBrainzToken -> Reply.Flag(fake.scrobbling.listenBrainzToken(c.token))
            is Call.SignOut -> done { fake.scrobbling.signOut(c.service) }
            is Call.LyricsFetch -> done { fake.lyrics.setFetch(c.on) }
            is Call.SetDop -> done { fake.settings.setDop(c.on) }
            is Call.EqOn -> eq(stage(c.correction, c.out).on(c.on))
            is Call.EqPick -> eq(stage(c.correction, c.out).pick(c.key))
            is Call.EqPreamp -> eq(stage(c.correction, c.out).preamp(c.preamp10))
            is Call.EqFilterSet -> eq(stage(c.correction, c.out).filter(c.index, c.part, c.value))
            is Call.EqAdd -> eq(stage(c.correction, c.out).add(c.filter))
            is Call.EqRemove -> eq(stage(c.correction, c.out).remove())
            is Call.EqSave -> eq(stage(c.correction, c.out).save())
            is Call.EqReset -> eq(stage(c.correction, c.out).resetCustom())
            is Call.EqDelete -> eq(fake.eq.delete(c.key))
            is Call.EqImport -> eq(stage(c.correction, c.out).import(c.name, c.text))
            is Call.EqUpdate -> eq(stage(c.correction, c.out).update(c.name))
            is Call.EqExport -> eq(fake.eq.export(c.key))
            is Call.EqRename -> eq(fake.eq.rename(c.key, c.name))
            is Call.PlaylistRename -> Reply.Renamed(fake.playlists.rename(c.id, c.name))
            is Call.LyricSource, is Call.LyricMove -> Reply.Failed(Fault.Refused, NO_SOURCES)
            is Call.ArtistPhoto -> done { photoState.value = Item.PhotoState(c.on, photoState.value.revision + 1) }
            is Call.Sleep -> Reply.Failed(Fault.Argument, CALL_BYTES)
            is Call.SetPlay -> done { fake.modes.set(c.prefs) }
            is Call.Delete -> deletes(c)
            is Call.ArtBlock, is Call.ArtUnblock, is Call.ArtSources, is Call.ArtKey, is Call.ArtClear, is Call.ArtBrowse, is Call.ArtOffer, is Call.ArtStop,
            is Call.ArtPick, is Call.ArtUndoPick, is Call.ArtTryAgain -> Reply.Failed(Fault.Refused, NO_FETCH)
            is Call.Request -> fake.player.request(c.tracks, c.index, c.shuffle)?.let { Reply.Requested(it.id, it.track) } ?: Reply.Done
            is Call.Commit -> Reply.Flag(fake.player.commit(c.id))
            is Call.Veto -> done { fake.player.veto(c.id) }
            is Call.EqMark -> done {
                marks[slot(c.correction, c.out)] = c.mark to stage(c.correction, c.out).snapshot()
            }
            is Call.EqRestore -> restore(c)
            is Call.Skip -> done { fake.player.skip(c.ms) }
            is Call.Speed -> done { fake.player.speed(c.pct) }
            is Call.Spot -> fake.player.spot(c.album)?.let { Reply.Spot(it.track, it.ms, it.speed) } ?: Reply.Done
            is Call.SetArtists -> done {
                fake.artists(c.byAlbum)
                artistsState.value = Item.ArtistsState(c.byAlbum)
            }
            is Call.LyricPick -> pick(c)
        }
    } catch (e: Expired) {
        Reply.Expired(e.generation)
    } catch (e: Stale) {
        Reply.Stale(e.revision)
    } catch (e: Busy) {
        Reply.Failed(Fault.Busy, e.text)
    } catch (e: Refused) {
        Reply.Failed(Fault.Refused, e.text, e.title)
    } catch (e: NoCard) {
        Reply.Failed(Fault.NoCard, e.message.orEmpty())
    } catch (e: NoSpace) {
        Reply.Failed(Fault.NoSpace, e.message.orEmpty())
    } catch (e: CancellationException) {
        throw e
    } catch (e: IllegalArgumentException) {
        Reply.Failed(Fault.Argument, e.message ?: e.javaClass.name)
    } catch (e: Exception) {
        Reply.Failed(Fault.Internal, e.message ?: e.javaClass.name)
    }

    private inline fun done(block: () -> Unit): Reply {
        block()
        return Reply.Done
    }

    private fun slot(correction: Boolean, out: Int): Int {
        require(out in 0 until OUTPUTS) { "eq out $out" }
        return if (correction) out + OUTPUTS else out
    }

    private fun stage(correction: Boolean, out: Int): FakeEq = stages[slot(correction, out)]

    private fun eq(r: EqResult): Reply = Reply.Eq(r.answer, r.name, r.log, r.text)

    private suspend fun restore(c: Call.EqRestore): Reply {
        val m = marks[slot(c.correction, c.out)]?.takeIf { it.first == c.mark }
            ?: return eq(EqResult(EqAnswer.Refused))
        return eq(stage(c.correction, c.out).restore(m.second))
    }

    private suspend fun pick(c: Call.LyricPick): Reply = when (c.hit.key) {
        UNSAVED_HIT -> Reply.LyricPicked(HandPick.Toast, PlayerLyrics.UNSAVED)
        OWN_HIT -> Reply.LyricPicked(HandPick.Toast, PlayerLyrics.OWN_STAYS)
        else -> when (val p = fake.lyrics.search(c.track)?.store(LyricHit(c.hit.title, c.hit.artist, c.hit.durationMs, c.hit.key))) {
            null, LyricPicked.Empty -> Reply.LyricPicked(HandPick.Empty, null)
            LyricPicked.Done -> Reply.LyricPicked(HandPick.Done, null)
            LyricPicked.Offline -> Reply.LyricPicked(HandPick.Offline, null)
            is LyricPicked.Toast -> Reply.LyricPicked(HandPick.Toast, p.line)
        }
    }

    private companion object {
        const val ART = "art"
        const val CALL_BYTES = "call bytes"
        const val NO_SOURCES = "no second source"
        const val NO_FETCH = "no fetched photos"
        const val UNSAVED_HIT = "hit19"
        const val OWN_HIT = "hit20"
        const val OUTPUTS = 2
    }
}
