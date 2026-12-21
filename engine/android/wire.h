#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace fp::w {

enum class Kind : int32_t { Artist, Album, Song, Genre, Folder, Playlist, Service };
enum class Repeat : int32_t { Off, All, One };
enum class Output : int32_t { System, BitPerfect, Usb };
enum class ReplayGain : int32_t { Off, Track, Album };
enum class Crossfeed : int32_t { Off, Default, ChuMoy, JanMeier };
enum class Tube : int32_t { Off, Low, Mid, High };
enum class Priority : int32_t { Newest, Usb, Bluetooth };
enum class Fault : int32_t { Argument, State, Busy, Refused, NoCard, NoSpace, Internal };
enum class EqAnswer : int32_t { Done, Refused, NoSpace, Failed, Fitting, Taken };
enum class EqPart : int32_t { Type, Freq, Gain, Q };
enum class EqFilterType : int32_t { Off, Peak, LowShelf, HighShelf };
enum class Through : int32_t { Off, Folders, Albums, Playlist, Library };
enum class ResumeMode : int32_t { Off, Track, Position };
enum class DelAnswer : int32_t { Done, Partly, Refused, ReadOnly, Cue, NoCard, NoWrite, Running };
enum class Renamed : int32_t { Done, NameTaken, NameNotAllowed, Gone };

constexpr int kKinds = 7;

struct Listing {
    enum Tag : int32_t {
        Artists, Albums, Songs, Genres, Playlists, ArtistAlbums, ArtistTracks, AlbumTracks, GenreAlbums, GenreTracks,
        PlaylistTracks, Folder, FolderTracks, Search, Favorites, Pins, History, NewAlbums, Queue, Books
    } tag = Artists;
    int64_t id = 0;
    std::string query;
    bool has_kind = false;
    Kind kind = Kind::Artist;

    bool live() const
    {
        return tag == Queue || tag == Pins || tag == History || tag == Favorites || tag == Playlists ||
               tag == PlaylistTracks;
    }
    bool operator==(const Listing& o) const
    {
        return tag == o.tag && id == o.id && query == o.query && has_kind == o.has_kind && (!has_kind || kind == o.kind);
    }
};

struct ArtRef {
    bool embedded = true;
    int64_t track = 0;
    int64_t offset = 0;
    int64_t length = 0;
    std::string name;
    bool operator==(const ArtRef& o) const
    {
        return embedded == o.embedded && track == o.track && offset == o.offset && length == o.length && name == o.name;
    }
};

template <class T> struct Opt {
    bool on = false;
    T v{};
    Opt() = default;
    Opt(T x) : on(true), v(x) {}
    bool operator==(const Opt& o) const { return on == o.on && (!on || v == o.v); }
    bool operator!=(const Opt& o) const { return !(*this == o); }
};

struct Row {
    int64_t id = 0;
    Kind kind = Kind::Song;
    std::string title, sub;
    Opt<ArtRef> art;
    Opt<int32_t> no;
    Opt<int64_t> duration_ms;
    Opt<int32_t> year;
    Opt<std::string> album;
    Opt<int32_t> count, count2;
    bool writable = false;
    bool book = false;
};

struct Page {
    int64_t generation = 0;
    int32_t offset = 0;
    int32_t total = 0;
    std::vector<Row> rows;
    int64_t revision = 0;
};

struct TrackInfo {
    std::string path;
    std::vector<std::string> lines;
};

struct TrackIds {
    std::vector<int64_t> artists;
    Opt<int64_t> album, genre;
    std::vector<int64_t> folders;
    std::vector<int64_t> lit;
};

struct Root {
    int64_t id = 0;
    std::string uri;
    bool available = true;
    bool operator==(const Root& o) const { return id == o.id && uri == o.uri && available == o.available; }
};

struct Scan {
    bool running = false;
    int32_t found = 0;
    bool failed = false;
    int32_t not_read = 0;
    int64_t asked = 0;
    int64_t done = 0;
    bool good = true;
    bool operator==(const Scan& o) const
    {
        return running == o.running && found == o.found && failed == o.failed && not_read == o.not_read &&
               asked == o.asked && done == o.done && good == o.good;
    }
};

struct Sound {
    bool gapless = true;
    int32_t crossfade_ms = 0;
    ReplayGain replay_gain = ReplayGain::Off;
    float preamp_db = 0;
    Crossfeed crossfeed = Crossfeed::Off;
    int32_t width = 100;
    Tube tube = Tube::Off;
    Output output = Output::System;
    Opt<int32_t> volume, volume_pct, volume_step_pct;
    Priority priority = Priority::Usb;
    int32_t volume_step = 5;
    int32_t max_volume = 100;
    int32_t power_on_volume = 0;
    int32_t balance = 0;
    bool operator==(const Sound& o) const
    {
        return gapless == o.gapless && crossfade_ms == o.crossfade_ms && replay_gain == o.replay_gain &&
               preamp_db == o.preamp_db && crossfeed == o.crossfeed && width == o.width && tube == o.tube &&
               output == o.output && volume == o.volume && volume_pct == o.volume_pct &&
               volume_step_pct == o.volume_step_pct && priority == o.priority && volume_step == o.volume_step &&
               max_volume == o.max_volume && power_on_volume == o.power_on_volume && balance == o.balance;
    }
};

struct Format {
    int32_t rate = 0, bits = 0, channels = 0;
    bool operator==(const Format& o) const { return rate == o.rate && bits == o.bits && channels == o.channels; }
};

struct Anchor {
    int64_t frame = 0;
    int32_t rate = 0;
    int64_t elapsed_ns = 0;
    bool running = false;
    int64_t duration_ms = 0;
    int32_t speed_pct = 100;
    bool operator==(const Anchor& o) const
    {
        return frame == o.frame && rate == o.rate && elapsed_ns == o.elapsed_ns && running == o.running &&
               duration_ms == o.duration_ms && speed_pct == o.speed_pct;
    }
};

struct EqFilter {
    EqFilterType type = EqFilterType::Peak;
    int32_t milli_hz = 0, gain10 = 0, q100 = 0;
    bool operator==(const EqFilter& o) const
    {
        return type == o.type && milli_hz == o.milli_hz && gain10 == o.gain10 && q100 == o.q100;
    }
};

struct EqCurve {
    int32_t preamp10 = 0;
    std::vector<EqFilter> filters;
    bool operator==(const EqCurve& o) const { return preamp10 == o.preamp10 && filters == o.filters; }
};

struct EqLevels {
    int32_t level = 0, rate = 0, dsd = 0;
    bool dop = false;
    int32_t dop_trim = 0;
    Opt<int32_t> peak10, preamp10, alone_peak10;
    bool corrected = false;
    bool operator==(const EqLevels& o) const
    {
        return level == o.level && rate == o.rate && dsd == o.dsd && dop == o.dop && dop_trim == o.dop_trim &&
               peak10 == o.peak10 && preamp10 == o.preamp10 && alone_peak10 == o.alone_peak10 &&
               corrected == o.corrected;
    }
};

struct EqView {
    bool on = true;
    std::string key = "off";
    std::vector<std::string> presets;
    Opt<EqCurve> shown;
    bool missing = false;
    EqLevels levels;
    Opt<std::string> origin;
    Opt<std::string> importing;
    bool playing = false;
    Opt<std::string> headset;
    int64_t target = 0;
    Opt<std::string> default_key;
    bool operator==(const EqView& o) const
    {
        return on == o.on && key == o.key && presets == o.presets && shown == o.shown && missing == o.missing &&
               levels == o.levels && origin == o.origin && importing == o.importing && playing == o.playing &&
               headset == o.headset && target == o.target && default_key == o.default_key;
    }
};

struct PlayPrefs {
    Through through = Through::Off;
    Opt<Listing> list;
    ResumeMode resume = ResumeMode::Position;
    bool operator==(const PlayPrefs& o) const { return through == o.through && list == o.list && resume == o.resume; }
    bool operator!=(const PlayPrefs& o) const { return !(*this == o); }
};

struct Fails {
    int32_t seq = 0;
    int32_t card_seq = 0;
    int32_t run = 0;
    int32_t run_n = 0;
    std::string title;
    bool card = false;
    bool operator==(const Fails& o) const
    {
        return seq == o.seq && card_seq == o.card_seq && run == o.run && run_n == o.run_n && title == o.title &&
               card == o.card;
    }
};

struct State {
    int32_t queue_size = 0;
    int64_t queue_revision = 0;
    int32_t index = -1;
    Opt<int64_t> track;
    Opt<Listing> origin;
    bool playing = false;
    Anchor anchor;
    bool shuffle = false;
    Repeat repeat = Repeat::Off;
    Output route = Output::System;
    bool resampled = false;
    Opt<Format> input, output;
    int64_t xruns = 0;
    Fails fails;
    bool no_output = false;
    int32_t starts = 0;
    bool book = false;
    bool stretch = false;
    Opt<int64_t> book_rest_ms;
    bool operator==(const State& o) const
    {
        return queue_size == o.queue_size && queue_revision == o.queue_revision && index == o.index &&
               track == o.track && origin == o.origin && playing == o.playing && anchor == o.anchor &&
               shuffle == o.shuffle && repeat == o.repeat && route == o.route && resampled == o.resampled &&
               input == o.input && output == o.output && xruns == o.xruns && fails == o.fails &&
               no_output == o.no_output && starts == o.starts && book == o.book && stretch == o.stretch &&
               book_rest_ms == o.book_rest_ms;
    }
    bool operator!=(const State& o) const { return !(*this == o); }
};

struct Event {
    enum Tag : int32_t {
        Started, Ended, Failed, OutputLost, RouteTimeout, FormatChanged, RouteChanged, Xruns, QueueChanged, Scanned,
        NotRenamed
    } tag = QueueChanged;
    int64_t track = 0;
    std::string message;
    Format input, output;
    Output route = Output::System;
    bool resampled = false;
    int64_t count = 0;
    Scan scan;
};

struct Call {
    enum Tag : int32_t {
        Play, PlayListing, Toggle, Pause, Resume, Next, Prev, Seek, Stop, Enqueue, EnqueueListing, PlayNext,
        PlayNextListing, Move, Remove, Clear, Shuffle, SetRepeat, AddRoot, RemoveRoot, Rescan, Pin, Unpin,
        ToggleFavorite, CreatePlaylist, PlaylistAdd, PlaylistRemove, PlaylistMove, DeletePlaylist, Update, SetVolume,
        SetOffset = 32, SetVolumePercent, StepVolume, SetDop = 41, PlayAt, PlayNextAt, FavoritesAdd, FavoritesRemove,
        FavoritesMove, EqOn, EqPick, EqPreamp, EqFilterSet, EqAdd, EqRemove, EqSave, EqReset, EqDelete, EqImport,
        SetPlay = 59, Delete, Rebuild, EqUpdate, EqExport, EqRename, PlaylistRename, Request = 80, Commit, Veto, EqMark,
        EqRestore, Skip, Speed, Spot, SetArtists
    } tag = Toggle;
    std::vector<int64_t> ids;
    bool listed = false;
    Listing listing;
    int64_t generation = 0;
    int32_t index = 0;
    int64_t pos_ms = 0;
    int32_t from = 0, to = 0;
    int64_t revision = 0;
    bool on = false;
    bool shuffle = false;
    Repeat mode = Repeat::Off;
    std::string uri;
    Kind kind = Kind::Song;
    int64_t id = 0;
    Sound sound;
    int32_t value = 0;
    std::string key, name, text;
    EqPart part = EqPart::Type;
    EqFilter filter;
    PlayPrefs play;
    bool correction = false;
    int32_t out = 0;
};

struct Reply {
    enum Tag : int32_t { Done, Flag, Id, Expired, Stale, Failed, Eq, Deleted = 8, Renamed, Requested = 13, Spot } tag = Done;
    bool flag = false;
    int64_t value = 0;
    Fault fault = Fault::State;
    std::string message;
    std::string title;
    EqAnswer answer = EqAnswer::Done;
    DelAnswer del = DelAnswer::Done;
    w::Renamed ren = w::Renamed::Done;
    Opt<std::string> name;
    std::vector<std::string> log;
    Opt<std::string> text;
    int64_t track = 0;
    int64_t ms = 0;
    int32_t speed = 0;

    static Reply done() { return Reply{}; }
    static Reply of_flag(bool v)
    {
        Reply r;
        r.tag = Flag;
        r.flag = v;
        return r;
    }
    static Reply of_id(int64_t v)
    {
        Reply r;
        r.tag = Id;
        r.value = v;
        return r;
    }
    static Reply expired(int64_t g)
    {
        Reply r;
        r.tag = Expired;
        r.value = g;
        return r;
    }
    static Reply stale(int64_t rev)
    {
        Reply r;
        r.tag = Stale;
        r.value = rev;
        return r;
    }
    static Reply failed(Fault f, std::string m, std::string t = {})
    {
        Reply r;
        r.tag = Failed;
        r.fault = f;
        r.message = std::move(m);
        r.title = std::move(t);
        return r;
    }
    static Reply eq(EqAnswer a, Opt<std::string> n, std::vector<std::string> lines, Opt<std::string> t = {})
    {
        Reply r;
        r.tag = Eq;
        r.answer = a;
        r.name = std::move(n);
        r.log = std::move(lines);
        r.text = std::move(t);
        return r;
    }
    static Reply deleted(DelAnswer a, int32_t kept)
    {
        Reply r;
        r.tag = Deleted;
        r.del = a;
        r.value = kept;
        return r;
    }
    static Reply renamed(w::Renamed a)
    {
        Reply r;
        r.tag = Renamed;
        r.ren = a;
        return r;
    }
};

struct Item {
    enum Tag : int32_t {
        Generation, Roots, ScanState, QuickplayRevision, FavoritesRevision, PlaylistsRevision, SoundState,
        DacState = 10, EqState = 12, PlayState = 14, Books = 17, ArtistsState
    } tag = Generation;
    int64_t value = 0;
    bool ready = false;
    std::vector<Root> roots;
    Scan scan;
    Sound sound;
    EqView view, correction, bluetooth, bluetooth_correction;
    bool held = false;
    Opt<bool> dop;
    Opt<std::string> why;
    PlayPrefs play;
    bool books = false;
    bool by_album = false;
    bool same(const Item& o) const
    {
        if (tag != o.tag)
            return false;
        switch (tag) {
        case Generation:
            return value == o.value && ready == o.ready;
        case QuickplayRevision:
        case FavoritesRevision:
        case PlaylistsRevision:
            return value == o.value;
        case Roots:
            return roots == o.roots;
        case ScanState:
            return scan == o.scan;
        case SoundState:
            return sound == o.sound;
        case EqState:
            return view == o.view && correction == o.correction && bluetooth == o.bluetooth &&
                   bluetooth_correction == o.bluetooth_correction;
        case DacState:
            return held == o.held && dop == o.dop && why == o.why;
        case PlayState:
            return play == o.play;
        case Books:
            return books == o.books;
        case ArtistsState:
            return by_album == o.by_album;
        }
        return false;
    }
};

constexpr int kItems = 12;

struct Query {
    enum Tag : int32_t {
        Rows, Sections, Jump, IndexOf, Info, Ids, Pinned, ArtOf, Favorite, Offset, LyricText, DeleteOffer = 14,
        Deleting = 19, Artist = 20, ChapterOffer = 21
    } tag = Rows;
    Listing listing;
    int32_t offset = 0, count = 0, letter = 0;
    Kind kind = Kind::Song;
    int64_t id = 0;
};

struct DeleteOffer {
    int32_t songs = 0;
    Opt<int64_t> artist;
    int32_t files = 0;
    int32_t chapters = 0;
    Opt<std::string> file;
    bool operator==(const DeleteOffer& o) const
    {
        return songs == o.songs && artist == o.artist && files == o.files && chapters == o.chapters && file == o.file;
    }
};

struct Answer {
    enum Tag : int32_t { Paged, Bytes, Index, Info, Ids, Flag, Art, Number, Text, Offer = 11, Artist = 16 } tag = Paged;
    Opt<Page> page;
    std::vector<uint8_t> bytes;
    Opt<int32_t> index;
    Opt<TrackInfo> info;
    Opt<TrackIds> ids;
    bool flag = false;
    Opt<ArtRef> art;
    int32_t number = 0;
    Opt<std::string> text;
    bool own = false;
    Opt<DeleteOffer> offer;
    Opt<Row> row;
};

struct Out {
    enum Tag : int32_t { Stated, Evented, Changed, Replied } tag = Stated;
    State state;
    Event event;
    int32_t skipped = 0;
    Item item;
    int64_t id = 0;
    Reply reply;
};

struct Play {
    int64_t seq = 0;
    Opt<int64_t> start_s;
    Opt<int32_t> zone_s;
    int64_t dur_ms = 0;
    int32_t track_no = 0;
    std::string title, artist, album, album_artist;
    std::vector<std::string> artists, mbids;
};

struct Plays {
    int64_t log = 0;
    bool more = false;
    std::vector<Play> plays;
};

struct PhotoCard {
    int64_t root = 0;
    int32_t tier = 0;
    int64_t size = 0, mtime = 0, crc = 0;
    int32_t fx = 0, fy = 0;
    std::string name, source, credit;
};

struct PhotoArtist {
    std::string name, mbid;
    int64_t key = 0;
    Opt<PhotoCard> card;
    std::string skipped;
};

struct PhotoStore {
    int64_t root = 0;
    std::string word;
};

struct PhotoArtists {
    std::vector<PhotoArtist> artists;
    std::vector<PhotoStore> stores;
};

struct PhotoCredit {
    std::string name, source, credit;
};

struct PhotoCredits {
    std::vector<PhotoCredit> rows;
    std::vector<PhotoStore> stores;
};

enum class RouteEnc : int32_t { None, I16, I24Packed, I32 };

struct RouteFmt {
    RouteEnc enc = RouteEnc::None;
    int32_t rate = 0, channels = 0;
    bool operator==(const RouteFmt& o) const { return enc == o.enc && rate == o.rate && channels == o.channels; }
};

struct RouteAnswer {
    bool ok = false;
    RouteEnc enc = RouteEnc::None;
    int32_t device = -1;
    RouteFmt fmt;
    bool operator==(const RouteAnswer& o) const
    {
        return ok == o.ok && enc == o.enc && device == o.device && fmt == o.fmt;
    }
};

class Writer {
public:
    void i32(int32_t v);
    void i64(int64_t v);
    void f32(float v);
    void flag(bool v) { i32(v ? 1 : 0); }
    void str(const std::string& s);
    void nstr(const Opt<std::string>& s);
    void raw(const uint8_t* p, size_t n);
    std::vector<uint8_t>& bytes() { return b_; }

private:
    std::vector<uint8_t> b_;
};

class Reader {
public:
    Reader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
    int32_t i32();
    int64_t i64();
    float f32();
    bool flag() { return i32() != 0; }
    std::string str();
    Opt<std::string> nstr();
    int32_t tag(int32_t count);
    void fail() { ok_ = false; }
    bool ok() const { return ok_; }
    bool done() const { return ok_ && at_ == n_; }

private:
    bool take(void* dst, size_t n);

    const uint8_t* p_;
    size_t n_;
    size_t at_ = 0;
    bool ok_ = true;
};

void put(Writer& o, const Listing& l);
void put(Writer& o, const ArtRef& r);
void put(Writer& o, const Row& r);
void put(Writer& o, const Page& p);
void put(Writer& o, const Sound& s);
void put(Writer& o, const Format& f);
void put(Writer& o, const State& s);
void put(Writer& o, const Event& e);
void put(Writer& o, const Reply& r);
void put(Writer& o, const Item& i);
void put(Writer& o, const Answer& a);
void put(Writer& o, const Out& m);
void put(Writer& o, const RouteAnswer& a);

bool get(Reader& in, Listing& l);
bool get(Reader& in, ArtRef& r);
bool get(Reader& in, Sound& s);
bool get(Reader& in, Call& c);
bool get(Reader& in, Query& q);
bool get(Reader& in, RouteAnswer& a);

std::vector<uint8_t> encode(const Out& m);
std::vector<uint8_t> encode(const State& s);
std::vector<uint8_t> encode(const std::vector<Item>& items);
std::vector<uint8_t> encode(const Answer& a);
std::vector<uint8_t> encode(const Listing& l);
std::vector<uint8_t> encode(const Plays& p);
std::vector<uint8_t> encode(const PhotoArtists& p);
std::vector<uint8_t> encode(const PhotoCredits& p);
std::vector<uint8_t> encode(const Reply& r);
std::vector<uint8_t> encode(const RouteAnswer& a);
bool decode(const uint8_t* p, size_t n, Call& c);
bool decode(const uint8_t* p, size_t n, Query& q);
bool decode(const uint8_t* p, size_t n, ArtRef& r);
bool decode(const uint8_t* p, size_t n, Listing& l);
bool decode(const uint8_t* p, size_t n, RouteAnswer& a);

}
