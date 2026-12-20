package net.seilent.funeplayer.widget

import android.app.ActivityOptions
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.hardware.display.DisplayManager
import android.os.Build
import android.os.SystemClock
import android.view.Display
import androidx.annotation.VisibleForTesting
import androidx.core.content.ContextCompat
import net.seilent.funeplayer.CoverActivity
import net.seilent.funeplayer.MainActivity

object CoverLaunch {
    const val NOW_PLAYING = "net.seilent.funeplayer.cover.NOW_PLAYING"
    const val NO_FORWARD = "net.seilent.funeplayer.cover.NO_FORWARD"
    const val OTHER = "net.seilent.funeplayer.cover.OTHER"
    const val ASK_MS = 60000L
    private const val ART = 1

    fun displayOf(context: Context): Display = ContextCompat.getDisplayOrDefault(context)

    @VisibleForTesting
    internal var onCover: (Context) -> Boolean = { CoverSize.isCover(displayOf(it)) }

    @VisibleForTesting
    internal var displayId: (Context) -> Int = { displayOf(it).displayId }

    @VisibleForTesting
    internal var clock: () -> Long = { SystemClock.elapsedRealtime() }

    fun cover(context: Context, ask: Boolean, other: Boolean = false): Intent = Intent(context, CoverActivity::class.java).apply {
        if (ask) action = NOW_PLAYING
        if (other) putExtra(OTHER, true)
        addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
    }

    fun main(context: Context, ask: Boolean, other: Boolean = false): Intent = Intent(context, MainActivity::class.java).apply {
        if (ask) action = NOW_PLAYING
        if (other) putExtra(OTHER, true)
        addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        putExtra(NO_FORWARD, true)
    }

    fun options(display: Int): ActivityOptions {
        val o = ActivityOptions.makeBasic()
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) o.setLaunchDisplayId(display) else o
    }

    fun pending(context: Context): PendingIntent =
        PendingIntent.getActivity(context, ART, cover(context, true), PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT, null)

    fun asked(intent: Intent?, saved: Boolean): Boolean =
        !saved && intent?.action == NOW_PLAYING && intent.flags and Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY == 0

    fun stale(ask: Long, now: Long): Boolean = ask != 0L && now - ask > ASK_MS

    fun lit(context: Context): Boolean = displayOf(context).state == Display.STATE_ON

    fun mainLit(context: Context): Boolean =
        context.getSystemService(DisplayManager::class.java)?.getDisplay(Display.DEFAULT_DISPLAY)?.state == Display.STATE_ON

    fun forwards(intent: Intent?): Boolean = intent?.hasExtra(NO_FORWARD) != true

    fun other(intent: Intent?, saved: Boolean): Boolean = !saved && intent?.getBooleanExtra(OTHER, false) == true
}
