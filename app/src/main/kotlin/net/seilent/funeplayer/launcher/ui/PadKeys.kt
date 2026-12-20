package net.seilent.funeplayer.launcher.ui

import android.view.KeyEvent
import net.seilent.funekit.kit.stack.KeyPress
import net.seilent.funekit.kit.stack.press

class PadKeys {
    var onKey: ((KeyPress) -> Boolean)? = null
    var seen: ((KeyEvent, Boolean) -> Unit)? = null

    fun key(e: KeyEvent): Boolean {
        val took = onKey?.invoke(e.press()) == true
        seen?.invoke(e, took)
        return took
    }
}
