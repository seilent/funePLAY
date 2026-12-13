package net.seilent.funeplayer.engine

import android.content.ContentProvider
import android.content.ContentValues
import android.content.res.AssetFileDescriptor
import android.database.Cursor
import android.database.MatrixCursor
import android.net.Uri
import android.os.Bundle
import android.os.CancellationSignal
import android.os.Parcel
import android.os.ParcelFileDescriptor
import android.util.Log
import net.seilent.funekit.api.Busy
import net.seilent.funekit.api.Expired
import net.seilent.funeplayer.wire.Answer
import net.seilent.funeplayer.wire.PickAsk
import net.seilent.funeplayer.wire.Wire
import net.seilent.funeplayer.wire.readQuery
import net.seilent.funeplayer.wire.writeAnswer
import net.seilent.funeplayer.wire.writeCredit
import net.seilent.funeplayer.wire.writeHandHit
import net.seilent.funeplayer.wire.writeRow
import java.io.File
import java.io.FileNotFoundException
import java.io.IOException

class LibraryProvider : ContentProvider() {
    @Volatile
    var engine: FuneEngine? = null

    @Volatile
    var log: (String) -> Unit = { Log.w(TAG, it) }

    @Volatile
    var pickDir: File? = null

    private fun engine(): FuneEngine = engine ?: Engines.of(checkNotNull(context)).also { engine = it }

    override fun onCreate() = true

    override fun query(uri: Uri, projection: Array<out String>?, queryArgs: Bundle?, cancellationSignal: CancellationSignal?): Cursor {
        val bytes = checkNotNull(queryArgs?.getByteArray(Wire.QUERY)) { "no query" }
        val query = Wire.read(bytes) { readQuery() }
        val cursor = MatrixCursor(arrayOf(Wire.ANSWER))
        try {
            val answer = engine().query(Wire.generation(uri), query)
            cursor.addRow(arrayOf<Any>(encode(answer)))
        } catch (e: Expired) {
            cursor.extras = Bundle().apply { putLong(Wire.EXPIRED, e.generation) }
        } catch (e: Busy) {
            cursor.extras = Bundle().apply { putString(Wire.BUSY, e.text) }
        }
        return cursor
    }

    private fun encode(answer: Answer): ByteArray {
        val whole = Wire.bytes { writeAnswer(answer) }
        if (whole.size <= BUDGET) return whole
        return when (answer) {
            is Answer.Paged -> {
                val p = answer.page ?: return whole
                trimmed(p.rows.size, { writeRow(p.rows[it]) }) { n -> Answer.Paged(p.copy(rows = p.rows.take(n))) }
            }
            is Answer.Credits -> trimmed(answer.rows.size, { writeCredit(answer.rows[it]) }) { n -> answer.copy(rows = answer.rows.take(n)) }
            is Answer.LyricHits -> trimmed(answer.hits.size, { writeHandHit(answer.hits[it]) }) { n -> answer.copy(hits = answer.hits.take(n)) }
            else -> whole
        }
    }

    private fun trimmed(rows: Int, row: Parcel.(Int) -> Unit, taking: (Int) -> Answer): ByteArray {
        var size = Wire.bytes { writeAnswer(taking(0)) }.size
        var n = 0
        while (n < rows) {
            size += Wire.bytes { row(n) }.size
            if (size > BUDGET && n > 0) break
            n++
        }
        return Wire.bytes { writeAnswer(taking(n)) }
    }

    override fun openAssetFile(uri: Uri, mode: String, signal: CancellationSignal?): AssetFileDescriptor? {
        Wire.pickOf(uri)?.let { return pickFile(it) }
        val at = Wire.photoOf(uri) ?: return openAssetFile(uri, mode)
        val file = try {
            engine().photo(Wire.generation(uri), at.id, at.crc, at.w, at.h) { signal?.isCanceled == true }
        } catch (e: Expired) {
            throw FileNotFoundException(Wire.expiredMessage(e.generation))
        } ?: return null
        return AssetFileDescriptor(file.adopt(), file.offset, file.length)
    }

    private fun pickFile(at: PickAsk): AssetFileDescriptor? {
        val bytes = engine().pickPreview(at.tile, at.id, at.n) ?: return null
        var f: File? = null
        try {
            f = File.createTempFile(PICKOUT, null, pickDir)
            f.writeBytes(bytes)
            return AssetFileDescriptor(ParcelFileDescriptor.open(f, ParcelFileDescriptor.MODE_READ_ONLY), 0, bytes.size.toLong())
        } catch (e: IOException) {
            log("$PICK_FILE $e")
            throw FileNotFoundException("$PICK_FILE ${e.message}")
        } finally {
            f?.delete()
        }
    }

    override fun openAssetFile(uri: Uri, mode: String): AssetFileDescriptor? {
        val ref = Wire.artRef(uri) ?: return null
        val file = try {
            engine().art(Wire.generation(uri), ref, Wire.side(uri))
        } catch (e: Expired) {
            throw FileNotFoundException(Wire.expiredMessage(e.generation))
        } catch (e: Busy) {
            throw FileNotFoundException(Wire.busyMessage(e.text))
        } ?: return null
        return AssetFileDescriptor(file.adopt(), file.offset, file.length)
    }

    override fun query(uri: Uri, projection: Array<out String>?, selection: String?, selectionArgs: Array<out String>?, sortOrder: String?): Cursor? = null

    override fun getType(uri: Uri): String? = null

    override fun insert(uri: Uri, values: ContentValues?): Uri? = null

    override fun delete(uri: Uri, selection: String?, selectionArgs: Array<out String>?) = 0

    override fun update(uri: Uri, values: ContentValues?, selection: String?, selectionArgs: Array<out String>?) = 0

    private companion object {
        const val BUDGET = 1_048_576
        const val PICKOUT = "pickout"
        const val PICK_FILE = "pick file:"
        const val TAG = "fp-player"
    }
}
