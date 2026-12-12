package net.seilent.funeplayer.widget

import android.os.Build
import net.seilent.funekit.Insets
import net.seilent.funekit.Nav
import net.seilent.funekit.Role
import net.seilent.funekit.Roles
import net.seilent.funekit.Scale
import net.seilent.funekit.Surface
import net.seilent.funekit.Window
import net.seilent.funekit.kit.Metrics
import net.seilent.funekit.kit.np.NP_RINGS
import net.seilent.funekit.kit.np.NpLayout
import net.seilent.funekit.kit.np.NpRect
import net.seilent.funekit.kit.rolePx
import net.seilent.funekit.scale

private const val HALF = 2

class CoverText(val role: Role, val baseline: Int, val px: Int, val ppu: Float) {
    val top: Int = baseline - Metrics.lineAscent(px)
    val em: Float = role.tracking * ppu / px
}

class CoverLayout private constructor(val s: Scale) {
    val g = NpLayout(s, album = false)
    val left: Int = s.left
    val widthPx: Int = s.widthPx
    val heightPx: Int = s.heightPx
    val art: NpRect = NpRect(g.artX, g.artY, g.artX + g.artSide, g.artY + g.artSide)
    val clip: NpRect = g.textClip
    val artist = CoverText(Roles.npViewArtist, g.artistY, rolePx(Roles.npViewArtist, s, g.p), g.p)
    val title = CoverText(Roles.npViewTitle, g.titleY, rolePx(Roles.npViewTitle, s, g.p), g.p)
    val ringD: Int = g.ringD
    val ringStroke: Int = g.ringStroke
    val ringCy: Int = g.ringCy
    val glyph: Int = ringD / HALF

    fun ringCx(i: Int): Int = g.ringCx(i)

    fun ring(i: Int): NpRect {
        val x0 = ringCx(i) - (ringD shr 1)
        val y0 = ringCy - (ringD shr 1)
        return NpRect(x0, y0, x0 + ringD, y0 + ringD)
    }

    fun glyphIn(i: Int): NpRect {
        val r = ring(i)
        val x0 = ringCx(i) - (glyph shr 1) - r.x0
        val y0 = ringCy - (glyph shr 1) - r.y0
        return NpRect(x0, y0, x0 + glyph, y0 + glyph)
    }

    val rings: Int = NP_RINGS

    companion object {
        private val none = Insets(0, 0, 0, 0)

        fun window(widthPx: Int, heightPx: Int): Window =
            Window(widthPx, heightPx, Build.VERSION_CODES.S, none, none, none, none, none)

        fun of(widthPx: Int, heightPx: Int): CoverLayout =
            CoverLayout(scale(window(widthPx, heightPx), Nav.None, Surface.NowPlaying))
    }
}
