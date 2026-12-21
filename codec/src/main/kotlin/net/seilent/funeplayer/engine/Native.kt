package net.seilent.funeplayer.engine

import net.seilent.funekit.api.ArtRef
import net.seilent.funekit.api.EngineEvent
import net.seilent.funekit.api.PlayerState
import net.seilent.funeplayer.wire.Answer
import net.seilent.funeplayer.wire.Call
import net.seilent.funeplayer.wire.Item
import net.seilent.funeplayer.wire.Query
import net.seilent.funeplayer.wire.Reply

sealed interface NativeEvent {
    data class State(val state: PlayerState) : NativeEvent
    data class Event(val event: EngineEvent, val skipped: Int = 0) : NativeEvent
    data class Change(val item: Item) : NativeEvent
    data class Done(val id: Long, val reply: Reply) : NativeEvent
}

class ArtFile(val fd: Int, val offset: Long, val length: Long)

enum class CardTier { Artist, Source }

data class CardPhoto(
    val root: Long,
    val tier: CardTier,
    val size: Long,
    val mtime: Long,
    val crc: Long,
    val fx: Int,
    val fy: Int,
    val name: String,
    val source: String,
    val credit: String,
)

data class PhotoArtist(val name: String, val mbid: String, val key: Long, val card: CardPhoto?, val skipped: String)

data class PhotoStore(val root: Long, val word: String)

data class PhotoArtists(val artists: List<PhotoArtist>, val stores: List<PhotoStore>)

data class CardCredit(val name: String, val source: String, val credit: String)

data class CardCredits(val rows: List<CardCredit>, val stores: List<PhotoStore>)

enum class PhotoRes { Ok, Undecodable, Refused, Io, Torn, Cut, Error, Stale, None }

class PhotoFile(val res: PhotoRes, val marked: Boolean, val file: ArtFile?)

interface Native {
    fun listen(sink: (NativeEvent) -> Unit)
    fun post(id: Long, call: Call)
    fun duck(on: Boolean)
    fun clearPreference() = Unit
    fun releaseDac() = Unit
    fun usbGranted(name: String) = Unit
    fun bluetoothGranted() = Unit
    fun state(): PlayerState
    fun items(): List<Item>
    fun query(generation: Long, query: Query): Answer
    fun art(generation: Long, ref: ArtRef, maxSide: Int): ArtFile?
    fun photoArtists(generation: Long, track: Long): PhotoArtists? = null
    fun pickPreview(tile: Boolean, id: Long, n: Int): ByteArray? = null
    fun photo(generation: Long, id: String, crc: Long, w: Int, h: Int, cut: () -> Boolean): ArtFile? = null
    fun photoKept(id: String, crc: Long, w: Int, h: Int): ArtFile? = null
    fun photoFile(id: String, crc: Long, w: Int, h: Int, cut: () -> Boolean): PhotoFile? = null
    fun photoCredits(): CardCredits? = null
}
