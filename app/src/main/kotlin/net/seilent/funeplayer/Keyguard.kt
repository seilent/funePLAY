package net.seilent.funeplayer

import android.app.Activity
import android.app.KeyguardManager
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.Build
import android.view.WindowManager
import androidx.annotation.RequiresApi
import androidx.annotation.VisibleForTesting

enum class Dismissal { Done, Failed, Cancelled }

interface Keyguard {
    val locked: Boolean
    val secure: Boolean
    val asks: Boolean get() = true

    fun dismiss(activity: Activity, done: (Dismissal) -> Unit)

    fun focused(hasFocus: Boolean) = Unit

    fun cancel() = Unit

    companion object {
        @VisibleForTesting
        internal var of: (Context) -> Keyguard = {
            val km = it.getSystemService(KeyguardManager::class.java)
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) SystemKeyguard(km) else FlagKeyguard(km)
        }
    }
}

@RequiresApi(Build.VERSION_CODES.O)
private class SystemKeyguard(private val km: KeyguardManager) : Keyguard {
    override val locked: Boolean get() = km.isKeyguardLocked

    override val secure: Boolean get() = km.isKeyguardSecure

    override fun dismiss(activity: Activity, done: (Dismissal) -> Unit) {
        km.requestDismissKeyguard(
            activity,
            object : KeyguardManager.KeyguardDismissCallback() {
                override fun onDismissSucceeded() = done(Dismissal.Done)

                override fun onDismissError() = done(Dismissal.Failed)

                override fun onDismissCancelled() = done(Dismissal.Cancelled)
            },
        )
    }
}

private class FlagKeyguard(private val km: KeyguardManager) : Keyguard {
    private class Asked(val activity: Activity, val present: BroadcastReceiver, val done: (Dismissal) -> Unit)

    private var asked: Asked? = null

    override val locked: Boolean get() = km.isKeyguardLocked

    override val secure: Boolean get() = km.isKeyguardSecure

    override val asks: Boolean get() = false

    override fun dismiss(activity: Activity, done: (Dismissal) -> Unit) {
        asked?.let { release(it) }
        val present = object : BroadcastReceiver() {
            override fun onReceive(c: Context, intent: Intent) = answer(Dismissal.Done)
        }
        activity.applicationContext.registerReceiver(present, IntentFilter(Intent.ACTION_USER_PRESENT))
        asked = Asked(activity, present, done)
        flag(activity, true)
    }

    override fun focused(hasFocus: Boolean) {
        if (hasFocus && !km.isKeyguardLocked) answer(Dismissal.Done)
    }

    override fun cancel() {
        asked?.let { release(it) }
    }

    private fun answer(d: Dismissal) {
        val a = asked ?: return
        release(a)
        a.done(d)
    }

    private fun release(a: Asked) {
        asked = null
        a.activity.applicationContext.unregisterReceiver(a.present)
        flag(a.activity, false)
    }

    @Suppress("DEPRECATION")
    private fun flag(activity: Activity, on: Boolean) {
        val f = WindowManager.LayoutParams.FLAG_DISMISS_KEYGUARD
        if (on) activity.window.addFlags(f) else activity.window.clearFlags(f)
    }
}
