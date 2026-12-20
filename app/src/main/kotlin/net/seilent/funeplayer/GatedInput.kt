package net.seilent.funeplayer

import android.graphics.Matrix
import android.os.Build
import android.os.SystemClock
import android.view.InputDevice
import android.view.KeyEvent
import android.view.KeyboardShortcutGroup
import android.view.Menu
import android.view.MotionEvent
import android.view.Window
import androidx.annotation.RequiresApi
import net.seilent.funekit.kit.stack.InputGate
import net.seilent.funekit.screens.host.IdleClock
import net.seilent.funeplayer.launcher.ui.InputDowns
import net.seilent.funeplayer.launcher.ui.SaverKeys

internal fun gated(
    cb: Window.Callback,
    gate: InputGate,
    idle: IdleClock? = null,
    saver: SaverKeys? = null,
    downs: InputDowns? = null,
): Window.Callback = object : Window.Callback by cb {
    override fun dispatchTouchEvent(event: MotionEvent): Boolean {
        idle?.touch(event.actionMasked, SystemClock.uptimeMillis())
        downs?.touch(event)
        return gate.touch(event) { cb.dispatchTouchEvent(it) }
    }

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean {
        idle?.moved(SystemClock.uptimeMillis())
        if (!event.isFromSource(InputDevice.SOURCE_CLASS_POINTER)) return cb.dispatchGenericMotionEvent(event)
        return gate.touch(event) { cb.dispatchGenericMotionEvent(it) }
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        idle?.key(event.action, event.keyCode, SystemClock.uptimeMillis())
        val at = downs?.key(event) ?: 0
        if (saver?.key(event) == true) return true
        return gate.key(event) {
            downs?.base = at
            cb.dispatchKeyEvent(it)
        }
    }

    override fun onProvideKeyboardShortcuts(data: MutableList<KeyboardShortcutGroup>, menu: Menu?, deviceId: Int) = cb.onProvideKeyboardShortcuts(data, menu, deviceId)

    @RequiresApi(Build.VERSION_CODES.O)
    override fun onPointerCaptureChanged(hasCapture: Boolean) = cb.onPointerCaptureChanged(hasCapture)
}

internal fun windowCarry(left: Int, top: Int, m: Matrix?): Matrix? = m?.let {
    Matrix(it).apply {
        preTranslate(-left.toFloat(), -top.toFloat())
        postTranslate(left.toFloat(), top.toFloat())
    }
}
