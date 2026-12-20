package net.seilent.funeplayer.wire

import android.net.Uri
import android.os.Parcel
import android.util.Base64
import net.seilent.funekit.api.ArtRef

object Wire {
    const val SERVICE = "net.seilent.funeplayer.engine.FuneService"
    const val LIBRARY = ".library"
    const val QUERY = "query"
    const val ANSWER = "answer"
    const val EXPIRED = "expired"
    const val BUSY = "busy"
    const val PICKIN = "pickin"
    private const val SCHEME = "content"
    private const val ART = "art"
    private const val TRACK = "track"
    private const val OFFSET = "offset"
    private const val LENGTH = "length"
    private const val NAME = "name"
    private const val SIDE = "side"
    private const val PHOTO = "photo"
    private const val ID = "id"
    private const val CRC = "crc"
    private const val W = "w"
    private const val H = "h"
    private const val TILE = "tile"
    private const val OFFER = "offer"
    private const val N = "n"

    fun pages(authority: String, generation: Long): Uri =
        Uri.Builder().scheme(SCHEME).authority(authority).appendPath(generation.toString()).build()

    fun art(authority: String, generation: Long, ref: ArtRef, maxSide: Int): Uri {
        val b = Uri.Builder().scheme(SCHEME).authority(authority).appendPath(ART).appendPath(generation.toString())
            .appendQueryParameter(SIDE, maxSide.toString())
        when (ref) {
            is ArtRef.Embedded -> b.appendQueryParameter(TRACK, ref.track.toString())
                .appendQueryParameter(OFFSET, ref.offset.toString())
                .appendQueryParameter(LENGTH, ref.length.toString())
            is ArtRef.Cover -> b.appendQueryParameter(TRACK, ref.track.toString()).appendQueryParameter(NAME, ref.name)
            is ArtRef.Track -> throw IllegalArgumentException("art $ref")
        }
        return b.build()
    }

    fun photo(authority: String, generation: Long, ref: PhotoRef, w: Int, h: Int): Uri =
        Uri.Builder().scheme(SCHEME).authority(authority).appendPath(PHOTO).appendPath(generation.toString())
            .appendQueryParameter(ID, ref.id).appendQueryParameter(CRC, ref.crc.toString())
            .appendQueryParameter(W, w.toString()).appendQueryParameter(H, h.toString()).build()

    fun photoOf(uri: Uri): PhotoAsk? {
        if (uri.pathSegments.firstOrNull() != PHOTO) return null
        val id = uri.getQueryParameter(ID) ?: return null
        val crc = uri.getQueryParameter(CRC)?.toLongOrNull() ?: return null
        val w = uri.getQueryParameter(W)?.toIntOrNull() ?: return null
        val h = uri.getQueryParameter(H)?.toIntOrNull() ?: return null
        return PhotoAsk(id, crc, w, h)
    }

    fun tile(authority: String, session: Long, n: Int): Uri = pick(authority, TILE, session, n)

    fun offer(authority: String, id: Long, n: Int): Uri = pick(authority, OFFER, id, n)

    private fun pick(authority: String, kind: String, id: Long, n: Int): Uri =
        Uri.Builder().scheme(SCHEME).authority(authority).appendPath(kind).appendPath(id.toString()).appendQueryParameter(N, n.toString()).build()

    fun pickOf(uri: Uri): PickAsk? {
        val kind = uri.pathSegments.firstOrNull()
        if (kind != TILE && kind != OFFER) return null
        val id = uri.pathSegments.getOrNull(1)?.toLongOrNull() ?: return null
        val n = uri.getQueryParameter(N)?.toIntOrNull() ?: return null
        return PickAsk(kind == TILE, id, n)
    }

    fun generation(uri: Uri): Long = uri.lastPathSegment?.toLongOrNull() ?: 0

    fun artRef(uri: Uri): ArtRef? {
        val track = uri.getQueryParameter(TRACK)?.toLongOrNull() ?: return null
        val name = uri.getQueryParameter(NAME)
        if (name != null) return ArtRef.Cover(track, name)
        val offset = uri.getQueryParameter(OFFSET)?.toLongOrNull() ?: return null
        val length = uri.getQueryParameter(LENGTH)?.toLongOrNull() ?: return null
        return ArtRef.Embedded(track, offset, length)
    }

    fun side(uri: Uri): Int = uri.getQueryParameter(SIDE)?.toIntOrNull() ?: 0

    fun expiredMessage(generation: Long) = "$EXPIRED $generation"

    fun expiredOf(message: String?): Long? =
        message?.takeIf { it.startsWith("$EXPIRED ") }?.substringAfter(' ')?.toLongOrNull()

    fun busyMessage(text: String) = "$BUSY $text"

    fun busyOf(message: String?): String? = message?.takeIf { it.startsWith("$BUSY ") }?.substringAfter(' ')

    fun queryArg(query: Query): String = Base64.encodeToString(bytes { writeQuery(query) }, Base64.NO_WRAP)

    fun queryOf(arg: String): Query = read(Base64.decode(arg, Base64.NO_WRAP)) { readQuery() }

    fun bytes(block: Parcel.() -> Unit): ByteArray {
        val p = Parcel.obtain()
        try {
            p.block()
            return p.marshall()
        } finally {
            p.recycle()
        }
    }

    fun <T> read(bytes: ByteArray, block: Parcel.() -> T): T {
        val p = Parcel.obtain()
        try {
            p.unmarshall(bytes, 0, bytes.size)
            p.setDataPosition(0)
            return p.block()
        } finally {
            p.recycle()
        }
    }
}

data class PhotoAsk(val id: String, val crc: Long, val w: Int, val h: Int)

data class PickAsk(val tile: Boolean, val id: Long, val n: Int)
