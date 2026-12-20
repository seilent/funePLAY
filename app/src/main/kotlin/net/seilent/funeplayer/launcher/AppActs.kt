package net.seilent.funeplayer.launcher

import android.graphics.Rect
import android.net.Uri
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.future.await
import kotlinx.coroutines.withContext
import net.seilent.funekit.Roles
import net.seilent.funekit.kit.cased
import net.seilent.funekit.kit.MenuForm
import net.seilent.funekit.kit.motion.Overlay
import net.seilent.funekit.screens.host.NAME_MAX
import net.seilent.funekit.screens.host.TypedAsk
import net.seilent.funekit.screens.music.overlay.INFO
import net.seilent.funekit.screens.music.overlay.MOVE_DOWN
import net.seilent.funekit.screens.music.overlay.MOVE_UP
import net.seilent.funekit.screens.music.overlay.NAME_NOT_ALLOWED
import net.seilent.funekit.screens.music.overlay.PIN
import net.seilent.funekit.screens.music.overlay.PIN_TOAST
import net.seilent.funekit.screens.music.overlay.UNPIN_QP
import net.seilent.funekit.screens.music.overlay.UNPIN_TOAST
import net.seilent.funekit.screens.settings.SettingSheet
import net.seilent.funeplayer.settings.GalleryRead
import net.seilent.funeplayer.ui.settings.SettingsAct
import net.seilent.funeplayer.ui.settings.SettingsHome
import net.seilent.funeplayer.ui.settings.removeEntrySheet
import java.util.concurrent.CompletableFuture

private const val PIN_TOP_WORD = "pin to top"
private const val UNPIN_TOP = "unpin from top"
private const val RENAME = "rename app"
private const val UNDO_RENAME = "undo rename"
private const val PICK_ICON = "pick icon"
private const val UNDO_ICON = "undo icon"
private const val HIDE = "hide app"
private const val ADD_HOME = "add to home"
private const val REMOVE_HOME = "remove from home"
private const val EDIT_TEXT = "edit text"
private const val NOT_IMAGE = "not an image"

private fun typedName(t: String): String = t.lines().joinToString(" ").trim()

private fun spaced(t: String): String = t.replace('\t', ' ').lines().joinToString(" ").trim()

class AppActs(
    private val apps: Apps,
    private val open: (SettingSheet, (Int) -> Boolean) -> Overlay?,
    private val typed: (TypedAsk) -> Boolean,
    private val homeRefusal: (String, String?) -> String?,
    private val pickIcon: (AppEntry) -> Boolean,
    private val readIcon: suspend (Uri) -> GalleryRead.Icon?,
    private val toast: (String, String) -> Unit,
    private val run: (suspend () -> Unit) -> Unit,
    private val quickplay: () -> Boolean,
    private val line: (String) -> Unit,
    private val log: (String) -> Unit = {},
) {
    private sealed interface Act {
        data class PinTop(val on: Boolean) : Act

        data class MoveTop(val by: Int) : Act

        data class PinQuickplay(val on: Boolean) : Act

        data object AddHome : Act

        data object RemoveHome : Act

        data object Rename : Act

        data object UndoRename : Act

        data object PickIcon : Act

        data object UndoIcon : Act

        data object Hide : Act

        data object Info : Act

        data class Shortcut(val id: String) : Act
    }

    private var pending: Pair<String, CompletableFuture<List<AppShortcut>>>? = null

    fun armed(app: AppEntry): Pair<String, CompletableFuture<List<AppShortcut>>> =
        (app.key to apps.shortcutsLater(app)).also { pending = it }

    fun held(app: AppEntry, bounds: Rect?, fromTop: Boolean, renamed: (String) -> Unit): Boolean {
        val top = apps.top()
        val at = top.indexOf(app.key)
        val acts = listOfNotNull<Pair<String, Act>>(
            if (at < 0) PIN_TOP_WORD to Act.PinTop(true) else UNPIN_TOP to Act.PinTop(false),
            (MOVE_UP to Act.MoveTop(-1)).takeIf { fromTop && at > 0 },
            (MOVE_DOWN to Act.MoveTop(1)).takeIf { fromTop && at >= 0 && at < top.size - 1 },
            (if (apps.quickplayed(app)) UNPIN_QP to Act.PinQuickplay(false) else PIN to Act.PinQuickplay(true)).takeIf { quickplay() },
            if (apps.hasHome(app)) REMOVE_HOME to Act.RemoveHome else ADD_HOME to Act.AddHome,
            RENAME to Act.Rename,
            (UNDO_RENAME to Act.UndoRename).takeIf { app.name != app.label },
            PICK_ICON to Act.PickIcon,
            (UNDO_ICON to Act.UndoIcon).takeIf { app.icon != 0L },
            HIDE to Act.Hide,
            INFO to Act.Info,
        )
        val cuts: List<AppShortcut>? = pending?.takeIf { it.first == app.key }?.second?.getNow(null)
        pending = null
        val rows = acts + shortcutRows(cuts)
        return open(sheetOf(app, rows), pick(app, bounds, rows, renamed)) != null
    }

    fun keyHeld(app: AppEntry, bounds: () -> Rect?, fromTop: Boolean, still: () -> Boolean, renamed: (String) -> Unit) {
        val p = armed(app)
        run {
            p.second.handle { _, _ -> }.await()
            if (pending === p && still()) held(app, bounds(), fromTop, renamed)
        }
    }

    private fun shortcutRows(cuts: List<AppShortcut>?): List<Pair<String, Act>> = cuts.orEmpty().map { it.label to Act.Shortcut(it.id) }

    private fun sheetOf(app: AppEntry, rows: List<Pair<String, Act>>): SettingSheet {
        val mixed = rows.map { it.second is Act.Shortcut }.takeIf { true in it }.orEmpty()
        return SettingSheet(MenuForm.Sheet, app.name, rows.map { it.first }, mixed = mixed, mixedTitle = true)
    }

    private fun pick(app: AppEntry, bounds: Rect?, rows: List<Pair<String, Act>>, renamed: (String) -> Unit): (Int) -> Boolean = { i ->
        rows.getOrNull(i)?.let { act(app, bounds, it.second, renamed) } ?: true
    }

    fun iconPicked(key: String, uri: Uri) = run {
        when (val r = readIcon(uri)) {
            is GalleryRead.Icon.Ok -> if (!withContext(Dispatchers.IO) { apps.setIcon(key, r.bmp) }) log("app icon: $key not kept")
            GalleryRead.Icon.NotImage -> toast(NOT_IMAGE, apps.find(key)?.name.orEmpty())
            null -> Unit
        }
    }

    private fun act(app: AppEntry, bounds: Rect?, a: Act, renamed: (String) -> Unit): Boolean = when (a) {
        is Act.PinTop -> {
            apps.pinTop(app, a.on)
            true
        }
        is Act.MoveTop -> {
            apps.moveTop(app, a.by)
            true
        }
        is Act.PinQuickplay -> {
            apps.pinQuickplay(app, a.on)
            line(if (a.on) PIN_TOAST else UNPIN_TOAST)
            true
        }
        Act.Rename -> {
            lateinit var ask: TypedAsk
            ask = TypedAsk(RENAME, app.name, true, "", "", 0, 1, NAME_MAX, { t -> NAME_NOT_ALLOWED.takeIf { typedName(t).isEmpty() } }, { t -> if (t != ask.shown) rename(app, typedName(t), renamed) })
            !typed(ask)
        }
        Act.UndoRename -> {
            rename(app, app.label, renamed)
            true
        }
        Act.PickIcon -> {
            if (!pickIcon(app)) log("pick icon: no picker")
            true
        }
        Act.UndoIcon -> {
            run { withContext(Dispatchers.IO) { apps.clearIcon(app) } }
            true
        }
        Act.AddHome -> !typed(TypedAsk(ADD_HOME, cased(app.name, Roles.homeItem), true, "", "", 0, 1, NAME_MAX, { t -> homeRefusal(spaced(t), null) }, { t -> apps.addHome(app, spaced(t)) }))
        Act.RemoveHome -> !askRemove(app.key)
        Act.Hide -> {
            apps.hide(app)
            true
        }
        Act.Info -> {
            if (!apps.info(app, bounds)) log("app info: ${app.pkg} not opened")
            true
        }
        is Act.Shortcut -> {
            if (!apps.startShortcut(app, a.id, bounds)) log("app shortcut: ${app.pkg} not opened")
            true
        }
    }

    fun editEntry(key: String): Boolean {
        val text = apps.homes().firstOrNull { it.first == key }?.second ?: return false
        return typed(TypedAsk(EDIT_TEXT, text, true, "", "", 0, 1, NAME_MAX, { t -> homeRefusal(spaced(t), key) }, { t -> apps.homeText(key, spaced(t)) }))
    }

    fun moveEntry(key: String, by: Int) = apps.moveHome(key, by)

    fun removeEntry(key: String) = apps.removeHome(key)

    private fun askRemove(key: String): Boolean {
        val e = apps.homes().firstOrNull { it.first == key } ?: return false
        val sh = removeEntrySheet(SettingsHome(e.first, e.second))
        return open(sh) { i ->
            if (sh.acts.getOrNull(i) is SettingsAct.RemoveEntry) apps.removeHome(key)
            true
        } != null
    }

    private fun rename(app: AppEntry, name: String, renamed: (String) -> Unit) {
        if (name == app.name) return
        apps.rename(app, name)
        renamed(name)
    }
}
