package net.seilent.funeplayer.launcher.ui

import android.graphics.BitmapFactory
import android.os.Build
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.asImageBitmap
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.flowWithLifecycle
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.flatMapLatest
import kotlinx.coroutines.flow.flowOf
import kotlinx.coroutines.flow.mapLatest
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.withContext
import net.seilent.funekit.api.PlayerState
import net.seilent.funekit.kit.art.configFor
import net.seilent.funekit.screens.music.nowplaying.NpPicture
import net.seilent.funeplayer.client.Photos
import net.seilent.funeplayer.wire.PhotoRef
import kotlin.coroutines.CoroutineContext

data class BackdropInputs(val photos: Photos?, val player: StateFlow<PlayerState>?, val w: Int, val h: Int, val safe: Boolean)

private data class Want(val photos: Photos, val track: Long, val w: Int, val h: Int, val revision: Long)

private class Drawn(val ref: PhotoRef, val ask: Want, val picture: NpPicture)

private sealed interface Wanted {
    data object None : Wanted

    data object Pending : Wanted

    data class Read(val track: Long, val photo: Boolean) : Wanted
}

class ArtistPhoto(
    val picture: StateFlow<NpPicture?>,
    private val shown: () -> PhotoRef?,
    private val asked: () -> Long? = { null },
    private val wants: (Long?) -> Boolean,
    private val steady: () -> Boolean,
    private val drawn: (NpPicture) -> Boolean = { true },
) {
    fun ref(): PhotoRef? = shown()

    fun settled(): Boolean = steady()

    fun track(): Long? = asked()

    fun current(p: NpPicture): Boolean = drawn(p)

    fun wanted(track: Long?): Boolean = wants(track)
}

@OptIn(ExperimentalCoroutinesApi::class)
fun artistBackdrop(
    lifecycle: Lifecycle,
    scope: CoroutineScope,
    inputs: StateFlow<BackdropInputs>,
    log: (String) -> Unit,
    work: CoroutineContext = Dispatchers.Default,
): ArtistPhoto {
    var last: Want? = null
    var shown: Drawn? = null
    var read: PhotoRef? = null
    var prev: Drawn? = null
    var wanted by mutableStateOf<Wanted>(Wanted.Pending)

    fun want(i: BackdropInputs, photos: Photos, s: PlayerState, on: Boolean, revision: Long): Want? {
        if (!on) {
            last = null
            return null
        }
        val w = s.track?.let { Want(photos, it, i.w, i.h, revision) }
        last = w
        return w
    }

    suspend fun picture(w: Want?): NpPicture? {
        if (w == null) {
            shown = null
            read = null
            wanted = Wanted.None
            return null
        }
        if ((wanted as? Wanted.Read)?.track != w.track) wanted = Wanted.Pending
        try {
            val ref = w.photos.ref(w.track)
            read = ref
            wanted = Wanted.Read(w.track, ref != null)
            if (ref == null) {
                shown = null
                return null
            }
            val s = shown?.takeIf { it.ref.id == ref.id && it.ref.crc == ref.crc && it.ask.w == w.w && it.ask.h == w.h }
            if (s != null) {
                shown = Drawn(ref, w, s.picture)
                return s.picture
            }
            val bytes = w.photos.bytes(ref, w.w, w.h)
            if (bytes == null) {
                shown = null
                return null
            }
            val opts = BitmapFactory.Options().apply { inPreferredConfig = configFor(Build.VERSION.SDK_INT, false) }
            val bmp = withContext(work) { BitmapFactory.decodeByteArray(bytes, 0, bytes.size, opts) }
            if (bmp == null) {
                log("photo ${ref.id}: not decoded")
                shown = null
                return null
            }
            return NpPicture(bmp.asImageBitmap()).also {
                prev = shown?.takeIf { d -> d.ref.id == ref.id && d.ref.crc == ref.crc }
                shown = Drawn(ref, w, it)
            }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            log("photo: $e")
            shown = null
            if ((wanted as? Wanted.Read)?.track != w.track) wanted = Wanted.Read(w.track, false)
            return null
        }
    }

    val shownPicture = inputs.flatMapLatest { i ->
        val photos = i.photos
        val player = i.player
        if (photos == null || player == null || i.safe || i.w <= 0 || i.h <= 0) {
            flowOf(null)
        } else {
            combine(player, photos.on, photos.revision) { s, on, rev -> want(i, photos, s, on, rev) }
        }
    }.flowWithLifecycle(lifecycle, Lifecycle.State.STARTED).distinctUntilChanged().mapLatest { picture(it) }
        .stateIn(scope, SharingStarted.Eagerly, null)
    fun drawnAs(d: Drawn?, p: NpPicture, r: PhotoRef): Boolean = d != null && d.picture === p && d.ref.id == r.id && d.ref.crc == r.crc

    fun wants(track: Long?): Boolean = track != null && when (val v = wanted) {
        Wanted.None -> false
        Wanted.Pending -> true
        is Wanted.Read -> v.photo || v.track != track
    }

    fun forAsk(d: Drawn): Boolean = d.ask.track == last?.track && d.ask.revision == last?.revision

    val settled = { shown?.let(::forAsk) != false }
    return ArtistPhoto(shownPicture, { shown?.takeIf(::forAsk)?.ref }, { last?.track }, ::wants, settled) { p ->
        val r = read
        r != null && (drawnAs(shown, p, r) || drawnAs(prev, p, r))
    }
}
