package net.seilent.funeplayer.launcher.ui

import android.view.KeyEvent
import kotlinx.coroutines.CoroutineScope
import net.seilent.funekit.kit.stack.PadKey
import net.seilent.funekit.kit.stack.PadRepeat
import net.seilent.funekit.kit.stack.padDead
import net.seilent.funekit.kit.stack.padKeyOf
import net.seilent.funekit.kit.stack.press

class PadVolume(scope: CoroutineScope, now: () -> Long, private val all: Boolean, step: (Int) -> Unit) {
    private val pad = PadRepeat(scope, null, now) { p -> step(if (p.key == PadKey.Up) 1 else -1) }

    fun key(e: KeyEvent): Boolean = when (padKeyOf(e.keyCode)) {
        PadKey.Up, PadKey.Down -> pad.key(e.press())
        PadKey.Left, PadKey.Right, PadKey.L2, PadKey.R2 -> {
            if (e.action == KeyEvent.ACTION_DOWN && e.repeatCount == 0) pad.stop()
            all
        }
        null -> all && padDead(e.keyCode)
        else -> all
    }

    fun stop() {
        pad.stop()
    }

    fun dispose() {
        pad.dispose()
    }
}
