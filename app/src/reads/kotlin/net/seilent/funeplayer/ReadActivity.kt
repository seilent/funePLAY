package net.seilent.funeplayer

import android.app.Activity
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.os.Build
import android.os.Bundle
import android.os.SystemClock
import android.util.Log
import android.util.TypedValue
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.annotation.VisibleForTesting
import androidx.compose.runtime.Composable
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.platform.LocalView
import androidx.core.content.res.ResourcesCompat
import androidx.lifecycle.lifecycleScope
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeoutOrNull
import net.seilent.funekit.Platform
import net.seilent.funekit.R
import net.seilent.funekit.appPpi
import net.seilent.funekit.dpiReject
import net.seilent.funekit.api.Library
import net.seilent.funekit.api.Listing
import net.seilent.funekit.api.Row
import net.seilent.funeplayer.client.FuneClient
import net.seilent.funeplayer.launcher.Prefs
import net.seilent.funeplayer.launcher.ui.laidBars
import net.seilent.funeplayer.launcher.ui.laidInsets
import net.seilent.funeplayer.ui.settings.Look
import net.seilent.funekit.screens.host.Fits
import net.seilent.funekit.screens.host.HostBox
import net.seilent.funekit.screens.posture.postures
import java.util.zip.CRC32

const val READ = "read"
const val READ_TAG = "fp-read"
const val CLIENT_TAG = "fp-client"
const val READ_PAGES = 40
const val READ_ARTS = 20
const val PAGE_COUNT = 50
const val ART_DP = 48
const val CLIENT_WAIT_MS = 30_000L
const val POSTURE_WAIT_MS = 5_000L
private const val BOX_WAIT_MS = 1_920L
private const val VERT_PX = 60f
private const val VERT_FEATURES = "vert,vrt2,vkna"
private const val PATH_ERROR = 0.5f
private val vertSet = intArrayOf(0x3001, 0x3002, 0x300C, 0x300D, 0x30FC, 0xFF08, 0xFF5E, 0x3041, 0x30A1)
private val vertControls = intArrayOf(0x6F22, 0x2014)

fun scaleLines(activity: Activity, fits: Fits): List<String> {
    val d = Platform.dpi(activity)
    val home = fits.home.scale
    val page = fits.page.scale
    return listOf(
        "xdpi ${d.x}, ydpi ${d.y}, density ${activity.resources.displayMetrics.densityDpi}, stable ${d.stable}",
        "mode ${d.modeW} x ${d.modeH}, ${d.modeSizes} mode sizes, logical ${d.logicalW} x ${d.logicalH}",
        "app ppi ${appPpi(d) ?: "none"}, ${dpiReject(d)?.let { "untrusted: ${it.name.lowercase()}" } ?: "trusted"}",
        "fit ${home.stdPpu} px/u, ${home.w} x ${home.h} u",
        "page ${page.stdPpu} px/u, ${page.w} x ${page.h} u",
    )
}

@Composable
private fun ReadBox(rowLaid: Boolean, inMultiWindow: Boolean, laid: (Fits) -> Unit) {
    val view = LocalView.current
    val insets = Platform.hostInsets(view) ?: return
    val bars = laidBars(insets, rowLaid, inMultiWindow)
    val edges = remember(view, bars.hidden) { laidInsets({ Platform.hostInsets(view) }, bars.hidden) }
    HostBox(Modifier.graphicsLayer { alpha = 0f }, edges = edges) { fits, _, _ -> SideEffect { laid(fits) } }
}

private fun micros(t0: Long): Long = (SystemClock.elapsedRealtimeNanos() - t0) / 1000

private fun crc(b: ByteArray): Long = CRC32().apply { update(b) }.value

suspend fun readClient(library: Library, artSide: Int, log: (String) -> Unit, waitMs: Long = CLIENT_WAIT_MS) {
    val g = withTimeoutOrNull(waitMs) { library.generation.first { it > 0L } }
    if (g == null) {
        log("client timeout")
        return
    }
    val view = library.view(g)
    val total = view.page(Listing.Songs, 0, 0).total
    val span = (total - PAGE_COUNT).coerceAtLeast(0)
    val rows = ArrayList<Row>()
    for (i in 0 until READ_PAGES) {
        val o = (span.toLong() * i / (READ_PAGES - 1)).toInt()
        val t0 = SystemClock.elapsedRealtimeNanos()
        val got = view.page(Listing.Songs, o, PAGE_COUNT)
        log("page us=${micros(t0)} offset=$o asked=$PAGE_COUNT read=${got.rows.size}")
        rows += got.rows
    }
    for (l in view.sections(Listing.Songs).map { it.toInt() }.distinct().sorted()) {
        val t0 = SystemClock.elapsedRealtimeNanos()
        val got = view.jump(Listing.Songs, l, PAGE_COUNT)
        log("jump us=${micros(t0)} letter=$l offset=${got?.offset ?: -1} read=${got?.rows?.size ?: 0}")
    }
    val want = FuneClient.PAGE_ROWS
    val end = (total - want).coerceAtLeast(0)
    val t0 = SystemClock.elapsedRealtimeNanos()
    val largest = view.page(Listing.Songs, end, want)
    log("largest us=${micros(t0)} offset=$end asked=$want read=${largest.rows.size}")
    for (r in rows.filter { it.art != null }.distinctBy { it.id }.take(READ_ARTS)) {
        val ref = r.art ?: continue
        val a0 = SystemClock.elapsedRealtimeNanos()
        val b = view.art(ref, artSide) ?: continue
        log("art us=${micros(a0)} track=${r.id} bytes=${b.size} crc=${crc(b)}")
    }
}

class ReadActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE)
        val mode = intent.getStringExtra(READ)
        lifecycleScope.launch {
            try {
                when (mode) {
                    "scale" -> scale()
                    "posture" -> posture()
                    "client" -> client()
                    "idle" -> idle()
                    "vert" -> vert()
                    else -> Log.i(READ_TAG, "read: no mode $mode")
                }
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                Log.i(READ_TAG, "read: $mode failed ${e.javaClass.simpleName}")
            } finally {
                finish()
            }
        }
    }

    private suspend fun scale() {
        val laid = CompletableDeferred<Fits>()
        val row = Look.of(Prefs.of(this).values.value).navBar
        val multi = isInMultiWindowMode
        Platform.hostWindow(this)
        setContent { ReadBox(row, multi) { laid.complete(it) } }
        val fits = withTimeoutOrNull(BOX_WAIT_MS) { laid.await() }
        if (fits == null) {
            Log.i(READ_TAG, "scale: no box")
            return
        }
        for (l in scaleLines(this, fits)) Log.i(READ_TAG, l)
    }

    private suspend fun posture() {
        val got = withTimeoutOrNull(POSTURE_WAIT_MS) { listOf(postures(this@ReadActivity).first()) }
        if (got == null) {
            Log.i(READ_TAG, "posture: none")
            return
        }
        Log.i(READ_TAG, got[0]?.let { "posture: half opened, fold y ${it.top} to ${it.bottom} px" } ?: "posture: flat")
    }

    private fun idle() {
        val c = (application as FuneApp).idle
        val r = c.returned.takeIf { it != Long.MIN_VALUE }
        Log.i(READ_TAG, "idle: uptime ${SystemClock.uptimeMillis()} last ${c.last} returned ${r ?: "none"} gap ${r?.let { it - c.last } ?: "none"}")
    }

    private fun vert() {
        for ((name, id) in listOf("serif" to R.font.notoserifjp, "hans" to R.font.notosanshans_demilight)) {
            val plain = Paint(Paint.ANTI_ALIAS_FLAG).also {
                it.typeface = ResourcesCompat.getFont(this, id)
                it.textSize = VERT_PX
            }
            val twin = Paint(plain).also { it.fontFeatureSettings = VERT_FEATURES }
            for (cp in vertSet + vertControls) {
                val s = String(Character.toChars(cp))
                val a = Path()
                val b = Path()
                plain.getTextPath(s, 0, s.length, 0f, 0f, a)
                twin.getTextPath(s, 0, s.length, 0f, 0f, b)
                val ra = RectF()
                val rb = RectF()
                a.computeBounds(ra, true)
                b.computeBounds(rb, true)
                val same = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                    a.approximate(PATH_ERROR).contentEquals(b.approximate(PATH_ERROR)).toString()
                } else {
                    "skipped"
                }
                val expect = if (cp in vertSet) "alt" else "none"
                Log.i(READ_TAG, "vert: sdk ${Build.VERSION.SDK_INT} face $name cp ${Integer.toHexString(cp)} expect $expect plain ${ra.toShortString()} twin ${rb.toShortString()} adv ${plain.measureText(s)} ${twin.measureText(s)} same $same")
            }
        }
    }

    private suspend fun client() {
        val side = TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_DIP, ART_DP.toFloat(), resources.displayMetrics).toInt()
        readClient(clientOf(this).library, side, { Log.i(CLIENT_TAG, it) })
    }

    companion object {
        @VisibleForTesting
        var clientOf: (ReadActivity) -> FuneClient = { PlayerLink.of(it) }
    }
}
