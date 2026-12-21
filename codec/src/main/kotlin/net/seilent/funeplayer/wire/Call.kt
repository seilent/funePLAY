package net.seilent.funeplayer.wire

import net.seilent.funekit.api.Kind
import net.seilent.funekit.api.Listing
import net.seilent.funekit.api.PlayPrefs
import net.seilent.funekit.api.Repeat
import net.seilent.funekit.api.ScrobbleService
import net.seilent.funekit.api.TrackSet
import net.seilent.funekit.api.engine.EqAnswer
import net.seilent.funekit.api.engine.EqFilter
import net.seilent.funekit.api.engine.EqPart
import net.seilent.funekit.api.engine.Sound

sealed interface Call {
    data class Play(val ids: List<Long>, val index: Int, val posMs: Long) : Call
    data class PlayListing(val listing: Listing, val generation: Long, val index: Int, val posMs: Long, val shuffle: Boolean = false) : Call
    data object Toggle : Call
    data object Pause : Call
    data object Resume : Call
    data object Next : Call
    data object Prev : Call
    data class Seek(val ms: Long) : Call
    data object Stop : Call
    data class Enqueue(val ids: List<Long>) : Call
    data class EnqueueListing(val listing: Listing, val generation: Long) : Call
    data class PlayNext(val ids: List<Long>) : Call
    data class PlayNextListing(val listing: Listing, val generation: Long) : Call
    data class Move(val from: Int, val to: Int, val revision: Long) : Call
    data class Remove(val index: Int, val revision: Long) : Call
    data object Clear : Call
    data class Shuffle(val on: Boolean) : Call
    data class SetRepeat(val mode: Repeat) : Call
    data class AddRoot(val uri: String) : Call
    data class RemoveRoot(val uri: String) : Call
    data object Rescan : Call
    data object Rebuild : Call
    data class Pin(val kind: Kind, val id: Long) : Call
    data class Unpin(val kind: Kind, val id: Long) : Call
    data class ToggleFavorite(val track: Long) : Call
    data class CreatePlaylist(val tracks: TrackSet) : Call
    data class PlaylistAdd(val id: Long, val tracks: TrackSet) : Call
    data class PlaylistRemove(val id: Long, val index: Int, val revision: Long) : Call
    data class PlaylistMove(val id: Long, val from: Int, val to: Int, val revision: Long) : Call
    data class DeletePlaylist(val id: Long) : Call
    data class Update(val sound: Sound) : Call
    data class SetVolume(val volume: Int) : Call
    data class SetVolumePercent(val pct: Int) : Call
    data class StepVolume(val detents: Int) : Call
    data class SetOffset(val track: Long, val ms: Int) : Call
    data class ScrobbleOn(val service: ScrobbleService, val on: Boolean) : Call
    data object LastFmStart : Call
    data object LastFmFinish : Call
    data class ListenBrainzToken(val token: String) : Call
    data class SignOut(val service: ScrobbleService) : Call
    data class LyricsFetch(val on: Boolean) : Call
    data class SetDop(val on: Boolean) : Call
    data class PlayAt(val index: Int, val revision: Long) : Call
    data class PlayNextAt(val slot: Int, val revision: Long) : Call
    data class FavoritesAdd(val tracks: TrackSet) : Call
    data class FavoritesRemove(val index: Int, val revision: Long) : Call
    data class FavoritesMove(val from: Int, val to: Int, val revision: Long) : Call
    data class EqOn(val on: Boolean, val correction: Boolean = false, val out: Int = 0) : Call
    data class EqPick(val key: String, val correction: Boolean = false, val out: Int = 0) : Call
    data class EqPreamp(val preamp10: Int, val correction: Boolean = false, val out: Int = 0) : Call
    data class EqFilterSet(
        val index: Int,
        val part: EqPart,
        val value: Int,
        val correction: Boolean = false,
        val out: Int = 0,
    ) : Call
    data class EqAdd(val filter: EqFilter, val correction: Boolean = false, val out: Int = 0) : Call
    data class EqRemove(val correction: Boolean = false, val out: Int = 0) : Call
    data class EqSave(val correction: Boolean = false, val out: Int = 0) : Call
    data class EqReset(val correction: Boolean = false, val out: Int = 0) : Call
    data class EqDelete(val key: String) : Call
    data class EqImport(val name: String, val text: String, val correction: Boolean = false, val out: Int = 0) : Call
    data class ArtistPhoto(val on: Boolean) : Call
    data class Sleep(val minutes: Int) : Call
    data class SetPlay(val prefs: PlayPrefs) : Call
    data class Delete(val kind: Kind, val id: Long, val generation: Long, val songs: Int) : Call
    data class EqUpdate(val name: String, val correction: Boolean = false, val out: Int = 0) : Call
    data class EqExport(val key: String) : Call
    data class EqRename(val key: String, val name: String) : Call
    data class PlaylistRename(val id: Long, val name: String) : Call
    data class LyricSource(val id: String, val on: Boolean) : Call
    data class LyricMove(val id: String, val by: Int) : Call
    data class ArtBlock(val id: String, val crc: Long, val wrong: Boolean) : Call
    data class ArtUnblock(val key: String, val at: Long, val wrong: Boolean) : Call
    data class ArtSources(val order: List<String>, val on: List<String>) : Call
    data class ArtKey(val key: String) : Call
    data class ArtClear(val source: String?) : Call
    data class ArtBrowse(val name: String, val mbid: String?, val px: Int, val query: String) : Call
    data class ArtOffer(val session: Long, val tile: Int, val file: String?, val link: String?, val name: String) : Call
    data class ArtStop(val id: Long) : Call {
        companion object {
            const val OFFER = 0L
        }
    }
    data class ArtPick(val offer: Long, val n: Int, val window: PickWindow?, val name: String, val mbid: String?) : Call
    data class ArtUndoPick(val key: String, val at: Long) : Call
    data class ArtTryAgain(val key: String, val at: Long) : Call
    data class Request(val tracks: TrackSet, val index: Int, val shuffle: Boolean) : Call
    data class Commit(val id: Long) : Call
    data class Veto(val id: Long) : Call
    data class EqMark(val mark: Long, val correction: Boolean = false, val out: Int = 0) : Call
    data class EqRestore(val mark: Long, val correction: Boolean = false, val out: Int = 0) : Call
    data class Skip(val ms: Long) : Call
    data class Speed(val pct: Int) : Call
    data class Spot(val album: Long) : Call
    data class SetArtists(val byAlbum: Boolean) : Call
    data class LyricPick(val track: Long, val hit: HandHit) : Call
}

sealed interface Reply {
    data object Done : Reply
    data class Flag(val value: Boolean) : Reply
    data class Id(val value: Long) : Reply
    data class Expired(val generation: Long) : Reply
    data class Stale(val revision: Long) : Reply
    data class Failed(val fault: Fault, val message: String, val title: String = "") : Reply
    data class Eq(val answer: EqAnswer, val name: String?, val log: List<String>, val text: String? = null) : Reply
    data class Text(val value: String?) : Reply
    data class Deleted(val answer: DelAnswer, val kept: Int) : Reply
    data class Renamed(val answer: net.seilent.funekit.api.Renamed) : Reply
    data class Number(val value: Int) : Reply
    data class Offers(val id: Long, val offers: List<PickOffer>, val refused: String? = null) : Reply
    data class Requested(val id: Long, val track: Long) : Reply
    data class Spot(val track: Long, val ms: Long, val speed: Int) : Reply
    data class LyricPicked(val answer: HandPick, val line: String?) : Reply
}

enum class HandPick { Done, Empty, Offline, Toast }

enum class Fault { Argument, State, Busy, Refused, NoCard, NoSpace, Internal }

enum class DelAnswer { Done, Partly, Refused, ReadOnly, Cue, NoCard, NoWrite, Running }
