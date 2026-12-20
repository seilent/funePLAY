package net.seilent.funeplayer.engine

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.media.AudioManager
import android.os.Handler
import android.os.Looper
import androidx.annotation.OptIn
import androidx.media3.common.AudioAttributes
import androidx.media3.common.C
import androidx.media3.common.DeviceInfo
import androidx.media3.common.MediaItem
import androidx.media3.common.MediaMetadata
import androidx.media3.common.PlaybackParameters
import androidx.media3.common.Player
import androidx.media3.common.SimpleBasePlayer
import androidx.media3.common.SimpleBasePlayer.MediaItemData
import androidx.media3.common.SimpleBasePlayer.PositionSupplier
import androidx.media3.common.SimpleBasePlayer.State
import androidx.media3.common.audio.AudioFocusRequestCompat
import androidx.media3.common.audio.AudioManagerCompat
import androidx.media3.common.util.UnstableApi
import androidx.media3.common.util.Util
import androidx.media3.session.LibraryResult
import androidx.media3.session.MediaLibraryService
import androidx.media3.session.MediaSession
import com.google.common.collect.ImmutableList
import com.google.common.util.concurrent.Futures
import com.google.common.util.concurrent.ListenableFuture
import com.google.common.util.concurrent.SettableFuture
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChangedBy
import kotlinx.coroutines.flow.filterNotNull
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import net.seilent.funekit.api.ArtRef
import net.seilent.funekit.api.Listing
import net.seilent.funekit.api.PlayerState
import net.seilent.funekit.api.Repeat
import net.seilent.funekit.api.Row
import net.seilent.funekit.api.engine.Output
import net.seilent.funekit.api.engine.Sound
import net.seilent.funeplayer.wire.Answer
import net.seilent.funeplayer.wire.Call
import net.seilent.funeplayer.wire.Query
import java.io.IOException

@OptIn(markerClass = [UnstableApi::class])
class EnginePlayer(
    private val context: Context,
    looper: Looper,
    private val engine: FuneEngine,
    main: CoroutineDispatcher,
    private val io: CoroutineDispatcher,
    private val clearPreference: () -> Unit,
) : SimpleBasePlayer(looper), AudioManager.OnAudioFocusChangeListener {
    private data class Key(val revision: Long, val index: Int, val size: Int, val track: Long?, val ready: Long)

    private data class Slot(val at: Int, val track: Long)

    private class Window(val key: Key, val start: Int, val rows: List<Row>, val art: ByteArray?, var state: PlayerState)

    private class Read(val key: Key, var state: PlayerState)

    private val audio = context.getSystemService(AudioManager::class.java)
    private val handler = Handler(looper)
    private val scope = CoroutineScope(SupervisorJob() + main)
    private val window = MutableStateFlow<Window?>(null)
    private var reading: Read? = null
    private var skipping = false
    private var request: AudioFocusRequestCompat? = null
    private var playing = false
    private var transient = false
    private var ducked = false
    private var engineDucked = false
    private var usb = false
    private var noisy = false
    private var reason = Player.PLAY_WHEN_READY_CHANGE_REASON_USER_REQUEST

    private val receiver = object : BroadcastReceiver() {
        override fun onReceive(c: Context, intent: Intent) {
            if (intent.action == AudioManager.ACTION_AUDIO_BECOMING_NOISY && !usb && !UsbClaim.on) {
                pauseFor(Player.PLAY_WHEN_READY_CHANGE_REASON_AUDIO_BECOMING_NOISY)
            }
        }
    }

    init {
        scope.launch { engine.sound.collect { routed() } }
        scope.launch { engine.state.collect { seen(it) } }
        scope.launch {
            engine.pauses.collect {
                drop()
                invalidateState()
            }
        }
        scope.launch {
            engine.ended.collect {
                if (it != null) drop()
                invalidateState()
            }
        }
        scope.launch {
            combine(engine.state, engine.ready) { s, r -> keyOf(s, r) to s }.distinctUntilChangedBy { it.first }.collectLatest { (k, s) ->
                val read = Read(k, engine.state.value.takeIf { keyOf(it) == k } ?: s)
                reading = read
                val w = withContext(io) { load(k, s) }
                if (w != null) {
                    w.state = engine.state.value.takeIf { keyOf(it) == k } ?: read.state
                    window.value = w
                }
                invalidateState()
            }
        }
    }

    fun resumption(): ListenableFuture<MediaSession.MediaItemsWithStartPosition> = settled { w ->
        if (w.rows.isEmpty()) throw UnsupportedOperationException()
        val items = w.rows.mapIndexed { i, r -> item(r, if (w.start + i == w.key.index) w.art else null) }
        MediaSession.MediaItemsWithStartPosition(items, w.key.index - w.start, engine.state.value.anchor.ms(engine.clock()))
    }

    fun recent(params: MediaLibraryService.LibraryParams?): ListenableFuture<LibraryResult<ImmutableList<MediaItem>>> = settled { w ->
        LibraryResult.ofItemList(listOfNotNull(w.rows.getOrNull(w.key.index - w.start)?.let { item(it, w.art) }), params)
    }

    override fun onAudioFocusChange(focusChange: Int) {
        when (focusChange) {
            AudioManager.AUDIOFOCUS_LOSS -> lose()
            AudioManager.AUDIOFOCUS_LOSS_TRANSIENT -> if (playing) {
                transient = true
                send(Call.Pause)
                invalidateState()
            }
            AudioManager.AUDIOFOCUS_LOSS_TRANSIENT_CAN_DUCK -> {
                ducked = true
                duck()
            }
            AudioManager.AUDIOFOCUS_GAIN -> {
                ducked = false
                duck()
                if (transient) {
                    transient = false
                    send(Call.Resume)
                }
            }
        }
    }

    override fun getState(): State {
        val s = engine.state.value
        val held = s.track != null && engine.ended.value == s.track && !s.playing
        val hold = transient && !held
        val remote = remote(engine.sound.value)
        val b = State.Builder()
            .setAvailableCommands((if (remote != null) REMOTE_COMMANDS else COMMANDS).buildUpon().removeIf(Player.COMMAND_SEEK_IN_CURRENT_MEDIA_ITEM, held).build())
            .setRepeatMode(repeatOf(s.repeat))
            .setShuffleModeEnabled(s.shuffle)
            .setAudioAttributes(MUSIC)
        if (remote == null) {
            b.setDeviceInfo(DeviceInfo.UNKNOWN)
        } else {
            val (pct, step, max) = remote
            b.setDeviceInfo(DeviceInfo.Builder(DeviceInfo.PLAYBACK_TYPE_REMOTE).setMinVolume(0).setMaxVolume(detents(max, step)).build())
                .setDeviceVolume(detents(pct, step))
        }
        val w = window.value?.takeIf { it.rows.isNotEmpty() }
            ?: return b.setPlayWhenReady(s.playing || hold, reason).setPlaybackState(Player.STATE_IDLE).build()
        val slot = s.index - w.start
        val live = s.queueRevision == w.key.revision && slot in w.rows.indices && w.rows[slot].id == s.track
        val shown = if (live) s else w.state
        val anchor = shown.anchor
        return b.setPlayWhenReady(shown.playing || hold, if (held) Player.PLAY_WHEN_READY_CHANGE_REASON_END_OF_MEDIA_ITEM else reason)
            .setPlaybackSuppressionReason(if (hold) Player.PLAYBACK_SUPPRESSION_REASON_TRANSIENT_AUDIO_FOCUS_LOSS else Player.PLAYBACK_SUPPRESSION_REASON_NONE)
            .setPlaybackState(Player.STATE_READY)
            .setPlaylist(w.rows.mapIndexed { i, r -> data(w, i, r) })
            .setCurrentMediaItemIndex(if (live) slot else w.key.index - w.start)
            .setContentPositionMs(PositionSupplier { anchor.ms(engine.clock()) })
            .setPlaybackParameters(PlaybackParameters(anchor.speedPct.toFloat() / PERCENT))
            .build()
    }

    override fun handleSetPlayWhenReady(playWhenReady: Boolean): ListenableFuture<*> {
        if (!playWhenReady) drop()
        return future(if (playWhenReady) Call.Resume else Call.Pause)
    }

    override fun handlePrepare(): ListenableFuture<*> = Futures.immediateVoidFuture()

    override fun handleStop(): ListenableFuture<*> {
        drop()
        return future(Call.Stop)
    }

    override fun handleRelease(): ListenableFuture<*> {
        quiet()
        abandon()
        scope.cancel()
        return Futures.immediateVoidFuture()
    }

    override fun handleSetRepeatMode(repeatMode: Int): ListenableFuture<*> = future(
        Call.SetRepeat(
            when (repeatMode) {
                Player.REPEAT_MODE_ONE -> Repeat.One
                Player.REPEAT_MODE_ALL -> Repeat.All
                else -> Repeat.Off
            },
        ),
    )

    override fun handleSetShuffleModeEnabled(shuffleModeEnabled: Boolean): ListenableFuture<*> = future(Call.Shuffle(shuffleModeEnabled))

    override fun handleSeek(mediaItemIndex: Int, positionMs: Long, seekCommand: Int): ListenableFuture<*> {
        val call = when (seekCommand) {
            Player.COMMAND_SEEK_TO_NEXT, Player.COMMAND_SEEK_TO_NEXT_MEDIA_ITEM -> Call.Next
            Player.COMMAND_SEEK_TO_PREVIOUS, Player.COMMAND_SEEK_TO_PREVIOUS_MEDIA_ITEM -> Call.Prev
            else -> Call.Seek(positionMs.coerceAtLeast(0))
        }
        skipping = call !is Call.Seek
        return future(call)
    }

    override fun getPlaceholderState(suggestedPlaceholderState: State): State {
        if (!skipping) return suggestedPlaceholderState
        skipping = false
        return getState()
    }

    override fun handleSetDeviceVolume(deviceVolume: Int, flags: Int): ListenableFuture<*> {
        val step = remote(engine.sound.value)?.second ?: return Futures.immediateVoidFuture()
        return future(Call.SetVolumePercent((deviceVolume.coerceAtLeast(0) * step).coerceAtMost(PERCENT)))
    }

    override fun handleIncreaseDeviceVolume(flags: Int): ListenableFuture<*> = future(Call.StepVolume(1))

    override fun handleDecreaseDeviceVolume(flags: Int): ListenableFuture<*> = future(Call.StepVolume(-1))

    private fun remote(sound: Sound?): Triple<Int, Int, Int>? {
        val pct = sound?.volumePct ?: return null
        val step = sound.volumeStepPct?.takeIf { it > 0 } ?: return null
        return Triple(pct, step, sound.maxVolume)
    }

    private fun detents(pct: Int, step: Int): Int = (pct + step - 1) / step

    private fun <T> settled(answer: (Window) -> T): ListenableFuture<T> {
        val f = SettableFuture.create<T>()
        scope.launch {
            val w = combine(window.filterNotNull(), engine.state, engine.ready) { v, s, r -> v.takeIf { it.key == keyOf(s, r) } }.filterNotNull().first()
            runCatching { answer(w) }.fold({ f.set(it) }, { f.setException(it) })
        }
        return f
    }

    private fun future(call: Call): ListenableFuture<*> {
        val f = SettableFuture.create<Any>()
        scope.launch {
            try {
                engine.call(call)
            } finally {
                f.set(Unit)
            }
        }
        return f
    }

    private fun send(call: Call) {
        scope.launch { engine.call(call) }
    }

    private fun pauseFor(why: Int) {
        reason = why
        send(Call.Pause)
    }

    private fun drop() {
        reason = Player.PLAY_WHEN_READY_CHANGE_REASON_USER_REQUEST
        if (!transient) return
        transient = false
        if (!playing) abandon()
    }

    private fun lose() {
        transient = false
        abandon()
        reason = Player.PLAY_WHEN_READY_CHANGE_REASON_AUDIO_FOCUS_LOSS
        scope.launch {
            engine.call(Call.Pause)
            clearPreference()
        }
        invalidateState()
    }

    private fun seen(s: PlayerState) {
        val k = keyOf(s)
        window.value?.takeIf { it.key == k }?.state = s
        reading?.takeIf { it.key == k }?.state = s
        if (s.playing && !playing) {
            reason = Player.PLAY_WHEN_READY_CHANGE_REASON_USER_REQUEST
            started()
        }
        if (!s.playing && playing) stopped()
        playing = s.playing
        invalidateState()
    }

    private fun started() {
        transient = false
        val r = request ?: focusRequest()
        if (AudioManagerCompat.requestAudioFocus(audio, r) != AudioManager.AUDIOFOCUS_REQUEST_GRANTED) {
            request = null
            pauseFor(Player.PLAY_WHEN_READY_CHANGE_REASON_AUDIO_FOCUS_LOSS)
            return
        }
        request = r
        if (!noisy) {
            context.registerReceiver(receiver, IntentFilter(AudioManager.ACTION_AUDIO_BECOMING_NOISY))
            noisy = true
        }
    }

    private fun stopped() {
        quiet()
        if (!transient) abandon()
    }

    private fun quiet() {
        if (!noisy) return
        context.unregisterReceiver(receiver)
        noisy = false
    }

    private fun abandon() {
        request?.let { AudioManagerCompat.abandonAudioFocusRequest(audio, it) }
        request = null
        ducked = false
        duck()
    }

    private fun routed() {
        usb = engine.sound.value?.output == Output.Usb
        invalidateState()
    }

    private fun duck() {
        if (ducked == engineDucked) return
        engineDucked = ducked
        engine.duck(ducked)
    }

    private fun focusRequest(): AudioFocusRequestCompat =
        AudioFocusRequestCompat.Builder(AudioManagerCompat.AUDIOFOCUS_GAIN)
            .setAudioAttributes(MUSIC)
            .setWillPauseWhenDucked(true)
            .setOnAudioFocusChangeListener(this, handler)
            .build()

    private fun keyOf(s: PlayerState, ready: Long = engine.ready.value) = Key(s.queueRevision, s.index, s.queueSize, s.track, ready)

    private fun load(k: Key, s: PlayerState): Window? {
        if (k.track == null || k.index < 0) return Window(k, 0, emptyList(), null, s)
        val start = (k.index - 1).coerceAtLeast(0)
        val end = minOf(k.size, k.index + 2)
        val g = engine.generation
        val page = (engine.query(g, Query.Rows(Listing.Queue, start, end - start)) as Answer.Paged).page
        if (page != null && page.revision != k.revision) return null
        val current = page?.rows?.getOrNull(k.index - start)
        if (page == null || current == null || current.id != k.track) return Window(k, 0, emptyList(), null, s)
        return Window(k, start, page.rows, current.art?.let { ref -> art(g, ref, current.id) }, s)
    }

    private fun art(g: Long, ref: ArtRef, track: Long): ByteArray? {
        val raw = try {
            EngineArt.raw(engine, g, ref, ART_SIDE)
        } catch (e: IOException) {
            engine.log("session art $track at $ART_SIDE px: $e")
            return null
        } ?: return null
        val out = try {
            ArtScale.scaled(raw, ART_SIDE, shorter = false)
        } catch (e: IOException) {
            null
        }
        if (out == null) engine.log("session art $track at $ART_SIDE px: does not decode")
        return out
    }

    private fun data(w: Window, i: Int, r: Row): MediaItemData {
        val at = w.start + i
        return MediaItemData.Builder(Slot(at, r.id))
            .setMediaItem(item(r, if (at == w.key.index) w.art else null))
            .setDurationUs(r.durationMs?.let { Util.msToUs(it) } ?: C.TIME_UNSET)
            .setIsSeekable(true)
            .build()
    }

    private fun item(r: Row, art: ByteArray?): MediaItem = MediaItem.Builder().setMediaId(r.id.toString()).setMediaMetadata(metadata(r, art)).build()

    private fun metadata(r: Row, art: ByteArray?): MediaMetadata = MediaMetadata.Builder()
        .setTitle(r.title)
        .setArtist(r.sub)
        .setAlbumTitle(r.album ?: "")
        .setDurationMs(r.durationMs)
        .setIsBrowsable(false)
        .setIsPlayable(true)
        .apply { art?.let { setArtworkData(it, MediaMetadata.PICTURE_TYPE_FRONT_COVER) } }
        .build()

    private fun repeatOf(r: Repeat): Int = when (r) {
        Repeat.Off -> Player.REPEAT_MODE_OFF
        Repeat.One -> Player.REPEAT_MODE_ONE
        Repeat.All -> Player.REPEAT_MODE_ALL
    }

    private companion object {
        const val PERCENT = 100
        const val ART_SIDE = 320
        val MUSIC: AudioAttributes = AudioAttributes.Builder().setUsage(C.USAGE_MEDIA).setContentType(C.AUDIO_CONTENT_TYPE_MUSIC).build()
        val COMMANDS: Player.Commands = Player.Commands.Builder().addAll(
            Player.COMMAND_PLAY_PAUSE,
            Player.COMMAND_PREPARE,
            Player.COMMAND_STOP,
            Player.COMMAND_SEEK_IN_CURRENT_MEDIA_ITEM,
            Player.COMMAND_SEEK_TO_PREVIOUS_MEDIA_ITEM,
            Player.COMMAND_SEEK_TO_PREVIOUS,
            Player.COMMAND_SEEK_TO_NEXT_MEDIA_ITEM,
            Player.COMMAND_SEEK_TO_NEXT,
            Player.COMMAND_SET_SHUFFLE_MODE,
            Player.COMMAND_SET_REPEAT_MODE,
            Player.COMMAND_GET_CURRENT_MEDIA_ITEM,
            Player.COMMAND_GET_TIMELINE,
            Player.COMMAND_GET_METADATA,
            Player.COMMAND_GET_AUDIO_ATTRIBUTES,
            Player.COMMAND_RELEASE,
        ).build()
        val REMOTE_COMMANDS: Player.Commands = Player.Commands.Builder().addAll(COMMANDS).addAll(
            Player.COMMAND_GET_DEVICE_VOLUME,
            Player.COMMAND_SET_DEVICE_VOLUME_WITH_FLAGS,
            Player.COMMAND_ADJUST_DEVICE_VOLUME_WITH_FLAGS,
        ).build()
    }
}
