package net.seilent.funeplayer.ui.eq

import androidx.compose.runtime.State
import androidx.compose.runtime.derivedStateOf
import androidx.compose.runtime.mutableStateListOf
import net.seilent.funekit.api.Disconnected
import net.seilent.funekit.api.Eq
import net.seilent.funekit.api.EqResult
import net.seilent.funekit.api.engine.EQ_CUSTOM
import net.seilent.funekit.api.engine.EQ_DEFAULT
import net.seilent.funekit.api.engine.EQ_OFF
import net.seilent.funekit.api.engine.EqAnswer
import net.seilent.funekit.api.engine.EqCurve
import net.seilent.funekit.api.engine.EqFilter
import net.seilent.funekit.api.engine.EqFilterType
import net.seilent.funekit.api.engine.EqPart
import net.seilent.funekit.api.engine.EqView
import net.seilent.funekit.core.AutoEq
import net.seilent.funekit.gen.Tok
import net.seilent.funekit.screens.eq.EqBand
import net.seilent.funekit.screens.eq.EqBandType
import net.seilent.funekit.screens.eq.EqChoice
import net.seilent.funekit.screens.eq.EqEntry
import net.seilent.funekit.screens.eq.EqField
import net.seilent.funekit.screens.eq.EqKind
import net.seilent.funekit.screens.eq.EqOutcome
import net.seilent.funekit.screens.eq.EqPivot
import net.seilent.funekit.screens.eq.EqRow
import net.seilent.funekit.screens.eq.EqRows
import net.seilent.funekit.screens.eq.EqSaved
import net.seilent.funekit.screens.eq.EqSnap
import net.seilent.funekit.screens.eq.ask
import net.seilent.funekit.screens.eq.eqGridOf
import net.seilent.funekit.screens.eq.eqLevelRows
import net.seilent.funekit.screens.host.TypedAsk

const val EQ_HEADER = "eq"
const val CORRECTION_HEADER = "correction eq"
const val HEADPHONES = "headphones"
const val BLUETOOTH = "bluetooth"
private const val ON = "on"
private const val OFF = "off"
private const val MISSING = " (missing)"
private const val DEFAULT = "default"
private const val CUSTOM_SAVED = "custom saved"
private const val NOT_SAVED = "preset not saved"
private const val NOT_RESET = "custom not reset"
private const val IMPORTED = "imported"
private const val IMPORTING = "importing"
private const val IMPORT_FAILED = "import failed"
private const val TOO_MANY = "too many presets"
private const val NAME_TAKEN = "name taken"
private const val NAME_NOT_ALLOWED = "name not allowed"

private val bandsMax: Int = Tok.eq_bands.toInt()

class EqOutput(val name: String, val eq: () -> Eq?, val view: State<EqView>)

private class Laid(val lay: (EqView) -> EqView)

private class Mark(val id: Long, val view: EqView) : EqSnap

private fun keyText(key: String, missing: Boolean): String = if (missing) key + MISSING else key

private fun defaultChoice(v: EqView): EqChoice? = v.defaultKey?.let { d ->
    EqChoice(EQ_DEFAULT, "$DEFAULT (${keyText(d, d != EQ_OFF && d != EQ_CUSTOM && d !in v.presets)})")
}

fun eqProfileText(v: EqView): String =
    defaultChoice(v)?.takeIf { v.key == EQ_DEFAULT }?.label ?: keyText(v.key, v.missing)

private fun keyOf(v: EqView): String = if (v.key == EQ_DEFAULT) v.defaultKey ?: v.key else v.key

private fun EqFilter.band(): EqBand = EqBand(EqBandType.valueOf(type.name), milliHz, eqGridOf(milliHz), gain10, q100)

private fun EqBand.filter(): EqFilter = EqFilter(EqFilterType.valueOf(type.name), milliHz, gain10, q100)

private fun EqFilter.with(part: EqPart, value: Int): EqFilter = when (part) {
    EqPart.Type -> copy(type = EqFilterType.entries[value])
    EqPart.Freq -> copy(milliHz = value)
    EqPart.Gain -> copy(gain10 = value)
    EqPart.Q -> copy(q100 = value)
}

private fun outcome(r: EqResult): EqOutcome = when (r.answer) {
    EqAnswer.Done -> EqOutcome.Done
    EqAnswer.Refused, EqAnswer.Fitting -> EqOutcome.Refused
    EqAnswer.NoSpace -> EqOutcome.NoSpace
    EqAnswer.Failed -> EqOutcome.Failed
    EqAnswer.Taken -> EqOutcome.NameTaken
}

class EngineEq(
    private val correction: Boolean,
    private val outputs: List<EqOutput>,
    private val run: (suspend () -> Unit) -> Unit,
    private val pickFile: (String) -> Unit,
    private val saveFile: (String, String) -> Unit,
    private val toast: (String, String) -> Unit,
    private val log: (String) -> Unit,
    private val typed: (TypedAsk) -> Boolean,
) : EqRows {
    private val laid = outputs.associate { it.name to mutableStateListOf<Laid>() }

    private fun outOf(slot: String): EqOutput = outputs.first { it.name == slot }

    private fun shown(slot: String): EqView = laid.getValue(slot).fold(outOf(slot).view.value) { v, l -> l.lay(v) }

    override val pivots: State<List<EqPivot>> = derivedStateOf {
        outputs.filter { it.eq() != null }.map { pivotOf(it.name, shown(it.name)) }
    }

    private fun pivotOf(slot: String, v: EqView): EqPivot {
        val c = v.shown
        val key = keyOf(v)
        val rows = ArrayList<EqRow>()
        rows += EqRow(EqKind.On, if (v.on) ON else OFF)
        rows += EqRow(EqKind.Profile, eqProfileText(v))
        if (key == EQ_CUSTOM) {
            rows += EqRow(EqKind.SavePreset)
            v.origin?.let { rows += EqRow(EqKind.UpdatePreset, it) }
            rows += EqRow(EqKind.ResetCustom)
        } else if (key in v.presets) {
            rows += EqRow(EqKind.DeletePreset)
            rows += EqRow(EqKind.RenamePreset)
            rows += EqRow(EqKind.ExportPreset)
        }
        rows += EqRow(EqKind.Import, if (v.importing == null) "" else IMPORTING)
        if (c != null) {
            rows += EqRow(EqKind.Preamp)
            rows += c.filters.indices.map { EqRow(EqKind.Band, band = it) }
            if (c.filters.size < bandsMax) rows += EqRow(EqKind.AddBand)
            if (c.filters.size > 1) rows += EqRow(EqKind.RemoveBand)
        }
        return EqPivot(
            slot,
            slot,
            eqLevelRows(rows, v.levels, v.on, c != null),
            preamp10 = c?.preamp10 ?: 0,
            bands = c?.filters.orEmpty().map { it.band() },
            headset = v.headset,
            target = v.target,
            levels = v.levels,
            correction = correction,
            defaultKey = v.defaultKey,
        )
    }

    override fun choices(slot: String, kind: EqKind): List<EqChoice> {
        if (kind != EqKind.Profile) return emptyList()
        val v = shown(slot)
        return listOfNotNull(defaultChoice(v)) + (listOf(EQ_OFF) + v.presets + EQ_CUSTOM).map { EqChoice(it, it) }
    }

    override fun current(slot: String, kind: EqKind): String? {
        val v = shown(slot)
        return when (kind) {
            EqKind.On -> if (v.on) ON else OFF
            EqKind.Profile -> v.key
            else -> null
        }
    }

    override fun entry(e: EqEntry): Boolean = typed(e.ask())

    private suspend fun send(slot: String, lay: ((EqView) -> EqView)?, call: suspend (Eq) -> EqResult): EqResult {
        val e = outOf(slot).eq() ?: return EqResult(EqAnswer.Refused)
        val list = laid.getValue(slot)
        val l = lay?.let(::Laid)
        if (l != null) list += l
        return try {
            call(e)
        } catch (x: Disconnected) {
            log("eq: ${x.message}")
            EqResult(EqAnswer.Failed)
        } finally {
            if (l != null) list -= l
        }
    }

    private suspend fun edit(slot: String, lay: (EqCurve) -> EqCurve, call: suspend (Eq) -> EqResult): EqOutcome =
        kept(send(slot, { v -> v.copy(shown = v.shown?.let(lay)) }, call))

    private fun kept(r: EqResult): EqOutcome {
        val n = r.name
        if (n != null && r.answer == EqAnswer.Done) toast(CUSTOM_SAVED, n)
        if (n != null && r.answer == EqAnswer.Failed) toast(NOT_SAVED, n)
        return outcome(r)
    }

    override suspend fun on(slot: String, on: Boolean): EqOutcome =
        outcome(send(slot, { it.copy(on = on) }) { it.on(on) })

    override suspend fun pick(slot: String, kind: EqKind, key: String): EqOutcome =
        kept(send(slot, { it.copy(key = key) }) { it.pick(key) })

    override suspend fun save(slot: String): EqSaved =
        send(slot, null) { it.save() }.let { r -> EqSaved(outcome(r), r.name.orEmpty()) }

    override suspend fun resetCustom(slot: String): EqOutcome {
        val r = send(slot, null) { it.resetCustom() }
        if (r.answer == EqAnswer.Refused) toast(NOT_RESET, "")
        return outcome(r)
    }

    override suspend fun delete(slot: String, key: String): EqOutcome = outcome(send(slot, null) { it.delete(key) })

    override fun renameRefusal(slot: String, key: String, name: String): String? = when {
        name == key -> null
        !AutoEq.validName(name) || AutoEq.foldKey(name) == EQ_DEFAULT -> NAME_NOT_ALLOWED
        shown(slot).presets.any { it != key && AutoEq.foldKey(it) == AutoEq.foldKey(name) } -> NAME_TAKEN
        else -> null
    }

    override suspend fun rename(slot: String, key: String, name: String): EqOutcome =
        outcome(send(slot, null) { it.rename(key, name) })

    override fun import(slot: String) = pickFile(slot)

    override fun export(slot: String) {
        val key = keyOf(shown(slot))
        run {
            val r = send(slot, null) { it.export(key) }
            val name = r.name
            val text = r.text
            if (r.answer == EqAnswer.Done && name != null && text != null) saveFile(name, text)
        }
    }

    override suspend fun update(slot: String, name: String): EqOutcome = outcome(send(slot, null) { it.update(name) })

    override suspend fun preamp(slot: String, preamp10: Int): EqOutcome =
        edit(slot, { it.copy(preamp10 = preamp10) }) { it.preamp(preamp10) }

    override suspend fun band(slot: String, band: Int, field: EqField, value: Int): EqOutcome {
        val part = EqPart.valueOf(field.name)
        val v = if (field == EqField.Type) EqFilterType.valueOf(EqBandType.entries[value].name).ordinal else value
        val lay: (EqCurve) -> EqCurve = { c ->
            c.copy(filters = c.filters.mapIndexed { i, f -> if (i == band) f.with(part, v) else f })
        }
        return edit(slot, lay) { it.filter(band, part, v) }
    }

    override suspend fun add(slot: String, band: EqBand): EqOutcome {
        val f = band.filter()
        return edit(slot, { it.copy(filters = it.filters + f) }) { it.add(f) }
    }

    override suspend fun remove(slot: String): EqOutcome =
        edit(slot, { it.copy(filters = it.filters.dropLast(1)) }) { it.remove() }

    override fun snapshot(slot: String): EqSnap =
        Mark(checkNotNull(outOf(slot).eq()) { "an eq snapshot comes from a listed pivot" }.snapshot(), shown(slot))

    override suspend fun restore(slot: String, snap: EqSnap): EqOutcome {
        val m = snap as Mark
        val v = m.view
        val lay: (EqView) -> EqView = { it.copy(on = v.on, key = v.key, shown = v.shown, origin = v.origin) }
        return outcome(send(slot, lay) { it.restore(m.id) })
    }

    fun imported(slot: String, name: String, text: String?) {
        if (outputs.firstOrNull { it.name == slot }?.eq() == null || text == null) {
            toast(IMPORT_FAILED, name)
            return
        }
        run {
            val r = send(slot, null) { it.import(name, text) }
            when (r.answer) {
                EqAnswer.Done -> toast(IMPORTED, r.name ?: name)
                EqAnswer.Refused, EqAnswer.Taken -> {
                    toast(IMPORT_FAILED, r.name ?: name)
                    r.log.forEach(log)
                }
                EqAnswer.NoSpace -> toast(TOO_MANY, "")
                EqAnswer.Failed -> toast(NOT_SAVED, r.name ?: name)
                EqAnswer.Fitting -> Unit
            }
        }
    }
}
