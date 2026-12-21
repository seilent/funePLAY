#include "wire.h"

#include <cstring>

namespace fp::w {

void Writer::i32(int32_t v)
{
    uint32_t u = uint32_t(v);
    for (int i = 0; i < 4; i++)
        b_.push_back(uint8_t(u >> (8 * i)));
}

void Writer::i64(int64_t v)
{
    uint64_t u = uint64_t(v);
    for (int i = 0; i < 8; i++)
        b_.push_back(uint8_t(u >> (8 * i)));
}

void Writer::f32(float v)
{
    uint32_t u;
    memcpy(&u, &v, 4);
    i32(int32_t(u));
}

void Writer::str(const std::string& s)
{
    i32(int32_t(s.size()));
    raw(reinterpret_cast<const uint8_t*>(s.data()), s.size());
}

void Writer::nstr(const Opt<std::string>& s)
{
    if (!s.on) {
        i32(-1);
        return;
    }
    str(s.v);
}

void Writer::raw(const uint8_t* p, size_t n)
{
    b_.insert(b_.end(), p, p + n);
}

bool Reader::take(void* dst, size_t n)
{
    if (!ok_ || n > n_ - at_) {
        ok_ = false;
        memset(dst, 0, n);
        return false;
    }
    memcpy(dst, p_ + at_, n);
    at_ += n;
    return true;
}

int32_t Reader::i32()
{
    uint8_t b[4];
    if (!take(b, 4))
        return 0;
    uint32_t u = 0;
    for (int i = 0; i < 4; i++)
        u |= uint32_t(b[i]) << (8 * i);
    return int32_t(u);
}

int64_t Reader::i64()
{
    uint8_t b[8];
    if (!take(b, 8))
        return 0;
    uint64_t u = 0;
    for (int i = 0; i < 8; i++)
        u |= uint64_t(b[i]) << (8 * i);
    return int64_t(u);
}

float Reader::f32()
{
    uint32_t u = uint32_t(i32());
    float v;
    memcpy(&v, &u, 4);
    return v;
}

std::string Reader::str()
{
    int32_t n = i32();
    if (!ok_ || n < 0 || size_t(n) > n_ - at_) {
        ok_ = false;
        return std::string();
    }
    std::string s(reinterpret_cast<const char*>(p_ + at_), size_t(n));
    at_ += size_t(n);
    return s;
}

Opt<std::string> Reader::nstr()
{
    int32_t n = i32();
    if (!ok_)
        return {};
    if (n == -1)
        return {};
    if (n < 0 || size_t(n) > n_ - at_) {
        ok_ = false;
        return {};
    }
    std::string s(reinterpret_cast<const char*>(p_ + at_), size_t(n));
    at_ += size_t(n);
    return Opt<std::string>(std::move(s));
}

int32_t Reader::tag(int32_t count)
{
    int32_t t = i32();
    if (t < 0 || t >= count)
        ok_ = false;
    return ok_ ? t : 0;
}

namespace {

template <class T> void put_opt(Writer& o, const Opt<T>& v, void (*f)(Writer&, const T&))
{
    o.flag(v.on);
    if (v.on)
        f(o, v.v);
}

void put_i32(Writer& o, const int32_t& v)
{
    o.i32(v);
}

void put_i64(Writer& o, const int64_t& v)
{
    o.i64(v);
}

void put_art(Writer& o, const ArtRef& v)
{
    put(o, v);
}

void put_listing(Writer& o, const Listing& v)
{
    put(o, v);
}

void put_format(Writer& o, const Format& v)
{
    put(o, v);
}

void put_page(Writer& o, const Page& v)
{
    put(o, v);
}

void put_row(Writer& o, const Row& v)
{
    put(o, v);
}

void put_info(Writer& o, const TrackInfo& v)
{
    o.str(v.path);
    o.i32(int32_t(v.lines.size()));
    for (const std::string& l : v.lines)
        o.str(l);
}

void put_ids(Writer& o, const TrackIds& v)
{
    o.i32(int32_t(v.artists.size()));
    for (int64_t a : v.artists)
        o.i64(a);
    put_opt(o, v.album, put_i64);
    put_opt(o, v.genre, put_i64);
    o.i32(int32_t(v.folders.size()));
    for (int64_t f : v.folders)
        o.i64(f);
    o.i32(int32_t(v.lit.size()));
    for (int64_t a : v.lit)
        o.i64(a);
}

void put_offer(Writer& o, const DeleteOffer& v)
{
    o.i32(v.songs);
    put_opt(o, v.artist, put_i64);
    o.i32(v.files);
    o.i32(v.chapters);
    o.nstr(v.file);
}

void put_scan(Writer& o, const Scan& s)
{
    o.flag(s.running);
    o.i32(s.found);
    o.flag(s.failed);
    o.i32(s.not_read);
    o.i64(s.asked);
    o.i64(s.done);
    o.flag(s.good);
}

void put_anchor(Writer& o, const Anchor& a)
{
    o.i64(a.frame);
    o.i32(a.rate);
    o.i64(a.elapsed_ns);
    o.flag(a.running);
    o.i64(a.duration_ms);
    o.i32(a.speed_pct);
}

void put_curve(Writer& o, const EqCurve& c)
{
    o.i32(c.preamp10);
    o.i32(int32_t(c.filters.size()));
    for (const EqFilter& f : c.filters) {
        o.i32(int32_t(f.type));
        o.i32(f.milli_hz);
        o.i32(f.gain10);
        o.i32(f.q100);
    }
}

void put_eq(Writer& o, const EqView& v, bool presets)
{
    o.flag(v.on);
    o.str(v.key);
    if (presets) {
        o.i32(int32_t(v.presets.size()));
        for (const std::string& p : v.presets)
            o.str(p);
    }
    put_opt(o, v.shown, put_curve);
    o.flag(v.missing);
    o.i32(v.levels.level);
    o.i32(v.levels.rate);
    o.i32(v.levels.dsd);
    o.flag(v.levels.dop);
    o.i32(v.levels.dop_trim);
    put_opt(o, v.levels.peak10, put_i32);
    put_opt(o, v.levels.preamp10, put_i32);
    put_opt(o, v.levels.alone_peak10, put_i32);
    o.flag(v.levels.corrected);
    o.nstr(v.origin);
    o.nstr(v.importing);
    o.flag(v.playing);
    o.nstr(v.headset);
    o.i64(v.target);
    o.nstr(v.default_key);
}

template <class E> E enum_of(Reader& in, int32_t count)
{
    return E(in.tag(count));
}

bool get_ids(Reader& in, std::vector<int64_t>& out)
{
    int32_t n = in.i32();
    if (!in.ok() || n < 0)
        return false;
    out.clear();
    for (int32_t i = 0; i < n && in.ok(); i++)
        out.push_back(in.i64());
    return in.ok();
}

}

void put(Writer& o, const Listing& l)
{
    o.i32(l.tag);
    switch (l.tag) {
    case Listing::ArtistAlbums:
    case Listing::ArtistTracks:
    case Listing::AlbumTracks:
    case Listing::GenreAlbums:
    case Listing::GenreTracks:
    case Listing::PlaylistTracks:
    case Listing::Folder:
    case Listing::FolderTracks:
        o.i64(l.id);
        break;
    case Listing::Search:
        o.str(l.query);
        o.flag(l.has_kind);
        if (l.has_kind)
            o.i32(int32_t(l.kind));
        break;
    case Listing::Artists:
    case Listing::Albums:
    case Listing::Songs:
    case Listing::Genres:
    case Listing::Playlists:
    case Listing::Favorites:
    case Listing::Pins:
    case Listing::History:
    case Listing::NewAlbums:
    case Listing::Queue:
    case Listing::Books:
        break;
    }
}

void put(Writer& o, const ArtRef& r)
{
    o.i32(r.embedded ? 0 : 1);
    o.i64(r.track);
    if (r.embedded) {
        o.i64(r.offset);
        o.i64(r.length);
    } else {
        o.str(r.name);
    }
}

void put(Writer& o, const Row& r)
{
    o.i64(r.id);
    o.i32(int32_t(r.kind));
    o.str(r.title);
    o.str(r.sub);
    put_opt(o, r.art, put_art);
    put_opt(o, r.no, put_i32);
    put_opt(o, r.duration_ms, put_i64);
    put_opt(o, r.year, put_i32);
    o.nstr(r.album);
    put_opt(o, r.count, put_i32);
    put_opt(o, r.count2, put_i32);
    o.flag(r.writable);
    o.flag(r.book);
}

void put(Writer& o, const Page& p)
{
    o.i64(p.generation);
    o.i32(p.offset);
    o.i32(p.total);
    o.i32(int32_t(p.rows.size()));
    for (const Row& r : p.rows)
        put(o, r);
    o.i64(p.revision);
}

void put(Writer& o, const Sound& s)
{
    o.flag(s.gapless);
    o.i32(s.crossfade_ms);
    o.i32(int32_t(s.replay_gain));
    o.f32(s.preamp_db);
    o.i32(int32_t(s.crossfeed));
    o.i32(s.width);
    o.i32(int32_t(s.tube));
    o.i32(int32_t(s.output));
    put_opt(o, s.volume, put_i32);
    put_opt(o, s.volume_pct, put_i32);
    put_opt(o, s.volume_step_pct, put_i32);
    o.i32(int32_t(s.priority));
    o.i32(s.volume_step);
    o.i32(s.max_volume);
    o.i32(s.power_on_volume);
    o.i32(s.balance);
}

void put(Writer& o, const Format& f)
{
    o.i32(f.rate);
    o.i32(f.bits);
    o.i32(f.channels);
}

void put(Writer& o, const State& s)
{
    o.i32(s.queue_size);
    o.i64(s.queue_revision);
    o.i32(s.index);
    put_opt(o, s.track, put_i64);
    put_opt(o, s.origin, put_listing);
    o.flag(s.playing);
    put_anchor(o, s.anchor);
    o.flag(s.shuffle);
    o.i32(int32_t(s.repeat));
    o.i32(int32_t(s.route));
    o.flag(s.resampled);
    put_opt(o, s.input, put_format);
    put_opt(o, s.output, put_format);
    o.i64(s.xruns);
    o.i32(s.fails.seq);
    o.i32(s.fails.card_seq);
    o.i32(s.fails.run);
    o.i32(s.fails.run_n);
    o.str(s.fails.title);
    o.flag(s.fails.card);
    o.flag(s.no_output);
    o.i32(s.starts);
    o.flag(s.book);
    o.flag(s.stretch);
    put_opt(o, s.book_rest_ms, put_i64);
}

void put(Writer& o, const Event& e)
{
    o.i32(e.tag);
    switch (e.tag) {
    case Event::Started:
    case Event::Ended:
        o.i64(e.track);
        break;
    case Event::Failed:
        o.i64(e.track);
        o.str(e.message);
        break;
    case Event::FormatChanged:
        put(o, e.input);
        put(o, e.output);
        break;
    case Event::RouteChanged:
        o.i32(int32_t(e.route));
        o.flag(e.resampled);
        break;
    case Event::Xruns:
        o.i64(e.count);
        break;
    case Event::Scanned:
        put_scan(o, e.scan);
        break;
    case Event::NotRenamed:
        o.str(e.message);
        break;
    case Event::OutputLost:
    case Event::RouteTimeout:
    case Event::QueueChanged:
        break;
    }
}

void put(Writer& o, const Reply& r)
{
    o.i32(r.tag);
    switch (r.tag) {
    case Reply::Flag:
        o.flag(r.flag);
        break;
    case Reply::Id:
    case Reply::Expired:
    case Reply::Stale:
        o.i64(r.value);
        break;
    case Reply::Failed:
        o.i32(int32_t(r.fault));
        o.str(r.message);
        o.str(r.title);
        break;
    case Reply::Eq:
        o.i32(int32_t(r.answer));
        o.nstr(r.name);
        o.i32(int32_t(r.log.size()));
        for (const std::string& l : r.log)
            o.str(l);
        o.nstr(r.text);
        break;
    case Reply::Deleted:
        o.i32(int32_t(r.del));
        o.i32(int32_t(r.value));
        break;
    case Reply::Renamed:
        o.i32(int32_t(r.ren));
        break;
    case Reply::Requested:
        o.i64(r.value);
        o.i64(r.track);
        break;
    case Reply::Spot:
        o.i64(r.track);
        o.i64(r.ms);
        o.i32(r.speed);
        break;
    case Reply::Done:
        break;
    }
}

void put(Writer& o, const Item& i)
{
    o.i32(i.tag);
    switch (i.tag) {
    case Item::Generation:
        o.i64(i.value);
        o.flag(i.ready);
        break;
    case Item::QuickplayRevision:
    case Item::FavoritesRevision:
    case Item::PlaylistsRevision:
        o.i64(i.value);
        break;
    case Item::Roots:
        o.i32(int32_t(i.roots.size()));
        for (const Root& r : i.roots) {
            o.i64(r.id);
            o.str(r.uri);
            o.flag(r.available);
        }
        break;
    case Item::ScanState:
        put_scan(o, i.scan);
        break;
    case Item::SoundState:
        put(o, i.sound);
        break;
    case Item::EqState:
        put_eq(o, i.view, true);
        put_eq(o, i.correction, false);
        put_eq(o, i.bluetooth, false);
        put_eq(o, i.bluetooth_correction, false);
        break;
    case Item::DacState:
        o.flag(i.held);
        o.flag(i.dop.on);
        if (i.dop.on)
            o.flag(i.dop.v);
        o.nstr(i.why);
        break;
    case Item::PlayState:
        o.i32(int32_t(i.play.through));
        put_opt(o, i.play.list, put_listing);
        o.i32(int32_t(i.play.resume));
        break;
    case Item::Books:
        o.flag(i.books);
        break;
    case Item::ArtistsState:
        o.flag(i.by_album);
        break;
    }
}

void put(Writer& o, const Answer& a)
{
    o.i32(a.tag);
    switch (a.tag) {
    case Answer::Paged:
        put_opt(o, a.page, put_page);
        break;
    case Answer::Bytes:
        o.i32(int32_t(a.bytes.size()));
        o.raw(a.bytes.data(), a.bytes.size());
        break;
    case Answer::Index:
        put_opt(o, a.index, put_i32);
        break;
    case Answer::Info:
        put_opt(o, a.info, put_info);
        break;
    case Answer::Ids:
        put_opt(o, a.ids, put_ids);
        break;
    case Answer::Flag:
        o.flag(a.flag);
        break;
    case Answer::Art:
        put_opt(o, a.art, put_art);
        break;
    case Answer::Number:
        o.i32(a.number);
        break;
    case Answer::Text:
        o.nstr(a.text);
        o.flag(a.own);
        break;
    case Answer::Offer:
        put_opt(o, a.offer, put_offer);
        break;
    case Answer::Artist:
        put_opt(o, a.row, put_row);
        break;
    }
}

void put(Writer& o, const Out& m)
{
    o.i32(m.tag);
    switch (m.tag) {
    case Out::Stated:
        put(o, m.state);
        break;
    case Out::Evented:
        o.i32(m.skipped);
        put(o, m.event);
        break;
    case Out::Changed:
        put(o, m.item);
        break;
    case Out::Replied:
        o.i64(m.id);
        put(o, m.reply);
        break;
    }
}

bool get(Reader& in, Listing& l)
{
    l = Listing{};
    l.tag = Listing::Tag(in.tag(int32_t(Listing::Books) + 1));
    switch (l.tag) {
    case Listing::ArtistAlbums:
    case Listing::ArtistTracks:
    case Listing::AlbumTracks:
    case Listing::GenreAlbums:
    case Listing::GenreTracks:
    case Listing::PlaylistTracks:
    case Listing::Folder:
    case Listing::FolderTracks:
        l.id = in.i64();
        break;
    case Listing::Search:
        l.query = in.str();
        l.has_kind = in.flag();
        if (l.has_kind)
            l.kind = enum_of<Kind>(in, kKinds);
        break;
    case Listing::Artists:
    case Listing::Albums:
    case Listing::Songs:
    case Listing::Genres:
    case Listing::Playlists:
    case Listing::Favorites:
    case Listing::Pins:
    case Listing::History:
    case Listing::NewAlbums:
    case Listing::Queue:
    case Listing::Books:
        break;
    }
    return in.ok();
}

bool get(Reader& in, ArtRef& r)
{
    r = ArtRef{};
    r.embedded = in.tag(2) == 0;
    r.track = in.i64();
    if (r.embedded) {
        r.offset = in.i64();
        r.length = in.i64();
    } else {
        r.name = in.str();
    }
    return in.ok();
}

namespace {

Opt<int32_t> get_opt_i32(Reader& in)
{
    if (!in.flag())
        return {};
    return Opt<int32_t>(in.i32());
}

}

bool get(Reader& in, Sound& s)
{
    s = Sound{};
    s.gapless = in.flag();
    s.crossfade_ms = in.i32();
    s.replay_gain = enum_of<ReplayGain>(in, 3);
    s.preamp_db = in.f32();
    s.crossfeed = enum_of<Crossfeed>(in, 4);
    s.width = in.i32();
    s.tube = enum_of<Tube>(in, 4);
    s.output = enum_of<Output>(in, 3);
    s.volume = get_opt_i32(in);
    s.volume_pct = get_opt_i32(in);
    s.volume_step_pct = get_opt_i32(in);
    s.priority = enum_of<Priority>(in, 3);
    s.volume_step = in.i32();
    s.max_volume = in.i32();
    s.power_on_volume = in.i32();
    s.balance = in.i32();
    return in.ok();
}

namespace {

void get_tracks(Reader& in, Call& c)
{
    c.listed = in.tag(2) == 1;
    if (c.listed) {
        get(in, c.listing);
        c.generation = in.i64();
    } else {
        get_ids(in, c.ids);
    }
}

}

bool get(Reader& in, Call& c)
{
    c = Call{};
    int32_t t = in.i32();
    bool known = (t >= 0 && t <= int32_t(Call::SetVolume)) ||
                 (t >= int32_t(Call::SetOffset) && t <= int32_t(Call::StepVolume)) ||
                 (t >= int32_t(Call::SetDop) && t <= int32_t(Call::EqImport)) || t == int32_t(Call::SetPlay) ||
                 (t >= int32_t(Call::Delete) && t <= int32_t(Call::PlaylistRename)) ||
                 (t >= int32_t(Call::Request) && t <= int32_t(Call::SetArtists));
    if (!known)
        in.fail();
    c.tag = in.ok() ? Call::Tag(t) : Call::Toggle;
    switch (c.tag) {
    case Call::Play:
        get_ids(in, c.ids);
        c.index = in.i32();
        c.pos_ms = in.i64();
        break;
    case Call::PlayListing:
        get(in, c.listing);
        c.generation = in.i64();
        c.index = in.i32();
        c.pos_ms = in.i64();
        c.shuffle = in.flag();
        break;
    case Call::Seek:
        c.pos_ms = in.i64();
        break;
    case Call::Enqueue:
    case Call::PlayNext:
        get_ids(in, c.ids);
        break;
    case Call::EnqueueListing:
    case Call::PlayNextListing:
        get(in, c.listing);
        c.generation = in.i64();
        break;
    case Call::Move:
    case Call::FavoritesMove:
        c.from = in.i32();
        c.to = in.i32();
        c.revision = in.i64();
        break;
    case Call::Remove:
    case Call::PlayAt:
    case Call::PlayNextAt:
    case Call::FavoritesRemove:
        c.index = in.i32();
        c.revision = in.i64();
        break;
    case Call::Shuffle:
        c.on = in.flag();
        break;
    case Call::SetRepeat:
        c.mode = enum_of<Repeat>(in, 3);
        break;
    case Call::AddRoot:
    case Call::RemoveRoot:
        c.uri = in.str();
        break;
    case Call::Pin:
    case Call::Unpin:
        c.kind = enum_of<Kind>(in, kKinds);
        c.id = in.i64();
        break;
    case Call::ToggleFavorite:
    case Call::DeletePlaylist:
        c.id = in.i64();
        break;
    case Call::CreatePlaylist:
    case Call::FavoritesAdd:
        get_tracks(in, c);
        break;
    case Call::PlaylistAdd:
        c.id = in.i64();
        get_tracks(in, c);
        break;
    case Call::PlaylistRemove:
        c.id = in.i64();
        c.index = in.i32();
        c.revision = in.i64();
        break;
    case Call::PlaylistMove:
        c.id = in.i64();
        c.from = in.i32();
        c.to = in.i32();
        c.revision = in.i64();
        break;
    case Call::Update:
        get(in, c.sound);
        break;
    case Call::SetVolume:
    case Call::SetVolumePercent:
    case Call::StepVolume:
        c.value = in.i32();
        break;
    case Call::EqPreamp:
        c.value = in.i32();
        c.correction = in.flag();
        c.out = in.tag(2);
        break;
    case Call::SetOffset:
        c.id = in.i64();
        c.value = in.i32();
        break;
    case Call::SetDop:
    case Call::SetArtists:
        c.on = in.flag();
        break;
    case Call::EqOn:
        c.on = in.flag();
        c.correction = in.flag();
        c.out = in.tag(2);
        break;
    case Call::EqPick:
        c.key = in.str();
        c.correction = in.flag();
        c.out = in.tag(2);
        break;
    case Call::EqDelete:
    case Call::EqExport:
        c.key = in.str();
        break;
    case Call::EqFilterSet:
        c.index = in.i32();
        c.part = enum_of<EqPart>(in, 4);
        c.value = in.i32();
        c.correction = in.flag();
        c.out = in.tag(2);
        break;
    case Call::EqAdd:
        c.filter.type = enum_of<EqFilterType>(in, 4);
        c.filter.milli_hz = in.i32();
        c.filter.gain10 = in.i32();
        c.filter.q100 = in.i32();
        c.correction = in.flag();
        c.out = in.tag(2);
        break;
    case Call::EqImport:
        c.name = in.str();
        c.text = in.str();
        c.correction = in.flag();
        c.out = in.tag(2);
        break;
    case Call::EqUpdate:
        c.name = in.str();
        c.correction = in.flag();
        c.out = in.tag(2);
        break;
    case Call::EqRename:
        c.key = in.str();
        c.name = in.str();
        break;
    case Call::PlaylistRename:
        c.id = in.i64();
        c.name = in.str();
        break;
    case Call::Request:
        get_tracks(in, c);
        c.index = in.i32();
        c.shuffle = in.flag();
        break;
    case Call::Commit:
    case Call::Veto:
        c.id = in.i64();
        break;
    case Call::EqMark:
    case Call::EqRestore:
        c.id = in.i64();
        c.correction = in.flag();
        c.out = in.tag(2);
        break;
    case Call::Skip:
        c.pos_ms = in.i64();
        break;
    case Call::Speed:
        c.value = in.i32();
        break;
    case Call::Spot:
        c.id = in.i64();
        break;
    case Call::EqRemove:
    case Call::EqSave:
    case Call::EqReset:
        c.correction = in.flag();
        c.out = in.tag(2);
        break;
    case Call::SetPlay:
        c.play.through = Through(in.i32());
        if (in.flag()) {
            c.play.list.on = true;
            get(in, c.play.list.v);
        }
        c.play.resume = ResumeMode(in.i32());
        break;
    case Call::Delete:
        c.kind = enum_of<Kind>(in, kKinds);
        c.id = in.i64();
        c.generation = in.i64();
        c.value = in.i32();
        break;
    case Call::Toggle:
    case Call::Pause:
    case Call::Resume:
    case Call::Next:
    case Call::Prev:
    case Call::Stop:
    case Call::Clear:
    case Call::Rescan:
    case Call::Rebuild:
        break;
    }
    return in.ok();
}

bool get(Reader& in, Query& q)
{
    q = Query{};
    int32_t t = in.i32();
    if (!(t >= 0 && t <= int32_t(Query::LyricText)) && t != int32_t(Query::DeleteOffer) &&
        t != int32_t(Query::Deleting) && t != int32_t(Query::Artist) && t != int32_t(Query::ChapterOffer))
        in.fail();
    q.tag = in.ok() ? Query::Tag(t) : Query::Rows;
    switch (q.tag) {
    case Query::Rows:
        get(in, q.listing);
        q.offset = in.i32();
        q.count = in.i32();
        break;
    case Query::Sections:
        get(in, q.listing);
        break;
    case Query::Jump:
        get(in, q.listing);
        q.letter = in.i32();
        q.count = in.i32();
        break;
    case Query::IndexOf:
        get(in, q.listing);
        q.kind = enum_of<Kind>(in, kKinds);
        q.id = in.i64();
        break;
    case Query::Pinned:
    case Query::Deleting:
        q.kind = enum_of<Kind>(in, kKinds);
        q.id = in.i64();
        break;
    case Query::Info:
    case Query::Ids:
    case Query::ArtOf:
    case Query::Favorite:
    case Query::Offset:
    case Query::LyricText:
    case Query::DeleteOffer:
    case Query::Artist:
    case Query::ChapterOffer:
        q.id = in.i64();
        break;
    }
    return in.ok();
}

std::vector<uint8_t> encode(const Out& m)
{
    Writer o;
    put(o, m);
    return std::move(o.bytes());
}

std::vector<uint8_t> encode(const State& s)
{
    Writer o;
    put(o, s);
    return std::move(o.bytes());
}

std::vector<uint8_t> encode(const std::vector<Item>& items)
{
    Writer o;
    o.i32(int32_t(items.size()));
    for (const Item& i : items)
        put(o, i);
    return std::move(o.bytes());
}

std::vector<uint8_t> encode(const Answer& a)
{
    Writer o;
    put(o, a);
    return std::move(o.bytes());
}

std::vector<uint8_t> encode(const Listing& l)
{
    Writer o;
    put(o, l);
    return std::move(o.bytes());
}

std::vector<uint8_t> encode(const Reply& r)
{
    Writer o;
    put(o, r);
    return std::move(o.bytes());
}

void put(Writer& o, const RouteAnswer& a)
{
    o.flag(a.ok);
    o.i32(int32_t(a.enc));
    o.i32(a.device);
    o.i32(int32_t(a.fmt.enc));
    o.i32(a.fmt.rate);
    o.i32(a.fmt.channels);
}

bool get(Reader& in, RouteAnswer& a)
{
    a = RouteAnswer{};
    a.ok = in.flag();
    a.enc = RouteEnc(in.tag(4));
    a.device = in.i32();
    a.fmt.enc = RouteEnc(in.tag(4));
    a.fmt.rate = in.i32();
    a.fmt.channels = in.i32();
    return in.ok();
}

std::vector<uint8_t> encode(const RouteAnswer& a)
{
    Writer o;
    put(o, a);
    return std::move(o.bytes());
}

std::vector<uint8_t> encode(const Plays& p)
{
    Writer o;
    o.i64(p.log);
    o.flag(p.more);
    o.i32(int32_t(p.plays.size()));
    for (const Play& e : p.plays) {
        o.i64(e.seq);
        o.flag(e.start_s.on);
        if (e.start_s.on)
            o.i64(e.start_s.v);
        o.flag(e.zone_s.on);
        if (e.zone_s.on)
            o.i32(e.zone_s.v);
        o.i64(e.dur_ms);
        o.i32(e.track_no);
        o.str(e.title);
        o.str(e.artist);
        o.str(e.album);
        o.str(e.album_artist);
        o.i32(int32_t(e.artists.size()));
        for (const std::string& a : e.artists)
            o.str(a);
        o.i32(int32_t(e.mbids.size()));
        for (const std::string& m : e.mbids)
            o.str(m);
    }
    return std::move(o.bytes());
}

std::vector<uint8_t> encode(const PhotoArtists& p)
{
    Writer o;
    o.i32(int32_t(p.artists.size()));
    for (const PhotoArtist& a : p.artists) {
        o.str(a.name);
        o.str(a.mbid);
        o.i64(a.key);
        o.flag(a.card.on);
        if (a.card.on) {
            const PhotoCard& c = a.card.v;
            o.i64(c.root);
            o.i32(c.tier);
            o.i64(c.size);
            o.i64(c.mtime);
            o.i64(c.crc);
            o.i32(c.fx);
            o.i32(c.fy);
            o.str(c.name);
            o.str(c.source);
            o.str(c.credit);
        }
        o.str(a.skipped);
    }
    o.i32(int32_t(p.stores.size()));
    for (const PhotoStore& s : p.stores) {
        o.i64(s.root);
        o.str(s.word);
    }
    return std::move(o.bytes());
}

std::vector<uint8_t> encode(const PhotoCredits& p)
{
    Writer o;
    o.i32(int32_t(p.rows.size()));
    for (const PhotoCredit& c : p.rows) {
        o.str(c.name);
        o.str(c.source);
        o.str(c.credit);
    }
    o.i32(int32_t(p.stores.size()));
    for (const PhotoStore& s : p.stores) {
        o.i64(s.root);
        o.str(s.word);
    }
    return std::move(o.bytes());
}

bool decode(const uint8_t* p, size_t n, Call& c)
{
    Reader in(p, n);
    return get(in, c) && in.done();
}

bool decode(const uint8_t* p, size_t n, Query& q)
{
    Reader in(p, n);
    return get(in, q) && in.done();
}

bool decode(const uint8_t* p, size_t n, ArtRef& r)
{
    Reader in(p, n);
    return get(in, r) && in.done();
}

bool decode(const uint8_t* p, size_t n, Listing& l)
{
    Reader in(p, n);
    return get(in, l) && in.done();
}

bool decode(const uint8_t* p, size_t n, RouteAnswer& a)
{
    Reader in(p, n);
    return get(in, a) && in.done();
}

}
