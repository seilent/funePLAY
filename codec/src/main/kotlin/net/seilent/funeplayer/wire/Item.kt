package net.seilent.funeplayer.wire

import net.seilent.funekit.api.Down
import net.seilent.funekit.api.PlayPrefs
import net.seilent.funekit.api.ScanProgress
import net.seilent.funekit.api.ScrobbleView
import net.seilent.funekit.api.engine.EqView
import net.seilent.funekit.api.engine.Outputs
import net.seilent.funekit.api.engine.Root
import net.seilent.funekit.api.engine.Sound

sealed interface Item {
    data class Generation(val value: Long, val ready: Boolean) : Item
    data class Roots(val roots: List<Root>) : Item
    data class ScanState(val progress: ScanProgress) : Item
    data class QuickplayRevision(val revision: Long) : Item
    data class FavoritesRevision(val revision: Long) : Item
    data class PlaylistsRevision(val revision: Long) : Item
    data class SoundState(val sound: Sound) : Item
    data class EqState(
        val view: EqView,
        val correction: EqView,
        val bluetooth: EqView = EqView(),
        val bluetoothCorrection: EqView = EqView(),
    ) : Item
    data class ScrobbleState(val view: ScrobbleView) : Item
    data class LyricsState(val fetch: Boolean, val revision: Long, val sources: List<Pair<String, Boolean>> = emptyList(), val search: Boolean = false) : Item
    data class DacState(val held: Boolean, val dop: Boolean?, val why: String? = null) : Item
    data class OutputsState(val outputs: Outputs) : Item
    data class PhotoState(val on: Boolean, val revision: Long) : Item
    data class PlayState(val prefs: PlayPrefs) : Item
    data class ArtState(val view: ArtView) : Item
    data class BrowseState(val session: Long, val revision: Long) : Item
    data class Books(val on: Boolean) : Item
    data class ArtistsState(val byAlbum: Boolean) : Item
    data class DownState(val down: Down) : Item
}
