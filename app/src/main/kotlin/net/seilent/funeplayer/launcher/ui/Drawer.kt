package net.seilent.funeplayer.launcher.ui

import android.graphics.Rect
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.SideEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.layout.boundsInWindow
import androidx.compose.ui.text.TextMeasurer
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.Density
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import net.seilent.funekit.Scale
import net.seilent.funekit.core.Section
import net.seilent.funekit.gen.Tok
import net.seilent.funekit.kit.Band
import net.seilent.funekit.kit.Chrome
import net.seilent.funekit.kit.Covers
import net.seilent.funekit.kit.FocusTrack
import net.seilent.funekit.kit.GlowPair
import net.seilent.funekit.kit.JumpGrid
import net.seilent.funekit.kit.PageChrome
import net.seilent.funekit.kit.PressSlots
import net.seilent.funekit.kit.RowGlow
import net.seilent.funekit.kit.RowInk
import net.seilent.funekit.kit.RowKind
import net.seilent.funekit.kit.RowModel
import net.seilent.funekit.kit.Rows
import net.seilent.funekit.kit.ThumbFade
import net.seilent.funekit.kit.ThumbLayer
import net.seilent.funekit.kit.ThumbRect
import net.seilent.funekit.kit.focusAfterScroll
import net.seilent.funekit.kit.keyPage
import net.seilent.funekit.kit.keyStep
import net.seilent.funekit.kit.listRow
import net.seilent.funekit.kit.listThumbOf
import net.seilent.funekit.kit.pageGround
import net.seilent.funekit.kit.pxSize
import net.seilent.funekit.kit.rememberLook
import net.seilent.funekit.kit.rowInk
import net.seilent.funekit.kit.scrub.edgeScrub
import net.seilent.funekit.kit.stack.PadKey
import net.seilent.funekit.kit.stack.PadKind
import net.seilent.funekit.kit.stack.PadPress
import net.seilent.funekit.kit.stack.PageLayer
import net.seilent.funekit.kit.thumbProps
import net.seilent.funekit.kit.tileGlowOf
import net.seilent.funekit.kit.tileGlows
import net.seilent.funekit.kit.touch.AimRunner
import net.seilent.funekit.kit.touch.Arbiter
import net.seilent.funekit.kit.touch.FuneList
import net.seilent.funekit.kit.touch.ListTouch
import net.seilent.funekit.kit.touch.RowSpec
import net.seilent.funekit.kit.touch.Tap
import net.seilent.funekit.px
import net.seilent.funeplayer.launcher.AppEntry
import net.seilent.funeplayer.launcher.AppRow
import net.seilent.funeplayer.launcher.Apps
import net.seilent.funekit.screens.music.staleIn
import kotlin.math.max

private const val HIDDEN = -1
private const val TOP = "top/"
private const val LIST_ID = "drawer/list"
private const val ROW_ID = "drawer/row/"
private const val TOP_ID = "top:"

const val DRAWER = "apps"

class DrawerRow(val app: AppEntry?, val letter: Int, val top: Boolean = false) {
    val model: RowModel = if (app == null) {
        RowModel(kind = RowKind.Divider, primary = Section.letter(letter), collection = true, appTile = true)
    } else {
        RowModel(primary = app.name, collection = true, ring = true, art = true, appTile = true)
    }
}

fun drawerRows(rows: List<AppRow>, top: List<AppRow> = emptyList()): List<DrawerRow> {
    val out = ArrayList<DrawerRow>(top.size + rows.size)
    for (r in top) out += DrawerRow(r.app, r.letter, true)
    var last = -1
    for (r in rows) {
        if (r.letter != last) {
            out += DrawerRow(null, r.letter)
            last = r.letter
        }
        out += DrawerRow(r.app, r.letter)
    }
    return out
}

fun drawerIndex(rows: List<DrawerRow>, letter: Int): Int {
    val dividers = rows.indices.filter { rows[it].app == null }
    if (dividers.isEmpty()) return 0
    return dividers[Section.first(dividers.size, letter) { rows[dividers[it]].letter }]
}

fun drawerApp(rows: List<DrawerRow>, from: Int): Int = (from until rows.size).firstOrNull { rows[it].app != null } ?: from

fun drawerRefocus(old: List<DrawerRow>, rows: List<DrawerRow>, row: Int): Int {
    val was = old.getOrNull(row)
    val app = was?.app
    val same = if (was == null || app == null) {
        -1
    } else {
        rows.indexOfFirst { drawerKey(it) == drawerKey(was) }.takeIf { it >= 0 }
            ?: rows.indexOfFirst { it.top == was.top && it.app?.user == app.user && it.app?.pkg == app.pkg }
    }
    if (same >= 0) return same
    return (row until rows.size).firstOrNull { rows[it].app != null } ?: drawerApp(rows, 0)
}

fun drawerKey(r: DrawerRow): String = r.app?.let { "${if (r.top) TOP else ""}${it.user}/${it.pkg}/${it.cls}" } ?: "#${r.letter}"

fun drawerIds(rows: List<DrawerRow>): List<String?> {
    val seen = HashSet<String>()
    return rows.map { r ->
        r.app?.let {
            val key = (if (r.top) TOP_ID else "") + it.pkg
            ROW_ID + if (seen.add(key)) key else "$key:${it.user}:${it.cls}"
        }
    }
}

fun drawerAnchor(old: List<DrawerRow>?, rows: List<DrawerRow>, first: Int): Int {
    val k = old?.getOrNull(first)?.let { drawerKey(it) } ?: return first
    val i = rows.indexOfFirst { drawerKey(it) == k }
    return if (i >= 0) i else first
}

fun drawerFocus(rows: List<DrawerRow>, row: Int, off: Long, view: Long, pitch: Long): Int {
    val to = focusAfterScroll(row, rows.size, off, view, pitch)
    if (to !in rows.indices || rows[to].app != null) return to
    val step = if (to < row) -1 else 1
    var i = to + step
    while (i in rows.indices && i * pitch >= off && (i + 1) * pitch <= off + view) {
        if (rows[i].app != null) return i
        i += step
    }
    return row
}

fun drawerInto(top: Int, end: Int, off: Int, view: Int): Int = when {
    top < off -> top
    end > off + view -> end - view
    else -> off
}

fun drawerLetters(rows: List<DrawerRow>): BooleanArray = BooleanArray(Section.count).also { a -> for (r in rows) a[r.letter] = true }

data class RowLook(val alpha: Float, val focused: Boolean, val glow: Float?, val back: Boolean = false, val frame: Float = 0f)

class DrawerGeo(val s: Scale) {
    val top: Int = px(s.board.page_contentTop, s.ppu)
    val bottom: Int = px(s.stdContentBottom, s.stdPpu)
    val pitch: Int = Rows.pitch(s, true)
    val spec: RowSpec = RowSpec(pitch, bottom - top)
}

class DrawerState {
    val focus = FocusTrack()
    val press = PressSlots()
    val glow = GlowPair()
    val jump = JumpGrid()
    val fade = ThumbFade()
    val shown = HashMap<AppEntry, ImageBitmap>()
    var composed = false
    var follow: Pair<String, String>? = null
    var pad: ((PadPress, Long) -> Boolean)? = null
    var rows: List<DrawerRow> = emptyList()
        private set
    var aim by mutableIntStateOf(-1)
        private set
    var aims by mutableIntStateOf(0)
        private set
    var aimed = 0

    fun aimTo(q: Int) {
        aim = q
        aims++
    }

    fun reset(rows: List<DrawerRow>) {
        this.rows = rows
        follow = null
        focus.attach()
        focus.set(drawerApp(rows, 0), rows.size, 0L, false)
        press.reset()
        glow.off()
    }

    fun refocus(rows: List<DrawerRow>, now: Long) {
        if (rows === this.rows) return
        focus.set(drawerRefocus(this.rows, rows, focus.row), rows.size, now, false)
        this.rows = rows
    }
}

class Drawer(val s: Scale, val chrome: Chrome, val st: DrawerState) {
    val geo = DrawerGeo(s)
    val focus: FocusTrack get() = st.focus
    val press: PressSlots get() = st.press
    val glow: GlowPair get() = st.glow
    val jump: JumpGrid get() = st.jump
    val fade: ThumbFade get() = st.fade
    private val inks = HashMap<RowModel, RowInk>()

    fun ink(m: TextMeasurer, fonts: FontFamily.Resolver, density: Density, r: DrawerRow, accentOff: Boolean, covers: Covers?): RowInk =
        inks.getOrPut(r.model) { rowInk(m, fonts, r.model, s, density, accentOff, covers) }

    fun down(i: Int, count: Int, pressable: Boolean, now: Long) {
        if (!pressable) return
        focus.set(i, count, now, true)
        press.down(i, now)
        glow.arm(i, now)
    }

    fun cancel(now: Long) = press.cancel(now)

    fun cut() {
        press.drop()
        glow.off()
    }

    fun tap(now: Long) = press.tap(now)

    fun afterScroll(rows: List<DrawerRow>, off: Int, now: Long) {
        val to = drawerFocus(rows, focus.row, off.toLong(), (geo.bottom - geo.top).toLong(), geo.pitch.toLong())
        focus.set(to, rows.size, now, false)
    }

    fun jumpTo(rows: List<DrawerRow>, touch: ListTouch, letter: Int, now: Long) {
        val i = drawerIndex(rows, letter)
        touch.toRow(i)
        focus.set(drawerApp(rows, i), rows.size, now, false)
    }

    fun thumbAt(count: Int, off: Int): ThumbRect? = listThumbOf(s, geo.top, geo.bottom, count, geo.pitch, off.toLong())

    fun look(i: Int, app: Boolean, now: Long): RowLook {
        focus.revision
        press.revision
        val alpha = if (app) focus.rowAlpha(i, now, Tok.alpha_full, Tok.type_listPrimary_alphaDim) else Tok.type_listPrimary_alphaDim
        val back = glow.glow.key != i && glow.back.key == i
        val frame = if (press.ring(i, now) > 0f) press.lit(i, now) else 0f
        return RowLook(alpha, app && i == focus.row, if (glow.glow.key == i || back) press.lit(i, now) else null, back, frame)
    }

    fun tick(now: Long, thumb: Boolean, moving: Boolean) {
        if (st.composed) fade.track(thumb, moving, now)
        for (g in listOf(glow.glow, glow.back)) {
            val k = g.key ?: continue
            if (!press.framed(k, now) && press.lit(k, now) == 0f) g.clear()
        }
    }

    fun animating(now: Long, off: Int): Boolean = focus.animating(now) || press.staleIn(off / geo.pitch, (off + geo.bottom - geo.top - 1) / geo.pitch, 1, now) || glow.glow.moving(now) || glow.back.moving(now) || (st.composed && fade.fading(now))

    fun wakeAt(now: Long): Long? = listOfNotNull(press.due(now), fade.wakeAt(now).takeIf { st.composed && it >= 0 }).minOrNull()
}

fun DrawScope.drawerRow(d: Drawer, ink: RowInk, look: RowLook, accent: Color, accentOff: Boolean, art: ImageBitmap?) {
    listRow(ink, d.s, look.alpha, look.focused, 1f, accent, accentOff, look.glow?.let { RowGlow(if (look.back) d.glow.back else d.glow.glow, it) }, art, focusShown = true)
    val spot = ink.spot?.takeIf { ink.r.art && look.frame > 0f } ?: return
    val icon = Rows.artSlot(spot)
    tileGlows(listOf(tileGlowOf(icon, false, look.frame, d.s)), listOfNotNull(icon.takeIf { art != null }), d.s)
}

@Composable
fun rememberIcon(apps: Apps, d: Drawer, app: AppEntry?): ImageBitmap? {
    val icon by produceState(app?.let { d.st.shown[it] ?: apps.icons.cached(it)?.asImageBitmap() }, d.st, app) {
        if (app == null) return@produceState
        val b = withContext(Dispatchers.IO) { apps.icons.get(app)?.asImageBitmap() }
        if (b != null) d.st.shown[app] = b
        value = b
    }
    DisposableEffect(d.st, app) { onDispose { if (app != null) d.st.shown.remove(app) } }
    return icon
}

@Composable
fun DrawerLayer(
    d: Drawer,
    rows: List<DrawerRow>,
    ink: (DrawerRow) -> RowInk,
    bands: List<Band>,
    apps: Apps,
    a: Arbiter,
    touch: ListTouch,
    frame: () -> Long,
    now: () -> Long,
    accent: Color,
    accentOff: Boolean,
    live: Boolean,
    visible: Boolean,
    poke: () -> Unit,
    onBack: () -> Unit,
    onJump: (Int) -> Unit,
    onLaunch: (AppEntry, Rect?) -> Unit,
    frozen: Boolean = !visible,
    leavesLit: () -> Boolean = { false },
    onHold: (DrawerRow, Rect?) -> Boolean = { _, _ -> false },
    onKeyHold: (DrawerRow, () -> Rect?, () -> Boolean) -> Unit = { _, _, _ -> },
    onArm: (DrawerRow) -> Unit = {},
) {
    val s = d.s
    val g = d.geo
    val buckets = remember(rows) { drawerLetters(rows).let { a -> (0 until Section.count).filter { a[it] } } }
    val scrubs = live && buckets.isNotEmpty() && g.spec.topOf(rows.size) > g.bottom - g.top
    SideEffect {
        d.st.refocus(rows, now())
        d.st.pad = pad@{ p, t ->
            if (p.kind != PadKind.Press) return@pad false
            val i = d.focus.row
            val r = rows.getOrNull(i)
            val skip = { n: Int -> rows[n].app == null }
            when (p.key) {
                PadKey.Up -> keyStep(-1, d.focus, touch, rows.size, t, d.press, skip = skip)?.let(d.st::aimTo)
                PadKey.Down -> keyStep(1, d.focus, touch, rows.size, t, d.press, skip = skip)?.let(d.st::aimTo)
                PadKey.L2 -> keyPage(-1, d.focus, touch, rows.size, t, d.press, skip = skip)?.let(d.st::aimTo)
                PadKey.R2 -> keyPage(1, d.focus, touch, rows.size, t, d.press, skip = skip)?.let(d.st::aimTo)
                PadKey.Accept -> if (r?.app != null) onLaunch(r.app, slotBounds(d, r, i, touch))
                PadKey.Select -> if (r != null) onJump(r.letter)
                PadKey.Context -> if (r?.app != null) {
                    onKeyHold(r, { slotBounds(d, r, i, touch) }) { d.st.rows === rows && d.focus.row == i }
                }
                PadKey.Left, PadKey.Right -> Unit
                else -> return@pad false
            }
            poke()
            true
        }
    }
    DisposableEffect(d.st) { onDispose { d.st.pad = null } }
    DrawerAim(d.st, touch)
    val bar = remember(d, rows.size) { d.thumbAt(rows.size, 0) }
    val ids = remember(rows) { lazy { drawerIds(rows) } }
    val rowTap: (Int) -> Tap? = { i ->
        rows.getOrNull(i)?.takeIf { live }?.let { r ->
            Tap(
                onPress = {
                    d.down(i, rows.size, r.app != null, now())
                    if (r.app != null) onArm(r)
                    poke()
                },
                onCancel = {
                    d.cancel(now())
                    poke()
                },
                onTap = {
                    d.tap(now())
                    poke()
                    val app = r.app
                    if (app == null) onJump(r.letter) else onLaunch(app, slotBounds(d, r, i, touch))
                },
                onLong = r.app?.let {
                    {
                        val held = onHold(r, slotBounds(d, r, i, touch))
                        if (held) {
                            d.press.reset()
                            d.glow.off()
                            poke()
                        }
                        held
                    }
                },
                onCut = {
                    d.cut()
                    poke()
                },
            )
        }
    }
    PageLayer(visible, frozen, Modifier.pxSize(s.widthPx, s.heightPx)) { covered ->
        Canvas(Modifier.pxSize(s.widthPx, s.heightPx)) { pageGround(bands, accent) }
        Column {
            Box(Modifier.pxSize(s.widthPx, g.top))
            val list = Modifier.pxSize(s.widthPx, g.bottom - g.top)
            Box(if (scrubs) list.edgeScrub(s, buckets, a) { d.jumpTo(rows, touch, it, now()); poke() } else list) {
                FuneList(a, touch, Modifier.pxSize(s.widthPx, g.bottom - g.top), if (live) 0 else HIDDEN, rowTap, name = { LIST_ID }, rowName = { ids.value.getOrNull(it) }) {
                    itemsIndexed(rows, key = { _, r -> drawerKey(r) }) { i, r ->
                        val icon = rememberIcon(apps, d, r.app)
                        val look = rememberLook(i, d, r.model, covered = covered) { d.look(i, r.app != null, frame()) }
                        val k = ink(r)
                        Canvas(Modifier.pxSize(s.widthPx, g.pitch)) { drawerRow(d, k, look.value, accent, accentOff, icon) }
                    }
                }
            }
        }
        if (bar != null) {
            ThumbLayer(bar, covered, 0) { thumbProps(d.thumbAt(rows.size, touch.px), d.fade.at(frame())) }
        }
        PageChrome(d.chrome, a, now, onPivot = {}, onHeader = if (live) onBack else null, leavesLit = leavesLit)
    }
}

@Composable
private fun DrawerAim(st: DrawerState, t: ListTouch) {
    AimRunner(st, st.aims, st.aimed, st.aim, t) { if (it > st.aimed) st.aimed = it }
}

private fun slotBounds(d: Drawer, r: DrawerRow, i: Int, touch: ListTouch): Rect? {
    val box = touch.box?.takeIf { it.isAttached }?.boundsInWindow() ?: return null
    val y = box.top - touch.over
    val top = max(y + i * d.geo.pitch - touch.px, y)
    val e = Rows.artSlot(Rows.ring(d.s, 0, r.model, false))
    return Rect(box.left.toInt() + e.x0, top.toInt() + e.y0, box.left.toInt() + e.x1, top.toInt() + e.y1)
}
