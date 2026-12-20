package net.seilent.funeplayer

import android.content.Context
import android.content.Intent
import android.os.Build
import android.provider.Settings
import kotlinx.coroutines.flow.StateFlow
import net.seilent.funeplayer.ui.settings.UpdateView

fun installsAllowed(context: Context): Boolean {
    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) return context.packageManager.canRequestPackageInstalls()
    return unknownSources(context)
}

@Suppress("DEPRECATION")
private fun unknownSources(context: Context): Boolean =
    Settings.Secure.getInt(context.contentResolver, Settings.Secure.INSTALL_NON_MARKET_APPS, 0) == 1

interface AppUpdate {
    val view: StateFlow<UpdateView>
    var front: ((Intent) -> Boolean)?
    var askNotify: (() -> Boolean)?

    fun check(): Boolean

    fun due()

    fun install()

    fun cancel()

    fun resumed(canInstall: Boolean)

    fun notifyAnswered(granted: Boolean)

    fun shown(toast: (String, String) -> Unit)

    fun left()

    fun take(nonce: String?): Boolean

    companion object {
        const val ACTION_UPDATE = "net.seilent.funeplayer.UPDATE"
        const val EXTRA_NONCE = "net.seilent.funeplayer.UPDATE_NONCE"
        const val TAG = "fp-update"
    }
}
