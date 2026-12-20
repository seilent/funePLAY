package net.seilent.funeplayer.launcher.ui

import android.view.KeyEvent
import net.seilent.funekit.kit.stack.KeyPress
import net.seilent.funekit.kit.stack.press

class PadKeys {
    var onKey: ((KeyPress) -> Boolean)? = null

    fun key(e: KeyEvent): Boolean = onKey?.invoke(e.press()) == true
}
