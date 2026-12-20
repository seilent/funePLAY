package net.seilent.funeplayer.engine

import android.app.PendingIntent
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.view.KeyEvent
import androidx.annotation.OptIn
import androidx.media3.common.Player
import androidx.media3.common.util.UnstableApi
import androidx.media3.session.PlaybackPendingIntentBuilder

@OptIn(markerClass = [UnstableApi::class])
object PlaybackIntents {
    private const val SESSION = "androidx://media3.session/"
    private const val FLAGS = PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT

    fun previous(context: Context): PendingIntent =
        PlaybackPendingIntentBuilder(context, Player.COMMAND_SEEK_TO_PREVIOUS, PlaybackService::class.java).build()

    fun next(context: Context): PendingIntent =
        PlaybackPendingIntentBuilder(context, Player.COMMAND_SEEK_TO_NEXT, PlaybackService::class.java).build()

    fun play(context: Context): PendingIntent {
        val i = key(context, KeyEvent.KEYCODE_MEDIA_PLAY)
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            PendingIntent.getForegroundService(context, KeyEvent.KEYCODE_MEDIA_PLAY, i, FLAGS)
        } else {
            PendingIntent.getService(context, KeyEvent.KEYCODE_MEDIA_PLAY, i, FLAGS)
        }
    }

    fun pauseForward(context: Context): Intent = key(context, KeyEvent.KEYCODE_MEDIA_PAUSE)

    private fun key(context: Context, code: Int): Intent = Intent(Intent.ACTION_MEDIA_BUTTON)
        .setComponent(ComponentName(context, PlaybackService::class.java))
        .setData(Uri.parse(SESSION))
        .putExtra(Intent.EXTRA_KEY_EVENT, KeyEvent(KeyEvent.ACTION_DOWN, code))
}
