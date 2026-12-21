package net.seilent.funeplayer.wire

import android.os.Parcel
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

private fun Parcel.writeFlag(v: Boolean) = writeInt(if (v) 1 else 0)

private fun Parcel.readFlag(): Boolean = readInt() != 0

private fun Parcel.text(): String = checkNotNull(readString())

private fun Parcel.writeLongs(ids: List<Long>) = writeLongArray(ids.toLongArray())

private fun Parcel.readLongs(): List<Long> = checkNotNull(createLongArray()).toList()

private fun Parcel.writeTexts(t: List<String>) {
    writeInt(t.size)
    for (s in t) writeString(s)
}

private fun Parcel.readTexts(): List<String> = List(readInt()) { text() }

private inline fun <T : Any> Parcel.writeNullable(v: T?, write: Parcel.(T) -> Unit) {
    if (v == null) {
        writeInt(0)
    } else {
        writeInt(1)
        write(v)
    }
}

private inline fun <T : Any> Parcel.readNullable(read: Parcel.() -> T): T? = if (readInt() != 0) read() else null

private fun Parcel.writeKind(k: Kind) = writeInt(k.ordinal)

private fun Parcel.readKind(): Kind = Kind.entries[readInt()]

fun Parcel.writeListing(l: Listing) {
    when (l) {
        Listing.Artists -> writeInt(0)
        Listing.Albums -> writeInt(1)
        Listing.Songs -> writeInt(2)
        Listing.Genres -> writeInt(3)
        Listing.Playlists -> writeInt(4)
        is Listing.ArtistAlbums -> {
            writeInt(5)
            writeLong(l.artist)
        }
        is Listing.ArtistTracks -> {
            writeInt(6)
            writeLong(l.artist)
        }
        is Listing.AlbumTracks -> {
            writeInt(7)
            writeLong(l.album)
        }
        is Listing.GenreAlbums -> {
            writeInt(8)
            writeLong(l.genre)
        }
        is Listing.GenreTracks -> {
            writeInt(9)
            writeLong(l.genre)
        }
        is Listing.PlaylistTracks -> {
            writeInt(10)
            writeLong(l.playlist)
        }
        is Listing.Folder -> {
            writeInt(11)
            writeLong(l.folder)
        }
        is Listing.FolderTracks -> {
            writeInt(12)
            writeLong(l.folder)
        }
        is Listing.Search -> {
            writeInt(13)
            writeString(l.query)
            writeNullable(l.kind) { writeKind(it) }
        }
        Listing.Favorites -> writeInt(14)
        Listing.Pins -> writeInt(15)
        Listing.History -> writeInt(16)
        Listing.NewAlbums -> writeInt(17)
        Listing.Queue -> writeInt(18)
        Listing.Books -> writeInt(19)
    }
}

fun Parcel.readListing(): Listing = when (val tag = readInt()) {
    0 -> Listing.Artists
    1 -> Listing.Albums
    2 -> Listing.Songs
    3 -> Listing.Genres
    4 -> Listing.Playlists
    5 -> Listing.ArtistAlbums(readLong())
    6 -> Listing.ArtistTracks(readLong())
    7 -> Listing.AlbumTracks(readLong())
    8 -> Listing.GenreAlbums(readLong())
    9 -> Listing.GenreTracks(readLong())
    10 -> Listing.PlaylistTracks(readLong())
    11 -> Listing.Folder(readLong())
    12 -> Listing.FolderTracks(readLong())
    13 -> Listing.Search(text(), readNullable { readKind() })
    14 -> Listing.Favorites
    15 -> Listing.Pins
    16 -> Listing.History
    17 -> Listing.NewAlbums
    18 -> Listing.Queue
    19 -> Listing.Books
    else -> throw IllegalArgumentException("listing $tag")
}

fun Parcel.writeArtRef(r: ArtRef) {
    when (r) {
        is ArtRef.Embedded -> {
            writeInt(0)
            writeLong(r.track)
            writeLong(r.offset)
            writeLong(r.length)
        }
        is ArtRef.Cover -> {
            writeInt(1)
            writeLong(r.track)
            writeString(r.name)
        }
        is ArtRef.Track -> throw IllegalArgumentException("art $r")
    }
}

fun Parcel.readArtRef(): ArtRef = when (val tag = readInt()) {
    0 -> ArtRef.Embedded(readLong(), readLong(), readLong())
    1 -> ArtRef.Cover(readLong(), text())
    else -> throw IllegalArgumentException("art $tag")
}

fun Parcel.writeRow(r: Row) {
    writeLong(r.id)
    writeKind(r.kind)
    writeString(r.title)
    writeString(r.sub)
    writeNullable(r.art) { writeArtRef(it) }
    writeNullable(r.no) { writeInt(it) }
    writeNullable(r.durationMs) { writeLong(it) }
    writeNullable(r.year) { writeInt(it) }
    writeString(r.album)
    writeNullable(r.count) { writeInt(it) }
    writeNullable(r.count2) { writeInt(it) }
    writeFlag(r.writable)
    writeFlag(r.book)
}

fun Parcel.readRow(): Row = Row(
    id = readLong(),
    kind = readKind(),
    title = text(),
    sub = text(),
    art = readNullable { readArtRef() },
    no = readNullable { readInt() },
    durationMs = readNullable { readLong() },
    year = readNullable { readInt() },
    album = readString(),
    count = readNullable { readInt() },
    count2 = readNullable { readInt() },
    writable = readFlag(),
    book = readFlag(),
)

fun Parcel.writePage(p: Page) {
    writeLong(p.generation)
    writeInt(p.offset)
    writeInt(p.total)
    writeInt(p.rows.size)
    for (r in p.rows) writeRow(r)
    writeLong(p.revision)
}

fun Parcel.readPage(): Page = Page(
    generation = readLong(),
    offset = readInt(),
    total = readInt(),
    rows = List(readInt()) { readRow() },
    revision = readLong(),
)

fun Parcel.writeTrackInfo(t: TrackInfo) {
    writeString(t.path)
    writeInt(t.lines.size)
    for (l in t.lines) writeString(l)
}

fun Parcel.readTrackInfo(): TrackInfo = TrackInfo(text(), List(readInt()) { text() })

fun Parcel.writeTrackIds(t: TrackIds) {
    writeLongs(t.artists)
    writeNullable(t.album) { writeLong(it) }
    writeNullable(t.genre) { writeLong(it) }
    writeLongs(t.folders)
    writeLongs(t.lit)
}

fun Parcel.readTrackIds(): TrackIds = TrackIds(readLongs(), readNullable { readLong() }, readNullable { readLong() }, readLongs(), readLongs())

fun Parcel.writeRoot(r: Root) {
    writeLong(r.id)
    writeString(r.uri)
    writeFlag(r.available)
}

fun Parcel.readRoot(): Root = Root(readLong(), text(), readFlag())

fun Parcel.writeScan(s: ScanProgress) {
    writeFlag(s.running)
    writeInt(s.found)
    writeFlag(s.failed)
    writeInt(s.notRead)
    writeLong(s.asked)
    writeLong(s.done)
    writeFlag(s.good)
}

fun Parcel.readScan(): ScanProgress = ScanProgress(readFlag(), readInt(), readFlag(), readInt(), readLong(), readLong(), readFlag())

fun Parcel.writeSound(s: Sound) {
    writeFlag(s.gapless)
    writeInt(s.crossfadeMs)
    writeInt(s.replayGain.ordinal)
    writeFloat(s.preampDb)
    writeInt(s.crossfeed.ordinal)
    writeInt(s.width)
    writeInt(s.tube.ordinal)
    writeInt(s.output.ordinal)
    writeNullable(s.volume) { writeInt(it) }
    writeNullable(s.volumePct) { writeInt(it) }
    writeNullable(s.volumeStepPct) { writeInt(it) }
    writeInt(s.priority.ordinal)
    writeInt(s.volumeStep)
    writeInt(s.maxVolume)
    writeInt(s.powerOnVolume)
    writeInt(s.balance)
}

fun Parcel.readSound(): Sound = Sound(
    gapless = readFlag(),
    crossfadeMs = readInt(),
    replayGain = ReplayGain.entries[readInt()],
    preampDb = readFloat(),
    crossfeed = Crossfeed.entries[readInt()],
    width = readInt(),
    tube = Tube.entries[readInt()],
    output = Output.entries[readInt()],
    volume = readNullable { readInt() },
    volumePct = readNullable { readInt() },
    volumeStepPct = readNullable { readInt() },
    priority = Priority.entries[readInt()],
    volumeStep = readInt(),
    maxVolume = readInt(),
    powerOnVolume = readInt(),
    balance = readInt(),
)

fun Parcel.writeEqFilter(f: EqFilter) {
    writeInt(f.type.ordinal)
    writeInt(f.milliHz)
    writeInt(f.gain10)
    writeInt(f.q100)
}

fun Parcel.readEqFilter(): EqFilter = EqFilter(EqFilterType.entries[readInt()], readInt(), readInt(), readInt())

fun Parcel.writeEqView(v: EqView, presets: Boolean = true) {
    writeFlag(v.on)
    writeString(v.key)
    if (presets) {
        writeInt(v.presets.size)
        for (p in v.presets) writeString(p)
    }
    writeNullable(v.shown) { c ->
        writeInt(c.preamp10)
        writeInt(c.filters.size)
        for (f in c.filters) writeEqFilter(f)
    }
    writeFlag(v.missing)
    writeInt(v.levels.level)
    writeInt(v.levels.rateHz)
    writeInt(v.levels.dsd)
    writeFlag(v.levels.dop)
    writeInt(v.levels.dopTrim)
    writeNullable(v.levels.peak10) { writeInt(it) }
    writeNullable(v.levels.preamp10) { writeInt(it) }
    writeNullable(v.levels.alonePeak10) { writeInt(it) }
    writeFlag(v.levels.corrected)
    writeString(v.origin)
    writeString(v.importing)
    writeFlag(v.playing)
    writeString(v.headset)
    writeLong(v.target)
    writeString(v.defaultKey)
}

fun Parcel.readEqView(presets: List<String>? = null): EqView = EqView(
    on = readFlag(),
    key = text(),
    presets = presets ?: List(readInt()) { text() },
    shown = readNullable { EqCurve(readInt(), List(readInt()) { readEqFilter() }) },
    missing = readFlag(),
    levels = EqLevels(readInt(), readInt(), readInt(), readFlag(), readInt(), readNullable { readInt() }, readNullable { readInt() }, readNullable { readInt() }, readFlag()),
    origin = readString(),
    importing = readString(),
    playing = readFlag(),
    headset = readString(),
    target = readLong(),
    defaultKey = readString(),
)

fun Parcel.writeFormat(f: Format) {
    writeInt(f.rate)
    writeInt(f.bits)
    writeInt(f.channels)
}

fun Parcel.readFormat(): Format = Format(readInt(), readInt(), readInt())

fun Parcel.writeAnchor(a: Anchor) {
    writeLong(a.frame)
    writeInt(a.rate)
    writeLong(a.elapsedNanos)
    writeFlag(a.running)
    writeLong(a.durationMs)
    writeInt(a.speedPct)
}

fun Parcel.readAnchor(): Anchor = Anchor(readLong(), readInt(), readLong(), readFlag(), readLong(), readInt())

fun Parcel.writeFails(f: PlayFails) {
    writeInt(f.seq)
    writeInt(f.cardSeq)
    writeInt(f.run)
    writeInt(f.runN)
    writeString(f.title)
    writeFlag(f.card)
}

fun Parcel.readFails(): PlayFails = PlayFails(readInt(), readInt(), readInt(), readInt(), text(), readFlag())

fun Parcel.writeState(s: PlayerState) {
    writeInt(s.queueSize)
    writeLong(s.queueRevision)
    writeInt(s.index)
    writeNullable(s.track) { writeLong(it) }
    writeNullable(s.origin) { writeListing(it) }
    writeFlag(s.playing)
    writeAnchor(s.anchor)
    writeFlag(s.shuffle)
    writeInt(s.repeat.ordinal)
    writeInt(s.route.ordinal)
    writeFlag(s.resampled)
    writeNullable(s.input) { writeFormat(it) }
    writeNullable(s.output) { writeFormat(it) }
    writeLong(s.xruns)
    writeNullable(s.sleepAtNanos) { writeLong(it) }
    writeFails(s.fails)
    writeFlag(s.noOutput)
    writeInt(s.starts)
    writeFlag(s.book)
    writeFlag(s.stretch)
    writeNullable(s.bookRestMs) { writeLong(it) }
}

fun Parcel.readState(): PlayerState = PlayerState(
    queueSize = readInt(),
    queueRevision = readLong(),
    index = readInt(),
    track = readNullable { readLong() },
    origin = readNullable { readListing() },
    playing = readFlag(),
    anchor = readAnchor(),
    shuffle = readFlag(),
    repeat = Repeat.entries[readInt()],
    route = Output.entries[readInt()],
    resampled = readFlag(),
    input = readNullable { readFormat() },
    output = readNullable { readFormat() },
    xruns = readLong(),
    sleepAtNanos = readNullable { readLong() },
    fails = readFails(),
    noOutput = readFlag(),
    starts = readInt(),
    book = readFlag(),
    stretch = readFlag(),
    bookRestMs = readNullable { readLong() },
)

fun Parcel.writeEvent(e: EngineEvent) {
    when (e) {
        is EngineEvent.Started -> {
            writeInt(0)
            writeLong(e.track)
        }
        is EngineEvent.Ended -> {
            writeInt(1)
            writeLong(e.track)
        }
        is EngineEvent.Failed -> {
            writeInt(2)
            writeLong(e.track)
            writeString(e.message)
        }
        EngineEvent.OutputLost -> writeInt(3)
        EngineEvent.RouteTimeout -> writeInt(4)
        is EngineEvent.FormatChanged -> {
            writeInt(5)
            writeFormat(e.input)
            writeFormat(e.output)
        }
        is EngineEvent.RouteChanged -> {
            writeInt(6)
            writeInt(e.route.ordinal)
            writeFlag(e.resampled)
        }
        is EngineEvent.Xruns -> {
            writeInt(7)
            writeLong(e.count)
        }
        EngineEvent.QueueChanged -> writeInt(8)
        is EngineEvent.Scan -> {
            writeInt(9)
            writeScan(e.progress)
        }
        is EngineEvent.NotRenamed -> {
            writeInt(10)
            writeString(e.name)
        }
    }
}

fun Parcel.readEvent(): EngineEvent = when (val tag = readInt()) {
    0 -> EngineEvent.Started(readLong())
    1 -> EngineEvent.Ended(readLong())
    2 -> EngineEvent.Failed(readLong(), text())
    3 -> EngineEvent.OutputLost
    4 -> EngineEvent.RouteTimeout
    5 -> EngineEvent.FormatChanged(readFormat(), readFormat())
    6 -> EngineEvent.RouteChanged(Output.entries[readInt()], readFlag())
    7 -> EngineEvent.Xruns(readLong())
    8 -> EngineEvent.QueueChanged
    9 -> EngineEvent.Scan(readScan())
    10 -> EngineEvent.NotRenamed(text())
    else -> throw IllegalArgumentException("event $tag")
}

fun Parcel.writeCall(c: Call) {
    when (c) {
        is Call.Play -> {
            writeInt(0)
            writeLongs(c.ids)
            writeInt(c.index)
            writeLong(c.posMs)
        }
        is Call.PlayListing -> {
            writeInt(1)
            writeListing(c.listing)
            writeLong(c.generation)
            writeInt(c.index)
            writeLong(c.posMs)
            writeFlag(c.shuffle)
        }
        Call.Toggle -> writeInt(2)
        Call.Pause -> writeInt(3)
        Call.Resume -> writeInt(4)
        Call.Next -> writeInt(5)
        Call.Prev -> writeInt(6)
        is Call.Seek -> {
            writeInt(7)
            writeLong(c.ms)
        }
        Call.Stop -> writeInt(8)
        is Call.Enqueue -> {
            writeInt(9)
            writeLongs(c.ids)
        }
        is Call.EnqueueListing -> {
            writeInt(10)
            writeListing(c.listing)
            writeLong(c.generation)
        }
        is Call.PlayNext -> {
            writeInt(11)
            writeLongs(c.ids)
        }
        is Call.PlayNextListing -> {
            writeInt(12)
            writeListing(c.listing)
            writeLong(c.generation)
        }
        is Call.Move -> {
            writeInt(13)
            writeInt(c.from)
            writeInt(c.to)
            writeLong(c.revision)
        }
        is Call.Remove -> {
            writeInt(14)
            writeInt(c.index)
            writeLong(c.revision)
        }
        Call.Clear -> writeInt(15)
        is Call.Shuffle -> {
            writeInt(16)
            writeFlag(c.on)
        }
        is Call.SetRepeat -> {
            writeInt(17)
            writeInt(c.mode.ordinal)
        }
        is Call.AddRoot -> {
            writeInt(18)
            writeString(c.uri)
        }
        is Call.RemoveRoot -> {
            writeInt(19)
            writeString(c.uri)
        }
        Call.Rescan -> writeInt(20)
        Call.Rebuild -> writeInt(61)
        is Call.Pin -> {
            writeInt(21)
            writeKind(c.kind)
            writeLong(c.id)
        }
        is Call.Unpin -> {
            writeInt(22)
            writeKind(c.kind)
            writeLong(c.id)
        }
        is Call.ToggleFavorite -> {
            writeInt(23)
            writeLong(c.track)
        }
        is Call.CreatePlaylist -> {
            writeInt(24)
            writeTracks(c.tracks)
        }
        is Call.PlaylistAdd -> {
            writeInt(25)
            writeLong(c.id)
            writeTracks(c.tracks)
        }
        is Call.PlaylistRemove -> {
            writeInt(26)
            writeLong(c.id)
            writeInt(c.index)
            writeLong(c.revision)
        }
        is Call.PlaylistMove -> {
            writeInt(27)
            writeLong(c.id)
            writeInt(c.from)
            writeInt(c.to)
            writeLong(c.revision)
        }
        is Call.DeletePlaylist -> {
            writeInt(28)
            writeLong(c.id)
        }
        is Call.Update -> {
            writeInt(29)
            writeSound(c.sound)
        }
        is Call.SetVolume -> {
            writeInt(30)
            writeInt(c.volume)
        }
        is Call.SetOffset -> {
            writeInt(32)
            writeLong(c.track)
            writeInt(c.ms)
        }
        is Call.SetVolumePercent -> {
            writeInt(33)
            writeInt(c.pct)
        }
        is Call.StepVolume -> {
            writeInt(34)
            writeInt(c.detents)
        }
        is Call.ScrobbleOn -> {
            writeInt(35)
            writeInt(c.service.ordinal)
            writeFlag(c.on)
        }
        Call.LastFmStart -> writeInt(36)
        Call.LastFmFinish -> writeInt(37)
        is Call.ListenBrainzToken -> {
            writeInt(38)
            writeString(c.token)
        }
        is Call.SignOut -> {
            writeInt(39)
            writeInt(c.service.ordinal)
        }
        is Call.LyricsFetch -> {
            writeInt(40)
            writeFlag(c.on)
        }
        is Call.SetDop -> {
            writeInt(41)
            writeFlag(c.on)
        }
        is Call.PlayAt -> {
            writeInt(42)
            writeInt(c.index)
            writeLong(c.revision)
        }
        is Call.PlayNextAt -> {
            writeInt(43)
            writeInt(c.slot)
            writeLong(c.revision)
        }
        is Call.FavoritesAdd -> {
            writeInt(44)
            writeTracks(c.tracks)
        }
        is Call.FavoritesRemove -> {
            writeInt(45)
            writeInt(c.index)
            writeLong(c.revision)
        }
        is Call.FavoritesMove -> {
            writeInt(46)
            writeInt(c.from)
            writeInt(c.to)
            writeLong(c.revision)
        }
        is Call.EqOn -> {
            writeInt(47)
            writeFlag(c.on)
            writeFlag(c.correction)
            writeInt(c.out)
        }
        is Call.EqPick -> {
            writeInt(48)
            writeString(c.key)
            writeFlag(c.correction)
            writeInt(c.out)
        }
        is Call.EqPreamp -> {
            writeInt(49)
            writeInt(c.preamp10)
            writeFlag(c.correction)
            writeInt(c.out)
        }
        is Call.EqFilterSet -> {
            writeInt(50)
            writeInt(c.index)
            writeInt(c.part.ordinal)
            writeInt(c.value)
            writeFlag(c.correction)
            writeInt(c.out)
        }
        is Call.EqAdd -> {
            writeInt(51)
            writeEqFilter(c.filter)
            writeFlag(c.correction)
            writeInt(c.out)
        }
        is Call.EqRemove -> {
            writeInt(52)
            writeFlag(c.correction)
            writeInt(c.out)
        }
        is Call.EqSave -> {
            writeInt(53)
            writeFlag(c.correction)
            writeInt(c.out)
        }
        is Call.EqReset -> {
            writeInt(54)
            writeFlag(c.correction)
            writeInt(c.out)
        }
        is Call.EqDelete -> {
            writeInt(55)
            writeString(c.key)
        }
        is Call.EqImport -> {
            writeInt(56)
            writeString(c.name)
            writeString(c.text)
            writeFlag(c.correction)
            writeInt(c.out)
        }
        is Call.EqUpdate -> {
            writeInt(62)
            writeString(c.name)
            writeFlag(c.correction)
            writeInt(c.out)
        }
        is Call.EqExport -> {
            writeInt(63)
            writeString(c.key)
        }
        is Call.EqRename -> {
            writeInt(64)
            writeString(c.key)
            writeString(c.name)
        }
        is Call.PlaylistRename -> {
            writeInt(65)
            writeLong(c.id)
            writeString(c.name)
        }
        is Call.LyricSource -> {
            writeInt(67)
            writeString(c.id)
            writeFlag(c.on)
        }
        is Call.LyricMove -> {
            writeInt(68)
            writeString(c.id)
            writeInt(c.by)
        }
        is Call.ArtistPhoto -> {
            writeInt(57)
            writeFlag(c.on)
        }
        is Call.Sleep -> {
            writeInt(58)
            writeInt(c.minutes)
        }
        is Call.SetPlay -> {
            writeInt(59)
            writePlay(c.prefs)
        }
        is Call.Delete -> {
            writeInt(60)
            writeKind(c.kind)
            writeLong(c.id)
            writeLong(c.generation)
            writeInt(c.songs)
        }
        is Call.ArtBlock -> {
            writeInt(69)
            writeString(c.id)
            writeLong(c.crc)
            writeFlag(c.wrong)
        }
        is Call.ArtUnblock -> {
            writeInt(70)
            writeString(c.key)
            writeLong(c.at)
            writeFlag(c.wrong)
        }
        is Call.ArtSources -> {
            writeInt(71)
            writeTexts(c.order)
            writeTexts(c.on)
        }
        is Call.ArtKey -> {
            writeInt(72)
            writeString(c.key)
        }
        is Call.ArtClear -> {
            writeInt(73)
            writeString(c.source)
        }
        is Call.ArtBrowse -> {
            writeInt(74)
            writeString(c.name)
            writeString(c.mbid)
            writeInt(c.px)
            writeString(c.query)
        }
        is Call.ArtOffer -> {
            writeInt(75)
            writeLong(c.session)
            writeInt(c.tile)
            writeString(c.file)
            writeString(c.link)
            writeString(c.name)
        }
        is Call.ArtStop -> {
            writeInt(76)
            writeLong(c.id)
        }
        is Call.ArtPick -> {
            writeInt(77)
            writeLong(c.offer)
            writeInt(c.n)
            writeNullable(c.window) { writeWindow(it) }
            writeString(c.name)
            writeString(c.mbid)
        }
        is Call.ArtUndoPick -> {
            writeInt(78)
            writeString(c.key)
            writeLong(c.at)
        }
        is Call.ArtTryAgain -> {
            writeInt(79)
            writeString(c.key)
            writeLong(c.at)
        }
        is Call.Request -> {
            writeInt(80)
            writeTracks(c.tracks)
            writeInt(c.index)
            writeFlag(c.shuffle)
        }
        is Call.Commit -> {
            writeInt(81)
            writeLong(c.id)
        }
        is Call.Veto -> {
            writeInt(82)
            writeLong(c.id)
        }
        is Call.EqMark -> {
            writeInt(83)
            writeLong(c.mark)
            writeFlag(c.correction)
            writeInt(c.out)
        }
        is Call.EqRestore -> {
            writeInt(84)
            writeLong(c.mark)
            writeFlag(c.correction)
            writeInt(c.out)
        }
        is Call.Skip -> {
            writeInt(85)
            writeLong(c.ms)
        }
        is Call.Speed -> {
            writeInt(86)
            writeInt(c.pct)
        }
        is Call.Spot -> {
            writeInt(87)
            writeLong(c.album)
        }
        is Call.SetArtists -> {
            writeInt(88)
            writeFlag(c.byAlbum)
        }
        is Call.LyricPick -> {
            writeInt(89)
            writeLong(c.track)
            writeHandHit(c.hit)
        }
    }
}

fun Parcel.writeTracks(t: TrackSet) {
    when (t) {
        is TrackSet.Ids -> {
            writeInt(0)
            writeLongs(t.ids)
        }
        is TrackSet.Listed -> {
            writeInt(1)
            writeListing(t.listing)
            writeLong(t.generation)
        }
    }
}

fun Parcel.readTracks(): TrackSet = when (val tag = readInt()) {
    0 -> TrackSet.Ids(readLongs())
    1 -> TrackSet.Listed(readListing(), readLong())
    else -> throw IllegalArgumentException("tracks $tag")
}

fun Parcel.readCall(): Call = when (val tag = readInt()) {
    0 -> Call.Play(readLongs(), readInt(), readLong())
    1 -> Call.PlayListing(readListing(), readLong(), readInt(), readLong(), readFlag())
    2 -> Call.Toggle
    3 -> Call.Pause
    4 -> Call.Resume
    5 -> Call.Next
    6 -> Call.Prev
    7 -> Call.Seek(readLong())
    8 -> Call.Stop
    9 -> Call.Enqueue(readLongs())
    10 -> Call.EnqueueListing(readListing(), readLong())
    11 -> Call.PlayNext(readLongs())
    12 -> Call.PlayNextListing(readListing(), readLong())
    13 -> Call.Move(readInt(), readInt(), readLong())
    14 -> Call.Remove(readInt(), readLong())
    15 -> Call.Clear
    16 -> Call.Shuffle(readFlag())
    17 -> Call.SetRepeat(Repeat.entries[readInt()])
    18 -> Call.AddRoot(text())
    19 -> Call.RemoveRoot(text())
    20 -> Call.Rescan
    21 -> Call.Pin(readKind(), readLong())
    22 -> Call.Unpin(readKind(), readLong())
    23 -> Call.ToggleFavorite(readLong())
    24 -> Call.CreatePlaylist(readTracks())
    25 -> Call.PlaylistAdd(readLong(), readTracks())
    26 -> Call.PlaylistRemove(readLong(), readInt(), readLong())
    27 -> Call.PlaylistMove(readLong(), readInt(), readInt(), readLong())
    28 -> Call.DeletePlaylist(readLong())
    29 -> Call.Update(readSound())
    30 -> Call.SetVolume(readInt())
    32 -> Call.SetOffset(readLong(), readInt())
    33 -> Call.SetVolumePercent(readInt())
    34 -> Call.StepVolume(readInt())
    35 -> Call.ScrobbleOn(ScrobbleService.entries[readInt()], readFlag())
    36 -> Call.LastFmStart
    37 -> Call.LastFmFinish
    38 -> Call.ListenBrainzToken(text())
    39 -> Call.SignOut(ScrobbleService.entries[readInt()])
    40 -> Call.LyricsFetch(readFlag())
    41 -> Call.SetDop(readFlag())
    42 -> Call.PlayAt(readInt(), readLong())
    43 -> Call.PlayNextAt(readInt(), readLong())
    44 -> Call.FavoritesAdd(readTracks())
    45 -> Call.FavoritesRemove(readInt(), readLong())
    46 -> Call.FavoritesMove(readInt(), readInt(), readLong())
    47 -> Call.EqOn(readFlag(), readFlag(), readInt())
    48 -> Call.EqPick(text(), readFlag(), readInt())
    49 -> Call.EqPreamp(readInt(), readFlag(), readInt())
    50 -> Call.EqFilterSet(readInt(), EqPart.entries[readInt()], readInt(), readFlag(), readInt())
    51 -> Call.EqAdd(readEqFilter(), readFlag(), readInt())
    52 -> Call.EqRemove(readFlag(), readInt())
    53 -> Call.EqSave(readFlag(), readInt())
    54 -> Call.EqReset(readFlag(), readInt())
    55 -> Call.EqDelete(text())
    56 -> Call.EqImport(text(), text(), readFlag(), readInt())
    57 -> Call.ArtistPhoto(readFlag())
    58 -> Call.Sleep(readInt())
    59 -> Call.SetPlay(readPlay())
    60 -> Call.Delete(readKind(), readLong(), readLong(), readInt())
    61 -> Call.Rebuild
    62 -> Call.EqUpdate(text(), readFlag(), readInt())
    63 -> Call.EqExport(text())
    64 -> Call.EqRename(text(), text())
    65 -> Call.PlaylistRename(readLong(), text())
    67 -> Call.LyricSource(text(), readFlag())
    68 -> Call.LyricMove(text(), readInt())
    69 -> Call.ArtBlock(text(), readLong(), readFlag())
    70 -> Call.ArtUnblock(text(), readLong(), readFlag())
    71 -> Call.ArtSources(readTexts(), readTexts())
    72 -> Call.ArtKey(text())
    73 -> Call.ArtClear(readString())
    74 -> Call.ArtBrowse(text(), readString(), readInt(), text())
    75 -> Call.ArtOffer(readLong(), readInt(), readString(), readString(), text())
    76 -> Call.ArtStop(readLong())
    77 -> Call.ArtPick(readLong(), readInt(), readNullable { readWindow() }, text(), readString())
    78 -> Call.ArtUndoPick(text(), readLong())
    79 -> Call.ArtTryAgain(text(), readLong())
    80 -> Call.Request(readTracks(), readInt(), readFlag())
    81 -> Call.Commit(readLong())
    82 -> Call.Veto(readLong())
    83 -> Call.EqMark(readLong(), readFlag(), readInt())
    84 -> Call.EqRestore(readLong(), readFlag(), readInt())
    85 -> Call.Skip(readLong())
    86 -> Call.Speed(readInt())
    87 -> Call.Spot(readLong())
    88 -> Call.SetArtists(readFlag())
    89 -> Call.LyricPick(readLong(), readHandHit())
    else -> throw IllegalArgumentException("call $tag")
}

fun Parcel.writeReply(r: Reply) {
    when (r) {
        Reply.Done -> writeInt(0)
        is Reply.Flag -> {
            writeInt(1)
            writeFlag(r.value)
        }
        is Reply.Id -> {
            writeInt(2)
            writeLong(r.value)
        }
        is Reply.Expired -> {
            writeInt(3)
            writeLong(r.generation)
        }
        is Reply.Stale -> {
            writeInt(4)
            writeLong(r.revision)
        }
        is Reply.Failed -> {
            writeInt(5)
            writeInt(r.fault.ordinal)
            writeString(r.message)
            writeString(r.title)
        }
        is Reply.Eq -> {
            writeInt(6)
            writeInt(r.answer.ordinal)
            writeString(r.name)
            writeInt(r.log.size)
            for (l in r.log) writeString(l)
            writeString(r.text)
        }
        is Reply.Text -> {
            writeInt(7)
            writeString(r.value)
        }
        is Reply.Deleted -> {
            writeInt(8)
            writeInt(r.answer.ordinal)
            writeInt(r.kept)
        }
        is Reply.Renamed -> {
            writeInt(9)
            writeInt(r.answer.ordinal)
        }
        is Reply.Number -> {
            writeInt(11)
            writeInt(r.value)
        }
        is Reply.Offers -> {
            writeInt(12)
            writeLong(r.id)
            writeInt(r.offers.size)
            for (o in r.offers) writePickOffer(o)
            writeString(r.refused)
        }
        is Reply.Requested -> {
            writeInt(13)
            writeLong(r.id)
            writeLong(r.track)
        }
        is Reply.Spot -> {
            writeInt(14)
            writeLong(r.track)
            writeLong(r.ms)
            writeInt(r.speed)
        }
        is Reply.LyricPicked -> {
            writeInt(15)
            writeInt(r.answer.ordinal)
            writeString(r.line)
        }
    }
}

fun Parcel.readReply(): Reply = when (val tag = readInt()) {
    0 -> Reply.Done
    1 -> Reply.Flag(readFlag())
    2 -> Reply.Id(readLong())
    3 -> Reply.Expired(readLong())
    4 -> Reply.Stale(readLong())
    5 -> Reply.Failed(Fault.entries[readInt()], text(), text())
    6 -> Reply.Eq(EqAnswer.entries[readInt()], readString(), List(readInt()) { text() }, readString())
    7 -> Reply.Text(readString())
    8 -> Reply.Deleted(DelAnswer.entries[readInt()], readInt())
    9 -> Reply.Renamed(Renamed.entries[readInt()])
    11 -> Reply.Number(readInt())
    12 -> Reply.Offers(readLong(), List(readInt()) { readPickOffer() }, readString())
    13 -> Reply.Requested(readLong(), readLong())
    14 -> Reply.Spot(readLong(), readLong(), readInt())
    15 -> Reply.LyricPicked(HandPick.entries[readInt()], readString())
    else -> throw IllegalArgumentException("reply $tag")
}

fun Parcel.writeItem(i: Item) {
    when (i) {
        is Item.Generation -> {
            writeInt(0)
            writeLong(i.value)
            writeFlag(i.ready)
        }
        is Item.Roots -> {
            writeInt(1)
            writeInt(i.roots.size)
            for (r in i.roots) writeRoot(r)
        }
        is Item.ScanState -> {
            writeInt(2)
            writeScan(i.progress)
        }
        is Item.QuickplayRevision -> {
            writeInt(3)
            writeLong(i.revision)
        }
        is Item.FavoritesRevision -> {
            writeInt(4)
            writeLong(i.revision)
        }
        is Item.PlaylistsRevision -> {
            writeInt(5)
            writeLong(i.revision)
        }
        is Item.SoundState -> {
            writeInt(6)
            writeSound(i.sound)
        }
        is Item.ScrobbleState -> {
            writeInt(8)
            writeScrobble(i.view)
        }
        is Item.LyricsState -> {
            writeInt(9)
            writeFlag(i.fetch)
            writeLong(i.revision)
            writeInt(i.sources.size)
            for ((id, on) in i.sources) {
                writeString(id)
                writeFlag(on)
            }
            writeFlag(i.search)
        }
        is Item.DacState -> {
            writeInt(10)
            writeFlag(i.held)
            writeNullable(i.dop) { writeFlag(it) }
            writeString(i.why)
        }
        is Item.OutputsState -> {
            writeInt(11)
            writeOutputs(i.outputs)
        }
        is Item.EqState -> {
            writeInt(12)
            writeEqView(i.view)
            writeEqView(i.correction, false)
            writeEqView(i.bluetooth, false)
            writeEqView(i.bluetoothCorrection, false)
        }
        is Item.PhotoState -> {
            writeInt(13)
            writeFlag(i.on)
            writeLong(i.revision)
        }
        is Item.PlayState -> {
            writeInt(14)
            writePlay(i.prefs)
        }
        is Item.ArtState -> {
            writeInt(15)
            writeInt(i.view.blocked)
            writeInt(i.view.picked)
            writeLong(i.view.revision)
            writeInt(i.view.sources.size)
            for (s in i.view.sources) {
                writeString(s.id)
                writeString(s.label)
                writeFlag(s.on)
                writeNullable(s.key) { writeFlag(it) }
            }
        }
        is Item.BrowseState -> {
            writeInt(16)
            writeLong(i.session)
            writeLong(i.revision)
        }
        is Item.Books -> {
            writeInt(17)
            writeFlag(i.on)
        }
        is Item.ArtistsState -> {
            writeInt(18)
            writeFlag(i.byAlbum)
        }
        is Item.DownState -> {
            writeInt(19)
            writeInt(i.down.ordinal)
        }
    }
}

fun Parcel.writePlay(p: PlayPrefs) {
    writeInt(p.through.ordinal)
    writeNullable(p.list) { writeListing(it) }
    writeInt(p.resume.ordinal)
}

fun Parcel.readPlay(): PlayPrefs = PlayPrefs(PlayThrough.entries[readInt()], readNullable { readListing() }, ResumeMode.entries[readInt()])

fun Parcel.writeOutputs(o: Outputs) {
    writeInt(o.offered.size)
    for (out in o.offered) writeInt(out.ordinal)
    writeString(o.dac)
    writeFlag(o.held)
    writeFlag(o.asks)
    writeString(o.usbWhy)
    writeNullable(o.dop) { writeFlag(it) }
}

fun Parcel.readOutputs(): Outputs =
    Outputs(List(readInt()) { Output.entries[readInt()] }, readString(), readFlag(), readFlag(), readString(), readNullable { readFlag() })

fun Parcel.writeScrobble(v: ScrobbleView) {
    writeFlag(v.lastFm)
    writeString(v.lastFmUser)
    writeFlag(v.listenBrainz)
    writeString(v.listenBrainzUser)
    writeInt(v.queued)
    writeString(v.lastFmNote)
    writeString(v.listenBrainzNote)
    writeFlag(v.signingIn)
    writeFlag(v.appKey)
}

fun Parcel.readScrobble(): ScrobbleView = ScrobbleView(readFlag(), text(), readFlag(), text(), readInt(), text(), text(), readFlag(), readFlag())

fun Parcel.readItem(): Item = when (val tag = readInt()) {
    0 -> Item.Generation(readLong(), readFlag())
    1 -> Item.Roots(List(readInt()) { readRoot() })
    2 -> Item.ScanState(readScan())
    3 -> Item.QuickplayRevision(readLong())
    4 -> Item.FavoritesRevision(readLong())
    5 -> Item.PlaylistsRevision(readLong())
    6 -> Item.SoundState(readSound())
    8 -> Item.ScrobbleState(readScrobble())
    9 -> Item.LyricsState(readFlag(), readLong(), List(readInt()) { text() to readFlag() }, readFlag())
    10 -> Item.DacState(readFlag(), readNullable { readFlag() }, readString())
    11 -> Item.OutputsState(readOutputs())
    12 -> readEqView().let { Item.EqState(it, readEqView(it.presets), readEqView(it.presets), readEqView(it.presets)) }
    13 -> Item.PhotoState(readFlag(), readLong())
    14 -> Item.PlayState(readPlay())
    15 -> Item.ArtState(ArtView(readInt(), readInt(), readLong(), List(readInt()) { ArtSource(text(), text(), readFlag(), readNullable { readFlag() }) }))
    16 -> Item.BrowseState(readLong(), readLong())
    17 -> Item.Books(readFlag())
    18 -> Item.ArtistsState(readFlag())
    19 -> Item.DownState(Down.entries[readInt()])
    else -> throw IllegalArgumentException("item $tag")
}

fun Parcel.writeQuery(q: Query) {
    when (q) {
        is Query.Rows -> {
            writeInt(0)
            writeListing(q.listing)
            writeInt(q.offset)
            writeInt(q.count)
        }
        is Query.Sections -> {
            writeInt(1)
            writeListing(q.listing)
        }
        is Query.Jump -> {
            writeInt(2)
            writeListing(q.listing)
            writeInt(q.letter)
            writeInt(q.count)
        }
        is Query.IndexOf -> {
            writeInt(3)
            writeListing(q.listing)
            writeKind(q.kind)
            writeLong(q.id)
        }
        is Query.Info -> {
            writeInt(4)
            writeLong(q.track)
        }
        is Query.Ids -> {
            writeInt(5)
            writeLong(q.track)
        }
        is Query.Pinned -> {
            writeInt(6)
            writeKind(q.kind)
            writeLong(q.id)
        }
        is Query.ArtOf -> {
            writeInt(7)
            writeLong(q.track)
        }
        is Query.Favorite -> {
            writeInt(8)
            writeLong(q.track)
        }
        is Query.Offset -> {
            writeInt(9)
            writeLong(q.track)
        }
        is Query.LyricText -> {
            writeInt(10)
            writeLong(q.track)
        }
        is Query.Photo -> {
            writeInt(11)
            writeLong(q.track)
        }
        is Query.Credits -> {
            writeInt(13)
            writeInt(q.offset)
            writeInt(q.count)
        }
        is Query.DeleteOffer -> {
            writeInt(14)
            writeLong(q.album)
        }
        Query.ArtLists -> writeInt(15)
        Query.ArtUsage -> writeInt(16)
        is Query.Browse -> {
            writeInt(17)
            writeLong(q.session)
            writeInt(q.from)
        }
        is Query.PickFor -> {
            writeInt(18)
            writeLong(q.track)
        }
        is Query.Deleting -> {
            writeInt(19)
            writeKind(q.kind)
            writeLong(q.id)
        }
        is Query.Artist -> {
            writeInt(20)
            writeLong(q.id)
        }
        is Query.ChapterOffer -> {
            writeInt(21)
            writeLong(q.track)
        }
        is Query.LyricSearch -> {
            writeInt(22)
            writeLong(q.track)
            writeString(q.title)
            writeString(q.artist)
        }
    }
}

fun Parcel.readQuery(): Query = when (val tag = readInt()) {
    0 -> Query.Rows(readListing(), readInt(), readInt())
    1 -> Query.Sections(readListing())
    2 -> Query.Jump(readListing(), readInt(), readInt())
    3 -> Query.IndexOf(readListing(), readKind(), readLong())
    4 -> Query.Info(readLong())
    5 -> Query.Ids(readLong())
    6 -> Query.Pinned(readKind(), readLong())
    7 -> Query.ArtOf(readLong())
    8 -> Query.Favorite(readLong())
    9 -> Query.Offset(readLong())
    10 -> Query.LyricText(readLong())
    11 -> Query.Photo(readLong())
    13 -> Query.Credits(readInt(), readInt())
    14 -> Query.DeleteOffer(readLong())
    15 -> Query.ArtLists
    16 -> Query.ArtUsage
    17 -> Query.Browse(readLong(), readInt())
    18 -> Query.PickFor(readLong())
    19 -> Query.Deleting(readKind(), readLong())
    20 -> Query.Artist(readLong())
    21 -> Query.ChapterOffer(readLong())
    22 -> Query.LyricSearch(readLong(), text(), text())
    else -> throw IllegalArgumentException("query $tag")
}

fun Parcel.writeAnswer(a: Answer) {
    when (a) {
        is Answer.Paged -> {
            writeInt(0)
            writeNullable(a.page) { writePage(it) }
        }
        is Answer.Bytes -> {
            writeInt(1)
            writeByteArray(a.bytes)
        }
        is Answer.Index -> {
            writeInt(2)
            writeNullable(a.index) { writeInt(it) }
        }
        is Answer.Info -> {
            writeInt(3)
            writeNullable(a.info) { writeTrackInfo(it) }
        }
        is Answer.Ids -> {
            writeInt(4)
            writeNullable(a.ids) { writeTrackIds(it) }
        }
        is Answer.Flag -> {
            writeInt(5)
            writeFlag(a.value)
        }
        is Answer.Art -> {
            writeInt(6)
            writeNullable(a.ref) { writeArtRef(it) }
        }
        is Answer.Number -> {
            writeInt(7)
            writeInt(a.value)
        }
        is Answer.Text -> {
            writeInt(8)
            writeString(a.text)
            writeFlag(a.own)
        }
        is Answer.Photo -> {
            writeInt(9)
            writeNullable(a.ref) { writePhotoRef(it) }
        }
        is Answer.Credits -> {
            writeInt(10)
            writeInt(a.offset)
            writeInt(a.total)
            writeInt(a.rows.size)
            for (c in a.rows) writeCredit(c)
        }
        is Answer.Offer -> {
            writeInt(11)
            writeNullable(a.offer) {
                writeInt(it.songs)
                writeNullable(it.artist) { v -> writeLong(v) }
                writeInt(it.files)
                writeInt(it.chapters)
                writeString(it.file)
            }
        }
        is Answer.ArtLists -> {
            writeInt(12)
            writeInt(a.blocked.size)
            for (r in a.blocked) writeArtRow(r)
            writeInt(a.picked.size)
            for (r in a.picked) writeArtRow(r)
        }
        is Answer.ArtUsage -> {
            writeInt(13)
            writeArtUse(a.total)
            writeInt(a.sources.size)
            for ((id, u) in a.sources) {
                writeString(id)
                writeArtUse(u)
            }
        }
        is Answer.Browse -> {
            writeInt(14)
            writeTexts(a.sections)
            writeInt(a.tiles.size)
            for (t in a.tiles) writeTileRef(t)
            writeFlag(a.ended)
            writeInt(a.lines.size)
            for ((label, line) in a.lines) {
                writeString(label)
                writeString(line)
            }
        }
        is Answer.PickFor -> {
            writeInt(15)
            writeTexts(a.names)
            writeTexts(a.mbids)
        }
        is Answer.Artist -> {
            writeInt(16)
            writeNullable(a.row) { writeRow(it) }
        }
        is Answer.LyricHits -> {
            writeInt(17)
            writeInt(a.hits.size)
            for (h in a.hits) writeHandHit(h)
            writeInt(a.round.ordinal)
        }
    }
}

fun Parcel.writePhotoRef(r: PhotoRef) {
    writeString(r.id)
    writeLong(r.crc)
    writeString(r.name)
    writeString(r.source)
    writeString(r.credit)
    writeString(r.page)
    writeFlag(r.wrong)
    writeFlag(r.picked)
    writeFlag(r.card)
}

fun Parcel.readPhotoRef(): PhotoRef = PhotoRef(text(), readLong(), text(), text(), text(), text(), readFlag(), readFlag(), readFlag())

fun Parcel.writeArtRow(r: ArtRow) {
    writeString(r.name)
    writeString(r.line)
    writeString(r.key)
    writeLong(r.at)
    writeString(r.kind)
}

fun Parcel.readArtRow(): ArtRow = ArtRow(text(), text(), text(), readLong(), text())

fun Parcel.writeArtUse(u: ArtUse) {
    writeInt(u.photos)
    writeLong(u.bytes)
}

fun Parcel.readArtUse(): ArtUse = ArtUse(readInt(), readLong())

fun Parcel.writeWindow(w: PickWindow) {
    writeInt(w.x)
    writeInt(w.y)
    writeInt(w.w)
    writeInt(w.h)
}

fun Parcel.readWindow(): PickWindow = PickWindow(readInt(), readInt(), readInt(), readInt())

fun Parcel.writePickOffer(o: PickOffer) {
    writeString(o.kind)
    writeString(o.label)
    writeString(o.title)
    writeInt(o.w)
    writeInt(o.h)
    writeNullable(o.window) { writeWindow(it) }
    writeNullable(o.faceY) { writeInt(it) }
}

fun Parcel.readPickOffer(): PickOffer = PickOffer(text(), text(), text(), readInt(), readInt(), readNullable { readWindow() }, readNullable { readInt() })

fun Parcel.writeTileRef(t: TileRef) {
    writeString(t.section)
    writeString(t.caption)
    writeInt(t.n)
}

fun Parcel.readTileRef(): TileRef = TileRef(text(), text(), readInt())

fun Parcel.writeCredit(c: PhotoCredit) {
    writeString(c.name)
    writeString(c.source)
    writeString(c.credit)
    writeString(c.license)
    writeString(c.page)
}

fun Parcel.readCredit(): PhotoCredit = PhotoCredit(text(), text(), text(), text(), text())

fun Parcel.writeHandHit(h: HandHit) {
    writeString(h.key)
    writeString(h.title)
    writeString(h.artist)
    writeNullable(h.durationMs) { writeLong(it) }
    writeString(h.text)
}

fun Parcel.readHandHit(): HandHit = HandHit(text(), text(), text(), readNullable { readLong() }, text())

fun Parcel.readAnswer(): Answer = when (val tag = readInt()) {
    0 -> Answer.Paged(readNullable { readPage() })
    1 -> Answer.Bytes(checkNotNull(createByteArray()))
    2 -> Answer.Index(readNullable { readInt() })
    3 -> Answer.Info(readNullable { readTrackInfo() })
    4 -> Answer.Ids(readNullable { readTrackIds() })
    5 -> Answer.Flag(readFlag())
    6 -> Answer.Art(readNullable { readArtRef() })
    7 -> Answer.Number(readInt())
    8 -> Answer.Text(readString(), readFlag())
    9 -> Answer.Photo(readNullable { readPhotoRef() })
    10 -> Answer.Credits(readInt(), readInt(), List(readInt()) { readCredit() })
    11 -> Answer.Offer(readNullable { DeleteOffer(readInt(), readNullable { readLong() }, readInt(), readInt(), readString()) })
    12 -> Answer.ArtLists(List(readInt()) { readArtRow() }, List(readInt()) { readArtRow() })
    13 -> Answer.ArtUsage(readArtUse(), List(readInt()) { text() to readArtUse() }.toMap())
    14 -> Answer.Browse(readTexts(), List(readInt()) { readTileRef() }, readFlag(), List(readInt()) { text() to text() }.toMap())
    15 -> Answer.PickFor(readTexts(), readTexts())
    16 -> Answer.Artist(readNullable { readRow() })
    17 -> Answer.LyricHits(List(readInt()) { readHandHit() }, HandRound.entries[readInt()])
    else -> throw IllegalArgumentException("answer $tag")
}
