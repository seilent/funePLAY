package net.seilent.funeplayer.engine

import net.seilent.funekit.artist.Lrclib
import net.seilent.funekit.artist.LyricChain
import net.seilent.funekit.artist.LyricSources
import net.seilent.funekit.artist.LyricsFileException
import net.seilent.funekit.core.Lrc
import net.seilent.funeplayer.wire.HandPick
import net.seilent.funeplayer.wire.Reply

class PlayerLyrics(
    private val store: (Long, String) -> Boolean,
    private val del: (Long) -> Boolean,
    private val hand: (Long, String) -> Int,
    private val run: (() -> Unit) -> Boolean,
    private val chain: (Ask) -> Found,
    private val poke: () -> Unit,
    fetch: Boolean,
    private val log: (String) -> Unit = {},
    private val replaced: (Ask) -> Unit = {},
) {
    data class Ask(val track: Long, val durationMs: Long, val title: String, val artist: String, val album: String?) {
        val query: Lrclib.Query get() = Lrclib.Query(title, artist, album, durationMs.takeIf { it > 0 })
    }

    sealed interface Found {
        data class Copy(val text: String, val source: String, val answered: Boolean = true) : Found
        data object Miss : Found
        data object Unavailable : Found
    }

    enum class Kind { Pending, Copy, Miss, Unavailable }

    data class Entry(val kind: Kind, val askedMs: Long = 0, val reasks: Int = 0, val source: String? = null)

    private val lock = Any()
    private val entries = lru<Long, Entry>(COPIES)
    private var seen: Long? = null
    private var seenAt = 0L
    private val queued = ArrayDeque<Ask>()
    private val replacing = ArrayDeque<Ask>()
    private var running: Long? = null
    private var posted = false
    private var gen = 0

    @Volatile
    var fetch = fetch
        private set

    @Volatile
    var revision = 0L
        private set

    var settled: Long? = null
        get() = synchronized(lock) { field }
        private set

    fun entry(track: Long): Entry? = synchronized(lock) { entries[track] }

    fun see(track: Long?, now: Long): Long? = synchronized(lock) {
        if (track == null) {
            seen = null
            settled = null
            return null
        }
        if (track != seen) {
            seen = track
            seenAt = now
        }
        val wait = SETTLE_MS - (now - seenAt)
        if (wait > 0) return wait
        if (settled != track) {
            settled = track
            if (entries[track]?.kind == Kind.Unavailable) entries.remove(track)
        }
        return null
    }

    fun want(asks: List<Ask>, marked: List<Ask> = emptyList()) {
        synchronized(lock) {
            val plan = asks.mapTo(HashSet()) { it.track }
            val held = queued.associateBy { it.track }
            for (q in queued) if (q.track !in plan) entries.remove(q.track)
            queued.clear()
            for (a in asks) if (a.track in held) queued.addLast(a) else take(a)
            replacing.clear()
            if (fetch && settled != null) for (m in marked) if (m.track != running && open(m.track)) replacing.addLast(m)
            post()
        }
    }

    private fun open(track: Long): Boolean = entries[track].let { it == null || it.kind == Kind.Unavailable }

    private fun take(a: Ask) {
        if (!fetch || settled == null) return
        val e = entries[a.track]
        val again = e != null && e.kind == Kind.Miss && a.durationMs > 0 && a.durationMs != e.askedMs && e.reasks < REASKS
        if (e != null && !again) return
        entries[a.track] = Entry(Kind.Pending, a.durationMs, if (e == null) 0 else e.reasks + 1)
        queued.addLast(a)
    }

    private fun post() {
        if (posted || queued.isEmpty() && replacing.isEmpty()) return
        posted = true
        if (!run { work() }) {
            posted = false
            for (q in queued) entries[q.track] = Entry(Kind.Unavailable)
            queued.clear()
            replacing.clear()
        }
    }

    fun setFetch(on: Boolean) {
        synchronized(lock) {
            if (fetch == on) return
            fetch = on
            gen++
            queued.clear()
            replacing.clear()
            entries.values.removeAll { it.kind != Kind.Copy }
        }
        poke()
    }

    fun retry() {
        synchronized(lock) { entries.values.removeAll { it.kind == Kind.Unavailable } }
        poke()
    }

    fun sources(off: String?) {
        synchronized(lock) {
            gen++
            entries.values.removeAll { it.kind == Kind.Miss || it.kind == Kind.Unavailable || (it.kind == Kind.Copy && it.source == off) }
        }
        poke()
    }

    fun replace(a: Ask): Boolean {
        val g = synchronized(lock) {
            if (!fetch || !open(a.track)) return false
            gen
        }
        val got = try {
            chain(a)
        } catch (e: LyricsFileException) {
            log("lyrics ${a.track}: $e")
            Found.Unavailable
        }
        if (got is Found.Unavailable || synchronized(lock) { g != gen }) return false
        if (got is Found.Copy && !got.answered && !synced(got.text)) return false
        val copy = (got as? Found.Copy)?.takeIf { fits(it.text) }
        val done = if (copy == null) del(a.track) else store(a.track, copy.text) || del(a.track) && store(a.track, copy.text)
        if (!done) return false
        synchronized(lock) {
            entries[a.track] = if (copy == null) Entry(Kind.Miss, a.durationMs) else Entry(Kind.Copy, a.durationMs, 0, copy.source)
            revision++
        }
        log("lyrics ${a.track} -> replaced by ${copy?.source ?: "none"}")
        replaced(a)
        poke()
        return true
    }

    fun pick(track: Long, text: String): Reply.LyricPicked {
        if (!storable(text)) return Reply.LyricPicked(HandPick.Empty, null)
        return when (val code = hand(track, text)) {
            LRC_OK -> {
                synchronized(lock) { revision++ }
                poke()
                Reply.LyricPicked(HandPick.Done, null)
            }
            LRC_OWN -> Reply.LyricPicked(HandPick.Toast, OWN_STAYS)
            else -> {
                log("lyric pick $track: $code")
                Reply.LyricPicked(HandPick.Toast, UNSAVED)
            }
        }
    }

    private fun work() {
        val (a, g) = synchronized(lock) {
            posted = false
            queued.removeFirstOrNull()?.let { it to gen } ?: replacing.removeFirstOrNull()?.also { running = it.track }?.let { it to null } ?: return
        }
        if (g == null) {
            replace(a)
            synchronized(lock) {
                running = null
                post()
            }
            return
        }
        val got = try {
            chain(a)
        } catch (e: LyricsFileException) {
            log("lyrics ${a.track}: $e")
            Found.Unavailable
        }
        val current = synchronized(lock) { g == gen }
        val stored = current && got is Found.Copy && save(a.track, got.text)
        val kept = synchronized(lock) {
            val prev = entries[a.track]
            if (g != gen) {
                if (prev?.kind == Kind.Pending && queued.none { it.track == a.track }) entries.remove(a.track)
                return@synchronized false
            }
            entries[a.track] = when {
                stored -> Entry(Kind.Copy, a.durationMs, prev?.reasks ?: 0, (got as Found.Copy).source)
                got is Found.Unavailable -> Entry(Kind.Unavailable)
                else -> Entry(Kind.Miss, a.durationMs, prev?.reasks ?: 0)
            }
            if (stored) revision++
            true
        }
        log("lyrics ${a.track} -> ${if (kept) entry(a.track)?.kind?.name?.lowercase() else "dropped"}")
        synchronized(lock) { post() }
        poke()
    }

    private fun save(track: Long, text: String): Boolean = fits(text) && store(track, text)

    companion object {
        const val SETTLE_MS = 1500L
        const val COPIES = 16
        const val REASKS = 2
        const val UNSAVED = "lyrics not saved"
        const val OWN_STAYS = "own lyrics stay"
        private const val LRC_OK = 0
        private const val LRC_OWN = -1

        fun storable(text: String): Boolean = synced(text) && fits(text)

        private fun fits(text: String): Boolean {
            val body = text.encodeToByteArray()
            if (body.size > Lrc.CAP) return false
            val p = Lrc.parse(body)
            return !p.cut && p.have != Lrc.Have.None
        }

        private fun synced(text: String): Boolean = Lrc.parse(text.toByteArray(Charsets.UTF_8)).have == Lrc.Have.Synced

        fun ask(
            a: Ask,
            sources: LyricSources,
            lrclib: (Lrclib.Query) -> Lrclib.Found?,
            netease: ((Lrclib.Query) -> Lrclib.Found?)?,
            open: (String) -> Boolean,
            result: (String, Boolean) -> Unit,
            log: (String) -> Unit = {},
        ): Found {
            if (sources.ordered.isEmpty() || sources.ordered.all(open)) return Found.Unavailable
            val q = a.query
            val unknown = { id: String -> id == LyricSources.NETEASE && q.durationMs == null }
            val fit = { f: Lrclib.Found? -> f?.takeIf { it.text.toByteArray(Charsets.UTF_8).size <= Lrc.CAP } }
            val second = netease?.let { n -> { query: Lrclib.Query -> fit(n(query)) } }
            val c = LyricChain(sources, { fit(lrclib(it)) }, second) { open(it) || unknown(it) }.get(q)
            for ((id, o) in c.outcome) {
                when (o) {
                    LyricChain.Outcome.Answered -> result(id, false)
                    is LyricChain.Outcome.Failed -> {
                        log("lyrics $id ${a.track}: ${o.e}")
                        if (o.e !is FetchRefused) result(id, true)
                    }
                    else -> {}
                }
            }
            c.found?.let { f -> return Found.Copy(f.text, f.source, c.outcome.values.none { it is LyricChain.Outcome.Failed || it == LyricChain.Outcome.Skipped }) }
            val asked = c.outcome.all { (id, o) -> o == LyricChain.Outcome.Answered || (o == LyricChain.Outcome.Skipped && unknown(id)) }
            return if (asked) Found.Miss else Found.Unavailable
        }

        private fun <K, V> lru(cap: Int) = object : LinkedHashMap<K, V>(cap, 0.75f, true) {
            override fun removeEldestEntry(eldest: MutableMap.MutableEntry<K, V>) = size > cap
        }
    }
}
