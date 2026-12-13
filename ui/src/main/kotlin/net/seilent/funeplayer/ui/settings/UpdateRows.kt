package net.seilent.funeplayer.ui.settings

import net.seilent.funekit.kit.MenuForm

private const val CHECK = "check"
private const val NEWER = "newer"
private const val UP_TO_DATE = "up to date"
private const val CANCEL_DOWNLOAD = "cancel download"
private const val UPDATE_ASK = "update app?"
private const val CANCEL = "cancel"
private const val NAME = "funePLAY"
private const val VERSION = "version"

fun updateItem(v: UpdateView): Pair<String, String> = UPDATE_APP to when {
    v.downloading -> v.download
    v.newer == true -> v.version.orEmpty()
    else -> ""
}

private fun releaseTitle(v: UpdateView): String? = v.version?.let { "$it, ${sizeText(v.size)}" }

private fun updateValue(v: UpdateView): String = when {
    v.downloading -> v.download
    v.verifying -> CHECKING_FILE
    v.installing -> INSTALLING
    v.newer == true -> NEWER
    v.newer == false -> UP_TO_DATE
    else -> ""
}

fun updateSheet(v: UpdateView, onRelease: Boolean = false): ActSheet {
    val line = listOf(v.info).filter { it.isNotEmpty() }
    val check = if (v.holds || v.status == CHECKING) SettingsAct.Line else SettingsAct.UpdateCheck
    val release = releaseTitle(v)
    val tap = if (v.downloading || (v.newer == true && !v.holds)) SettingsAct.UpdateAsk else SettingsAct.Line
    val items = line + CHECK + listOfNotNull(release)
    return ActSheet(
        MenuForm.Sheet,
        UPDATE,
        items,
        line.map { null } + check + listOfNotNull(release?.let { tap }),
        line.map { "" } + v.status + listOfNotNull(release?.let { updateValue(v) }),
        line.map { false } + false + listOfNotNull(release?.let { true }),
        lead = line.size,
        focus = if (onRelease && release != null) line.size + 1 else -1,
        splits = items.map { true },
    )
}

fun updateAsk(v: UpdateView): ActSheet {
    val leads = listOf(NAME, "$VERSION ${v.version.orEmpty()}, ${sizeText(v.size)}")
    val items = leads + UPDATE_APP + CANCEL
    return ActSheet(
        MenuForm.Dlg,
        UPDATE_ASK,
        items,
        leads.map { null } + SettingsAct.UpdateInstall + null,
        mixed = leads.map { true } + false + false,
        lead = leads.size,
        confirm = true,
    )
}

fun downloadSheet(v: UpdateView): ActSheet =
    ActSheet(MenuForm.Sheet, releaseTitle(v).orEmpty(), listOf(CANCEL_DOWNLOAD), listOf(SettingsAct.UpdateCancel), mixedTitle = true)
