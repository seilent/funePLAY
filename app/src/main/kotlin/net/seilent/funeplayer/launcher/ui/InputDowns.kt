package net.seilent.funeplayer.launcher.ui

import android.view.KeyEvent
import android.view.MotionEvent

class InputDowns {
    var count = 0
        private set
    var base = 0

    fun key(e: KeyEvent): Int {
        if (e.action == KeyEvent.ACTION_DOWN && e.repeatCount == 0) count++
        return count
    }

    fun touch(e: MotionEvent) {
        if (e.actionMasked == MotionEvent.ACTION_DOWN || e.actionMasked == MotionEvent.ACTION_POINTER_DOWN) count++
    }
}
