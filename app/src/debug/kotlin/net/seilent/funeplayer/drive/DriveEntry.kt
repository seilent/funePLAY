package net.seilent.funeplayer.drive

import android.content.ContentProvider
import android.content.ContentValues
import android.database.Cursor
import android.net.Uri
import android.os.Binder
import android.os.Bundle
import android.os.ParcelFileDescriptor
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeoutOrNull
import net.seilent.funekit.api.Listing
import net.seilent.funekit.api.LyricPicked
import net.seilent.funekit.drive.Entry
import net.seilent.funeplayer.PlayerLink
import net.seilent.funeplayer.client.FuneClient
import net.seilent.funeplayer.wire.HandHit
import kotlin.io.encoding.Base64

private const val REPLY = "r"
private const val PICK = "lyricpick"
private const val SUM = "lyricsum"
private const val SHELL_UID = 2000
private const val WAIT_MS = 10_000L
private const val DRIVE = "drive"
private const val SAME = "same"
private const val DIFFERS = "differs"
private const val NONE = "none"
private const val NO_TRACK = "no track"
private const val TIMEOUT = "timeout"
private const val FAULT = "fault"
private val URL = Base64.UrlSafe.withPadding(Base64.PaddingOption.PRESENT_OPTIONAL)

class DriveEntry : ContentProvider() {
    override fun onCreate(): Boolean = true

    override fun call(method: String, arg: String?, extras: Bundle?): Bundle? = when (method) {
        PICK, SUM -> Bundle().apply { putString(REPLY, own(method, arg)) }
        else -> Entry.call(checkNotNull(context), method, arg, extras)
    }

    private fun own(method: String, arg: String?): String {
        val uid = Binder.getCallingUid()
        if (uid != SHELL_UID) return "drive: uid $uid refused"
        val c = PlayerLink.of(checkNotNull(context))
        return runBlocking {
            withTimeoutOrNull(WAIT_MS) {
                try {
                    if (method == PICK) pick(c, arg) else sum(c, arg)
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    "$FAULT ${e.javaClass.simpleName}"
                }
            }
        } ?: TIMEOUT
    }

    private suspend fun pick(c: FuneClient, arg: String?): String {
        val track = c.player.state.value.track ?: return NO_TRACK
        val text = bytes(arg).decodeToString()
        return when (val p = c.lyricPick(track, HandHit(DRIVE, "", "", null, text))) {
            LyricPicked.Done -> "done"
            LyricPicked.Empty -> "empty"
            LyricPicked.Offline -> "offline"
            is LyricPicked.Toast -> "toast ${p.line}"
        }
    }

    private suspend fun sum(c: FuneClient, arg: String?): String {
        val s = c.player.state.value
        val track = s.track ?: return NO_TRACK
        val want = arg.orEmpty().split(' ')
        val title = if (s.index < 0) null else c.library.view().page(Listing.Queue, s.index, 1).rows.firstOrNull()?.takeIf { it.id == track }?.title
        val lyric = c.lyrics.lyrics(track)
        return "$track title=${compare(title, want.getOrNull(0))} lyric=${compare(lyric, want.getOrNull(1))} ${lyric?.encodeToByteArray()?.size ?: 0}"
    }

    private fun compare(read: String?, want: String?): String {
        if (read.isNullOrEmpty()) return NONE
        return if (read.encodeToByteArray().contentEquals(bytes(want))) SAME else DIFFERS
    }

    private fun bytes(value: String?): ByteArray = URL.decode(value.orEmpty())

    override fun query(uri: Uri, projection: Array<out String>?, selection: String?, selectionArgs: Array<out String>?, sortOrder: String?): Cursor? = throw UnsupportedOperationException("query")

    override fun insert(uri: Uri, values: ContentValues?): Uri? = throw UnsupportedOperationException("insert")

    override fun update(uri: Uri, values: ContentValues?, selection: String?, selectionArgs: Array<out String>?): Int = throw UnsupportedOperationException("update")

    override fun delete(uri: Uri, selection: String?, selectionArgs: Array<out String>?): Int = throw UnsupportedOperationException("delete")

    override fun openFile(uri: Uri, mode: String): ParcelFileDescriptor? = throw UnsupportedOperationException("openFile")

    override fun getType(uri: Uri): String? = null
}
