package net.seilent.funeplayer.engine

import net.seilent.funekit.core.PlayEntry
import net.seilent.funekit.api.Anchor
import net.seilent.funekit.api.ArtRef
import net.seilent.funekit.api.Down
import net.seilent.funekit.api.EngineEvent
import net.seilent.funekit.api.Kind
import net.seilent.funekit.api.Listing
import net.seilent.funekit.api.Page
import net.seilent.funekit.api.PlayFails
import net.seilent.funekit.api.PlayPrefs
import net.seilent.funekit.api.PlayThrough
import net.seilent.funekit.api.PlayerState
import net.seilent.funekit.api.Renamed
import net.seilent.funekit.api.Repeat
import net.seilent.funekit.api.ResumeMode
import net.seilent.funekit.api.Row
import net.seilent.funekit.api.ScanProgress
import net.seilent.funekit.api.ScrobbleService
import net.seilent.funekit.api.ScrobbleView
import net.seilent.funekit.api.TrackIds
import net.seilent.funekit.api.TrackInfo
import net.seilent.funekit.api.TrackSet
import net.seilent.funekit.api.engine.Crossfeed
import net.seilent.funekit.api.engine.EqAnswer
import net.seilent.funekit.api.engine.EqCurve
import net.seilent.funekit.api.engine.EqFilter
import net.seilent.funekit.api.engine.EqFilterType
import net.seilent.funekit.api.engine.EqLevels
import net.seilent.funekit.api.engine.EqPart
import net.seilent.funekit.api.engine.EqView
import net.seilent.funekit.api.engine.Format
import net.seilent.funekit.api.engine.Output
import net.seilent.funekit.api.engine.Outputs
import net.seilent.funekit.api.engine.Priority
import net.seilent.funekit.api.engine.ReplayGain
import net.seilent.funekit.api.engine.Root
import net.seilent.funekit.api.engine.Sound
import net.seilent.funekit.api.engine.Tube
import net.seilent.funeplayer.wire.Answer
import net.seilent.funeplayer.wire.ArtSource
import net.seilent.funeplayer.wire.ArtView
import net.seilent.funeplayer.wire.Call
import net.seilent.funeplayer.wire.DelAnswer
import net.seilent.funeplayer.wire.DeleteOffer
import net.seilent.funeplayer.wire.Fault
import net.seilent.funeplayer.wire.HandHit
import net.seilent.funeplayer.wire.HandPick
import net.seilent.funeplayer.wire.Item
import net.seilent.funeplayer.wire.PickOffer
import net.seilent.funeplayer.wire.PickWindow
import net.seilent.funeplayer.wire.Query
import net.seilent.funeplayer.wire.Reply

object CoreCodec {
    class Out {
        private var b = ByteArray(SIZE)
        private var n = 0

        fun int(v: Int) {
            for (i in 0 until INT) put(v ushr (BYTE * i))
        }

        fun long(v: Long) {
            for (i in 0 until LONG) put((v ushr (BYTE * i)).toInt())
        }

        fun float(v: Float) = int(v.toRawBits())

        fun flag(v: Boolean) = int(if (v) 1 else 0)

        fun text(s: String) {
            val u = s.encodeToByteArray()
            int(u.size)
            put(u)
        }

        fun nullableText(s: String?) = if (s == null) int(NULL) else text(s)

        fun raw(bytes: ByteArray) = put(bytes)

        fun <T : Any> nullable(v: T?, write: Out.(T) -> Unit) {
            flag(v != null)
            if (v != null) write(v)
        }

        fun bytes(): ByteArray = b.copyOf(n)

        private fun put(v: Int) {
            room(1)
            b[n++] = v.toByte()
        }

        private fun put(bytes: ByteArray) {
            room(bytes.size)
            bytes.copyInto(b, n)
            n += bytes.size
        }

        private fun room(more: Int) {
            if (b.size - n < more) b = b.copyOf(maxOf(b.size * 2, n + more))
        }
    }

    class In(private val b: ByteArray) {
        private var at = 0

        fun int(): Int {
            require(b.size - at >= INT) { "short native bytes" }
            var v = 0
            for (i in 0 until INT) v = v or ((b[at + i].toInt() and MASK) shl (BYTE * i))
            at += INT
            return v
        }

        fun long(): Long {
            require(b.size - at >= LONG) { "short native bytes" }
            var v = 0L
            for (i in 0 until LONG) v = v or ((b[at + i].toLong() and MASK.toLong()) shl (BYTE * i))
            at += LONG
            return v
        }

        fun float(): Float = Float.fromBits(int())

        fun flag(): Boolean = int() != 0

        fun text(): String = checkNotNull(nullableText()) { "null native text" }

        fun nullableText(): String? {
            val n = int()
            if (n == NULL) return null
            require(n >= 0 && b.size - at >= n) { "bad native text" }
            val s = b.decodeToString(at, at + n)
            at += n
            return s
        }

        fun raw(n: Int): ByteArray {
            require(n >= 0 && b.size - at >= n) { "bad native bytes" }
            val out = b.copyOfRange(at, at + n)
            at += n
            return out
        }

        fun <T : Any> nullable(read: In.() -> T): T? = if (flag()) read() else null

        fun done(): Boolean = at == b.size
    }

    private const val SIZE = 32
    private const val INT = 4
    private const val LONG = 8
    private const val BYTE = 8
    private const val MASK = 0xff
    private const val NULL = -1

    private const val STATED = 0
    private const val EVENTED = 1
    private const val CHANGED = 2
    private const val REPLIED = 3

    fun Out.listing(l: Listing) {
        when (l) {
            Listing.Artists -> int(0)
            Listing.Albums -> int(1)
            Listing.Songs -> int(2)
            Listing.Genres -> int(3)
            Listing.Playlists -> int(4)
            is Listing.ArtistAlbums -> tagged(5, l.artist)
            is Listing.ArtistTracks -> tagged(6, l.artist)
            is Listing.AlbumTracks -> tagged(7, l.album)
            is Listing.GenreAlbums -> tagged(8, l.genre)
            is Listing.GenreTracks -> tagged(9, l.genre)
            is Listing.PlaylistTracks -> tagged(10, l.playlist)
            is Listing.Folder -> tagged(11, l.folder)
            is Listing.FolderTracks -> tagged(12, l.folder)
            is Listing.Search -> {
                int(13)
                text(l.query)
                nullable(l.kind) { int(it.ordinal) }
            }
            Listing.Favorites -> int(14)
            Listing.Pins -> int(15)
            Listing.History -> int(16)
            Listing.NewAlbums -> int(17)
            Listing.Queue -> int(18)
            Listing.Books -> int(19)
        }
    }

    private fun Out.tagged(tag: Int, id: Long) {
        int(tag)
        long(id)
    }

    fun In.listing(): Listing = when (val tag = int()) {
        0 -> Listing.Artists
        1 -> Listing.Albums
        2 -> Listing.Songs
        3 -> Listing.Genres
        4 -> Listing.Playlists
        5 -> Listing.ArtistAlbums(long())
        6 -> Listing.ArtistTracks(long())
        7 -> Listing.AlbumTracks(long())
        8 -> Listing.GenreAlbums(long())
        9 -> Listing.GenreTracks(long())
        10 -> Listing.PlaylistTracks(long())
        11 -> Listing.Folder(long())
        12 -> Listing.FolderTracks(long())
        13 -> Listing.Search(text(), nullable { Kind.entries[int()] })
        14 -> Listing.Favorites
        15 -> Listing.Pins
        16 -> Listing.History
        17 -> Listing.NewAlbums
        18 -> Listing.Queue
        19 -> Listing.Books
        else -> throw IllegalArgumentException("listing $tag")
    }

    fun Out.artRef(r: ArtRef) {
        when (r) {
            is ArtRef.Embedded -> {
                int(0)
                long(r.track)
                long(r.offset)
                long(r.length)
            }
            is ArtRef.Cover -> {
                int(1)
                long(r.track)
                text(r.name)
            }
            is ArtRef.Track -> throw IllegalArgumentException("art $r")
        }
    }

    fun In.artRef(): ArtRef = when (val tag = int()) {
        0 -> ArtRef.Embedded(long(), long(), long())
        1 -> ArtRef.Cover(long(), text())
        else -> throw IllegalArgumentException("art $tag")
    }

    fun Out.row(r: Row) {
        long(r.id)
        int(r.kind.ordinal)
        text(r.title)
        text(r.sub)
        nullable(r.art) { artRef(it) }
        nullable(r.no) { int(it) }
        nullable(r.durationMs) { long(it) }
        nullable(r.year) { int(it) }
        nullableText(r.album)
        nullable(r.count) { int(it) }
        nullable(r.count2) { int(it) }
        flag(r.writable)
        flag(r.book)
    }

    fun In.row(): Row = Row(
        id = long(),
        kind = Kind.entries[int()],
        title = text(),
        sub = text(),
        art = nullable { artRef() },
        no = nullable { int() },
        durationMs = nullable { long() },
        year = nullable { int() },
        album = nullableText(),
        count = nullable { int() },
        count2 = nullable { int() },
        writable = flag(),
        book = flag(),
    )

    fun Out.page(p: Page) {
        long(p.generation)
        int(p.offset)
        int(p.total)
        int(p.rows.size)
        for (r in p.rows) row(r)
        long(p.revision)
    }

    fun In.page(): Page = Page(long(), int(), int(), List(int()) { row() }, long())

    fun Out.sound(s: Sound) {
        flag(s.gapless)
        int(s.crossfadeMs)
        int(s.replayGain.ordinal)
        float(s.preampDb)
        int(s.crossfeed.ordinal)
        int(s.width)
        int(s.tube.ordinal)
        int(s.output.ordinal)
        nullable(s.volume) { int(it) }
        nullable(s.volumePct) { int(it) }
        nullable(s.volumeStepPct) { int(it) }
        int(s.priority.ordinal)
        int(s.volumeStep)
        int(s.maxVolume)
        int(s.powerOnVolume)
        int(s.balance)
    }

    fun In.sound(): Sound = Sound(
        gapless = flag(),
        crossfadeMs = int(),
        replayGain = ReplayGain.entries[int()],
        preampDb = float(),
        crossfeed = Crossfeed.entries[int()],
        width = int(),
        tube = Tube.entries[int()],
        output = Output.entries[int()],
        volume = nullable { int() },
        volumePct = nullable { int() },
        volumeStepPct = nullable { int() },
        priority = Priority.entries[int()],
        volumeStep = int(),
        maxVolume = int(),
        powerOnVolume = int(),
        balance = int(),
    )

    private fun Out.eqFilter(f: EqFilter) {
        int(f.type.ordinal)
        int(f.milliHz)
        int(f.gain10)
        int(f.q100)
    }

    private fun In.eqFilter(): EqFilter = EqFilter(EqFilterType.entries[int()], int(), int(), int())

    private fun Out.eqView(v: EqView, presets: Boolean = true) {
        flag(v.on)
        text(v.key)
        if (presets) {
            int(v.presets.size)
            for (p in v.presets) text(p)
        }
        nullable(v.shown) { c ->
            int(c.preamp10)
            int(c.filters.size)
            for (f in c.filters) eqFilter(f)
        }
        flag(v.missing)
        int(v.levels.level)
        int(v.levels.rateHz)
        int(v.levels.dsd)
        flag(v.levels.dop)
        int(v.levels.dopTrim)
        nullable(v.levels.peak10) { int(it) }
        nullable(v.levels.preamp10) { int(it) }
        nullable(v.levels.alonePeak10) { int(it) }
        flag(v.levels.corrected)
        nullableText(v.origin)
        nullableText(v.importing)
        flag(v.playing)
        nullableText(v.headset)
        long(v.target)
        nullableText(v.defaultKey)
    }

    private fun In.eqView(presets: List<String>? = null): EqView = EqView(
        on = flag(),
        key = text(),
        presets = presets ?: List(int()) { text() },
        shown = nullable { EqCurve(int(), List(int()) { eqFilter() }) },
        missing = flag(),
        levels = EqLevels(int(), int(), int(), flag(), int(), nullable { int() }, nullable { int() }, nullable { int() }, flag()),
        origin = nullableText(),
        importing = nullableText(),
        playing = flag(),
        headset = nullableText(),
        target = long(),
        defaultKey = nullableText(),
    )

    fun Out.format(f: Format) {
        int(f.rate)
        int(f.bits)
        int(f.channels)
    }

    fun In.format(): Format = Format(int(), int(), int())

    fun Out.scan(s: ScanProgress) {
        flag(s.running)
        int(s.found)
        flag(s.failed)
        int(s.notRead)
        long(s.asked)
        long(s.done)
        flag(s.good)
    }

    fun In.scan(): ScanProgress = ScanProgress(flag(), int(), flag(), int(), long(), long(), flag())

    fun Out.state(s: PlayerState) {
        int(s.queueSize)
        long(s.queueRevision)
        int(s.index)
        nullable(s.track) { long(it) }
        nullable(s.origin) { listing(it) }
        flag(s.playing)
        long(s.anchor.frame)
        int(s.anchor.rate)
        long(s.anchor.elapsedNanos)
        flag(s.anchor.running)
        long(s.anchor.durationMs)
        int(s.anchor.speedPct)
        flag(s.shuffle)
        int(s.repeat.ordinal)
        int(s.route.ordinal)
        flag(s.resampled)
        nullable(s.input) { format(it) }
        nullable(s.output) { format(it) }
        long(s.xruns)
        int(s.fails.seq)
        int(s.fails.cardSeq)
        int(s.fails.run)
        int(s.fails.runN)
        text(s.fails.title)
        flag(s.fails.card)
        flag(s.noOutput)
        int(s.starts)
        flag(s.book)
        flag(s.stretch)
        nullable(s.bookRestMs) { long(it) }
    }

    fun In.state(): PlayerState = PlayerState(
        queueSize = int(),
        queueRevision = long(),
        index = int(),
        track = nullable { long() },
        origin = nullable { listing() },
        playing = flag(),
        anchor = Anchor(long(), int(), long(), flag(), long(), int()),
        shuffle = flag(),
        repeat = Repeat.entries[int()],
        route = Output.entries[int()],
        resampled = flag(),
        input = nullable { format() },
        output = nullable { format() },
        xruns = long(),
        fails = PlayFails(int(), int(), int(), int(), text(), flag()),
        noOutput = flag(),
        starts = int(),
        book = flag(),
        stretch = flag(),
        bookRestMs = nullable { long() },
    )

    fun Out.event(e: EngineEvent) {
        when (e) {
            is EngineEvent.Started -> tagged(0, e.track)
            is EngineEvent.Ended -> tagged(1, e.track)
            is EngineEvent.Failed -> {
                tagged(2, e.track)
                text(e.message)
            }
            EngineEvent.OutputLost -> int(3)
            EngineEvent.RouteTimeout -> int(4)
            is EngineEvent.FormatChanged -> {
                int(5)
                format(e.input)
                format(e.output)
            }
            is EngineEvent.RouteChanged -> {
                int(6)
                int(e.route.ordinal)
                flag(e.resampled)
            }
            is EngineEvent.Xruns -> tagged(7, e.count)
            EngineEvent.QueueChanged -> int(8)
            is EngineEvent.Scan -> {
                int(9)
                scan(e.progress)
            }
            is EngineEvent.NotRenamed -> {
                int(10)
                text(e.name)
            }
        }
    }

    fun In.event(): EngineEvent = when (val tag = int()) {
        0 -> EngineEvent.Started(long())
        1 -> EngineEvent.Ended(long())
        2 -> EngineEvent.Failed(long(), text())
        3 -> EngineEvent.OutputLost
        4 -> EngineEvent.RouteTimeout
        5 -> EngineEvent.FormatChanged(format(), format())
        6 -> EngineEvent.RouteChanged(Output.entries[int()], flag())
        7 -> EngineEvent.Xruns(long())
        8 -> EngineEvent.QueueChanged
        9 -> EngineEvent.Scan(scan())
        10 -> EngineEvent.NotRenamed(text())
        else -> throw IllegalArgumentException("event $tag")
    }

    fun Out.call(c: Call) {
        when (c) {
            is Call.Play -> {
                int(0)
                ids(c.ids)
                int(c.index)
                long(c.posMs)
            }
            is Call.PlayListing -> {
                int(1)
                listing(c.listing)
                long(c.generation)
                int(c.index)
                long(c.posMs)
                flag(c.shuffle)
            }
            Call.Toggle -> int(2)
            Call.Pause -> int(3)
            Call.Resume -> int(4)
            Call.Next -> int(5)
            Call.Prev -> int(6)
            is Call.Seek -> tagged(7, c.ms)
            Call.Stop -> int(8)
            is Call.Enqueue -> {
                int(9)
                ids(c.ids)
            }
            is Call.EnqueueListing -> {
                int(10)
                listing(c.listing)
                long(c.generation)
            }
            is Call.PlayNext -> {
                int(11)
                ids(c.ids)
            }
            is Call.PlayNextListing -> {
                int(12)
                listing(c.listing)
                long(c.generation)
            }
            is Call.Move -> {
                int(13)
                int(c.from)
                int(c.to)
                long(c.revision)
            }
            is Call.Remove -> {
                int(14)
                int(c.index)
                long(c.revision)
            }
            Call.Clear -> int(15)
            is Call.Shuffle -> {
                int(16)
                flag(c.on)
            }
            is Call.SetRepeat -> {
                int(17)
                int(c.mode.ordinal)
            }
            is Call.AddRoot -> {
                int(18)
                text(c.uri)
            }
            is Call.RemoveRoot -> {
                int(19)
                text(c.uri)
            }
            Call.Rescan -> int(20)
            Call.Rebuild -> int(61)
            is Call.Pin -> {
                int(21)
                int(c.kind.ordinal)
                long(c.id)
            }
            is Call.Unpin -> {
                int(22)
                int(c.kind.ordinal)
                long(c.id)
            }
            is Call.ToggleFavorite -> tagged(23, c.track)
            is Call.CreatePlaylist -> {
                int(24)
                tracks(c.tracks)
            }
            is Call.PlaylistAdd -> {
                tagged(25, c.id)
                tracks(c.tracks)
            }
            is Call.PlaylistRemove -> {
                tagged(26, c.id)
                int(c.index)
                long(c.revision)
            }
            is Call.PlaylistMove -> {
                tagged(27, c.id)
                int(c.from)
                int(c.to)
                long(c.revision)
            }
            is Call.DeletePlaylist -> tagged(28, c.id)
            is Call.Update -> {
                int(29)
                sound(c.sound)
            }
            is Call.SetVolume -> {
                int(30)
                int(c.volume)
            }
            is Call.SetOffset -> {
                tagged(32, c.track)
                int(c.ms)
            }
            is Call.SetVolumePercent -> {
                int(33)
                int(c.pct)
            }
            is Call.StepVolume -> {
                int(34)
                int(c.detents)
            }
            is Call.ScrobbleOn -> {
                int(35)
                int(c.service.ordinal)
                flag(c.on)
            }
            Call.LastFmStart -> int(36)
            Call.LastFmFinish -> int(37)
            is Call.ListenBrainzToken -> {
                int(38)
                text(c.token)
            }
            is Call.SignOut -> {
                int(39)
                int(c.service.ordinal)
            }
            is Call.LyricsFetch -> {
                int(40)
                flag(c.on)
            }
            is Call.SetDop -> {
                int(41)
                flag(c.on)
            }
            is Call.PlayAt -> {
                int(42)
                int(c.index)
                long(c.revision)
            }
            is Call.PlayNextAt -> {
                int(43)
                int(c.slot)
                long(c.revision)
            }
            is Call.FavoritesAdd -> {
                int(44)
                tracks(c.tracks)
            }
            is Call.FavoritesRemove -> {
                int(45)
                int(c.index)
                long(c.revision)
            }
            is Call.FavoritesMove -> {
                int(46)
                int(c.from)
                int(c.to)
                long(c.revision)
            }
            is Call.EqOn -> {
                int(47)
                flag(c.on)
                flag(c.correction)
                int(c.out)
            }
            is Call.EqPick -> {
                int(48)
                text(c.key)
                flag(c.correction)
                int(c.out)
            }
            is Call.EqPreamp -> {
                int(49)
                int(c.preamp10)
                flag(c.correction)
                int(c.out)
            }
            is Call.EqFilterSet -> {
                int(50)
                int(c.index)
                int(c.part.ordinal)
                int(c.value)
                flag(c.correction)
                int(c.out)
            }
            is Call.EqAdd -> {
                int(51)
                eqFilter(c.filter)
                flag(c.correction)
                int(c.out)
            }
            is Call.EqRemove -> {
                int(52)
                flag(c.correction)
                int(c.out)
            }
            is Call.EqSave -> {
                int(53)
                flag(c.correction)
                int(c.out)
            }
            is Call.EqReset -> {
                int(54)
                flag(c.correction)
                int(c.out)
            }
            is Call.EqDelete -> {
                int(55)
                text(c.key)
            }
            is Call.EqImport -> {
                int(56)
                text(c.name)
                text(c.text)
                flag(c.correction)
                int(c.out)
            }
            is Call.EqUpdate -> {
                int(62)
                text(c.name)
                flag(c.correction)
                int(c.out)
            }
            is Call.EqExport -> {
                int(63)
                text(c.key)
            }
            is Call.EqRename -> {
                int(64)
                text(c.key)
                text(c.name)
            }
            is Call.PlaylistRename -> {
                int(65)
                long(c.id)
                text(c.name)
            }
            is Call.LyricSource -> {
                int(67)
                text(c.id)
                flag(c.on)
            }
            is Call.LyricMove -> {
                int(68)
                text(c.id)
                int(c.by)
            }
            is Call.ArtistPhoto -> {
                int(57)
                flag(c.on)
            }
            is Call.Sleep -> {
                int(58)
                int(c.minutes)
            }
            is Call.SetPlay -> {
                int(59)
                play(c.prefs)
            }
            is Call.Delete -> {
                int(60)
                int(c.kind.ordinal)
                long(c.id)
                long(c.generation)
                int(c.songs)
            }
            is Call.ArtBlock -> {
                int(69)
                text(c.id)
                long(c.crc)
                flag(c.wrong)
            }
            is Call.ArtUnblock -> {
                int(70)
                text(c.key)
                long(c.at)
                flag(c.wrong)
            }
            is Call.ArtSources -> {
                int(71)
                texts(c.order)
                texts(c.on)
            }
            is Call.ArtKey -> {
                int(72)
                text(c.key)
            }
            is Call.ArtClear -> {
                int(73)
                nullableText(c.source)
            }
            is Call.ArtBrowse -> {
                int(74)
                text(c.name)
                nullableText(c.mbid)
                int(c.px)
                text(c.query)
            }
            is Call.ArtOffer -> {
                int(75)
                long(c.session)
                int(c.tile)
                nullableText(c.file)
                nullableText(c.link)
                text(c.name)
            }
            is Call.ArtStop -> {
                int(76)
                long(c.id)
            }
            is Call.ArtPick -> {
                int(77)
                long(c.offer)
                int(c.n)
                nullable(c.window) { window(it) }
                text(c.name)
                nullableText(c.mbid)
            }
            is Call.ArtUndoPick -> {
                int(78)
                text(c.key)
                long(c.at)
            }
            is Call.ArtTryAgain -> {
                int(79)
                text(c.key)
                long(c.at)
            }
            is Call.Request -> {
                int(80)
                tracks(c.tracks)
                int(c.index)
                flag(c.shuffle)
            }
            is Call.Commit -> {
                int(81)
                long(c.id)
            }
            is Call.Veto -> {
                int(82)
                long(c.id)
            }
            is Call.EqMark -> {
                int(83)
                long(c.mark)
                flag(c.correction)
                int(c.out)
            }
            is Call.EqRestore -> {
                int(84)
                long(c.mark)
                flag(c.correction)
                int(c.out)
            }
            is Call.Skip -> {
                int(85)
                long(c.ms)
            }
            is Call.Speed -> {
                int(86)
                int(c.pct)
            }
            is Call.Spot -> {
                int(87)
                long(c.album)
            }
            is Call.SetArtists -> {
                int(88)
                flag(c.byAlbum)
            }
            is Call.LyricPick -> {
                int(89)
                long(c.track)
                text(c.hit.key)
                text(c.hit.title)
                text(c.hit.artist)
                nullable(c.hit.durationMs) { long(it) }
                text(c.hit.text)
            }
        }
    }

    private fun Out.window(w: PickWindow) {
        int(w.x)
        int(w.y)
        int(w.w)
        int(w.h)
    }

    private fun In.window(): PickWindow = PickWindow(int(), int(), int(), int())

    private fun Out.tracks(t: TrackSet) {
        when (t) {
            is TrackSet.Ids -> {
                int(0)
                ids(t.ids)
            }
            is TrackSet.Listed -> {
                int(1)
                listing(t.listing)
                long(t.generation)
            }
        }
    }

    private fun In.tracks(): TrackSet = when (val tag = int()) {
        0 -> TrackSet.Ids(ids())
        1 -> TrackSet.Listed(listing(), long())
        else -> throw IllegalArgumentException("tracks $tag")
    }

    private fun Out.ids(ids: List<Long>) {
        int(ids.size)
        for (id in ids) long(id)
    }

    private fun In.ids(): List<Long> = List(int()) { long() }

    private fun Out.texts(t: List<String>) {
        int(t.size)
        for (s in t) text(s)
    }

    private fun In.texts(): List<String> = List(int()) { text() }

    fun In.call(): Call = when (val tag = int()) {
        0 -> Call.Play(ids(), int(), long())
        1 -> Call.PlayListing(listing(), long(), int(), long(), flag())
        2 -> Call.Toggle
        3 -> Call.Pause
        4 -> Call.Resume
        5 -> Call.Next
        6 -> Call.Prev
        7 -> Call.Seek(long())
        8 -> Call.Stop
        9 -> Call.Enqueue(ids())
        10 -> Call.EnqueueListing(listing(), long())
        11 -> Call.PlayNext(ids())
        12 -> Call.PlayNextListing(listing(), long())
        13 -> Call.Move(int(), int(), long())
        14 -> Call.Remove(int(), long())
        15 -> Call.Clear
        16 -> Call.Shuffle(flag())
        17 -> Call.SetRepeat(Repeat.entries[int()])
        18 -> Call.AddRoot(text())
        19 -> Call.RemoveRoot(text())
        20 -> Call.Rescan
        21 -> Call.Pin(Kind.entries[int()], long())
        22 -> Call.Unpin(Kind.entries[int()], long())
        23 -> Call.ToggleFavorite(long())
        24 -> Call.CreatePlaylist(tracks())
        25 -> Call.PlaylistAdd(long(), tracks())
        26 -> Call.PlaylistRemove(long(), int(), long())
        27 -> Call.PlaylistMove(long(), int(), int(), long())
        28 -> Call.DeletePlaylist(long())
        29 -> Call.Update(sound())
        30 -> Call.SetVolume(int())
        32 -> Call.SetOffset(long(), int())
        33 -> Call.SetVolumePercent(int())
        34 -> Call.StepVolume(int())
        35 -> Call.ScrobbleOn(ScrobbleService.entries[int()], flag())
        36 -> Call.LastFmStart
        37 -> Call.LastFmFinish
        38 -> Call.ListenBrainzToken(text())
        39 -> Call.SignOut(ScrobbleService.entries[int()])
        40 -> Call.LyricsFetch(flag())
        41 -> Call.SetDop(flag())
        42 -> Call.PlayAt(int(), long())
        43 -> Call.PlayNextAt(int(), long())
        44 -> Call.FavoritesAdd(tracks())
        45 -> Call.FavoritesRemove(int(), long())
        46 -> Call.FavoritesMove(int(), int(), long())
        47 -> Call.EqOn(flag(), flag(), int())
        48 -> Call.EqPick(text(), flag(), int())
        49 -> Call.EqPreamp(int(), flag(), int())
        50 -> Call.EqFilterSet(int(), EqPart.entries[int()], int(), flag(), int())
        51 -> Call.EqAdd(eqFilter(), flag(), int())
        52 -> Call.EqRemove(flag(), int())
        53 -> Call.EqSave(flag(), int())
        54 -> Call.EqReset(flag(), int())
        55 -> Call.EqDelete(text())
        56 -> Call.EqImport(text(), text(), flag(), int())
        57 -> Call.ArtistPhoto(flag())
        58 -> Call.Sleep(int())
        59 -> Call.SetPlay(play())
        60 -> Call.Delete(Kind.entries[int()], long(), long(), int())
        61 -> Call.Rebuild
        62 -> Call.EqUpdate(text(), flag(), int())
        63 -> Call.EqExport(text())
        64 -> Call.EqRename(text(), text())
        65 -> Call.PlaylistRename(long(), text())
        67 -> Call.LyricSource(text(), flag())
        68 -> Call.LyricMove(text(), int())
        69 -> Call.ArtBlock(text(), long(), flag())
        70 -> Call.ArtUnblock(text(), long(), flag())
        71 -> Call.ArtSources(texts(), texts())
        72 -> Call.ArtKey(text())
        73 -> Call.ArtClear(nullableText())
        74 -> Call.ArtBrowse(text(), nullableText(), int(), text())
        75 -> Call.ArtOffer(long(), int(), nullableText(), nullableText(), text())
        76 -> Call.ArtStop(long())
        77 -> Call.ArtPick(long(), int(), nullable { window() }, text(), nullableText())
        78 -> Call.ArtUndoPick(text(), long())
        79 -> Call.ArtTryAgain(text(), long())
        80 -> Call.Request(tracks(), int(), flag())
        81 -> Call.Commit(long())
        82 -> Call.Veto(long())
        83 -> Call.EqMark(long(), flag(), int())
        84 -> Call.EqRestore(long(), flag(), int())
        85 -> Call.Skip(long())
        86 -> Call.Speed(int())
        87 -> Call.Spot(long())
        88 -> Call.SetArtists(flag())
        89 -> Call.LyricPick(long(), HandHit(text(), text(), text(), nullable { long() }, text()))
        else -> throw IllegalArgumentException("call $tag")
    }

    fun Out.reply(r: Reply) {
        when (r) {
            Reply.Done -> int(0)
            is Reply.Flag -> {
                int(1)
                flag(r.value)
            }
            is Reply.Id -> tagged(2, r.value)
            is Reply.Expired -> tagged(3, r.generation)
            is Reply.Stale -> tagged(4, r.revision)
            is Reply.Failed -> {
                int(5)
                int(r.fault.ordinal)
                text(r.message)
                text(r.title)
            }
            is Reply.Eq -> {
                int(6)
                int(r.answer.ordinal)
                nullableText(r.name)
                int(r.log.size)
                for (l in r.log) text(l)
                nullableText(r.text)
            }
            is Reply.Text -> {
                int(7)
                nullableText(r.value)
            }
            is Reply.Deleted -> {
                int(8)
                int(r.answer.ordinal)
                int(r.kept)
            }
            is Reply.Renamed -> {
                int(9)
                int(r.answer.ordinal)
            }
            is Reply.Number -> {
                int(11)
                int(r.value)
            }
            is Reply.Offers -> {
                int(12)
                long(r.id)
                int(r.offers.size)
                for (o in r.offers) {
                    text(o.kind)
                    text(o.label)
                    text(o.title)
                    int(o.w)
                    int(o.h)
                    nullable(o.window) { window(it) }
                    nullable(o.faceY) { int(it) }
                }
                nullableText(r.refused)
            }
            is Reply.Requested -> {
                int(13)
                long(r.id)
                long(r.track)
            }
            is Reply.Spot -> {
                int(14)
                long(r.track)
                long(r.ms)
                int(r.speed)
            }
            is Reply.LyricPicked -> {
                int(15)
                int(r.answer.ordinal)
                nullableText(r.line)
            }
        }
    }

    fun In.reply(): Reply = when (val tag = int()) {
        0 -> Reply.Done
        1 -> Reply.Flag(flag())
        2 -> Reply.Id(long())
        3 -> Reply.Expired(long())
        4 -> Reply.Stale(long())
        5 -> Reply.Failed(Fault.entries[int()], text(), text())
        6 -> Reply.Eq(EqAnswer.entries[int()], nullableText(), List(int()) { text() }, nullableText())
        7 -> Reply.Text(nullableText())
        8 -> Reply.Deleted(DelAnswer.entries[int()], int())
        9 -> Reply.Renamed(Renamed.entries[int()])
        11 -> Reply.Number(int())
        12 -> Reply.Offers(long(), List(int()) { PickOffer(text(), text(), text(), int(), int(), nullable { window() }, nullable { int() }) }, nullableText())
        13 -> Reply.Requested(long(), long())
        14 -> Reply.Spot(long(), long(), int())
        15 -> Reply.LyricPicked(HandPick.entries[int()], nullableText())
        else -> throw IllegalArgumentException("reply $tag")
    }

    fun Out.item(i: Item) {
        when (i) {
            is Item.Generation -> {
                tagged(0, i.value)
                flag(i.ready)
            }
            is Item.Roots -> {
                int(1)
                int(i.roots.size)
                for (r in i.roots) {
                    long(r.id)
                    text(r.uri)
                    flag(r.available)
                }
            }
            is Item.ScanState -> {
                int(2)
                scan(i.progress)
            }
            is Item.QuickplayRevision -> tagged(3, i.revision)
            is Item.FavoritesRevision -> tagged(4, i.revision)
            is Item.PlaylistsRevision -> tagged(5, i.revision)
            is Item.SoundState -> {
                int(6)
                sound(i.sound)
            }
            is Item.ScrobbleState -> {
                int(8)
                flag(i.view.lastFm)
                text(i.view.lastFmUser)
                flag(i.view.listenBrainz)
                text(i.view.listenBrainzUser)
                int(i.view.queued)
                text(i.view.lastFmNote)
                text(i.view.listenBrainzNote)
                flag(i.view.signingIn)
                flag(i.view.appKey)
            }
            is Item.LyricsState -> {
                int(9)
                flag(i.fetch)
                long(i.revision)
                int(i.sources.size)
                for ((id, on) in i.sources) {
                    text(id)
                    flag(on)
                }
                flag(i.search)
            }
            is Item.DacState -> {
                int(10)
                flag(i.held)
                nullable(i.dop) { flag(it) }
                nullableText(i.why)
            }
            is Item.OutputsState -> {
                int(11)
                outputs(i.outputs)
            }
            is Item.EqState -> {
                int(12)
                eqView(i.view)
                eqView(i.correction, false)
                eqView(i.bluetooth, false)
                eqView(i.bluetoothCorrection, false)
            }
            is Item.PhotoState -> {
                int(13)
                flag(i.on)
                long(i.revision)
            }
            is Item.PlayState -> {
                int(14)
                play(i.prefs)
            }
            is Item.ArtState -> {
                int(15)
                int(i.view.blocked)
                int(i.view.picked)
                long(i.view.revision)
                int(i.view.sources.size)
                for (s in i.view.sources) {
                    text(s.id)
                    text(s.label)
                    flag(s.on)
                    nullable(s.key) { flag(it) }
                }
            }
            is Item.BrowseState -> {
                int(16)
                long(i.session)
                long(i.revision)
            }
            is Item.Books -> {
                int(17)
                flag(i.on)
            }
            is Item.ArtistsState -> {
                int(18)
                flag(i.byAlbum)
            }
            is Item.DownState -> {
                int(19)
                int(i.down.ordinal)
            }
        }
    }

    fun Out.play(p: PlayPrefs) {
        int(p.through.ordinal)
        nullable(p.list) { listing(it) }
        int(p.resume.ordinal)
    }

    fun In.play(): PlayPrefs = PlayPrefs(PlayThrough.entries[int()], nullable { listing() }, ResumeMode.entries[int()])

    fun Out.outputs(o: Outputs) {
        int(o.offered.size)
        for (out in o.offered) int(out.ordinal)
        nullableText(o.dac)
        flag(o.held)
        flag(o.asks)
        nullableText(o.usbWhy)
        nullable(o.dop) { flag(it) }
    }

    fun In.outputs(): Outputs = Outputs(List(int()) { Output.entries[int()] }, nullableText(), flag(), flag(), nullableText(), nullable { flag() })

    fun In.item(): Item = when (val tag = int()) {
        0 -> Item.Generation(long(), flag())
        1 -> Item.Roots(List(int()) { Root(long(), text(), flag()) })
        2 -> Item.ScanState(scan())
        3 -> Item.QuickplayRevision(long())
        4 -> Item.FavoritesRevision(long())
        5 -> Item.PlaylistsRevision(long())
        6 -> Item.SoundState(sound())
        8 -> Item.ScrobbleState(ScrobbleView(flag(), text(), flag(), text(), int(), text(), text(), flag(), flag()))
        9 -> Item.LyricsState(flag(), long(), List(int()) { text() to flag() }, flag())
        10 -> Item.DacState(flag(), nullable { flag() }, nullableText())
        11 -> Item.OutputsState(outputs())
        12 -> eqView().let { Item.EqState(it, eqView(it.presets), eqView(it.presets), eqView(it.presets)) }
        13 -> Item.PhotoState(flag(), long())
        14 -> Item.PlayState(play())
        15 -> Item.ArtState(ArtView(int(), int(), long(), List(int()) { ArtSource(text(), text(), flag(), nullable { flag() }) }))
        16 -> Item.BrowseState(long(), long())
        17 -> Item.Books(flag())
        18 -> Item.ArtistsState(flag())
        19 -> Item.DownState(Down.entries[int()])
        else -> throw IllegalArgumentException("item $tag")
    }

    fun Out.query(q: Query) {
        when (q) {
            is Query.Rows -> {
                int(0)
                listing(q.listing)
                int(q.offset)
                int(q.count)
            }
            is Query.Sections -> {
                int(1)
                listing(q.listing)
            }
            is Query.Jump -> {
                int(2)
                listing(q.listing)
                int(q.letter)
                int(q.count)
            }
            is Query.IndexOf -> {
                int(3)
                listing(q.listing)
                int(q.kind.ordinal)
                long(q.id)
            }
            is Query.Info -> tagged(4, q.track)
            is Query.Ids -> tagged(5, q.track)
            is Query.Artist -> tagged(20, q.id)
            is Query.ChapterOffer -> tagged(21, q.track)
            is Query.Pinned -> {
                int(6)
                int(q.kind.ordinal)
                long(q.id)
            }
            is Query.ArtOf -> tagged(7, q.track)
            is Query.Favorite -> tagged(8, q.track)
            is Query.Offset -> tagged(9, q.track)
            is Query.LyricText -> tagged(10, q.track)
            is Query.DeleteOffer -> tagged(14, q.album)
            is Query.Deleting -> {
                int(19)
                int(q.kind.ordinal)
                long(q.id)
            }
            is Query.Photo, is Query.Credits, Query.ArtLists, Query.ArtUsage, is Query.Browse, is Query.PickFor, is Query.LyricSearch -> throw IllegalArgumentException("query $q")
        }
    }

    fun In.query(): Query = when (val tag = int()) {
        0 -> Query.Rows(listing(), int(), int())
        1 -> Query.Sections(listing())
        2 -> Query.Jump(listing(), int(), int())
        3 -> Query.IndexOf(listing(), Kind.entries[int()], long())
        4 -> Query.Info(long())
        5 -> Query.Ids(long())
        6 -> Query.Pinned(Kind.entries[int()], long())
        7 -> Query.ArtOf(long())
        8 -> Query.Favorite(long())
        9 -> Query.Offset(long())
        10 -> Query.LyricText(long())
        14 -> Query.DeleteOffer(long())
        19 -> Query.Deleting(Kind.entries[int()], long())
        20 -> Query.Artist(long())
        21 -> Query.ChapterOffer(long())
        else -> throw IllegalArgumentException("query $tag")
    }

    fun Out.answer(a: Answer) {
        when (a) {
            is Answer.Paged -> {
                int(0)
                nullable(a.page) { page(it) }
            }
            is Answer.Bytes -> {
                int(1)
                int(a.bytes.size)
                raw(a.bytes)
            }
            is Answer.Index -> {
                int(2)
                nullable(a.index) { int(it) }
            }
            is Answer.Info -> {
                int(3)
                nullable(a.info) {
                    text(it.path)
                    int(it.lines.size)
                    for (l in it.lines) text(l)
                }
            }
            is Answer.Ids -> {
                int(4)
                nullable(a.ids) {
                    ids(it.artists)
                    nullable(it.album) { v -> long(v) }
                    nullable(it.genre) { v -> long(v) }
                    ids(it.folders)
                    ids(it.lit)
                }
            }
            is Answer.Flag -> {
                int(5)
                flag(a.value)
            }
            is Answer.Art -> {
                int(6)
                nullable(a.ref) { artRef(it) }
            }
            is Answer.Number -> {
                int(7)
                int(a.value)
            }
            is Answer.Text -> {
                int(8)
                nullableText(a.text)
                flag(a.own)
            }
            is Answer.Offer -> {
                int(11)
                nullable(a.offer) {
                    int(it.songs)
                    nullable(it.artist) { v -> long(v) }
                    int(it.files)
                    int(it.chapters)
                    nullableText(it.file)
                }
            }
            is Answer.Artist -> {
                int(16)
                nullable(a.row) { row(it) }
            }
            is Answer.Photo, is Answer.Credits, is Answer.ArtLists, is Answer.ArtUsage, is Answer.Browse, is Answer.PickFor, is Answer.LyricHits -> throw IllegalArgumentException("answer $a")
        }
    }

    fun In.answer(): Answer = when (val tag = int()) {
        0 -> Answer.Paged(nullable { page() })
        1 -> Answer.Bytes(raw(int()))
        2 -> Answer.Index(nullable { int() })
        3 -> Answer.Info(nullable { TrackInfo(text(), List(int()) { text() }) })
        4 -> Answer.Ids(nullable { TrackIds(ids(), nullable { long() }, nullable { long() }, ids(), ids()) })
        5 -> Answer.Flag(flag())
        6 -> Answer.Art(nullable { artRef() })
        7 -> Answer.Number(int())
        8 -> Answer.Text(nullableText(), flag())
        11 -> Answer.Offer(nullable { DeleteOffer(int(), nullable { long() }, int(), int(), nullableText()) })
        16 -> Answer.Artist(nullable { row() })
        else -> throw IllegalArgumentException("answer $tag")
    }

    fun Out.native(e: NativeEvent) {
        when (e) {
            is NativeEvent.State -> {
                int(STATED)
                state(e.state)
            }
            is NativeEvent.Event -> {
                int(EVENTED)
                int(e.skipped)
                event(e.event)
            }
            is NativeEvent.Change -> {
                int(CHANGED)
                item(e.item)
            }
            is NativeEvent.Done -> {
                tagged(REPLIED, e.id)
                reply(e.reply)
            }
        }
    }

    fun In.native(): NativeEvent = when (val tag = int()) {
        STATED -> NativeEvent.State(state())
        EVENTED -> {
            val skipped = int()
            NativeEvent.Event(event(), skipped)
        }
        CHANGED -> NativeEvent.Change(item())
        REPLIED -> NativeEvent.Done(long(), reply())
        else -> throw IllegalArgumentException("native $tag")
    }

    fun encode(block: Out.() -> Unit): ByteArray = Out().apply(block).bytes()

    fun <T> decode(bytes: ByteArray, block: In.() -> T): T {
        val i = In(bytes)
        val v = i.block()
        require(i.done()) { "native bytes left over" }
        return v
    }

    fun itemsOf(bytes: ByteArray): List<Item> = decode(bytes) { List(int()) { item() } }

    fun stateOf(bytes: ByteArray): PlayerState = decode(bytes) { state() }

    fun answerOf(bytes: ByteArray): Answer = decode(bytes) { answer() }

    fun nativeOf(bytes: ByteArray): NativeEvent = decode(bytes) { native() }

    fun In.plays(): Plays {
        val log = long()
        val more = flag()
        val entries = List(int()) {
            val seq = long()
            val start = nullable { long() }
            val zone = nullable { int() }
            val dur = long()
            val no = int()
            val title = text()
            val artist = text()
            val album = text()
            val albumArtist = text()
            val artists = List(int()) { text() }
            val mbids = List(int()) { text() }
            PlayEntry(
                seq, start, dur.takeIf { it > 0 }, title.ifEmpty { null }, artist.ifEmpty { null }, artists, mbids, album.ifEmpty { null },
                albumArtist.ifEmpty { null }, no.takeIf { it > 0 }, zone, liveSeen = false,
            )
        }
        return Plays(log, more, entries)
    }

    fun playsOf(bytes: ByteArray): Plays = decode(bytes) { plays() }

    fun Out.photoArtists(p: PhotoArtists) {
        int(p.artists.size)
        for (a in p.artists) {
            text(a.name)
            text(a.mbid)
            long(a.key)
            nullable(a.card) {
                long(it.root)
                int(it.tier.ordinal)
                long(it.size)
                long(it.mtime)
                long(it.crc)
                int(it.fx)
                int(it.fy)
                text(it.name)
                text(it.source)
                text(it.credit)
            }
            text(a.skipped)
        }
        int(p.stores.size)
        for (s in p.stores) {
            long(s.root)
            text(s.word)
        }
    }

    fun In.photoArtists(): PhotoArtists {
        val artists = List(int()) {
            val name = text()
            val mbid = text()
            val key = long()
            val card = nullable { CardPhoto(long(), CardTier.entries[int()], long(), long(), long(), int(), int(), text(), text(), text()) }
            PhotoArtist(name, mbid, key, card, text())
        }
        return PhotoArtists(artists, List(int()) { PhotoStore(long(), text()) })
    }

    fun photoArtistsOf(bytes: ByteArray): PhotoArtists = decode(bytes) { photoArtists() }

    fun Out.photoCredits(p: CardCredits) {
        int(p.rows.size)
        for (c in p.rows) {
            text(c.name)
            text(c.source)
            text(c.credit)
        }
        int(p.stores.size)
        for (s in p.stores) {
            long(s.root)
            text(s.word)
        }
    }

    fun In.photoCredits(): CardCredits = CardCredits(List(int()) { CardCredit(text(), text(), text()) }, List(int()) { PhotoStore(long(), text()) })

    fun photoCreditsOf(bytes: ByteArray): CardCredits = decode(bytes) { photoCredits() }

    fun callBytes(c: Call): ByteArray = encode { call(c) }

    fun queryBytes(q: Query): ByteArray = encode { query(q) }

    fun artBytes(r: ArtRef): ByteArray = encode { artRef(r) }
}

class Plays(val log: Long, val more: Boolean, val entries: List<PlayEntry>)
