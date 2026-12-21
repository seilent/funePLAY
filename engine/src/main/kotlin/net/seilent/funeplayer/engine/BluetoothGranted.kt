package net.seilent.funeplayer.engine

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent

class BluetoothGranted : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        val app = context.applicationContext
        val pending = goAsync()
        Thread({
            try {
                Engines.of(app).bluetoothGranted()
            } finally {
                pending.finish()
            }
        }, THREAD).start()
    }

    companion object {
        private const val THREAD = "fp-bt-granted"
    }
}
