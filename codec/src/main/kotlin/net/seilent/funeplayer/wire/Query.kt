package net.seilent.funeplayer.wire

import net.seilent.funekit.api.ArtRef
import net.seilent.funekit.api.Kind
import net.seilent.funekit.api.Listing
import net.seilent.funekit.api.Page
import net.seilent.funekit.api.Row
import net.seilent.funekit.api.TrackIds
import net.seilent.funekit.api.TrackInfo

sealed interface Query {
    data class Rows(val listing: Listing, val offset: Int, val count: Int) : Query
    data class Sections(val listing: Listing) : Query
    data class Jump(val listing: Listing, val letter: Int, val count: Int) : Query
    data class IndexOf(val listing: Listing, val kind: Kind, val id: Long) : Query
    data class Info(val track: Long) : Query
    data class Ids(val track: Long) : Query
    data class Pinned(val kind: Kind, val id: Long) : Query
    data class ArtOf(val track: Long) : Query
    data class Favorite(val track: Long) : Query
    data class Offset(val track: Long) : Query
    data class LyricText(val track: Long) : Query
    data class Photo(val track: Long) : Query
    data class Credits(val offset: Int, val count: Int) : Query
    data class DeleteOffer(val album: Long) : Query
    data object ArtLists : Query
    data object ArtUsage : Query
    data class Browse(val session: Long, val from: Int) : Query
    data class PickFor(val track: Long) : Query
    data class Deleting(val kind: Kind, val id: Long) : Query
    data class Artist(val id: Long) : Query
    data class ChapterOffer(val track: Long) : Query
    data class LyricSearch(val track: Long, val title: String, val artist: String) : Query
}

data class HandHit(val key: String, val title: String, val artist: String, val durationMs: Long?, val text: String)

enum class HandRound { Done, Offline, Gone }

data class PhotoRef(
    val id: String,
    val crc: Long,
    val name: String,
    val source: String,
    val credit: String,
    val page: String,
    val wrong: Boolean = false,
    val picked: Boolean = false,
    val card: Boolean = false,
)

data class PhotoCredit(val name: String, val source: String, val credit: String, val license: String, val page: String)

data class DeleteOffer(val songs: Int, val artist: Long?, val files: Int = 0, val chapters: Int = 0, val file: String? = null)

data class ArtRow(val name: String, val line: String, val key: String, val at: Long, val kind: String) {
    val wrong: Boolean get() = kind == REJECT

    companion object {
        const val BLOCK = "block"
        const val REJECT = "reject"
        const val BROKEN = "link broken"
    }
}

data class ArtSource(val id: String, val label: String, val on: Boolean, val key: Boolean? = null)

data class ArtView(val blocked: Int = 0, val picked: Int = 0, val revision: Long = 0, val sources: List<ArtSource> = emptyList())

data class ArtUse(val photos: Int, val bytes: Long)

data class PickWindow(val x: Int, val y: Int, val w: Int, val h: Int)

data class PickOffer(val kind: String, val label: String, val title: String, val w: Int, val h: Int, val window: PickWindow?, val faceY: Int?)

data class TileRef(val section: String, val caption: String, val n: Int)

sealed interface Answer {
    data class Paged(val page: Page?) : Answer
    class Bytes(val bytes: ByteArray) : Answer
    data class Index(val index: Int?) : Answer
    data class Info(val info: TrackInfo?) : Answer
    data class Ids(val ids: TrackIds?) : Answer
    data class Flag(val value: Boolean) : Answer
    data class Art(val ref: ArtRef?) : Answer
    data class Number(val value: Int) : Answer
    data class Text(val text: String?, val own: Boolean = false) : Answer
    data class Photo(val ref: PhotoRef?) : Answer
    data class Credits(val offset: Int, val total: Int, val rows: List<PhotoCredit>) : Answer
    data class Offer(val offer: DeleteOffer?) : Answer
    data class ArtLists(val blocked: List<ArtRow>, val picked: List<ArtRow>) : Answer
    data class ArtUsage(val total: ArtUse, val sources: Map<String, ArtUse>) : Answer
    data class Browse(val sections: List<String>, val tiles: List<TileRef>, val ended: Boolean, val lines: Map<String, String> = emptyMap()) : Answer
    data class PickFor(val names: List<String>, val mbids: List<String>) : Answer
    data class Artist(val row: Row?) : Answer
    data class LyricHits(val hits: List<HandHit>, val round: HandRound) : Answer
}
