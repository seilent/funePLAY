#include "core.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <new>
#include <poll.h>
#include <pthread.h>
#include <sys/eventfd.h>
#include <sys/syscall.h>
#include <unistd.h>
#ifdef FP_ENGINE_LOG
#include <cctype>
#endif

#include "../funeos/player/audio/src/decoder.h"
#include "../funeos/player/audio/src/dsdrate.h"
#include "../funeos/player/audio/src/eq.h"
#include "../funeos/player/audio/src/state.h"
#include "../funeos/player/core/log.h"
#include "../funeos/player/lib/tags.h"
#include "../funeos/player/lib/util.h"
#include "tokens_android.h"
#include "usb/uac_ctl.h"
#include "volcurve.h"

namespace fp {

namespace {

constexpr int64_t kNsPerMs = 1000000;
constexpr char kQueueFile[] = "queue.bin";
constexpr char kStateFile[] = "state.json";
constexpr char kIdsFile[] = "queue.ids";
constexpr char kSoundFile[] = "sound.bin";
constexpr char kPlayFile[] = "play.bin";
constexpr char kNoBoot[] = "-";
constexpr size_t kStateCap = 4096;
constexpr char kDecodeFailed[] = "decode failed";
constexpr char kReadFailed[] = "read failed";
constexpr char kMissing[] = "missing";
constexpr char kLoading[] = "library loading";
constexpr char kDopNotOffered[] = "dop not offered";
constexpr uint32_t kDsd64Rate = 2822400;
constexpr uint32_t kDsdFamily = 44100;
constexpr int64_t kStepBackMs = 5000;
constexpr int64_t kStepAfterMs = 600000;
constexpr int64_t kMaxSkipMs = 24 * 60 * 60000;
constexpr int32_t kSpeedPct[] = {75, 100, 125, 150, 175, 200};

bool root_of(const std::string& path, uint32_t& root, std::string& rel)
{
    size_t i = 1;
    while (i < path.size() && path[i] >= '0' && path[i] <= '9')
        i++;
    if (path.size() < 2 || path[0] != 'r' || i == 1 || i > 10 || i >= path.size() || path[i] != '/')
        return false;
    root = uint32_t(std::stoul(path.substr(1, i - 1)));
    rel = path.substr(i + 1);
    return true;
}

bool card_rel(const std::string& rel)
{
    return !rel.empty() && rel[0] != '/' && rel[0] != '.' && rel.find("/.") == std::string::npos;
}

w::Reply unlisted(ListingTracks t, int64_t gen)
{
    return t == ListingTracks::Refused ? w::Reply::failed(w::Fault::Refused, "") : w::Reply::expired(gen);
}

uint32_t target_tracks(const View& v, w::Kind kind, int64_t id, std::vector<uint32_t>& out)
{
    const fd::Snapshot& s = v.snap();
    uint32_t album = fd::kNone;
    if (kind == w::Kind::Song) {
        uint32_t t = v.track_of(uint64_t(id));
        if (t != fd::kNone)
            out.push_back(t);
    } else if (kind == w::Kind::Album) {
        album = v.album_of(uint64_t(id));
        for (uint32_t j = 0; album != fd::kNone && j < s.album(album).count; j++)
            out.push_back(s.album_track(s.album(album).first + j));
    }
    return album;
}

const char* usb_reason(const std::string& why)
{
    for (const char* x : {kNoDac, kNoPermission, kDacError, kDopChanged, kNotOffered})
        if (why == x)
            return x;
    return kDacError;
}

Enc enc_of(w::RouteEnc e)
{
    return e == w::RouteEnc::I16 ? Enc::I16 : e == w::RouteEnc::I24Packed ? Enc::I24Packed : Enc::I32;
}

int replay_gain(const fd::LibTrack& t, w::ReplayGain mode, int preamp)
{
    if (mode == w::ReplayGain::Off || t.depth == 1)
        return 0;
    bool album = mode == w::ReplayGain::Album ? t.album_gain != fd::kNoGain : t.track_gain == fd::kNoGain;
    int g = album ? t.album_gain : t.track_gain;
    int peak = album ? t.album_peak : t.track_peak;
    if (g == fd::kNoGain)
        return 0;
    return std::min(g + preamp,
                    int(std::floor(-2000.0 * std::log10(double(peak ? peak : fd::kPeakOne) / fd::kPeakOne))));
}

int tube_steps(double ref, int applied)
{
    return int(std::max(-4.0, std::min(4.0, std::round((ref - applied) / (2000.0 * std::log10(2.0))))));
}

int tube_offset(const fd::LibTrack& t, w::ReplayGain mode)
{
    bool album = mode == w::ReplayGain::Album ? t.album_gain != fd::kNoGain : t.track_gain == fd::kNoGain;
    int g = album ? t.album_gain : t.track_gain;
    return g == fd::kNoGain ? fa::kTubeUntagged : tube_steps(g, replay_gain(t, mode, 0));
}

bool album_continues(const fd::LibTrack& a, const fd::LibTrack& b, const char* title)
{
    return a.album == b.album && title && *title && strcmp(title, fd::kUnknownAlbum) && a.disc_no == b.disc_no &&
           a.track_no && b.track_no == a.track_no + 1;
}

bool resolves_library(w::Call::Tag t)
{
    switch (t) {
    case w::Call::Play:
    case w::Call::PlayListing:
    case w::Call::Enqueue:
    case w::Call::EnqueueListing:
    case w::Call::PlayNext:
    case w::Call::PlayNextListing:
    case w::Call::Pin:
    case w::Call::Unpin:
    case w::Call::ToggleFavorite:
    case w::Call::CreatePlaylist:
    case w::Call::PlaylistAdd:
    case w::Call::PlaylistRemove:
    case w::Call::PlaylistMove:
    case w::Call::FavoritesAdd:
    case w::Call::FavoritesRemove:
    case w::Call::FavoritesMove:
    case w::Call::Delete:
    case w::Call::Request:
        return true;
    case w::Call::Toggle:
    case w::Call::Pause:
    case w::Call::Resume:
    case w::Call::Next:
    case w::Call::Prev:
    case w::Call::Seek:
    case w::Call::Stop:
    case w::Call::Move:
    case w::Call::Remove:
    case w::Call::PlayAt:
    case w::Call::PlayNextAt:
    case w::Call::Clear:
    case w::Call::Shuffle:
    case w::Call::SetRepeat:
    case w::Call::AddRoot:
    case w::Call::RemoveRoot:
    case w::Call::Rescan:
    case w::Call::Rebuild:
    case w::Call::DeletePlaylist:
    case w::Call::Update:
    case w::Call::SetVolume:
    case w::Call::SetOffset:
    case w::Call::SetVolumePercent:
    case w::Call::StepVolume:
    case w::Call::SetDop:
    case w::Call::EqOn:
    case w::Call::EqPick:
    case w::Call::EqPreamp:
    case w::Call::EqFilterSet:
    case w::Call::EqAdd:
    case w::Call::EqRemove:
    case w::Call::EqSave:
    case w::Call::EqReset:
    case w::Call::EqDelete:
    case w::Call::EqImport:
    case w::Call::SetPlay:
    case w::Call::EqUpdate:
    case w::Call::EqExport:
    case w::Call::EqRename:
    case w::Call::PlaylistRename:
    case w::Call::Commit:
    case w::Call::Veto:
    case w::Call::EqMark:
    case w::Call::EqRestore:
    case w::Call::Skip:
    case w::Call::Speed:
    case w::Call::Spot:
    case w::Call::SetArtists:
        return false;
    }
    return false;
}

bool play_ok(const w::PlayPrefs& p)
{
    int32_t through = int32_t(p.through);
    int32_t resume = int32_t(p.resume);
    if (through < 0 || through > int32_t(w::Through::Library) || resume < 0 ||
        resume > int32_t(w::ResumeMode::Position))
        return false;
    if (p.list.on && p.list.v.tag != w::Listing::PlaylistTracks && p.list.v.tag != w::Listing::Favorites)
        return false;
    return p.through != w::Through::Playlist || p.list.on;
}

const char* resume_word(w::ResumeMode m)
{
    switch (m) {
    case w::ResumeMode::Off:
        return "off";
    case w::ResumeMode::Track:
        return "track";
    case w::ResumeMode::Position:
        return "position";
    }
    return "position";
}

const char* output_word(w::Output o)
{
    switch (o) {
    case w::Output::System:
        return "android";
    case w::Output::BitPerfect:
        return "bit perfect";
    case w::Output::Usb:
        return "usb direct";
    }
    return "android";
}

void log_output(w::Output from, w::Output to, const char* cause)
{
    fd::log_info("funeplayer: output %s to %s, %s\n", output_word(from), output_word(to), cause);
}

std::string addr_tail(const std::string& a)
{
    size_t last = a.rfind(':');
    size_t cut = last == std::string::npos || last == 0 ? std::string::npos : a.rfind(':', last - 1);
    std::string tail = cut == std::string::npos ? std::string() : a.substr(cut + 1);
    return tail.size() == 5 && tail[2] == ':' ? tail : std::string("none");
}

#ifdef FP_ENGINE_LOG
const char* addr_form(const std::string& a)
{
    if (a.empty())
        return "none";
    bool hex = a.size() == 17;
    for (size_t i = 0; hex && i < a.size(); i++)
        hex = i % 3 == 2 ? a[i] == ':' : std::isxdigit(static_cast<unsigned char>(a[i])) != 0;
    return hex ? "12 hex" : "other";
}
#endif

bool pass_event(const w::Out& m)
{
    return m.tag == w::Out::Evented && (m.event.tag == w::Event::Started || m.event.tag == w::Event::Ended ||
                                        m.event.tag == w::Event::Failed);
}

std::string hex(const std::vector<uint8_t>& b)
{
    static const char kDigits[] = "0123456789abcdef";
    std::string s;
    for (uint8_t v : b) {
        s.push_back(kDigits[v >> 4]);
        s.push_back(kDigits[v & 15]);
    }
    return s;
}

bool unhex(const std::string& s, std::vector<uint8_t>& out)
{
    auto digit = [](char c) {
        return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
    };
    out.clear();
    if (s.size() % 2)
        return false;
    for (size_t i = 0; i < s.size(); i += 2) {
        int hi = digit(s[i]), lo = digit(s[i + 1]);
        if (hi < 0 || lo < 0)
            return false;
        out.push_back(uint8_t(hi * 16 + lo));
    }
    return true;
}

std::vector<uint8_t> text_bytes(const std::string& s)
{
    return std::vector<uint8_t>(s.begin(), s.end());
}

bool wall_year_ok(int64_t wall)
{
    std::tm w{};
    time_t ws = time_t(wall);
    gmtime_r(&ws, &w);
    return w.tm_year + 1900 >= (fd::tok::settings_clockYearMin >> 16);
}

int64_t wall_now()
{
    return int64_t(time(nullptr));
}

bool book_origin(const std::string& tag)
{
    std::vector<uint8_t> raw;
    w::Listing l;
    return !tag.empty() && unhex(tag, raw) && w::decode(raw.data(), raw.size(), l) &&
           l.tag == w::Listing::AlbumTracks;
}

bool chapter_of(const fd::Snapshot& s, uint32_t t, uint32_t& album)
{
    if (t >= s.tracks() || !s.track(t).kind || s.track(t).album >= s.albums())
        return false;
    album = s.track(t).album;
    return true;
}

std::vector<uint32_t> chapters(const fd::Snapshot& s, uint32_t album)
{
    const fd::LibAlbum& a = s.album(album);
    uint32_t n = a.count;
    std::vector<uint32_t> out(n);
    for (uint32_t j = 0; j < n; j++)
        out[j] = s.album_track(a.first + j);
    return out;
}

bool locate(const fd::Snapshot& s, const std::vector<uint32_t>& all, const BookSpot& b, uint32_t& index, uint32_t& ms,
            bool* unread)
{
    fd::PathRec pr;
    uint32_t last = fd::kNone, file = fd::kNone;
    bool same = false, bad = false;
    if (unread)
        *unread = false;
    for (int pass = 0; pass < 2 && file == fd::kNone && !bad; pass++) {
        last = fd::kNone;
        for (uint32_t j = 0; j < all.size() && file == fd::kNone; j++) {
            const fd::LibTrack& tr = s.track(all[j]);
            if (tr.path == last)
                continue;
            last = tr.path;
            if (!s.path(all[j], pr)) {
                bad = true;
                continue;
            }
            bool size = uint64_t(pr.size) == b.size && pr.mtime == b.mtime;
            if (pass == 0 ? fd::hash64(pr.path) == b.path : size && fd::hash64(fd::base_of(pr.path)) == b.base) {
                file = tr.path;
                same = size;
            }
        }
    }
    if (bad && file == fd::kNone) {
        if (unread)
            *unread = true;
        return false;
    }
    if (file != fd::kNone && same) {
        uint32_t hit = fd::kNone;
        for (uint32_t j = 0; j < all.size(); j++) {
            const fd::LibTrack& tr = s.track(all[j]);
            bool later = hit == fd::kNone || tr.begin_ms >= s.track(all[hit]).begin_ms;
            if (tr.path == file && tr.begin_ms <= b.file_ms && later)
                hit = j;
        }
        if (hit != fd::kNone) {
            const fd::LibTrack& tr = s.track(all[hit]);
            index = hit;
            ms = std::min(b.file_ms - tr.begin_ms, tr.dur_ms);
            return true;
        }
    }
    uint64_t at = 0;
    for (uint32_t j = 0; j < all.size(); j++) {
        uint32_t d = s.track(all[j]).dur_ms;
        if (b.book_ms < at + d) {
            index = j;
            ms = uint32_t(b.book_ms - at);
            return true;
        }
        at += d;
    }
    return false;
}

int bits_of(fa::OutFormat f)
{
    return f == fa::OutFormat::S16 ? 16 : f == fa::OutFormat::S24 ? 24 : 32;
}

ShelfConfig shelf_config(const CoreConfig& c)
{
    ShelfConfig s;
    s.dir = c.files;
    s.cache = c.cache;
    s.tree = c.tree;
    s.fs = c.fs;
    s.remover = c.remover;
    s.card = c.card;
    s.lease_ms = c.lease_ms;
    s.clock = c.clock;
    CoreHost* host = c.host;
    if (host) {
        s.open = [host](const std::string& path) { return host->open(path); };
        s.scale = [host](int fd, int64_t offset, int64_t length, int side, std::vector<uint8_t>& out) {
            return host->scale(fd, offset, length, side, out);
        };
    }
    s.drop_root = c.drop_root;
    s.photo_card = c.photo_card;
    s.photo_fetched = c.photo_fetched;
    s.roots = c.roots;
    return s;
}

EqStoreConfig eq_config(const CoreConfig& c, std::function<void()> wake)
{
    EqStoreConfig e;
    e.dir = c.files;
    e.cap = fd::tok::eq_profilesMax >> 16;
    e.wake = std::move(wake);
    e.fit = c.eq_fit;
    e.scan = c.eq_scan;
    return e;
}

int slot_of(const w::Call& c) { return c.correction ? eq_correction_slot(c.out) : c.out; }

EqFilter eq_filter(const w::EqFilter& f)
{
    return {fa::BandType(uint8_t(f.type)), f.milli_hz, f.gain10, f.q100};
}

w::EqView eq_view(const EqStore& s, int slot, int out)
{
    w::EqView v;
    v.on = s.on(slot);
    v.key = s.key(slot);
    if (slot == kEqHeadphones)
        v.presets = s.presets();
    if (const EqCurve* c = s.shown(slot)) {
        w::EqCurve shown;
        shown.preamp10 = c->preamp10;
        for (const EqFilter& f : c->filters)
            shown.filters.push_back({w::EqFilterType(int32_t(f.type)), f.milli_hz, f.gain10, f.q100});
        v.shown = shown;
    }
    v.missing = s.missing(slot);
    const EqLevels& l = s.levels(slot % kEqOutputs);
    v.levels.level = l.level;
    v.levels.rate = int32_t(l.rate);
    v.levels.dsd = l.dsd;
    v.levels.dop = l.dop;
    v.levels.dop_trim = l.dop_trim;
    if (l.has_peak)
        v.levels.peak10 = l.peak10;
    if (l.has_preamp)
        v.levels.preamp10 = l.preamp10;
    if (l.has_alone)
        v.levels.alone_peak10 = l.alone_peak10;
    v.levels.corrected = l.corrected;
    std::string origin = s.origin(slot);
    if (!origin.empty())
        v.origin = origin;
    if (s.fit_from() == slot)
        v.importing = s.fit_name();
    v.playing = slot % kEqOutputs == out;
    if (slot == kEqBtCorrection && !s.headset().empty()) {
        if (!s.headset_name().empty())
            v.headset = s.headset_name();
        v.target = s.target();
        v.default_key = s.default_key();
        if (s.following())
            v.key = kEqDefault;
    }
    return v;
}

w::Reply eq_reply(const EqResult& r)
{
    w::Opt<std::string> name, text;
    if (!r.name.empty())
        name = r.name;
    if (!r.text.empty())
        text = r.text;
    return w::Reply::eq(r.answer, name, r.log, text);
}

}

Router::Router(CoreHost* host, AAudioSink& sink, std::function<int64_t()> now_ms)
    : host_(host), sink_(sink), now_ms_(std::move(now_ms))
{
}

Router::~Router()
{
    stop();
}

void Router::start()
{
    for (Lane* lane : {&audio_, &dac_}) {
        if (lane->th.joinable())
            continue;
        {
            std::lock_guard<std::mutex> l(lane->mu);
            lane->quit = false;
        }
        lane->th = std::thread([this, lane]() { run(*lane); });
        pthread_setname_np(lane->th.native_handle(), lane == &audio_ ? "fp-route" : "fp-dac");
    }
}

void Router::stop()
{
    for (Lane* lane : {&audio_, &dac_}) {
        {
            std::lock_guard<std::mutex> l(lane->mu);
            lane->quit = true;
        }
        lane->cv.notify_all();
        if (lane->th.joinable())
            lane->th.join();
    }
}

void Router::post(Lane& lane, Job j)
{
    {
        std::lock_guard<std::mutex> l(lane.mu);
        lane.jobs.push_back(std::move(j));
    }
    lane.cv.notify_all();
}

uint64_t Router::ask(const RouteReq& r)
{
    asks_++;
    uint64_t t;
    {
        std::lock_guard<std::mutex> l(audio_.mu);
        t = next_++;
        Job j;
        j.kind = Kind::Ask;
        j.ticket = t;
        j.req = r;
        audio_.jobs.push_back(std::move(j));
    }
    audio_.cv.notify_all();
    return t;
}

Router::Wait Router::poll(uint64_t ticket, w::RouteAnswer& a, int64_t& started)
{
    std::lock_guard<std::mutex> l(audio_.mu);
    auto it = answers_.find(ticket);
    if (it != answers_.end()) {
        a = it->second;
        return Wait::Done;
    }
    auto at = started_.find(ticket);
    if (at == started_.end())
        return Wait::Queued;
    started = at->second;
    return Wait::Running;
}

void Router::drop(uint64_t ticket)
{
    std::lock_guard<std::mutex> l(audio_.mu);
    answers_.erase(ticket);
    started_.erase(ticket);
    audio_.jobs.erase(std::remove_if(audio_.jobs.begin(), audio_.jobs.end(),
                                     [&](const Job& j) { return j.kind == Kind::Ask && j.ticket == ticket; }),
                      audio_.jobs.end());
    if (busy_ == ticket)
        dropped_.push_back(ticket);
}

void Router::clear(bool always)
{
    clears_++;
    {
        std::lock_guard<std::mutex> l(audio_.mu);
        held_.fast = false;
        Job j;
        j.kind = Kind::Clear;
        j.always = always;
        audio_.jobs.push_back(std::move(j));
    }
    audio_.cv.notify_all();
}

void Router::added()
{
    Job j;
    j.kind = Kind::Added;
    post(audio_, std::move(j));
}

void Router::dac(std::function<void()> job)
{
    Job j;
    j.kind = Kind::Run;
    j.run = std::move(job);
    post(dac_, std::move(j));
}

std::shared_ptr<std::atomic<bool>> Router::cap(int pct, int32_t opened)
{
    auto done = std::make_shared<std::atomic<bool>>(false);
    Job j;
    j.kind = Kind::Run;
    j.run = [this, pct, opened, done]() {
        if (host_)
            host_->stream_at_most(pct, opened);
        done->store(true);
        sink_.signal();
    };
    post(audio_, std::move(j));
    return done;
}

void Router::set_stream(int pct)
{
    Job j;
    j.kind = Kind::Run;
    j.run = [this, pct]() {
        if (host_)
            host_->stream_set(pct);
    };
    post(audio_, std::move(j));
}

bool Router::fast(const fa::PcmFormat& f, w::RouteAnswer& a)
{
    std::lock_guard<std::mutex> l(audio_.mu);
    const fa::PcmFormat& h = held_.fmt;
    if (!held_.on || !held_.fast || h.rate != f.rate || h.channels != f.channels || h.bits != f.bits || h.pad != f.pad)
        return false;
    a = held_.a;
    return true;
}

void Router::unfast()
{
    std::lock_guard<std::mutex> l(audio_.mu);
    held_.fast = false;
}

bool Router::stuck()
{
    std::lock_guard<std::mutex> l(audio_.mu);
    return audio_.busy_since >= 0 && now_ms_() - audio_.busy_since >= kHostCallMs;
}

void Router::tag()
{
    sink_.set_reroute(true);
    untag_at_ = -1;
}

void Router::route(Job& j, std::unique_lock<std::mutex>& l)
{
    started_[j.ticket] = now_ms_();
    busy_ = j.ticket;
    held_.fast = false;
    tag();
    audio_.busy_since = now_ms_();
    l.unlock();
    w::RouteAnswer a;
    if (host_)
        host_->route(j.req, a);
    else
        a.ok = true;
    l.lock();
    audio_.busy_since = -1;
    busy_ = 0;
    untag_at_ = now_ms_() + kRerouteTagMs;
    started_.erase(j.ticket);
    held_ = Held{};
    if (a.ok && a.enc != w::RouteEnc::None && j.req.route == Route::BitPerfect) {
        held_.on = held_.fast = true;
        held_.fmt = j.req.fmt;
        held_.a = a;
    }
    auto gone = std::find(dropped_.begin(), dropped_.end(), j.ticket);
    if (gone == dropped_.end()) {
        answers_[j.ticket] = a;
    } else {
        dropped_.erase(gone);
        if (held_.on) {
            held_.fast = false;
            clears_++;
            Job c;
            c.kind = Kind::Clear;
            audio_.jobs.push_front(std::move(c));
        }
    }
    l.unlock();
    sink_.signal();
    l.lock();
}

void Router::unroute(const Job& j, std::unique_lock<std::mutex>& l)
{
    if (!held_.on && !j.always)
        return;
    held_ = Held{};
    tag();
    audio_.busy_since = now_ms_();
    l.unlock();
    if (host_)
        host_->clear_route();
    l.lock();
    audio_.busy_since = -1;
    untag_at_ = now_ms_() + kRerouteTagMs;
}

void Router::run(Lane& lane)
{
    bool audio = &lane == &audio_;
    std::unique_lock<std::mutex> l(lane.mu);
    while (!lane.quit) {
        if (audio && untag_at_ >= 0 && now_ms_() >= untag_at_) {
            untag_at_ = -1;
            sink_.set_reroute(false);
        }
        if (lane.jobs.empty()) {
            if (audio && untag_at_ >= 0)
                lane.cv.wait_for(l, std::chrono::milliseconds(std::max<int64_t>(1, untag_at_ - now_ms_())));
            else
                lane.cv.wait(l);
            continue;
        }
        Job j = std::move(lane.jobs.front());
        lane.jobs.pop_front();
        switch (j.kind) {
        case Kind::Ask:
            route(j, l);
            break;
        case Kind::Clear:
            unroute(j, l);
            break;
        case Kind::Added:
            sink_.set_reroute(true);
            untag_at_ = now_ms_() + kRerouteTagMs;
            break;
        case Kind::Run:
            lane.busy_since = now_ms_();
            l.unlock();
            j.run();
            l.lock();
            lane.busy_since = -1;
            break;
        }
    }
}

void Gate::abort()
{
    aborted_ = true;
    primary_.abort();
    if (slot_)
        slot_->signal();
}

bool Gate::stopping() const
{
    const std::atomic<bool>* q = quit_.load();
    return aborted_.load() || (q && q->load());
}

bool Gate::fail(const FailRecord& f)
{
    {
        std::lock_guard<std::mutex> l(fail_mu_);
        if (fails_.size() >= kFailsKept)
            fails_.pop_front();
        fails_.push_back(f);
    }
    failed_++;
    return false;
}

void Gate::clear_fails()
{
    std::lock_guard<std::mutex> l(fail_mu_);
    fails_.clear();
}

bool Gate::pop(const fa::PcmFormat& fmt, FailRecord& out)
{
    std::lock_guard<std::mutex> l(fail_mu_);
    for (auto it = fails_.begin(); it != fails_.end(); ++it) {
        const fa::PcmFormat& f = it->fmt;
        if (f.rate == fmt.rate && f.channels == fmt.channels && f.bytes == fmt.bytes && f.bits == fmt.bits &&
            f.pad == fmt.pad) {
            out = *it;
            fails_.erase(fails_.begin(), it + 1);
            return true;
        }
    }
    return false;
}

bool Gate::hold(const fa::PcmFormat& in, FailRecord& f)
{
    if (!slot_ || !slot_->usable()) {
        f.why = kNoDac;
        return false;
    }
    if (slot_->stuck(kHostCallMs)) {
        f.timed = true;
        return false;
    }
    uint64_t id = slot_->hold();
    if (!id)
        return true;
    asking_ = true;
    int64_t cap = router_.now() + kRouteCapMs;
    auto settled = [&]() {
        int64_t at = -1;
        std::string why;
        DacSlot::Wait w = slot_->poll(id, at, why);
        return w == DacSlot::Wait::Ready || w == DacSlot::Wait::Failed || stopping();
    };
    for (;;) {
        int64_t started = -1;
        std::string why;
        DacSlot::Wait w = slot_->poll(id, started, why);
        if (w == DacSlot::Wait::Ready)
            break;
        if (w == DacSlot::Wait::Failed) {
            asking_ = false;
            f.why = usb_reason(why);
            return false;
        }
        if (stopping()) {
            asking_ = false;
            return false;
        }
        int64_t until = started >= 0 ? std::min(cap, started + kHoldWaitMs) : cap;
        int64_t left = until - router_.now();
        if (left <= 0) {
            asking_ = false;
            f.timed = true;
            return false;
        }
        slot_->wait_for(settled, std::min<int64_t>(left, kRouteSliceMs) * kNsPerMs);
    }
    asking_ = false;
    bool dop = in.pad & fa::kDopFlag;
    int cls = fa::dsd_class(in);
    if (dop_ && (dop || cls)) {
        bool could = dop || (in.rate % kDsdFamily == 0 && fa::dop_rate(kDsd64Rate << (cls - 1)) != 0);
        if (dop != (could && dop_->load())) {
            f.why = kDopChanged;
            return false;
        }
    }
    return true;
}

bool Gate::ask(const fa::PcmFormat& in, Route route, w::RouteAnswer& a, FailRecord& f)
{
    if (router_.fast(in, a))
        return true;
    if (router_.stuck()) {
        f.timed = true;
        return false;
    }
    RouteReq r;
    r.route = route;
    r.fmt = in;
    uint64_t t = router_.ask(r);
    asking_ = true;
    auto stop = [this]() {
        const std::atomic<bool>* q = quit_.load();
        return aborted_.load() || (q && q->load());
    };
    auto done = [&]() {
        w::RouteAnswer x;
        int64_t started = -1;
        return router_.poll(t, x, started) == Router::Wait::Done;
    };
    int64_t cap = router_.now() + kRouteCapMs;
    bool got = false;
    for (;;) {
        int64_t started = -1;
        got = router_.poll(t, a, started) == Router::Wait::Done;
        if (got || stop())
            break;
        int64_t until = started >= 0 ? std::min(cap, started + kRouteTimeoutMs) : cap;
        int64_t left = until - router_.now();
        if (left <= 0)
            break;
        primary_.wait_for([&]() { return done() || stop(); }, std::min<int64_t>(left, kRouteSliceMs) * kNsPerMs);
    }
    router_.drop(t);
    asking_ = false;
    if (!got) {
        if (!stop())
            f.timed = true;
        return false;
    }
    if (!a.ok && route == Route::System)
        f.sink = kRouteRefused;
    return a.ok;
}

bool Gate::open(const fa::PcmFormat& in, fa::SinkInfo& info, const fa::SinkRequest& req)
{
    bit_perfect_ = false;
    refused_ = false;
    FailRecord f;
    f.fmt = in;
    if (aborted_)
        return fail(f);
    Route route = want_.load();
    bool usb = route == Route::Usb;
    bool asked = route == Route::BitPerfect;
    opened_ = asked;
    auto shut = [&]() {
        opened_ = false;
        if (clear_.exchange(false))
            router_.clear();
        return fail(f);
    };
    if (!usb && settle_) {
        f.held_back = true;
        return shut();
    }
    w::RouteAnswer a;
    if (asked) {
        if (!ask(in, route, a, f))
            return shut();
        primary_.set_route_enc(a.enc != w::RouteEnc::None, enc_of(a.enc));
    } else if (system_ask_ && !usb && !ask(in, route, a, f)) {
        return shut();
    }
    if (usb && !hold(in, f))
        return shut();
    if (!route_.open(in, info, req)) {
        f.sink = usb && usb_ ? usb_->error() : primary_.error();
        refused_ = route_.open_refused();
        return shut();
    }
    int32_t check = check_.load();
    if (!usb && check != kNoCheck) {
        if (check < 0 || primary_.device() != check) {
            route_.close();
            f.replug = true;
            return shut();
        }
        check_.compare_exchange_strong(check, kNoCheck);
    }
    int once = usb ? -1 : cap_.exchange(-1);
    int cap = std::min(once < 0 ? 100 : once, max_.load());
    if (!usb && !asked && cap < 100 && !primary_.named()) {
        auto done = router_.cap(cap, primary_.device());
        int64_t until = router_.now() + kRouteTimeoutMs;
        for (;;) {
            int64_t left = until - router_.now();
            if (done->load() || stopping() || left <= 0)
                break;
            primary_.wait_for([&]() { return done->load() || stopping(); },
                              std::min<int64_t>(left, kRouteSliceMs) * kNsPerMs);
        }
        if (!done->load() && !stopping())
            fd::log_info("funeplayer: stream cap timed out\n");
    }
    if (asked && a.enc != w::RouteEnc::None) {
        bool same = a.fmt.enc != w::RouteEnc::None && primary_.device() == a.device &&
                    primary_.encoding() == enc_of(a.fmt.enc) && int32_t(primary_.out_rate()) == a.fmt.rate &&
                    int32_t(primary_.channels()) == a.fmt.channels;
        bit_perfect_ = same;
        if (!same)
            router_.unfast();
    }
    return true;
}

void Gate::close()
{
    route_.close();
    opened_ = false;
    if (clear_.exchange(false))
        router_.clear();
}

void Gate::clear_at_close()
{
    clear_ = true;
    if (!opened_.load() && clear_.exchange(false))
        router_.clear();
}

void Outbox::put(w::Out m)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        if (closed_)
            return;
        bool merged = false;
        if (m.tag == w::Out::Stated)
            for (w::Out& x : q_)
                if (x.tag == w::Out::Stated) {
                    x.state = std::move(m.state);
                    merged = true;
                    break;
                }
        if (m.tag == w::Out::Changed)
            for (w::Out& x : q_)
                if (x.tag == w::Out::Changed && x.item.tag == m.item.tag) {
                    x.item = std::move(m.item);
                    merged = true;
                    break;
                }
        if (pass_event(m))
            for (auto it = q_.end(); it != q_.begin();) {
                --it;
                if (it->tag != w::Out::Evented)
                    continue;
                if (!pass_event(*it) || it->event.track != m.event.track)
                    break;
                if (it->event.tag == m.event.tag) {
                    m.skipped += it->skipped;
                    q_.erase(it);
                    events_--;
                    break;
                }
            }
        if (!merged) {
            if (m.tag == w::Out::Evented && events_ >= kEventsKept) {
                for (auto it = q_.begin(); it != q_.end(); ++it)
                    if (it->tag == w::Out::Evented) {
                        int32_t gap = it->skipped + 1;
                        it = q_.erase(it);
                        events_--;
                        auto next = std::find_if(it, q_.end(), [](const w::Out& x) { return x.tag == w::Out::Evented; });
                        (next == q_.end() ? m : *next).skipped += gap;
                        break;
                    }
            }
            if (m.tag == w::Out::Evented)
                events_++;
            q_.push_back(std::move(m));
        }
    }
    cv_.notify_one();
}

bool Outbox::take(w::Out& m)
{
    std::unique_lock<std::mutex> l(mu_);
    cv_.wait(l, [this]() { return closed_ || !q_.empty(); });
    if (q_.empty())
        return false;
    m = std::move(q_.front());
    q_.pop_front();
    if (m.tag == w::Out::Evented)
        events_--;
    return true;
}

void Outbox::close()
{
    {
        std::lock_guard<std::mutex> l(mu_);
        closed_ = true;
    }
    cv_.notify_all();
}

size_t Outbox::size()
{
    std::lock_guard<std::mutex> l(mu_);
    return q_.size();
}

size_t Outbox::passes()
{
    std::lock_guard<std::mutex> l(mu_);
    return size_t(std::count_if(q_.begin(), q_.end(), pass_event));
}

Core::Core(CoreConfig c)
    : c_(std::move(c)), shelf_(shelf_config(c_)), primary_(c_.stream()),
      slot_(c_.usb, [this](std::function<void()> job) { router_.dac(std::move(job)); },
            [this](DacNote n) { note(std::move(n)); }, [this]() { return now_ms(); }),
      usb_(slot_), route_(&primary_, &usb_), router_(c_.host, primary_, [this]() { return now_ms(); }),
      gate_(route_, primary_, router_, &slot_, &dop_now_, &usb_), eng_(&gate_, nullptr), q_(uint32_t(time(nullptr))),
      session_(&eng_, &q_), eq_(eq_config(c_, [this]() { wake(); })),
      del_(shelf_.remover(), [this]() { return shelf_.card_seq(); }, [this]() { wake(); })
{
    offers_ = c_.offers;
    primary_.set_keep_rate(c_.rate_policy == RatePolicy::Keep);
    gate_.set_system_ask(c_.system_ask);
    session_.set_gain([this](uint32_t row) { return gain_of(row); });
    session_.set_tube([this](uint32_t row) { return tube_of(row); });
    session_.set_speed([this](uint32_t row) { return speed_of(id_at_row(row)); });
    session_.set_gapless([this](uint32_t prev, uint32_t row) { return continues(prev, row); });
}

Core::~Core()
{
    stop();
}

int64_t Core::now_ms() const
{
    return c_.clock() / kNsPerMs;
}

bool Core::start()
{
    if (started_)
        return true;
    wake_fd_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (wake_fd_ < 0 || !fd::mkdirs(c_.files))
        return false;
    persist_.start();
    if (!shelf_.start(&persist_))
        return false;
    load_sound();
    newest_ = sound_.output == w::Output::Usb ? Newest::Usb : Newest::None;
    gate_.cap_all(sound_.max_volume);
    usb_.set_balance(sound_.balance);
    w::Output route = routed();
    set_route(route);
    route_dirty_ = false;
    dop_ = fd::board::kDop && dop_wanted();
    dop_now_ = dop_;
    eng_.set_dop(dop_);
    eng_.set_crossfade(uint32_t(std::max(0, sound_.crossfade_ms)));
    eng_.set_crossfeed(int(sound_.crossfeed));
    eng_.set_width(sound_.width);
    eng_.set_tube(int(sound_.tube));
    eq_.load();
    apply_eq();
    if (!eng_.start(0))
        return false;
    router_.start();
    router_.clear(true);
    slot_.reattach();
    if (route == w::Output::Usb)
        slot_.probe();
    if (sound_.output != w::Output::System && route == sound_.output) {
        echo_ = w::Output::System;
        echo_until_ = now_ms() + kRerouteTagMs;
    }
    bool fresh = load_play();
    boot_ = fresh;
    fd::log_info("funeplayer: boot %s, resume %s, %s\n", c_.boot.empty() ? "none" : c_.boot.c_str(),
                 resume_word(play_.resume), fresh ? "new boot" : "same boot");
    restore(fresh ? play_.resume : w::ResumeMode::Position);
    save_play();
    edited();
    started_ = true;
    rebase();
    sync();
    ctl_ = std::thread([this]() { ctl_main(); });
    pthread_setname_np(ctl_.native_handle(), "fp-ctl");
    return true;
}

void Core::stop()
{
    if (!started_)
        return;
    quit_ = true;
    wake();
    if (ctl_.joinable())
        ctl_.join();
    write_spot(-1, true);
    save_queue();
    save_state();
    save_play();
    eq_.stop();
    reply_eq();
    for (const DelBatch& b : del_.stop())
        reply_deleted(b);
    gate_.abort();
    primary_.abort();
    usb_.abort();
    eng_.stop();
    usb_.close();
    router_.stop();
    slot_.shutdown();
    shelf_.stop();
    persist_.stop();
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        flush_done_ = flush_posted_;
    }
    flush_cv_.notify_all();
    out_.close();
    if (wake_fd_ >= 0)
        ::close(wake_fd_);
    wake_fd_ = -1;
    started_ = false;
}

void Core::wake()
{
    if (wake_fd_ < 0)
        return;
    uint64_t one = 1;
    ssize_t n = ::write(wake_fd_, &one, sizeof one);
    (void)n;
}

void Core::post(int64_t id, w::Call c)
{
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        cmds_.push_back(Cmd{id, std::move(c)});
    }
    wake();
}

void Core::ejected(std::vector<uint32_t> roots)
{
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        vols_.push_back(Vol{true, std::move(roots)});
    }
    wake();
}

void Core::mounted(std::vector<uint32_t> roots)
{
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        vols_.push_back(Vol{false, std::move(roots)});
    }
    wake();
}

void Core::note(DacNote n)
{
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        notes_.push_back(std::move(n));
    }
    wake();
}

void Core::fact(Fact f)
{
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        facts_q_.push_back(std::move(f));
    }
    wake();
}

void Core::usb_attached(const std::string& name)
{
    Fact f;
    f.kind = Fact::Attach;
    f.name = name;
    fact(std::move(f));
}

void Core::usb_granted(const std::string& name, bool take)
{
    Fact f;
    f.kind = Fact::Grant;
    f.name = name;
    f.take = take;
    fact(std::move(f));
}

void Core::sinks(const Sinks& s)
{
    Fact f;
    f.kind = Fact::Outs;
    f.outs = s;
    fact(std::move(f));
}

void Core::usb_gone(const std::string& name)
{
    Fact f;
    f.kind = Fact::Gone;
    f.name = name;
    fact(std::move(f));
    slot_.gone(name);
}

void Core::port_gone(int32_t id)
{
    Fact f;
    f.kind = Fact::PortGone;
    f.port = id;
    fact(std::move(f));
}

void Core::port_back(int32_t id)
{
    Fact f;
    f.kind = Fact::PortBack;
    f.port = id;
    fact(std::move(f));
}

void Core::choose_dop(bool on)
{
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        dops_.push_back(Dop{on});
    }
    wake();
}

bool Core::release_dac(int64_t wait_ms)
{
    slot_.release();
    return slot_.wait_for([this]() { return slot_.state() == DacState::None; }, wait_ms * kNsPerMs);
}

void Core::offers(uint8_t outputs)
{
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        offers_next_ = outputs;
        offers_posted_++;
    }
    wake();
}

bool Core::offers_taken(int64_t wait_ms)
{
    std::unique_lock<std::mutex> l(cmd_mu_);
    return offers_cv_.wait_for(l, std::chrono::milliseconds(wait_ms),
                               [this]() { return offers_applied_ == offers_posted_; });
}

bool Core::flush(int64_t wait_ms)
{
    uint64_t seq;
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        seq = ++flush_posted_;
    }
    wake();
    std::unique_lock<std::mutex> l(cmd_mu_);
    return flush_cv_.wait_for(l, std::chrono::milliseconds(wait_ms), [this, seq]() { return flush_done_ >= seq; });
}

std::string Core::usb_word() const
{
    std::lock_guard<std::mutex> l(st_mu_);
    return usb_word_;
}

void Core::refuse(int64_t id, const char* why)
{
    w::Out m;
    m.tag = w::Out::Replied;
    m.id = id;
    m.reply = w::Reply::failed(w::Fault::Argument, why);
    out_.put(std::move(m));
}

void Core::duck(bool on)
{
    duck_want_ = on ? 1 : 0;
    wake();
}

void Core::level(int index)
{
    if (level_.exchange(index) == index)
        return;
    fd::log_info("funeplayer: level %d\n", index);
    wake();
}

w::State Core::state() const
{
    std::lock_guard<std::mutex> l(st_mu_);
    return shown_;
}

std::vector<w::Item> Core::items() const
{
    std::lock_guard<std::mutex> l(st_mu_);
    return items_;
}

bool Core::engine_events_ready() const
{
    pollfd p{eng_.event_fd(), POLLIN, 0};
    return poll(&p, 1, 0) == 1 && (p.revents & POLLIN);
}

bool Core::on_output_thread() const
{
    return int(syscall(SYS_gettid)) == eng_.output_tid();
}

void Core::ctl_main()
{
    for (;;) {
        int64_t now = now_ms();
        int64_t at = due(now);
        int timeout = at < 0 ? -1 : int(std::clamp<int64_t>(at - now, 0, INT_MAX));
        pollfd p[3] = {{wake_fd_, POLLIN, 0}, {eng_.event_fd(), POLLIN, 0}, {shelf_.event_fd(), POLLIN, 0}};
        int r = poll(p, 3, timeout);
        if (quit_)
            return;
        if (r < 0 && errno != EINTR)
            continue;
        uint64_t v;
        for (int i = 0; i < 2; i++)
            if (p[i].fd >= 0 && (p[i].revents & POLLIN)) {
                ssize_t n = ::read(p[i].fd, &v, sizeof v);
                (void)n;
            }
        drain_events();
        if (shelf_.take()) {
            del_viewed();
            resolve_rows();
            settle_restore();
            edited();
            if (sound_.replay_gain != w::ReplayGain::Off || sound_.tube != w::Tube::Off) {
                moved_ = true;
                fed(regain_feeds(), [&]() { session_.regain(); });
            }
            if (fd::books_on() && !q_.empty() && !session_.yielded() &&
                session_.status() != fa::Session::Status::Stopped && stretches() &&
                speed_of(current_id()) != session_.speed()) {
                moved_ = true;
                fed(requeue_feeds(), [&]() { session_.respeed(); });
            }
            sync();
        }
        drain_vols();
        drain_dacs();
        drain_facts();
        if (c_.before_cmds)
            c_.before_cmds();
        drain_cmds();
        drain_offers();
        drain_eq();
        drain_dels();
        drain_events();
        tick(now_ms());
        drain_flush();
        unshow();
        sync();
    }
}

void Core::drain_cmds()
{
    std::deque<Cmd> cmds;
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        cmds.swap(cmds_);
    }
    for (Cmd& c : cmds) {
        w::Reply r;
        bool owed = false;
        w::Call::Tag t = c.call.tag;
        if (t == w::Call::Play || t == w::Call::PlayListing || t == w::Call::PlayAt || t == w::Call::Resume ||
            t == w::Call::Toggle || t == w::Call::Stop || t == w::Call::Next || t == w::Call::Prev ||
            t == w::Call::Seek || t == w::Call::Skip ||
            (t == w::Call::Pause && (session_.status() == fa::Session::Status::Playing || replug_.port >= 0)))
            replug_.playing = false;
        if (t == w::Call::Toggle || t == w::Call::Resume || t == w::Call::Seek || t == w::Call::Skip ||
            t == w::Call::Stop || t == w::Call::Prev || t == w::Call::Next || t == w::Call::PlayAt ||
            t == w::Call::Commit || t == w::Call::Clear ||
            (t == w::Call::Pause && session_.status() == fa::Session::Status::Playing))
            book_restore_.on = false;
        try {
            if (leaving_ && deferred(c.call))
                r = w::Reply::done();
            else
                r = run(c.call, c.id, owed);
        } catch (const std::bad_alloc&) {
            throw;
        } catch (const std::exception& e) {
            fd::log_info("funeplayer: call %d threw, %s\n", int(c.call.tag), e.what());
            r = w::Reply::failed(w::Fault::Internal, e.what());
        }
        if (held_ && session_.status() == fa::Session::Status::Playing)
            session_.pause();
        apply_eq();
        edited();
        sync();
        if (owed)
            continue;
        w::Out m;
        m.tag = w::Out::Replied;
        m.id = c.id;
        m.reply = std::move(r);
        out_.put(std::move(m));
    }
}

void Core::drain_offers()
{
    uint8_t m;
    uint64_t seq;
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        if (offers_applied_ == offers_posted_)
            return;
        m = offers_next_;
        seq = offers_posted_;
    }
    w::Output was = routed();
    bool usb = offered(w::Output::Usb);
    offers_ = m;
    if (routed() != was) {
        echo_ = was;
        echo_until_ = now_ms() + kRerouteTagMs;
        set_route(routed());
    }
    if (usb != offered(w::Output::Usb))
        prioritize("", true);
    sync();
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        offers_applied_ = seq;
    }
    offers_cv_.notify_all();
}

void Core::drain_flush()
{
    uint64_t seq;
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        if (flush_taken_ == flush_posted_)
            return;
        seq = flush_posted_;
    }
    flush_taken_ = seq;
    write_spot(-1, true);
    save_queue();
    save_state();
    save_play();
    eq_.flush();
    persist_.call([this, seq]() {
        {
            std::lock_guard<std::mutex> l(cmd_mu_);
            flush_done_ = seq;
        }
        flush_cv_.notify_all();
    });
}

void Core::drain_facts()
{
    std::deque<Fact> facts;
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        facts.swap(facts_q_);
    }
    for (const Fact& f : facts) {
        on_fact(f);
        sync();
    }
}

void Core::on_fact(const Fact& f)
{
    auto has = [](const std::vector<std::string>& v, const std::string& n) {
        return std::find(v.begin(), v.end(), n) != v.end();
    };
    switch (f.kind) {
    case Fact::Attach:
        if (!has(dacs_, f.name))
            dacs_.push_back(f.name);
        taken_.erase(std::remove(taken_.begin(), taken_.end(), f.name), taken_.end());
        if (replug_.on) {
            if (!replug_.hit && now_ms() - replug_.gone_ms <= kReplugMs) {
                replug_.hit = true;
                replug_.name = f.name;
            } else {
                replug_ = Replug{};
            }
        }
        if (gate_.want() == Route::Usb && (use_name_.empty() || use_name_ == f.name))
            slot_.probe();
        prioritize("", false);
        break;
    case Fact::Grant:
        if (!has(dacs_, f.name))
            break;
        grant(f.name);
        if (!f.take || has(taken_, f.name))
            break;
        taken_.push_back(f.name);
        newest_ = Newest::Usb;
        prioritize(f.name, true);
        if (!replug_.armed)
            replug_ = Replug{};
        break;
    case Fact::Outs: {
        std::vector<int32_t> ids;
        for (const BtOut& o : f.outs.bt_outs)
            ids.push_back(o.id);
        primary_.set_bt_outs(std::move(ids));
#ifdef FP_ENGINE_LOG
        for (const BtOut& o : f.outs.bt_outs)
            fd::log_info("funeplayer: bt out %d addr %s\n", int(o.id), addr_form(o.addr));
#endif
        const BtOut* head = f.outs.bt_outs.empty() ? nullptr : &f.outs.bt_outs.front();
        for (const BtOut& o : f.outs.bt_outs)
            if (o.id == primary_.open_id())
                head = &o;
        eq_.set_headset(head ? head->addr : std::string(), head ? head->name : std::string());
        if (f.outs.bonds_known)
            for (const std::string& k : eq_.headsets())
                if (std::find(f.outs.bonds.begin(), f.outs.bonds.end(), k) == f.outs.bonds.end())
                    eq_.forget_headset(k, now_ms());
        apply_eq();
        bool changed = f.outs.bt != outs_.bt || f.outs.bt_id != outs_.bt_id || f.outs.wired != outs_.wired;
        if (facts_ && f.outs.bt && (!outs_.bt || f.outs.bt_id > outs_.bt_id))
            newest_ = Newest::Bt;
        else if (facts_ && f.outs.wired && !outs_.wired)
            newest_ = Newest::Wired;
        outs_ = f.outs;
        if (!facts_) {
            facts_ = true;
            if (sound_.output == w::Output::Usb && dacs_.empty()) {
                log_output(sound_.output, w::Output::System, "start");
                flip(w::Output::System, false);
            }
            if (back_)
                arm_back();
            prioritize("", false);
            if (boot_ && sound_.power_on_volume > 0 && routed() == w::Output::System && !volume_.streaming())
                router_.set_stream(sound_.power_on_volume);
        } else if (changed) {
            bool lost = bt_out_ >= 0 && (!f.outs.bt || f.outs.bt_id < bt_out_);
            if (lost && session_.status() == fa::Session::Status::Playing) {
                session_.pause();
                refeed_ = true;
                gone_ = true;
                seq_++;
            }
            prioritize("", true);
        }
        break;
    }
    case Fact::Gone:
        dac_gone(f.name);
        break;
    case Fact::PortGone:
        if (routed() == w::Output::Usb)
            break;
        open_replug();
        replug_.port = f.port;
        fd::log_info("funeplayer: port %d gone, %s\n", int(f.port), replug_.playing ? "paused" : "idle");
        break;
    case Fact::PortBack: {
        if (!replug_.on || replug_.port < 0) {
            fd::log_info("funeplayer: port %d back, no window\n", int(f.port));
            break;
        }
        int64_t after = now_ms() - replug_.gone_ms;
        bool quick = replug_.port == f.port && after <= kReplugMs && replug_.playing && routed() != w::Output::Usb;
        replug_ = Replug{};
        if (quick)
            resume();
        fd::log_info("funeplayer: port %d back after %lld ms, %s\n", int(f.port), static_cast<long long>(after),
                     quick ? "resumed" : "not resumed");
        break;
    }
    }
}

void Core::dac_gone(const std::string& name)
{
    if (std::find(dacs_.begin(), dacs_.end(), name) == dacs_.end())
        return;
    bool held = has_held_ && held_name_ == name;
    bool cur = has_current_ && current_name_ == name;
    bool in_use = sound_.output == w::Output::Usb && (held || cur || use_name_ == name);
    int level = in_use && (held || cur) ? volume_.volume() : -1;
    Dac lost_dac = held ? held_dac_ : current_;
    for (std::vector<std::string>* v : {&dacs_, &granted_, &taken_})
        v->erase(std::remove(v->begin(), v->end(), name), v->end());
    if (use_name_ == name)
        use_dac("");
    if (in_use)
        unplugged(lost_dac, level);
    prioritize("", false);
}

bool Core::usb_wanted() const
{
    if (granted_.empty())
        return false;
    switch (sound_.priority) {
    case w::Priority::Usb:
        return true;
    case w::Priority::Bluetooth:
        return !outs_.bt;
    case w::Priority::Newest:
        return newest_ == Newest::Usb || (!outs_.bt && !outs_.wired);
    }
    return false;
}

bool Core::bt_wins() const
{
    if (!outs_.bt)
        return false;
    return sound_.priority == w::Priority::Bluetooth ||
           (sound_.priority == w::Priority::Newest && newest_ == Newest::Bt);
}

void Core::prioritize(const std::string& take, bool outputs)
{
    if (!facts_)
        return;
    if (!offered(w::Output::Usb)) {
        if (aim_stream(-1) && routed() != w::Output::Usb)
            eng_.reroute();
        return;
    }
    bool usb = usb_wanted();
    if (outputs && usb && sound_.output != w::Output::Usb) {
        std::string name = take;
        if (name.empty()) {
            for (const std::string& d : dacs_)
                if (std::find(granted_.begin(), granted_.end(), d) != granted_.end())
                    name = d;
            if (std::find(granted_.begin(), granted_.end(), use_name_) != granted_.end())
                name = use_name_;
        }
        enter_usb(name, !take.empty());
        return;
    }
    bool bt = bt_wins() && (bt_out_ >= 0 || !dacs_.empty());
    bool moved = aim_stream(bt ? outs_.bt_id : -1);
    if (outputs && !usb && sound_.output == w::Output::Usb && !granted_.empty()) {
        log_output(sound_.output, w::Output::System, "rule");
        flip(w::Output::System, false);
        return;
    }
    if (moved && routed() != w::Output::Usb)
        eng_.reroute();
}

void Core::flip(w::Output o, bool check, bool resuming)
{
    w::Output was = routed();
    sound_.output = o;
    save_sound();
    if (routed() == was)
        return;
    echo_ = was;
    echo_until_ = now_ms() + kRerouteTagMs;
    set_route(routed(), check, resuming);
}

void Core::enter_usb(const std::string& name, bool plug)
{
    use_dac(name);
    if (plug && replug_.on && replug_.hit && replug_.name == name) {
        replug_.on = false;
        replug_.armed = true;
    }
    power_on_ = plug;
    bool playing = session_.status() == fa::Session::Status::Playing;
    if (playing) {
        session_.pause();
        refeed_ = true;
    }
    log_output(sound_.output, w::Output::Usb, plug ? "take" : "rule");
    flip(w::Output::Usb, false, playing);
    if (playing)
        resume();
}

void Core::use_dac(const std::string& name)
{
    use_name_ = name;
    slot_.use(name);
}

void Core::grant(const std::string& name)
{
    if (std::find(dacs_.begin(), dacs_.end(), name) != dacs_.end() &&
        std::find(granted_.begin(), granted_.end(), name) == granted_.end())
        granted_.push_back(name);
}

bool Core::aim_stream(int32_t id)
{
    if (id == bt_out_)
        return false;
    std::string was = bt_out_addr_;
    bt_out_ = id;
    bt_out_addr_ = id >= 0 ? outs_.bt_addr : std::string();
    if (id < 0) {
        volume_.end_stream();
        auto kept = bt_levels_.find(was);
        fd::log_info("funeplayer: bt stream -1 addr %s level %d\n", addr_tail(was).c_str(),
                     kept != bt_levels_.end() ? kept->second : kUnityIndex);
    } else {
        auto it = bt_levels_.find(bt_out_addr_);
        int level = it != bt_levels_.end() ? it->second : kUnityIndex;
        if (gate_.want() == Route::Usb && volume_.owned())
            level = std::min(level, percent_volume(volume_percent(volume_.volume())));
        level = std::min(level, level_cap());
        volume_.stream(level);
        bt_levels_[bt_out_addr_] = level;
        gate_.end_check();
        check_name_.clear();
        fd::log_info("funeplayer: bt stream %d addr %s level %d\n", int(id), addr_tail(bt_out_addr_).c_str(), level);
    }
    place();
    return true;
}

void Core::place()
{
    bool on = volume_.streaming();
    bool sys = volume_.route() == Route::System;
    primary_.set_device(on ? bt_out_ : 0);
    primary_.set_gain(on ? volume_.volume() : kUnityIndex);
    primary_.set_balance(sys ? std::max(0, sound_.balance) : 0, sys ? std::max(0, -sound_.balance) : 0, sys);
}

int Core::level_cap() const
{
    return percent_volume(sound_.max_volume);
}

void Core::apply_level()
{
    if (volume_.streaming()) {
        primary_.set_gain(volume_.volume());
        bt_levels_[bt_out_addr_] = volume_.volume();
    } else if (volume_.owned()) {
        usb_.set_level(volume_.volume());
    }
}

void Core::open_replug()
{
    bool playing = session_.status() == fa::Session::Status::Playing;
    if (playing) {
        session_.pause();
        refeed_ = true;
        gone_ = true;
        seq_++;
    }
    replug_ = Replug{};
    replug_.on = true;
    replug_.gone_ms = now_ms();
    replug_.playing = playing || lost_play_;
    lost_play_ = false;
}

void Core::unplugged(const Dac& d, int level)
{
    open_replug();
    replug_.dac = d;
    no_output_ = false;
    if (level >= 0)
        gate_.cap_next(volume_percent(level));
    log_output(sound_.output, w::Output::System, "unplug");
    flip(w::Output::System, false);
}

void Core::arm_back()
{
    back_ = false;
    if (gate_.want() == Route::Usb || leaving_ || outs_.bt || outs_.wired || back_out_ < 0)
        return;
    check_name_ = back_name_;
    gate_.check_device(back_out_);
}

bool Core::deferred(const w::Call& c)
{
    bool playing = session_.status() == fa::Session::Status::Playing;
    if (c.tag == w::Call::Resume || (c.tag == w::Call::Toggle && !playing)) {
        leave_resume_ = true;
        return true;
    }
    if (c.tag == w::Call::Pause || c.tag == w::Call::Stop || c.tag == w::Call::Toggle)
        leave_resume_ = false;
    return false;
}

void Core::drain_vols()
{
    std::deque<Vol> vols;
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        vols.swap(vols_);
    }
    for (const Vol& v : vols) {
        if (v.out)
            gone(v.roots);
        else
            back(v.roots);
        edited();
        sync();
    }
}

void Core::drain_dacs()
{
    std::deque<DacNote> notes;
    std::deque<Dop> dops;
    {
        std::lock_guard<std::mutex> l(cmd_mu_);
        notes.swap(notes_);
        dops.swap(dops_);
    }
    for (const DacNote& n : notes) {
        on_dac(n);
        sync();
    }
    for (const Dop& d : dops) {
        if (!has_current_)
            continue;
        volume_.record(current_).dop = d.on;
        save_sound();
        apply_dop();
        sync();
    }
}

void Core::drain_eq()
{
    if (!eq_.land(now_ms()))
        return;
    apply_eq();
    sync();
    reply_eq();
}

void Core::drain_dels()
{
    DelBatch b;
    while (del_.take(b)) {
        bool asks = reply_deleted(b) == 0 || b.album;
        if (asks) {
            for (const DelPath& p : b.paths)
                deleted_.push_back(p.path);
            rescan_at_ = now_ms();
        }
        std::lock_guard<std::mutex> l(del_mu_);
        if (b.seq != shelf_.card_seq()) {
            del_guard_.clear();
            del_fresh_.clear();
            del_armed_.clear();
            continue;
        }
        for (size_t i = 0; i < b.ids.size(); i++)
            if (asks && i < b.errs.size() && b.errs[i] == 0)
                del_fresh_.push_back(b.ids[i]);
            else
                del_guard_.erase(b.ids[i]);
    }
}

void Core::del_viewed()
{
    if (del_armed_.empty())
        return;
    std::shared_ptr<const View> v = shelf_.current();
    bool scanned = shelf_.scans_done() >= del_ask_;
    std::vector<uint64_t> keep;
    std::lock_guard<std::mutex> l(del_mu_);
    for (uint64_t id : del_armed_)
        if (!scanned && v->track_of(id) != fd::kNone)
            keep.push_back(id);
        else
            del_guard_.erase(id);
    del_armed_.swap(keep);
}

bool Core::deleting(const View& v, uint32_t t) const
{
    return !del_guard_.empty() && del_guard_.count(v.track_id(t)) != 0;
}

bool Core::query(uint32_t gen, const w::Query& q, w::Answer& out)
{
    if (q.tag != w::Query::Deleting)
        return shelf_.answer(gen, q, out);
    std::shared_ptr<const View> v = shelf_.view(gen);
    if (!v)
        return false;
    std::vector<uint32_t> tracks;
    target_tracks(*v, q.kind, q.id, tracks);
    out = w::Answer{};
    out.tag = w::Answer::Flag;
    std::lock_guard<std::mutex> l(del_mu_);
    out.flag = std::any_of(tracks.begin(), tracks.end(), [&](uint32_t t) { return deleting(*v, t); });
    return true;
}

int32_t Core::reply_deleted(const DelBatch& b)
{
    int32_t kept = int32_t(std::count_if(b.errs.begin(), b.errs.end(), [](int e) { return e != 0; }));
    w::DelAnswer a = kept == 0                       ? w::DelAnswer::Done
                     : size_t(kept) == b.errs.size() ? w::DelAnswer::Refused
                                                     : w::DelAnswer::Partly;
    w::Out m;
    m.tag = w::Out::Replied;
    m.id = b.id;
    m.reply = w::Reply::deleted(a, kept);
    out_.put(std::move(m));
    return kept;
}

void Core::current(const Dac& d, const std::string& name)
{
    current_name_ = name;
    const DacRecord* r = volume_.find(d);
    FeatureUnit unit;
    unit.present = r && r->unit.present;
    unit.lo = 0;
    unit.hi = kUnityIndex;
    DacRecord& rec = volume_.record(d);
    rec.level = std::min(rec.level, level_cap());
    volume_.attach(d, unit);
    current_ = d;
    has_current_ = true;
    if (volume_.owned() && !volume_.streaming())
        usb_.set_level(volume_.volume());
}

void Core::on_dac(const DacNote& n)
{
    switch (n.kind) {
    case DacNote::Probed: {
        Replug plug = replug_;
        bool power = power_on_;
        power_on_ = false;
        if (replug_.armed)
            replug_ = Replug{};
        if (!n.why.empty()) {
            fd::log_info("funeplayer: usb probe, %s\n", n.why.c_str());
            break;
        }
        bool quick = plug.armed && n.dac == plug.dac;
        bool fresh = !volume_.find(n.dac);
        DacRecord& r = volume_.record(n.dac);
        if (power && !quick && sound_.power_on_volume > 0) {
            int v = percent_volume(sound_.power_on_volume);
            r.level = fresh ? std::min(v, kNewDacLevel) : v;
        }
        if (!n.unit.present) {
            r.unit = UnitRange{};
            r.unit_live = false;
        }
        if (n.rates_read)
            r.dop_rates = n.dop_rates;
        probed_ = n.dac;
        probed_name_ = n.name;
        grant(n.name);
        if (use_name_.empty() && routed() == w::Output::Usb)
            use_dac(n.name);
        has_probed_ = true;
        if (slot_.state() == DacState::None)
            current(n.dac, n.name);
        save_sound();
        if (quick && plug.playing && routed() == w::Output::Usb)
            resume();
        break;
    }
    case DacNote::Held: {
        DacRecord& r = volume_.record(n.dac);
        r.unit = n.unit;
        if (!n.unit.present)
            r.unit_live = false;
        r.dop_rates = n.dop_rates;
        held_dac_ = n.dac;
        held_name_ = n.name;
        has_held_ = true;
        grant(n.name);
        use_dac(n.name);
        current(n.dac, n.name);
        save_sound();
        idle_posted_ = false;
        apply_dop();
        sync();
        slot_.ready(n.gen);
        if (gate_.want() != Route::Usb)
            slot_.release();
        return;
    }
    case DacNote::Failed:
        if (leaving_ && slot_.state() == DacState::None) {
            if (!n.claimed && (n.name.empty() || n.name == check_name_)) {
                gate_.end_check();
                check_name_.clear();
            }
            leave_at_ = std::min(leave_at_, now_ms() + kLeaveSettleMs);
        }
        break;
    case DacNote::Released:
        if (slot_.state() == DacState::None && !check_name_.empty() && check_name_ == held_name_ &&
            gate_.checking() != kNoCheck)
            gate_.check_device(n.out);
        if (leaving_ && slot_.state() == DacState::None)
            leave_at_ = std::min(leave_at_, now_ms() + kLeaveSettleMs);
        has_held_ = false;
        if (has_probed_)
            current(probed_, probed_name_);
        break;
    case DacNote::Gone:
        dac_gone(n.name);
        dac_why_ = {};
        if (!check_name_.empty() && n.name == check_name_) {
            gate_.end_check();
            check_name_.clear();
            if (leaving_)
                end_leave(false);
        } else if (leaving_ && has_held_ && held_name_ == n.name) {
            end_leave(false);
        }
        if (has_held_ && held_name_ == n.name)
            has_held_ = false;
        if (has_probed_ && probed_name_ == n.name)
            has_probed_ = false;
        if (has_current_ && current_name_ == n.name) {
            has_current_ = false;
            volume_.detach();
            if (!has_held_ && has_probed_)
                current(probed_, probed_name_);
        }
        break;
    case DacNote::Reattached:
        fd::log_info("funeplayer: usb %s handed back, output %d\n", n.name.c_str(), int(n.out));
        back_ = true;
        back_name_ = n.name;
        back_out_ = n.out;
        if (facts_)
            arm_back();
        break;
    }
    apply_dop();
}

bool Core::dop_offered() const
{
    if (!fd::board::kDop || gate_.want() != Route::Usb || !has_current_)
        return false;
    const DacRecord* r = volume_.find(current_);
    if (!r || !r->dop_rates || !r->unit.present || !r->unit_live)
        return false;
    return uac::index_of(r->unit.min) <= r->level;
}

bool Core::dop_wanted() const
{
    if (!dop_offered())
        return false;
    const DacRecord* r = volume_.find(current_);
    return r && r->dop;
}

bool Core::on_roots(uint32_t row, const std::vector<uint32_t>& roots) const
{
    return under_roots(q_.path(row), roots);
}

bool Core::under_roots(const std::string& p, const std::vector<uint32_t>& roots) const
{
    for (uint32_t r : roots) {
        std::string prefix = c_.tree + "/r" + std::to_string(r) + "/";
        if (p.compare(0, prefix.size(), prefix) == 0)
            return true;
    }
    return false;
}

void Core::gone(const std::vector<uint32_t>& roots)
{
    if (roots.empty())
        return;
    shelf_.ejected();
    if (q_.empty())
        return;
    bool hit = on_roots(q_.current_row(), roots);
    int next = q_.next_slot();
    if (next >= 0)
        hit = hit || on_roots(q_.row_at(uint32_t(next)), roots);
    if (!hit)
        return;
    if (session_.status() == fa::Session::Status::Playing)
        session_.pause();
    if (!held_) {
        held_ = true;
        eng_.hold();
    }
    for (uint32_t r : roots)
        if (std::find(held_roots_.begin(), held_roots_.end(), r) == held_roots_.end())
            held_roots_.push_back(r);
}

void Core::back(const std::vector<uint32_t>& roots)
{
    if (roots.empty())
        return;
    for (uint32_t r : roots)
        held_roots_.erase(std::remove(held_roots_.begin(), held_roots_.end(), r), held_roots_.end());
    if (held_roots_.empty())
        release();
    shelf_.mounted();
}

void Core::release()
{
    held_roots_.clear();
    if (!held_)
        return;
    held_ = false;
    eng_.reopen();
}

void Core::drain_events()
{
    fa::EngineEvent ev;
    while (eng_.poll(ev)) {
        on_event(ev);
        edited();
    }
}

int64_t Core::due(int64_t now) const
{
    int64_t at = -1;
    auto soon = [&at](int64_t t) {
        if (t >= 0 && (at < 0 || t < at))
            at = t;
    };
    bool playing = session_.status() == fa::Session::Status::Playing;
    if (playing) {
        soon(last_save_ + kSaveEveryMs);
        soon(now + kPollMs);
    }
    if (shelf_.scanning() || shelf_.scan_unpolled() || shelf_.holding() || !shelf_.ready() || shelf_.list_waiting())
        soon(now + kPollMs);
    soon(tracker_.due(now));
    int64_t landed = slot_.landed_ms();
    if (!playing && landed >= 0 && !idle_posted_)
        soon(std::max(landed, stopped_ms_) + kDacIdleMs);
    if (leaving_)
        soon(leave_at_);
    soon(eq_.due());
    soon(rescan_at_);
    return at;
}

void Core::tick(int64_t now)
{
    if (no_output_ && eng_.first_word() != out_first_)
        no_output_ = false;
    int duck = duck_want_.exchange(-1);
    if (duck >= 0 && ducked_ != (duck == 1)) {
        ducked_ = duck == 1;
        primary_.set_duck(ducked_);
        usb_.set_duck(ducked_);
        w::Output o = shown();
        fd::log_info("funeplayer: duck %s, %s, %u ms queued\n", ducked_ ? "on" : "off", output_word(o),
                     o == w::Output::Usb ? usb_.ahead_ms() : primary_.ahead_ms());
    }
    if (shelf_.poll_scan()) {
        w::Event e;
        e.tag = w::Event::Scanned;
        std::vector<w::Item> it = shelf_.items();
        e.scan = it[2].scan;
        emit(e);
    }
    uint32_t x = eng_.xruns();
    if (x != xruns_) {
        xruns_ = x;
        w::Event e;
        e.tag = w::Event::Xruns;
        e.count = int64_t(x);
        emit(e);
    }
    int64_t landed = slot_.landed_ms();
    if (landed < 0 || session_.status() == fa::Session::Status::Playing) {
        idle_posted_ = false;
    } else if (!idle_posted_ && now >= std::max(landed, stopped_ms_) + kDacIdleMs) {
        idle_posted_ = true;
        fd::log_info("funeplayer: usb dac idle %lld ms, released\n", static_cast<long long>(kDacIdleMs));
        slot_.release();
    }
    if (leaving_ && now >= leave_at_)
        end_leave(true);
    if (!leaving_ && !check_name_.empty() && gate_.checking() == kNoCheck)
        check_name_.clear();
    if (rescan_at_ >= 0 && now >= rescan_at_) {
        shelf_.rescan_paths(deleted_);
        deleted_.clear();
        rescan_at_ = -1;
        if (!del_fresh_.empty())
            del_ask_ = shelf_.scans_asked();
        del_armed_.insert(del_armed_.end(), del_fresh_.begin(), del_fresh_.end());
        del_fresh_.clear();
    }
    track_play(now);
    shelf_.log_tick(now);
    shelf_.flush_same();
    for (const std::string& name : shelf_.list_tick()) {
        w::Event e;
        e.tag = w::Event::NotRenamed;
        e.message = name;
        emit(e);
    }
    int64_t through_at = now_ms();
    size_t added = play_through();
    save_queue();
    if (added)
        fd::log_info("funeplayer: play through adds %zu tracks, %lld ms\n", added,
                     static_cast<long long>(now_ms() - through_at));
    fa::Session::Status st = session_.status();
    uint32_t key = q_.empty() ? 0 : q_.key(q_.current_row());
    bool moved = key != last_key_save_;
    last_key_save_ = key;
    if (st == fa::Session::Status::Playing || moved)
        idle_key_ = 0;
    if (moved)
        write_spot(-1, false);
    if (st != last_status_ && last_status_ == fa::Session::Status::Playing) {
        if (st == fa::Session::Status::Stopped && session_.ended())
            book_end(current_track());
        else
            write_spot(-1, true);
    }
    if (moved || st != last_status_) {
        last_status_ = st;
        save_state();
    } else if (st == fa::Session::Status::Playing && now - last_save_ >= kSaveEveryMs) {
        save_state();
    }
    eq_.tick(now);
}

void Core::edge(fd::PlayEdge::Kind k, uint32_t key, int64_t pos)
{
    fd::PlayEdge e;
    e.kind = k;
    e.key = key;
    e.pos_ms = pos;
    e.boot_ms = now_ms();
    edges_.push_back(e);
    if (k == fd::PlayEdge::Started)
        fail_edge_ = true;
}

void Core::count_fail(uint32_t key)
{
    int row = q_.row_of_key(key);
    if (row < 0)
        return;
    std::shared_ptr<const View> v = shelf_.current();
    uint64_t id = id_at_row(uint32_t(row));
    uint32_t t = id ? v->track_of(id) : fd::kNone;
    std::string title = t == fd::kNone ? "" : v->snap().str(v->snap().track(t).title);
    if (title.empty()) {
        const std::string& p = q_.path(uint32_t(row));
        title = p.substr(p.rfind('/') + 1);
        size_t dot = title.rfind('.');
        if (dot != std::string::npos && dot > 0)
            title.resize(dot);
    }
    fails_.title = title;
    fails_.card = true;
    fails_.seq++;
    fails_.card_seq++;
    if (std::exchange(fail_edge_, false)) {
        fails_.run++;
        fails_.run_n = 0;
    }
    fails_.run_n++;
}

void Core::track_play(int64_t now)
{
    std::vector<fd::PlayEdge> edges = std::exchange(edges_, {});
    std::shared_ptr<const View> v = shelf_.current();
    uint64_t id = current_id();
    uint32_t at = v->track_of(id);
    fd::PlaySample s;
    s.boot_ms = now;
    s.key = q_.empty() ? 0 : q_.key(q_.current_row());
    s.track = at != fd::kNone && fd::books_on() && v->snap().track(at).kind ? 0 : id;
    s.pos_ms = position_ms();
    s.dur_ms = duration_ms();
    s.playing = session_.status() == fa::Session::Status::Playing;
    s.held = s.playing && !session_.pos_valid();
    s.audible = volume_.owned() ? volume_.volume() > 0 : shown() == w::Output::BitPerfect || level_ != 0;
    if (s.playing && id != recorded_ && at != fd::kNone) {
        recorded_ = id;
        shelf_.played(id);
    }
    for (const fd::PlayEdge& e : edges)
        tracker_.edge(e);
    tracker_.sample(s);
    if (tracker_.need_text()) {
        fd::PlayEntry& e = tracker_.text();
        uint32_t t = v->track_of(s.track);
        const fd::Snapshot& snap = v->snap();
        e.track = 0;
        if (t != fd::kNone && strcmp(snap.str(snap.track(t).artist), fd::kUnknownArtist) != 0) {
            const fd::LibTrack& tr = snap.track(t);
            e.track = tr.id;
            e.title = fd::play_text(snap.str(tr.title));
            e.artist = fd::play_text(snap.str(tr.artist));
            e.dur_ms = tr.dur_ms;
            e.track_no = tr.track_no;
            e.artists.clear();
            for (uint32_t k = tr.artist_first; k < snap.track_artists_end(t); k++)
                e.artists.push_back(snap.str(snap.artist(snap.track_artist(k)).name));
            if (tr.album < snap.albums()) {
                const fd::LibAlbum& al = snap.album(tr.album);
                if (strcmp(snap.str(al.title), fd::kUnknownAlbum) != 0)
                    e.album = fd::play_text(snap.str(al.title));
                if (tr.flags & fd::kAlbumFixed)
                    e.album_artist = fd::play_text(snap.str(al.artist));
            }
        }
    }
    for (fd::PlayEntry& e : tracker_.take()) {
        if (!e.track)
            continue;
        e.this_boot = true;
        e.timed = true;
        e.has_zone = true;
        e.zone_s = 0;
        e.start_local_s = int64_t(time(nullptr)) - (now - e.boot_open) / 1000;
        shelf_.log_append(e);
    }
}

uint64_t Core::id_at_row(uint32_t row) const
{
    return row < row_ids_.size() ? row_ids_[row] : 0;
}

uint64_t Core::current_id() const
{
    return q_.empty() ? 0 : id_at_row(q_.current_row());
}

uint32_t Core::current_track() const
{
    uint64_t id = current_id();
    return id ? shelf_.current()->track_of(id) : fd::kNone;
}

uint32_t Core::track_rate() const
{
    uint32_t t = current_track();
    if (t == fd::kNone)
        return 0;
    const fd::LibTrack& lt = shelf_.current()->snap().track(t);
    if (lt.depth != 1)
        return lt.rate;
    return dop_ && fa::dop_rate(lt.rate) ? fa::dop_rate(lt.rate) : fa::dsd_pcm_rate(lt.rate);
}

int64_t Core::duration_ms() const
{
    uint32_t t = current_track();
    return t == fd::kNone ? 0 : int64_t(shelf_.current()->snap().track(t).dur_ms);
}

int64_t Core::position_ms() const
{
    if (q_.empty())
        return 0;
    uint32_t rate = session_.position_rate();
    if (!rate)
        rate = track_rate();
    return rate ? int64_t(session_.position() * 1000 / rate) : 0;
}

int32_t Core::gain_of(uint32_t row) const
{
    if (sound_.replay_gain == w::ReplayGain::Off)
        return 0;
    uint64_t id = id_at_row(row);
    std::shared_ptr<const View> v = shelf_.current();
    uint32_t t = id ? v->track_of(id) : fd::kNone;
    if (t == fd::kNone)
        return 0;
    const fd::LibTrack& tr = v->snap().track(t);
    return replay_gain(tr, sound_.replay_gain, int(std::lround(double(sound_.preamp_db) * 100.0)));
}

int8_t Core::tube_of(uint32_t row) const
{
    if (sound_.replay_gain == w::ReplayGain::Off && sound_.tube == w::Tube::Off)
        return fa::kTubeUntagged;
    uint64_t id = id_at_row(row);
    std::shared_ptr<const View> v = shelf_.current();
    uint32_t t = id ? v->track_of(id) : fd::kNone;
    return int8_t(t == fd::kNone ? fa::kTubeUntagged : tube_offset(v->snap().track(t), sound_.replay_gain));
}

bool Core::continues(uint32_t prev, uint32_t row) const
{
    if (sound_.crossfade_ms <= 0)
        return false;
    if (prev == row)
        return true;
    std::shared_ptr<const View> v = shelf_.current();
    uint64_t a = id_at_row(prev), b = id_at_row(row);
    uint32_t x = a ? v->track_of(a) : fd::kNone, y = b ? v->track_of(b) : fd::kNone;
    if (x == fd::kNone || y == fd::kNone)
        return false;
    const fd::Snapshot& s = v->snap();
    const fd::LibTrack& tx = s.track(x);
    const fd::LibTrack& ty = s.track(y);
    if (fd::books_on() && tx.kind && tx.album == ty.album)
        return true;
    return tx.album < s.albums() && album_continues(tx, ty, s.str(s.album(tx.album).title));
}

bool Core::book() const
{
    uint32_t album;
    return fd::books_on() && chapter_of(shelf_.current()->snap(), current_track(), album);
}

bool Core::book_queue() const
{
    return fd::books_on() && !q_.empty() && shelf_.book_queue() && book_origin(q_.origin(q_.current_row()));
}

bool Core::book_state(const fa::PlayState& st) const
{
    return fd::books_on() && shelf_.book_queue() && st.index < st.entry_origin.size() &&
           st.entry_origin[st.index] < st.origins.size() && book_origin(st.origins[st.entry_origin[st.index]]);
}

bool Core::stretches() const
{
    uint32_t t = current_track();
    if (t == fd::kNone)
        return false;
    const fd::LibTrack& tr = shelf_.current()->snap().track(t);
    return tr.depth != 1 && tr.rate >= fa::kStretchRateMin && tr.rate <= fa::kStretchRateMax &&
           (tr.channels == 1 || tr.channels == 2);
}

uint32_t Core::speed_of(uint64_t id) const
{
    std::shared_ptr<const View> v = shelf_.current();
    uint32_t album;
    std::optional<BookSpot> b;
    if (fd::books_on() && id && chapter_of(v->snap(), v->track_of(id), album))
        b = shelf_.book(v->album_id(album));
    return b ? b->speed : fa::kStretchUnity;
}

uint32_t Core::applied_speed() const
{
    return session_.status() == fa::Session::Status::Stopped ? speed_of(current_id()) : session_.speed();
}

bool Core::set_book_speed(uint32_t pct)
{
    BookSpot b;
    if (q_.empty() || !stretches() || !spot_of(*shelf_.current(), current_track(), position_ms(), b))
        return false;
    std::optional<BookSpot> was = shelf_.book(b.key);
    if (was && (session_.status() == fa::Session::Status::Stopped || idle_restore()))
        b = *was;
    b.speed = uint16_t(pct);
    shelf_.set_book(b, ++save_);
    moved_ = true;
    seq_++;
    session_.respeed();
    return true;
}

bool Core::spot_of(const View& v, uint32_t t, int64_t pos_ms, BookSpot& out) const
{
    const fd::Snapshot& s = v.snap();
    uint32_t album;
    fd::PathRec pr;
    if (!chapter_of(s, t, album))
        return false;
    if (!s.path(t, pr)) {
        fd::log_info("funeplayer: book spot not written, a chapter's path record could not be read\n");
        return false;
    }
    uint64_t key = v.album_id(album);
    std::optional<BookSpot> was = shelf_.book(key);
    out = was ? *was : BookSpot{};
    out.key = key;
    out.name = book_name(s, album);
    out.path = fd::hash64(pr.path);
    out.size = uint64_t(pr.size);
    out.mtime = pr.mtime;
    out.base = fd::hash64(fd::base_of(pr.path));
    const fd::LibTrack& tr = s.track(t);
    uint32_t pos = uint32_t(std::clamp<int64_t>(pos_ms, 0, tr.dur_ms ? int64_t(tr.dur_ms) : int64_t(INT32_MAX)));
    out.file_ms = tr.begin_ms + pos;
    if (!shelf_.book_open(s, album)) {
        uint64_t before = 0;
        const fd::LibAlbum& al = s.album(album);
        for (uint32_t j = 0; j < al.count && s.album_track(al.first + j) != t; j++)
            before += s.track(s.album_track(al.first + j)).dur_ms;
        out.book_ms = uint32_t(std::min<uint64_t>(before + pos, UINT32_MAX));
    }
    out.flags &= uint8_t(~kBookFinished);
    return true;
}

void Core::write_spot(int64_t pos_ms, bool leave)
{
    BookSpot b;
    bool stopped = session_.status() == fa::Session::Status::Stopped;
    if (!fd::books_on() || q_.empty() ||
        (pos_ms < 0 && ((stopped && last_status_ != fa::Session::Status::Playing) || idle_restore())) ||
        !spot_of(*shelf_.current(), current_track(), pos_ms < 0 ? position_ms() : pos_ms, b))
        return;
    if (leave && (session_.status() == fa::Session::Status::Playing ||
                  last_status_ == fa::Session::Status::Playing)) {
        int64_t w = wall_now();
        b.paused = wall_year_ok(w) ? w : 0;
        paused_at_[b.key] = now_ms();
    }
    shelf_.set_book(b, ++save_);
}

uint32_t Core::stepped(const BookSpot& b, uint32_t ms) const
{
    bool far = true;
    auto it = paused_at_.find(b.key);
    int64_t w = wall_now();
    if (b.paused && wall_year_ok(b.paused) && wall_year_ok(w) && w >= b.paused)
        far = w - b.paused >= kStepAfterMs / 1000;
    else if (it != paused_at_.end())
        far = now_ms() - it->second >= kStepAfterMs;
    return far ? uint32_t(std::max<int64_t>(0, int64_t(ms) - kStepBackMs)) : ms;
}

bool Core::book_spot(uint64_t id, uint64_t& track, uint32_t& ms, uint32_t& speed) const
{
    std::shared_ptr<const View> v = shelf_.current();
    const fd::Snapshot& s = v->snap();
    uint32_t album = v->album_of(id), a, index = 0, t = current_track();
    if (!fd::books_on() || album == fd::kNone || !s.book_album(album))
        return false;
    std::optional<BookSpot> b = shelf_.book(id);
    speed = b ? b->speed : fa::kStretchUnity;
    if (session_.status() == fa::Session::Status::Playing && book_queue() && chapter_of(s, t, a) && a == album) {
        track = v->track_id(t);
        ms = uint32_t(std::max<int64_t>(0, position_ms()));
        return true;
    }
    std::vector<uint32_t> all = chapters(s, album);
    if (!b || !b->path || (b->flags & kBookFinished) || !locate(s, all, *b, index, ms, nullptr))
        return false;
    track = v->track_id(all[index]);
    return true;
}

bool Core::spot_ahead() const
{
    std::shared_ptr<const View> v = shelf_.current();
    const fd::Snapshot& s = v->snap();
    uint32_t album, t = current_track();
    if (!chapter_of(s, t, album))
        return false;
    std::optional<BookSpot> b = shelf_.book(v->album_id(album));
    if (!b)
        return false;
    if (b->flags & kBookFinished)
        return true;
    const fd::LibAlbum& al = s.album(album);
    int64_t at = std::max<int64_t>(0, position_ms());
    for (uint32_t j = 0; j < al.count; j++) {
        uint32_t c = s.album_track(al.first + j);
        if (c == t)
            break;
        at += s.track(c).dur_ms;
    }
    return int64_t(b->book_ms) > at;
}

bool Core::idle_restore() const
{
    return idle_key_ && !q_.empty() && idle_key_ == q_.key(q_.current_row());
}

void Core::keep_music(fa::Repeat r)
{
    music_ = int(r);
    shelf_.set_kept_repeat(uint8_t(r), ++save_);
}

fa::Repeat Core::music() const
{
    return music_ >= 0 ? fa::Repeat(music_) : fa::Repeat(shelf_.kept_repeat());
}

void Core::step_back()
{
    BookSpot b;
    int64_t pos = position_ms();
    if (!fd::books_on() || session_.status() != fa::Session::Status::Paused ||
        last_status_ == fa::Session::Status::Playing || !spot_of(*shelf_.current(), current_track(), pos, b))
        return;
    uint32_t ms = stepped(b, uint32_t(std::max<int64_t>(0, pos)));
    if (ms != pos)
        seek_ms(ms);
}

void Core::book_end(uint32_t t)
{
    std::shared_ptr<const View> v = shelf_.current();
    const fd::Snapshot& s = v->snap();
    uint32_t album;
    if (!fd::books_on() || !chapter_of(s, t, album))
        return;
    const fd::LibAlbum& al = s.album(album);
    uint32_t j = 0;
    while (j < al.count && s.album_track(al.first + j) != t)
        j++;
    bool last = j + 1 >= al.count, open = last && shelf_.book_open(s, album);
    BookSpot b;
    uint32_t to = open ? t : s.album_track(al.first + (last ? 0 : j + 1));
    if (!spot_of(*v, to, open ? s.track(t).dur_ms : 0, b))
        return;
    if (last && !open)
        b.flags |= kBookFinished;
    int64_t w = wall_now();
    b.paused = wall_year_ok(w) ? w : 0;
    paused_at_[b.key] = now_ms();
    shelf_.set_book(b, ++save_);
}

void Core::skip_to(uint32_t slot, int64_t ms)
{
    if (slot == q_.current_slot() && session_.status() != fa::Session::Status::Stopped) {
        seek_ms(ms);
        return;
    }
    edge(fd::PlayEdge::Seek, q_.key(q_.current_row()), position_ms());
    bool paused = session_.status() != fa::Session::Status::Playing;
    refeed_ = false;
    moved_ = true;
    fed(true, [&]() { session_.play_slot(slot, uint64_t(std::max<int64_t>(0, ms)), paused, 1000); });
    seq_++;
    write_spot(ms, false);
}

bool Core::skip_ms(int64_t ms)
{
    std::shared_ptr<const View> v = shelf_.current();
    const fd::Snapshot& s = v->snap();
    uint32_t album, a, t = current_track();
    if (q_.empty() || !chapter_of(s, t, album))
        return false;
    int64_t to = position_ms() + ms, dur = s.track(t).dur_ms;
    if (!book_queue()) {
        if (dur && to >= dur) {
            if (q_.next_slot() < 0)
                return false;
            write_spot(dur, false);
            refeed_ = false;
            moved_ = true;
            fed(!session_.yielded(), [&]() { session_.next(); });
            seq_++;
        } else {
            skip_to(q_.current_slot(), std::max<int64_t>(0, to));
        }
        return true;
    }
    auto track_at = [&](uint32_t slot) {
        uint64_t id = id_at_row(q_.row_at(slot));
        return id ? v->track_of(id) : fd::kNone;
    };
    auto ours = [&](uint32_t slot) { return slot < q_.count() && chapter_of(s, track_at(slot), a) && a == album; };
    auto len = [&](uint32_t slot) { return int64_t(s.track(track_at(slot)).dur_ms); };
    uint32_t at = q_.current_slot();
    while (to < 0 && at > 0 && ours(at - 1) && len(at - 1)) {
        at--;
        to += len(at);
    }
    to = std::max<int64_t>(0, to);
    while (len(at) && to >= len(at) && ours(at + 1)) {
        to -= len(at);
        at++;
    }
    skip_to(at, len(at) ? std::min(to, len(at)) : to);
    return true;
}

w::Opt<int64_t> Core::book_rest() const
{
    if (!book_queue() || !shelf_.ready())
        return {};
    std::shared_ptr<const View> v = shelf_.current();
    const fd::Snapshot& s = v->snap();
    uint32_t album = fd::kNone;
    int64_t left = 0;
    for (uint32_t i = q_.current_slot(); i < q_.count(); i++) {
        uint64_t id = id_at_row(q_.row_at(i));
        uint32_t t = id ? v->track_of(id) : fd::kNone;
        if (t >= s.tracks() || !s.track(t).kind || (album != fd::kNone && s.track(t).album != album))
            break;
        album = s.track(t).album;
        left += s.track(t).dur_ms;
    }
    return left;
}

w::Sound Core::sound() const
{
    w::Sound s = sound_;
    s.output = routed();
    s.volume = {};
    s.volume_pct = {};
    s.volume_step_pct = {};
    int v = volume_.volume();
    if (v >= 0) {
        s.volume = v;
        s.volume_pct = volume_percent(v);
        s.volume_step_pct = sound_.volume_step;
    }
    return s;
}

void Core::rebase()
{
    uint32_t rate = session_.position_rate();
    if (!rate)
        rate = track_rate();
    fa::Session::Status st = session_.status();
    int64_t dur = duration_ms();
    anchor_.rate = int32_t(rate);
    anchor_.duration_ms = dur;
    anchor_.elapsed_ns = c_.clock();
    anchor_.running = st == fa::Session::Status::Playing && session_.pos_valid();
    anchor_.frame = int64_t(session_.position());
    anchor_.speed_pct = int32_t(applied_speed());
}

void Core::sync()
{
    fa::Session::Status st = session_.status();
    bool playing = st == fa::Session::Status::Playing;
    if (was_playing_ && !playing) {
        gate_.clear_at_close();
        stopped_ms_ = now_ms();
    }
    was_playing_ = playing;
    if (playing)
        gone_ = false;
    std::vector<int64_t> sig = {int64_t(st),
                                session_.pos_valid() ? 1 : 0,
                                int64_t(q_.empty() ? 0 : q_.key(q_.current_row())),
                                int64_t(session_.position_rate()),
                                session_.ended() ? 1 : 0,
                                int64_t(seq_),
                                int64_t(shelf_.generation()),
                                int64_t(applied_speed())};
    if (sig != sig_) {
        sig_ = sig;
        rebase();
    }
    std::vector<int64_t> rest_at = {int64_t(q_.rev()), int64_t(q_.empty() ? 0 : q_.key(q_.current_row())),
                                    int64_t(shelf_.generation())};
    if (rest_at != rest_at_) {
        rest_at_ = rest_at;
        rest_ = book_rest();
    }
    w::State s;
    s.queue_size = int32_t(q_.count());
    s.queue_revision = int64_t(q_.rev());
    s.index = q_.empty() ? -1 : int32_t(q_.current_slot());
    uint64_t id = current_id();
    if (id)
        s.track = int64_t(id);
    s.origin = origin_;
    s.playing = st == fa::Session::Status::Playing;
    s.anchor = anchor_;
    s.shuffle = q_.shuffle();
    s.repeat = w::Repeat(int(q_.repeat()));
    s.route = shown();
    s.resampled = resampled_;
    if (!q_.empty()) {
        s.input = in_;
        s.output = out_fmt_;
    }
    s.xruns = int64_t(xruns_);
    s.fails = fails_;
    s.no_output = no_output_;
    s.starts = int32_t(starts_);
    s.book = book();
    s.stretch = s.book && stretches();
    s.book_rest_ms = rest_;
    std::vector<w::Item> items = shelf_.items();
    w::Item snd;
    snd.tag = w::Item::SoundState;
    snd.sound = sound();
    items.push_back(snd);
    int out = eq_output();
    eq_.set_output(out, eng_.eq_capped(), dop_now_.load(), eq_dsd_, eng_.dop_stream_trim());
    w::Item eq;
    eq.tag = w::Item::EqState;
    eq.view = eq_view(eq_, kEqHeadphones, out);
    eq.correction = eq_view(eq_, eq_correction_slot(kEqHeadphones), out);
    eq.bluetooth = eq_view(eq_, kEqBluetooth, out);
    eq.bluetooth_correction = eq_view(eq_, kEqBtCorrection, out);
    items.push_back(eq);
    w::Item dac;
    dac.tag = w::Item::DacState;
    dac.held = slot_.state() == DacState::Held;
    if (dop_offered())
        dac.dop = volume_.find(current_)->dop;
    dac.why = dac_why_;
    items.push_back(dac);
    w::Item play;
    play.tag = w::Item::PlayState;
    play.play = play_;
    items.push_back(play);
    w::Item books;
    books.tag = w::Item::Books;
    books.books = fd::books_on();
    items.push_back(books);
    std::vector<w::Out> outs;
    {
        std::lock_guard<std::mutex> l(st_mu_);
        if (!synced_ || s != shown_) {
            shown_ = s;
            w::Out m;
            m.tag = w::Out::Stated;
            m.state = s;
            outs.push_back(std::move(m));
        }
        if (items_.size() != items.size())
            items_.assign(items.size(), w::Item{});
        for (size_t i = 0; i < items.size(); i++)
            if (!synced_ || !items[i].same(items_[i])) {
                items_[i] = items[i];
                w::Out m;
                m.tag = w::Out::Changed;
                m.item = items[i];
                outs.push_back(std::move(m));
            }
        synced_ = true;
    }
    for (w::Out& m : outs)
        out_.put(std::move(m));
}

void Core::emit(const w::Event& e)
{
    sync();
    w::Out m;
    m.tag = w::Out::Evented;
    m.event = e;
    out_.put(std::move(m));
}

void Core::edited()
{
    if (rev_shown_ && q_.rev() == shown_rev_)
        return;
    rev_shown_ = true;
    shown_rev_ = q_.rev();
    QueueRows rows;
    rows.rev = int64_t(q_.rev());
    for (uint32_t s = 0; s < q_.count(); s++)
        rows.ids.push_back(id_at_row(q_.row_at(s)));
    shelf_.set_queue(std::move(rows));
    if (q_.empty())
        origin_ = {};
    w::Event e;
    e.tag = w::Event::QueueChanged;
    emit(e);
}

void Core::on_event(const fa::EngineEvent& ev)
{
    if (c_.on_event)
        c_.on_event(ev);
    if (session_.status() == fa::Session::Status::Playing)
        gone_ = false;
    bool going = session_.status() != fa::Session::Status::Stopped;
    bool decode = ev.type == fa::EngineEvent::Decoding || ev.type == fa::EngineEvent::DecodeFailed ||
                  ev.type == fa::EngineEvent::ReadFailed || ev.type == fa::EngineEvent::Parked;
    bool ev_stale = eng_.stale(decode ? ev.token : ev.gen);
    bool took = session_.handle(ev);
    auto id_of_key = [this](uint32_t key) -> uint64_t {
        int row = q_.row_of_key(key);
        return row < 0 ? 0 : id_at_row(uint32_t(row));
    };
    switch (ev.type) {
    case fa::EngineEvent::Opened:
        dac_why_ = {};
        run_keys_.clear();
        lost_play_ = false;
        if (gate_.want() == Route::Usb && has_held_) {
            DacRecord& r = volume_.record(held_dac_);
            bool live = r.unit.present && !usb_.unit_dead();
            if (live != r.unit_live) {
                r.unit_live = live;
                save_sound();
                apply_dop();
            }
        }
        break;
    case fa::EngineEvent::OpenFailed: {
        FailRecord f;
        gate_.pop(ev.fmt, f);
        bool usb = gate_.want() == Route::Usb;
        const char* why = f.why ? f.why : f.sink ? f.sink : usb ? usb_.error() : primary_.error();
        bool quiet = usb && !f.timed && (!strcmp(why, kDopChanged) || !strcmp(why, kUnitDead));
        if (quiet && ev.gen != 0 && !ev_stale) {
            if (!strcmp(why, kUnitDead)) {
                if (has_held_) {
                    volume_.record(held_dac_).unit_live = false;
                    save_sound();
                }
                if (!apply_dop())
                    lost(false);
            } else {
                fa::Session::Status st = session_.status();
                if (st != fa::Session::Status::Stopped && !session_.yielded() && !q_.empty()) {
                    uint64_t at = session_.position();
                    uint32_t rate = session_.position_rate();
                    if (!rate)
                        rate = track_rate();
                    moved_ = true;
                    fed(true, [&]() {
                        session_.play_slot(q_.current_slot(), at, st == fa::Session::Status::Paused, rate);
                    });
                }
            }
            break;
        }
        if (!going || ev_stale || (session_.status() != fa::Session::Status::Playing && gone_))
            break;
        if (ev.token != 1 && (f.held_back || (f.why && !usb))) {
            bool was = session_.status() == fa::Session::Status::Playing;
            if (was)
                session_.pause();
            refeed_ = true;
            gone_ = true;
            seq_++;
            if (was && leaving_)
                leave_resume_ = true;
            else if (was)
                resume();
            break;
        }
        if (ev.token != 1 && f.replug) {
            {
                std::lock_guard<std::mutex> l(st_mu_);
                usb_word_ = kReplugDac;
            }
            dac_why_ = std::string(kReplugDac);
            lost(false);
            break;
        }
        if (ev.token != 1) {
            bool unanswered = !usb && !strcmp(why, kNoAnswer);
            if (usb && !f.timed && !quiet) {
                std::lock_guard<std::mutex> l(st_mu_);
                usb_word_ = why;
            }
            if (unanswered || (usb && (f.timed || !strcmp(why, kNoDac) || !strcmp(why, kDacError))))
                out_lost();
            lost(f.timed || unanswered);
            break;
        }
        if (usb) {
            std::lock_guard<std::mutex> l(st_mu_);
            usb_word_ = why;
        }
        if (std::find(run_keys_.begin(), run_keys_.end(), ev.track) != run_keys_.end())
            break;
        run_keys_.push_back(ev.track);
        w::Event e;
        e.tag = w::Event::Failed;
        e.track = int64_t(id_of_key(ev.track));
        e.message = why;
        emit(e);
        break;
    }
    case fa::EngineEvent::Started: {
        uint32_t cur = q_.empty() ? 0 : q_.key(q_.current_row());
        if (cur == ev.track && !session_.stale_started()) {
            if (ev.fresh && !refeed_start_)
                starts_++;
            refeed_start_ = false;
        }
        if (!took)
            break;
        run_keys_.clear();
        if (ev.fresh && !moved_ && last_key_) {
            w::Event e;
            e.tag = w::Event::Ended;
            e.track = int64_t(id_of_key(last_key_));
            emit(e);
        }
        if (cur == ev.track && (ev.fresh || took)) {
            int64_t start = ev.fmt.rate ? int64_t(ev.frame * 1000 / ev.fmt.rate) : position_ms();
            edge(fd::PlayEdge::Started, ev.track, start);
        }
        last_key_ = ev.track;
        moved_ = false;
        refeed_ = false;
        eq_dsd_ = fa::dsd_class(ev.fmt);
        w::Format in;
        in.rate = int32_t(ev.fmt.rate);
        in.bits = int32_t(ev.fmt.bits);
        in.channels = int32_t(ev.fmt.channels);
        w::Format out;
        bool usb = gate_.want() == Route::Usb;
        out.rate = int32_t(usb ? usb_.out_rate() : primary_.out_rate());
        out.bits = std::min(in.bits, bits_of(ev.sink.format));
        out.channels = int32_t(ev.sink.channels);
        bool resampled = usb ? usb_.resampled() : primary_.resampled();
        bool bit_perfect = routed() == w::Output::BitPerfect && gate_.bit_perfect();
        seq_++;
        if (!in_.on || !(in_.v == in) || !out_fmt_.on || !(out_fmt_.v == out)) {
            in_ = in;
            out_fmt_ = out;
            w::Event e;
            e.tag = w::Event::FormatChanged;
            e.input = in;
            e.output = out;
            emit(e);
        }
        if (route_dirty_ || resampled != resampled_ || bit_perfect != bit_perfect_) {
            route_dirty_ = false;
            resampled_ = resampled;
            bit_perfect_ = bit_perfect;
            stretched_ = bit_perfect_ && applied_speed() != fa::kStretchUnity;
            w::Event e;
            e.tag = w::Event::RouteChanged;
            e.route = shown();
            e.resampled = resampled;
            emit(e);
        }
        w::Event e;
        e.tag = w::Event::Started;
        e.track = int64_t(id_of_key(ev.track));
        emit(e);
        break;
    }
    case fa::EngineEvent::Ended:
        if (going && session_.status() == fa::Session::Status::Stopped && session_.ended() && last_key_) {
            edge(fd::PlayEdge::Ended, last_key_, duration_ms());
            w::Event e;
            e.tag = w::Event::Ended;
            e.track = int64_t(id_of_key(last_key_));
            last_key_ = 0;
            emit(e);
        }
        break;
    case fa::EngineEvent::Decoding:
        break;
    case fa::EngineEvent::DecodeFailed:
    case fa::EngineEvent::ReadFailed: {
        if (ev_stale || std::find(run_keys_.begin(), run_keys_.end(), ev.track) != run_keys_.end())
            break;
        run_keys_.push_back(ev.track);
        count_fail(ev.track);
        w::Event e;
        e.tag = w::Event::Failed;
        e.track = int64_t(id_of_key(ev.track));
        e.message = ev.type == fa::EngineEvent::ReadFailed ? kReadFailed : kDecodeFailed;
        emit(e);
        break;
    }
    case fa::EngineEvent::LiveEnded:
    case fa::EngineEvent::LiveDelay:
    case fa::EngineEvent::LaneEnded:
        break;
    case fa::EngineEvent::SinkLost:
        session_.lost(ev.delay);
        fd::log_info("funeplayer: engine sink lost, %s\n", fa::lost_why_name(ev.token));
        if (gate_.want() != Route::Usb && primary_.rerouted() && session_.status() == fa::Session::Status::Playing) {
            eng_.resume();
            seq_++;
        } else {
            if ((ev.token == fa::LostStuck || ev.token == fa::LostPipe) &&
                !(gate_.want() == Route::Usb ? usb_.refusal() : primary_.disconnected()))
                out_lost();
            lost(false);
        }
        break;
    case fa::EngineEvent::Buffering:
    case fa::EngineEvent::BufferingEnd:
        break;
    case fa::EngineEvent::StallTimeout:
        if (session_.status() == fa::Session::Status::Playing)
            session_.pause();
        break;
    case fa::EngineEvent::Parked:
        if (!ev_stale)
            session_.park(ev.track);
        break;
    case fa::EngineEvent::Drained:
    case fa::EngineEvent::Reopened:
    case fa::EngineEvent::Retuned:
    case fa::EngineEvent::LpaFallback:
    case fa::EngineEvent::LpaWake:
    case fa::EngineEvent::LpaGuard:
    case fa::EngineEvent::LpaDeep:
        if (char line[64]; fa::output_line(ev, line, sizeof line))
            fd::log_info("%s\n", line);
        break;
    case fa::EngineEvent::LpaTrace:
        if (char trace[320]; fa::lpa_trace_line(ev, trace, sizeof trace))
            fd::log_info("%s\n", trace);
        break;
    }
}

void Core::unshow()
{
    bool stretched = bit_perfect_ && applied_speed() != fa::kStretchUnity;
    bool crossed = bit_perfect_ && stretched != stretched_;
    stretched_ = stretched;
    if (bit_perfect_ && session_.status() != fa::Session::Status::Playing)
        bit_perfect_ = false;
    else if (!crossed)
        return;
    w::Event e;
    e.tag = w::Event::RouteChanged;
    e.route = shown();
    e.resampled = resampled_;
    emit(e);
}

void Core::out_lost()
{
    no_output_ = true;
    out_first_ = eng_.first_word();
}

void Core::lost(bool timed)
{
    gate_.clear_fails();
    lost_play_ = session_.status() == fa::Session::Status::Playing;
    if (lost_play_)
        session_.pause();
    refeed_ = true;
    gone_ = true;
    seq_++;
    w::Event e;
    e.tag = timed ? w::Event::RouteTimeout : w::Event::OutputLost;
    emit(e);
}

void Core::resume()
{
    if (session_.yielded() && !q_.empty()) {
        refeed_ = false;
        moved_ = true;
        bool same = q_.key(q_.current_row()) == session_.current_key();
        uint64_t at = same ? session_.position() : 0;
        uint32_t rate = same ? session_.position_rate() : 0;
        fed(true, [&]() { session_.play_slot(q_.current_slot(), at, false, rate); });
        return;
    }
    if (refeed_ && !q_.empty() && session_.status() != fa::Session::Status::Stopped) {
        refeed_ = false;
        moved_ = true;
        fed(true, [&]() {
            refeed_start_ = true;
            session_.play_slot(q_.current_slot(), session_.position(), false, session_.position_rate());
        });
        return;
    }
    refeed_ = false;
    bool take = !session_.yielded() && session_.status() == fa::Session::Status::Stopped && !q_.empty();
    fed(take, [&]() { session_.resume(); });
}

void Core::fed(bool take, const std::function<void()>& call)
{
    if (take) {
        refeed_start_ = false;
        gate_.clear_fails();
        run_keys_.clear();
    }
    call();
    if (q_.empty() && session_.yielded())
        session_.resume();
}

bool Core::requeue_feeds() const
{
    return !session_.yielded() && session_.status() != fa::Session::Status::Stopped &&
           q_.row_of_key(session_.current_key()) < 0;
}

bool Core::regain_feeds() const
{
    return !session_.yielded() && session_.status() != fa::Session::Status::Stopped &&
           (session_.status() == fa::Session::Status::Paused || q_.row_of_key(session_.current_key()) < 0);
}

void Core::seek_ms(int64_t ms, bool follow)
{
    if (q_.empty() || session_.status() == fa::Session::Status::Stopped)
        return;
    if (session_.yielded() && q_.key(q_.current_row()) != session_.current_key())
        session_.park(q_.key(q_.current_row()));
    uint32_t rate = session_.position_rate();
    if (!rate)
        rate = track_rate();
    if (!rate)
        return;
    int64_t dur = duration_ms();
    ms = std::max<int64_t>(0, dur > 0 ? std::min(ms, dur) : ms);
    edge(fd::PlayEdge::Seek, q_.key(q_.current_row()), position_ms());
    fed(!session_.yielded(), [&]() { session_.seek(uint64_t(ms) * rate / 1000, rate); });
    moved_ = true;
    seq_++;
    if (!follow)
        write_spot(ms, false);
}

bool Core::build_tracks(const std::vector<uint32_t>& rows, const std::shared_ptr<const View>& v, int index, Build& b,
                        bool& keep, bool& refused)
{
    std::vector<uint32_t> tracks;
    int start = -1;
    bool held = false;
    for (size_t i = 0; i < rows.size(); i++) {
        if (int(i) == index)
            start = int(tracks.size());
        if (rows[i] == fd::kNone)
            continue;
        if (deleting(*v, rows[i]))
            held = true;
        else
            tracks.push_back(rows[i]);
    }
    keep = held && tracks.empty();
    if (keep)
        return false;
    uint32_t album = fd::books_on() && b.origin.on && b.origin.v.tag == w::Listing::AlbumTracks
                         ? v->album_of(uint64_t(b.origin.v.id))
                         : fd::kNone;
    if (album != fd::kNone && !tracks.empty() && v->snap().book_album(album) &&
        !book_start(*v, album, tracks, start, b)) {
        refused = true;
        return false;
    }
    v->picks(tracks, b.picks);
    if (b.picks.empty())
        return false;
    size_t at = 0;
    for (int i = 0; i < start && size_t(i) < tracks.size() && at < b.picks.size(); i++)
        if (b.picks[at].id == v->track_id(tracks[size_t(i)]))
            at++;
    b.start = start >= 0 && at < b.picks.size() ? int(at) : -1;
    b.view = v;
    return true;
}

bool Core::book_start(const View& v, uint32_t album, const std::vector<uint32_t>& tracks, int& start, Build& b)
{
    const fd::Snapshot& s = v.snap();
    int64_t given = b.pos_ms;
    b.book = v.album_id(album);
    b.pos_ms = 0;
    if (start >= 0) {
        b.pos_ms = given;
        return true;
    }
    auto place = [&](uint32_t t) {
        auto it = std::find(tracks.begin(), tracks.end(), t);
        return it == tracks.end() ? -1 : int(it - tracks.begin());
    };
    uint32_t a, cur = v.track_of(current_id());
    bool playing = session_.status() == fa::Session::Status::Playing;
    bool live = session_.status() != fa::Session::Status::Stopped && !idle_restore() && chapter_of(s, cur, a) &&
                a == album;
    if (!live && shelf_.books_unread()) {
        fd::log_info("funeplayer: book play failed, books.bin could not be read\n");
        return false;
    }
    if (live && playing)
        write_spot(-1, false);
    std::optional<BookSpot> spot = shelf_.book(b.book);
    std::vector<uint32_t> all = chapters(s, album);
    uint32_t index = 0, ms = 0;
    bool done = spot && (spot->flags & kBookFinished), unread = false;
    start = 0;
    if (!done && live) {
        start = place(cur);
        uint32_t at = uint32_t(std::max<int64_t>(0, position_ms()));
        b.pos_ms = playing || !spot ? at : stepped(*spot, at);
    } else if (!done && spot && locate(s, all, *spot, index, ms, &unread)) {
        start = place(all[index]);
        b.pos_ms = stepped(*spot, ms);
    } else if (unread) {
        fd::log_info("funeplayer: book play failed, a chapter's path record could not be read\n");
        return false;
    }
    if (start < 0) {
        start = 0;
        b.pos_ms = 0;
    }
    return true;
}

w::Reply Core::start_build(Build& b)
{
    bool from_book = book_queue();
    fa::Repeat was = q_.repeat();
    if (session_.ended() && session_.status() == fa::Session::Status::Stopped &&
        last_status_ == fa::Session::Status::Playing)
        book_end(current_track());
    else
        write_spot(-1, true);
    start_queue(b.picks, b.start, b.origin, b.shuffle);
    if (b.book != shelf_.book_queue())
        shelf_.set_book_queue(b.book, ++save_);
    if (b.book) {
        if (!from_book)
            keep_music(was);
        q_.set_repeat(fa::Repeat::Off);
    } else if (from_book) {
        q_.set_repeat(music());
    }
    const fd::LibTrack& tr = b.view->snap().track(b.view->track_of(row_ids_[q_.current_row()]));
    uint32_t rate = tr.depth == 1 ? fa::dsd_pcm_rate(tr.rate) : tr.rate;
    int64_t ms = std::clamp<int64_t>(b.pos_ms, 0, int64_t(tr.dur_ms));
    fed(!q_.empty(), [&]() {
        session_.play_slot(q_.current_slot(), rate ? uint64_t(ms) * rate / 1000 : 0, false, ms ? rate : 0);
    });
    seq_++;
    return w::Reply::done();
}

w::Reply Core::play_tracks(const std::vector<uint32_t>& rows, const std::shared_ptr<const View>& v, int index,
                           int64_t pos_ms, const w::Opt<w::Listing>& origin, bool shuffle)
{
    build_ = Build{};
    Build b;
    b.origin = origin;
    b.pos_ms = pos_ms;
    bool keep = false, refused = false;
    if (!build_tracks(rows, v, index, b, keep, refused)) {
        if (refused)
            return w::Reply::failed(w::Fault::Refused, "");
        if (!keep)
            clear();
        return w::Reply::done();
    }
    b.shuffle = !b.book && (shuffle || q_.shuffle());
    return start_build(b);
}

w::Reply Core::request_tracks(const std::vector<uint32_t>& rows, const std::shared_ptr<const View>& v, int index,
                              const w::Opt<w::Listing>& origin, bool shuffle)
{
    build_ = Build{};
    Build b;
    b.origin = origin;
    bool keep = false, refused = false;
    if (!build_tracks(rows, v, index, b, keep, refused))
        return refused ? w::Reply::failed(w::Fault::Refused, "") : w::Reply::done();
    b.shuffle = !b.book && (shuffle || q_.shuffle());
    if (b.start < 0 && b.shuffle) {
        if (!rng_)
            rng_ = uint32_t(time(nullptr)) | 1u;
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        b.start = int(rng_ % uint32_t(b.picks.size()));
    }
    if (b.start < 0)
        b.start = 0;
    b.id = ++builds_;
    w::Reply r;
    r.tag = w::Reply::Requested;
    r.value = b.id;
    r.track = int64_t(b.picks[size_t(b.start)].id);
    build_ = std::move(b);
    return r;
}

void Core::start_queue(std::vector<Pick>& picks, int start, const w::Opt<w::Listing>& origin, bool shuffle)
{
    std::vector<std::string> paths;
    std::vector<fa::Span> spans;
    row_ids_.clear();
    for (Pick& p : picks) {
        paths.push_back(std::move(p.path));
        spans.push_back(p.span);
        row_ids_.push_back(p.id);
    }
    std::string tag = origin.on ? hex(w::encode(origin.v)) : std::string();
    q_.set(std::move(paths), start, shuffle, spans, tag);
    origin_ = origin;
    refeed_ = false;
    moved_ = true;
}

w::Reply Core::add_tracks(const std::vector<uint32_t>& rows, const std::shared_ptr<const View>& v, bool next,
                          const w::Opt<w::Listing>& origin)
{
    std::vector<uint32_t> tracks;
    for (uint32_t t : rows)
        if (t != fd::kNone && !deleting(*v, t))
            tracks.push_back(t);
    std::vector<Pick> picks;
    v->picks(tracks, picks);
    if (picks.empty())
        return w::Reply::of_id(0);
    int64_t n = int64_t(picks.size());
    if (q_.empty() || session_.status() == fa::Session::Status::Stopped) {
        bool from_book = book_queue();
        start_queue(picks, 0, origin, q_.shuffle());
        if (shelf_.book_queue())
            shelf_.set_book_queue(0, ++save_);
        if (from_book)
            q_.set_repeat(music());
        fed(!session_.yielded(), [&]() { session_.play_slot(q_.current_slot(), 0, true); });
        seq_++;
        return w::Reply::of_id(n);
    }
    std::vector<std::string> paths;
    std::vector<fa::Span> spans;
    std::vector<uint64_t> ids;
    for (Pick& p : picks) {
        paths.push_back(std::move(p.path));
        spans.push_back(p.span);
        ids.push_back(p.id);
    }
    if (next) {
        uint32_t at = q_.current_row() + 1;
        q_.play_next(paths, spans);
        row_ids_.insert(row_ids_.begin() + long(at), ids.begin(), ids.end());
    } else {
        q_.enqueue(paths, spans);
        row_ids_.insert(row_ids_.end(), ids.begin(), ids.end());
    }
    fed(requeue_feeds(), [&]() { session_.requeue(); });
    seq_++;
    return w::Reply::of_id(n);
}

w::Reply Core::move(int32_t from, int32_t to, int64_t revision)
{
    if (revision != int64_t(q_.rev()))
        return w::Reply::stale(revision);
    if (from < 0 || to < 0 || uint32_t(from) >= q_.count() || uint32_t(to) >= q_.count() || from == to)
        return w::Reply::done();
    bool list = !q_.shuffle();
    int dir = to > from ? 1 : -1;
    for (int32_t s = from; s != to; s += dir) {
        if (!q_.move_slot(uint32_t(s), dir))
            break;
        if (list)
            std::swap(row_ids_[size_t(s)], row_ids_[size_t(s + dir)]);
    }
    fed(requeue_feeds(), [&]() { session_.requeue(); });
    return w::Reply::done();
}

w::Reply Core::remove(int32_t index, int64_t revision)
{
    if (revision != int64_t(q_.rev()))
        return w::Reply::stale(revision);
    if (index < 0 || uint32_t(index) >= q_.count())
        return w::Reply::done();
    uint32_t row = q_.row_at(uint32_t(index));
    bool cur = uint32_t(index) == q_.current_slot();
    if (!q_.remove_slot(uint32_t(index)))
        return w::Reply::done();
    if (row < row_ids_.size())
        row_ids_.erase(row_ids_.begin() + long(row));
    if (cur)
        replug_.playing = false;
    moved_ = true;
    fed(requeue_feeds(), [&]() { session_.requeue(); });
    if (q_.empty())
        unsave_queue();
    seq_++;
    return w::Reply::done();
}

w::Reply Core::play_at(int32_t index, int64_t revision)
{
    if (revision != int64_t(q_.rev()))
        return w::Reply::stale(revision);
    if (index < 0 || uint32_t(index) >= q_.count())
        return w::Reply::done();
    refeed_ = false;
    moved_ = true;
    fed(true, [&]() { session_.play_slot(uint32_t(index), 0, false); });
    seq_++;
    return w::Reply::done();
}

w::Reply Core::play_next_at(int32_t slot, int64_t revision)
{
    if (revision != int64_t(q_.rev()))
        return w::Reply::stale(revision);
    if (q_.empty() || slot < 0 || uint32_t(slot) >= q_.count())
        return w::Reply::done();
    int32_t cur = int32_t(q_.current_slot());
    if (slot == cur || slot == cur + 1)
        return w::Reply::done();
    return move(slot, slot < cur ? cur : cur + 1, revision);
}

void Core::clear()
{
    write_spot(-1, true);
    bool from_book = book_queue();
    q_.set(std::vector<std::string>{}, 0, false);
    if (from_book)
        q_.set_repeat(music());
    if (shelf_.book_queue())
        shelf_.set_book_queue(0, ++save_);
    row_ids_.clear();
    origin_ = {};
    refeed_ = false;
    last_key_ = 0;
    in_ = {};
    out_fmt_ = {};
    eq_dsd_ = 0;
    resampled_ = false;
    fed(requeue_feeds(), [&]() { session_.requeue(); });
    unsave_queue();
    queue_saved_ = false;
    seq_++;
}

w::Reply Core::volume(int index)
{
    if (!volume_.owned())
        return w::Reply::done();
    volume_.set_volume(std::clamp(index, 0, std::min(kVolumeMax, level_cap())));
    apply_level();
    save_sound();
    apply_dop();
    return w::Reply::done();
}

w::Reply Core::set_dop(bool on)
{
    if (!dop_offered())
        return w::Reply::failed(w::Fault::Argument, kDopNotOffered);
    volume_.record(current_).dop = on;
    save_sound();
    apply_dop();
    return w::Reply::done();
}

w::Reply Core::update(const w::Sound& s)
{
    w::Sound was = sound_;
    w::Output report = routed();
    if (echo_.on && now_ms() >= echo_until_)
        echo_ = {};
    sound_ = s;
    if (s.output == report || (echo_.on && s.output == echo_.v))
        sound_.output = was.output;
    if (sound_.output != was.output)
        replug_.playing = false;
    sound_.volume = {};
    sound_.volume_pct = {};
    sound_.volume_step_pct = {};
    sound_.crossfade_ms = std::max(0, sound_.crossfade_ms);
    sound_.volume_step = std::clamp(sound_.volume_step, 1, 100);
    sound_.max_volume = std::clamp(sound_.max_volume, 1, 100);
    sound_.power_on_volume = std::clamp(sound_.power_on_volume, 0, 100);
    sound_.balance = std::clamp(sound_.balance, -kBalanceLimit, kBalanceLimit);
    sound_.power_on_volume = std::min(sound_.power_on_volume, sound_.max_volume);
    if (sound_.crossfade_ms != was.crossfade_ms) {
        eng_.set_crossfade(uint32_t(sound_.crossfade_ms));
        if ((was.crossfade_ms > 0) != (sound_.crossfade_ms > 0))
            fed(requeue_feeds(), [&]() { session_.requeue(); });
    }
    if (sound_.crossfeed != was.crossfeed)
        eng_.set_crossfeed(int(sound_.crossfeed));
    if (sound_.width != was.width)
        eng_.set_width(sound_.width);
    bool regain = sound_.replay_gain != was.replay_gain || sound_.preamp_db != was.preamp_db;
    if (sound_.tube != was.tube) {
        eng_.set_tube(int(sound_.tube));
        regain = regain ||
                 (sound_.replay_gain == w::ReplayGain::Off && (was.tube != w::Tube::Off) != (sound_.tube != w::Tube::Off));
    }
    if (regain) {
        moved_ = true;
        fed(regain_feeds(), [&]() { session_.regain(); });
    }
    if (routed() != report)
        set_route(routed());
    else if (routed() == w::Output::Usb && !has_probed_)
        slot_.probe();
    if (sound_.max_volume != was.max_volume) {
        gate_.cap_all(sound_.max_volume);
        if (volume_.owned() && volume_.volume() > level_cap())
            volume(level_cap());
        else if (routed() == w::Output::System && !volume_.streaming())
            router_.cap(sound_.max_volume, -1);
    }
    if (sound_.balance != was.balance) {
        usb_.set_balance(sound_.balance);
        place();
    }
    save_sound();
    if (sound_.priority != was.priority) {
        if (sound_.priority == w::Priority::Newest && routed() == w::Output::Usb)
            newest_ = Newest::Usb;
        prioritize("", true);
    }
    return w::Reply::done();
}

bool Core::offered(w::Output o) const
{
    return o == w::Output::System || (offers_ & offer_bit(o));
}

w::Output Core::routed() const
{
    return offered(sound_.output) ? sound_.output : w::Output::System;
}

w::Output Core::shown() const
{
    w::Output o = routed();
    if (o != w::Output::BitPerfect)
        return o;
    return bit_perfect_ && applied_speed() == fa::kStretchUnity ? w::Output::BitPerfect : w::Output::System;
}

void Core::set_route(w::Output o, bool check, bool resuming)
{
    Route r = Route(uint8_t(o));
    bit_perfect_ = false;
    bool back = false;
    if (gate_.want() != r) {
        dac_why_ = {};
        run_keys_.clear();
    }
    if (r == Route::Usb) {
        gate_.end_check();
        check_name_.clear();
        aim_stream(-1);
        if (leaving_) {
            back = leave_resume_;
            leave_resume_ = false;
            end_leave(false);
        }
    }
    if (started_ && gate_.want() == Route::BitPerfect && r != Route::BitPerfect)
        router_.clear();
    if (started_ && gate_.want() == Route::Usb && r != Route::Usb) {
        if (volume_.owned())
            gate_.cap_next(volume_percent(volume_.volume()));
        if (slot_.state() != DacState::None) {
            bool playing = session_.status() == fa::Session::Status::Playing;
            if (playing) {
                session_.pause();
                refeed_ = true;
                gone_ = true;
                seq_++;
            }
            if (!leaving_) {
                leave_at_ = now_ms() + kHoldWaitMs + kTeardownMs + kLeaveSettleMs;
                if (check) {
                    check_name_ = has_held_ ? held_name_ : slot_.device_name();
                    gate_.check_device(-1);
                }
            }
            leaving_ = true;
            leave_resume_ = leave_resume_ || playing;
            gate_.settle(true);
        }
        slot_.release();
    }
    volume_.set_route(r);
    place();
    primary_.set_copy_ramp(r == Route::BitPerfect);
    gate_.set_route(r);
    route_.use_alt(r == Route::Usb);
    if (!started_)
        return;
    if (r == Route::Usb)
        slot_.probe();
    if (!apply_dop())
        eng_.reroute();
    if (back)
        resume();
    if (session_.status() == fa::Session::Status::Playing || resuming) {
        route_dirty_ = true;
        return;
    }
    route_dirty_ = false;
    w::Event e;
    e.tag = w::Event::RouteChanged;
    e.route = shown();
    e.resampled = false;
    emit(e);
}

void Core::end_leave(bool resume_now)
{
    leaving_ = false;
    leave_at_ = -1;
    gate_.settle(false);
    bool want = leave_resume_;
    leave_resume_ = false;
    if (resume_now && want && !q_.empty() && session_.status() != fa::Session::Status::Playing)
        resume();
}

bool Core::apply_dop()
{
    bool on = fd::board::kDop && dop_wanted();
    dop_now_ = on;
    if (on == dop_)
        return false;
    uint64_t at = session_.position();
    uint32_t rate = session_.position_rate();
    if (!rate)
        rate = track_rate();
    dop_ = on;
    eng_.set_dop(on);
    fa::Session::Status st = session_.status();
    if (st == fa::Session::Status::Stopped || session_.yielded() || q_.empty())
        return false;
    if (!fa::dop_file(q_.path(q_.current_row()))) {
        fed(requeue_feeds(), [&]() { session_.requeue(); });
        return false;
    }
    moved_ = true;
    fed(!session_.yielded(),
        [&]() { session_.play_slot(q_.current_slot(), at, st == fa::Session::Status::Paused, rate); });
    return true;
}

void Core::apply_eq()
{
    for (int o = 0; o < kEqOutputs; o++) {
        if (eq_.generation(o) == eq_gen_[o])
            continue;
        eq_gen_[o] = eq_.generation(o);
        eng_.set_eq(eq_.make_set(o).release(), o == kEqHeadphones ? fa::EqOut::Dac : fa::EqOut::Pipe);
    }
}

int Core::eq_output() const
{
    return gate_.want() == Route::Usb || primary_.dac() ? kEqHeadphones : kEqBluetooth;
}

void Core::reply_eq()
{
    EqReply r;
    if (!eq_.take_reply(r))
        return;
    w::Out m;
    m.tag = w::Out::Replied;
    m.id = r.id;
    m.reply = eq_reply(r.result);
    out_.put(std::move(m));
}

w::Reply Core::run(const w::Call& c, int64_t id, bool& owed)
{
    if (c.tag == w::Call::Pause || c.tag == w::Call::Stop || c.tag == w::Call::Toggle)
        lost_play_ = false;
    if (resolves_library(c.tag) && !shelf_.ready())
        return w::Reply::failed(w::Fault::Busy, kLoading);
    std::shared_ptr<const View> v;
    std::vector<uint32_t> rows;
    ListingTracks got;
    switch (c.tag) {
    case w::Call::Play: {
        v = shelf_.current();
        std::vector<uint32_t> ids;
        int index = c.index;
        for (size_t i = 0; i < c.ids.size(); i++) {
            uint32_t t = v->track_of(uint64_t(c.ids[i]));
            if (t == fd::kNone) {
                w::Event e;
                e.tag = w::Event::Failed;
                e.track = c.ids[i];
                e.message = kMissing;
                emit(e);
            }
            rows.push_back(t);
        }
        return play_tracks(rows, v, index, c.pos_ms, {}, false);
    }
    case w::Call::PlayListing:
        got = shelf_.listing_tracks(uint32_t(c.generation), c.listing, rows, v);
        if (got != ListingTracks::Ok)
            return unlisted(got, c.generation);
        return play_tracks(rows, v, c.index, c.pos_ms, c.listing, c.shuffle);
    case w::Call::Request:
        if (c.listed) {
            got = shelf_.listing_tracks(uint32_t(c.generation), c.listing, rows, v);
            if (got != ListingTracks::Ok)
                return unlisted(got, c.generation);
            return request_tracks(rows, v, c.index, c.listing, c.shuffle);
        }
        v = shelf_.current();
        for (int64_t t : c.ids)
            rows.push_back(v->track_of(uint64_t(t)));
        return request_tracks(rows, v, c.index, {}, c.shuffle);
    case w::Call::Commit: {
        if (!build_.id || build_.id != c.id)
            return w::Reply::of_flag(false);
        Build b = std::move(build_);
        build_ = Build{};
        start_build(b);
        return w::Reply::of_flag(true);
    }
    case w::Call::Veto:
        if (build_.id == c.id)
            build_ = Build{};
        return w::Reply::done();
    case w::Call::Toggle:
        if (session_.status() == fa::Session::Status::Playing) {
            session_.pause();
        } else {
            session_.lost(eng_.loss_word());
            step_back();
            resume();
        }
        return w::Reply::done();
    case w::Call::Pause:
        session_.pause();
        return w::Reply::done();
    case w::Call::Resume:
        session_.lost(eng_.loss_word());
        step_back();
        resume();
        return w::Reply::done();
    case w::Call::Next:
        if (!q_.empty()) {
            refeed_ = false;
            moved_ = true;
            fed(!session_.yielded() && q_.next_slot() >= 0, [&]() { session_.next(); });
            seq_++;
        }
        return w::Reply::done();
    case w::Call::Prev:
        if (q_.empty())
            return w::Reply::done();
        refeed_ = false;
        moved_ = true;
        if (session_.status() != fa::Session::Status::Stopped && position_ms() >= kRestartMs) {
            seek_ms(0, true);
        } else {
            edge(fd::PlayEdge::Seek, q_.key(q_.current_row()), position_ms());
            bool take = !session_.yielded() &&
                        (q_.prev_slot() >= 0 || session_.status() != fa::Session::Status::Stopped);
            fed(take, [&]() { session_.prev(); });
        }
        seq_++;
        return w::Reply::done();
    case w::Call::Seek:
        seek_ms(c.pos_ms);
        return w::Reply::done();
    case w::Call::Stop:
        if (session_.status() == fa::Session::Status::Playing)
            session_.pause();
        write_spot(-1, true);
        seek_ms(0, true);
        idle_key_ = fd::books_on() && !q_.empty() && spot_ahead() ? q_.key(q_.current_row()) : 0;
        return w::Reply::done();
    case w::Call::Enqueue:
    case w::Call::PlayNext:
        v = shelf_.current();
        for (int64_t id : c.ids)
            rows.push_back(v->track_of(uint64_t(id)));
        return add_tracks(rows, v, c.tag == w::Call::PlayNext, {});
    case w::Call::EnqueueListing:
    case w::Call::PlayNextListing:
        got = shelf_.listing_tracks(uint32_t(c.generation), c.listing, rows, v);
        if (got != ListingTracks::Ok)
            return unlisted(got, c.generation);
        return add_tracks(rows, v, c.tag == w::Call::PlayNextListing, c.listing);
    case w::Call::Move:
        return move(c.from, c.to, c.revision);
    case w::Call::Remove:
        return remove(c.index, c.revision);
    case w::Call::PlayAt:
        build_ = Build{};
        return play_at(c.index, c.revision);
    case w::Call::PlayNextAt:
        return play_next_at(c.index, c.revision);
    case w::Call::Clear:
        clear();
        return w::Reply::done();
    case w::Call::Shuffle:
        if (book_queue())
            return w::Reply::done();
        if (c.on != q_.shuffle() && !q_.empty()) {
            q_.set_shuffle(c.on);
            fed(requeue_feeds(), [&]() { session_.requeue(); });
        } else if (q_.empty()) {
            q_.set_shuffle(c.on);
        }
        return w::Reply::done();
    case w::Call::SetRepeat:
        if (book_queue())
            return w::Reply::done();
        if (fa::Repeat(int(c.mode)) != q_.repeat()) {
            q_.set_repeat(fa::Repeat(int(c.mode)));
            if (!q_.empty())
                fed(requeue_feeds(), [&]() { session_.requeue(); });
        }
        return w::Reply::done();
    case w::Call::AddRoot:
        return shelf_.add_root(c.uri);
    case w::Call::RemoveRoot: {
        uint32_t gone = UINT32_MAX;
        w::Reply out = shelf_.remove_root(c.uri, gone);
        if (gone != UINT32_MAX) {
            std::string prefix = c_.tree + "/r" + std::to_string(gone) + "/";
            bool hit = false;
            for (uint32_t s = q_.count(); s-- > 0;) {
                uint32_t row = q_.row_at(s);
                if (q_.path(row).compare(0, prefix.size(), prefix) == 0 && q_.remove_slot(s)) {
                    if (row < row_ids_.size())
                        row_ids_.erase(row_ids_.begin() + long(row));
                    hit = true;
                }
            }
            if (hit) {
                moved_ = true;
                fed(requeue_feeds(), [&]() { session_.requeue(); });
                if (q_.empty())
                    unsave_queue();
            }
            if (held_) {
                held_roots_.erase(std::remove(held_roots_.begin(), held_roots_.end(), gone), held_roots_.end());
                if (held_roots_.empty())
                    release();
            }
        }
        return out;
    }
    case w::Call::Rescan:
        return w::Reply::of_id(int64_t(shelf_.rescan()));
    case w::Call::Rebuild:
        return shelf_.rebuild();
    case w::Call::Pin:
        return shelf_.pin(c.kind, c.id, true);
    case w::Call::Unpin:
        return shelf_.pin(c.kind, c.id, false);
    case w::Call::ToggleFavorite:
        return shelf_.toggle_favorite(c.id);
    case w::Call::CreatePlaylist:
    case w::Call::PlaylistAdd:
    case w::Call::FavoritesAdd: {
        std::vector<uint64_t> ids;
        got = track_set(c, ids);
        if (got != ListingTracks::Ok)
            return unlisted(got, c.generation);
        if (c.tag == w::Call::CreatePlaylist)
            return shelf_.create_list(ids);
        if (c.tag == w::Call::FavoritesAdd)
            return shelf_.favorites_add(ids);
        return shelf_.list_add(c.id, ids);
    }
    case w::Call::PlaylistRemove:
        return shelf_.list_remove(c.id, c.index, c.revision);
    case w::Call::PlaylistMove:
        return shelf_.list_move(c.id, c.from, c.to, c.revision);
    case w::Call::FavoritesRemove:
        return shelf_.favorites_remove(c.index, c.revision);
    case w::Call::FavoritesMove:
        return shelf_.favorites_move(c.from, c.to, c.revision);
    case w::Call::DeletePlaylist: {
        bool gone = false;
        w::Reply r = shelf_.delete_list(c.id, &gone);
        if (gone && origin_.on && origin_.v.tag == w::Listing::PlaylistTracks && origin_.v.id == c.id) {
            q_.clear_origin(hex(w::encode(origin_.v)));
            origin_ = {};
        }
        return r;
    }
    case w::Call::Update:
        return update(c.sound);
    case w::Call::SetVolume:
        return volume(c.value);
    case w::Call::SetVolumePercent:
        return volume(percent_volume(c.value));
    case w::Call::StepVolume:
        if (!volume_.owned())
            return w::Reply::done();
        return volume(volume_step(volume_.volume(), c.value, sound_.volume_step));
    case w::Call::EqOn:
        return eq_reply(eq_.set_on(slot_of(c), c.on, now_ms()));
    case w::Call::EqPick:
        return eq_reply(eq_.pick(slot_of(c), c.key, now_ms()));
    case w::Call::EqPreamp:
        return eq_reply(eq_.set_preamp(slot_of(c), c.value, now_ms()));
    case w::Call::EqFilterSet:
        return eq_reply(eq_.set_filter(slot_of(c), c.index, c.part, c.value, now_ms()));
    case w::Call::EqAdd:
        return eq_reply(eq_.add_filter(slot_of(c), eq_filter(c.filter), now_ms()));
    case w::Call::EqRemove:
        return eq_reply(eq_.remove_filter(slot_of(c), now_ms()));
    case w::Call::EqSave:
        return eq_reply(eq_.save_preset(slot_of(c), now_ms()));
    case w::Call::EqReset:
        return eq_reply(eq_.reset_custom(slot_of(c), now_ms()));
    case w::Call::EqDelete:
        return eq_reply(eq_.delete_preset(c.key, now_ms()));
    case w::Call::EqImport: {
        EqResult r;
        owed = !eq_.import(id, slot_of(c), c.name, c.text, now_ms(), r);
        return eq_reply(r);
    }
    case w::Call::EqUpdate:
        return eq_reply(eq_.update_preset(slot_of(c), c.name, now_ms()));
    case w::Call::EqExport:
        return eq_reply(eq_.export_text(c.key));
    case w::Call::EqRename:
        return eq_reply(eq_.rename_preset(c.key, c.name, now_ms()));
    case w::Call::EqMark:
        eq_.mark(slot_of(c), c.id);
        return w::Reply::done();
    case w::Call::EqRestore:
        return eq_reply(eq_.restore(slot_of(c), c.id, now_ms()));
    case w::Call::PlaylistRename:
        return shelf_.rename_list(c.id, c.name);
    case w::Call::SetOffset:
        shelf_.set_offset(c.id, c.value);
        return w::Reply::done();
    case w::Call::SetDop:
        return set_dop(c.on);
    case w::Call::SetPlay:
        return set_play(c.play);
    case w::Call::SetArtists:
        return shelf_.set_artists(c.on);
    case w::Call::Delete:
        return delete_tracks(c, id, owed);
    case w::Call::Skip:
        if (c.pos_ms < -kMaxSkipMs || c.pos_ms > kMaxSkipMs)
            return w::Reply::failed(w::Fault::Argument, "skip");
        return skip_ms(c.pos_ms) ? w::Reply::done() : w::Reply::failed(w::Fault::Refused, "");
    case w::Call::Speed:
        if (std::find(std::begin(kSpeedPct), std::end(kSpeedPct), c.value) == std::end(kSpeedPct))
            return w::Reply::failed(w::Fault::Argument, "speed");
        return set_book_speed(uint32_t(c.value)) ? w::Reply::done() : w::Reply::failed(w::Fault::Refused, "");
    case w::Call::Spot: {
        uint64_t track = 0;
        uint32_t ms = 0, speed = 0;
        if (!book_spot(uint64_t(c.id), track, ms, speed))
            return w::Reply::done();
        w::Reply r;
        r.tag = w::Reply::Spot;
        r.track = int64_t(track);
        r.ms = int64_t(ms);
        r.speed = int32_t(speed);
        return r;
    }
    }
    return w::Reply::failed(w::Fault::Argument, "unknown call");
}

w::Reply Core::delete_tracks(const w::Call& c, int64_t id, bool& owed)
{
    std::shared_ptr<const View> v = shelf_.current();
    if (c.generation != int64_t(v->gen()))
        return w::Reply::expired(c.generation);
    if (!shelf_.card_settled())
        return w::Reply::failed(w::Fault::Busy, kLoading);
    if (shelf_.holding())
        return w::Reply::deleted(w::DelAnswer::NoCard, c.value);
    const fd::Snapshot& s = v->snap();
    std::vector<uint32_t> tracks;
    uint32_t album = target_tracks(*v, c.kind, c.id, tracks);
    uint32_t book = fd::kNone;
    bool file = false;
    if (album != fd::kNone && fd::books_on() && s.book_album(album)) {
        book = album;
    } else if (album == fd::kNone && tracks.size() == 1 && chapter_of(s, tracks[0], book) && fd::books_on() &&
               s.book_album(book)) {
        file = true;
        const fd::LibAlbum& a = s.album(book);
        for (uint32_t i = 0; i < a.count; i++) {
            uint32_t t = s.album_track(a.first + i);
            if (t != tracks[0] && s.track(t).path == s.track(tracks[0]).path)
                tracks.push_back(t);
        }
    } else {
        book = fd::kNone;
    }
    if (std::any_of(tracks.begin(), tracks.end(), [&](uint32_t t) { return deleting(*v, t); }))
        return w::Reply::deleted(w::DelAnswer::Running, c.value);
    fd::PathRec first;
    uint32_t root = 0;
    std::string rel;
    if (tracks.empty() || !s.path(tracks[0], first) || !root_of(first.path, root, rel))
        return w::Reply::deleted(w::DelAnswer::Refused, c.value);
    std::vector<w::Root> roots = shelf_.roots();
    if (std::none_of(roots.begin(), roots.end(), [root](const w::Root& r) { return r.id == root && r.available; }))
        return w::Reply::deleted(w::DelAnswer::NoCard, c.value);
    std::string top = c_.tree + "/r" + std::to_string(root);
    switch (shelf_.remover().access(top)) {
    case RootAccess::ReadOnly:
        return w::Reply::deleted(w::DelAnswer::ReadOnly, c.value);
    case RootAccess::NoGrant:
        return w::Reply::deleted(w::DelAnswer::NoWrite, c.value);
    case RootAccess::Write:
        break;
    }
    if (album != fd::kNone && s.album(album).count != uint32_t(c.value))
        return w::Reply::deleted(w::DelAnswer::Refused, c.value);
    if (file && tracks.size() != uint32_t(c.value))
        return w::Reply::deleted(w::DelAnswer::Refused, c.value);
    if (book == fd::kNone &&
        std::any_of(tracks.begin(), tracks.end(), [&](uint32_t t) { return fd::track_sub(s.track(t)) != 0; }))
        return w::Reply::deleted(w::DelAnswer::Cue, c.value);
    if (album != fd::kNone && !v->album_deletable(album))
        return w::Reply::deleted(w::DelAnswer::Refused, c.value);
    DelBatch b;
    b.id = id;
    b.album = album != fd::kNone;
    b.root = top;
    for (uint32_t t : tracks) {
        fd::PathRec p;
        uint32_t r = 0;
        if (!s.path(t, p) || !root_of(p.path, r, rel) || r != root || !card_rel(rel))
            return w::Reply::deleted(w::DelAnswer::Refused, c.value);
        std::string at = c_.tree + "/" + p.path;
        if (std::none_of(b.paths.begin(), b.paths.end(), [&](const DelPath& d) { return d.path == at; }))
            b.paths.push_back(DelPath{at, p.size});
        b.ids.push_back(v->track_id(t));
    }
    bool hit = false;
    for (uint32_t i = q_.count(); i-- > 0;) {
        uint32_t row = q_.row_at(i);
        const std::string& at = q_.path(row);
        bool gone = std::any_of(b.paths.begin(), b.paths.end(), [&](const DelPath& p) { return p.path == at; });
        bool cur = i == q_.current_slot();
        if (gone && q_.remove_slot(i)) {
            if (row < row_ids_.size())
                row_ids_.erase(row_ids_.begin() + long(row));
            if (cur)
                replug_.playing = false;
            hit = true;
        }
    }
    if (hit) {
        moved_ = true;
        fed(requeue_feeds(), [&]() { session_.requeue(); });
        if (q_.empty())
            unsave_queue();
        seq_++;
    }
    b.seq = shelf_.card_seq();
    {
        std::lock_guard<std::mutex> l(del_mu_);
        del_guard_.insert(b.ids.begin(), b.ids.end());
    }
    del_.post(std::move(b));
    owed = true;
    return w::Reply::done();
}

ListingTracks Core::track_set(const w::Call& c, std::vector<uint64_t>& ids)
{
    std::shared_ptr<const View> v;
    std::vector<uint32_t> rows;
    if (c.listed) {
        ListingTracks got = shelf_.listing_tracks(uint32_t(c.generation), c.listing, rows, v);
        if (got != ListingTracks::Ok)
            return got;
        if (c.listing.tag == w::Listing::Books)
            return ListingTracks::Refused;
        uint32_t album = c.listing.tag == w::Listing::AlbumTracks ? v->album_of(uint64_t(c.listing.id)) : fd::kNone;
        if (fd::books_on() && album != fd::kNone && v->snap().book_album(album))
            return ListingTracks::Refused;
    } else {
        v = shelf_.current();
        for (int64_t id : c.ids)
            rows.push_back(v->track_of(uint64_t(id)));
    }
    for (uint32_t t : rows)
        if (t != fd::kNone)
            ids.push_back(v->track_id(t));
    return ListingTracks::Ok;
}

void Core::restore(w::ResumeMode mode)
{
    fa::PlayState st;
    save_ = shelf_.books_save();
    if (mode == w::ResumeMode::Off || !fa::load_state(c_.files, st)) {
        restore_modes(mode == w::ResumeMode::Off);
        return;
    }
    if (mode == w::ResumeMode::Track) {
        st.position = 0;
        st.rate = 0;
        save_start_state(st.index, st.shuffle, st.repeat, st.rev, st.save);
    }
    if (!st.rate && st.position && st.index < st.paths.size())
        st.rate = fa::dsd_pcm_file_rate(st.paths[st.index]);
    size_t count = st.paths.size();
    uint32_t rev = st.rev;
    uint32_t saved = st.save;
    save_ = std::max(save_, saved);
    if (book_state(st)) {
        if (music_ < 0)
            music_ = shelf_.kept_repeat();
        st.repeat = fa::Repeat::Off;
    }
    std::vector<uint64_t> ids;
    std::vector<uint8_t> b;
    if (read_store(c_.files + "/" + kIdsFile, b)) {
        w::Reader in(b.data(), b.size());
        uint32_t r = uint32_t(in.i32());
        int32_t n = in.i32();
        for (int32_t i = 0; i < n && in.ok(); i++)
            ids.push_back(uint64_t(in.i64()));
        if (!in.ok() || r != rev || ids.size() != count)
            ids.clear();
    }
    uint64_t pos = st.position;
    bool take = !session_.yielded() && !st.paths.empty();
    fed(take, [&]() { session_.restore(std::move(st), true); });
    row_ids_ = ids.empty() ? std::vector<uint64_t>(q_.count(), 0) : ids;
    if (q_.count() > 0 && !q_.origin(0).empty()) {
        std::vector<uint8_t> raw;
        w::Listing l;
        if (unhex(q_.origin(0), raw) && w::decode(raw.data(), raw.size(), l))
            origin_ = l;
    }
    saved_rev_ = q_.rev();
    queue_saved_ = true;
    last_status_ = session_.status();
    last_key_save_ = q_.empty() ? 0 : q_.key(q_.current_row());
    book_restore_ = BookRestore{true, mode == w::ResumeMode::Position, saved, q_.rev(), last_key_save_};
    fd::log_info("funeplayer: restored %u tracks at %u, %llu frames, paused\n", q_.count(), q_.current_row(),
                 (unsigned long long)pos);
}

void Core::settle_restore()
{
    bool untouched = book_restore_.on && fd::books_on() && !q_.empty() && q_.rev() == book_restore_.rev &&
                     q_.key(q_.current_row()) == book_restore_.key &&
                     session_.status() != fa::Session::Status::Playing;
    if (untouched && current_track() == fd::kNone)
        return;
    BookRestore r = std::exchange(book_restore_, BookRestore{});
    if (!untouched)
        return;
    if (r.position && !restore_book(r.saved))
        return;
    uint32_t key = q_.key(q_.current_row());
    idle_key_ = spot_ahead() ? key : 0;
    last_key_save_ = key;
    last_status_ = session_.status();
    save_state();
}

bool Core::restore_book(uint32_t saved)
{
    std::shared_ptr<const View> v = shelf_.current();
    const fd::Snapshot& s = v->snap();
    uint32_t album;
    if (!fd::books_on() || !saved || !chapter_of(s, current_track(), album))
        return true;
    auto fail = [&](const char* why) {
        fd::log_info("funeplayer: book restore failed, %s\n", why);
        frozen_ = fa::PlayState{};
        frozen_.index = q_.current_row();
        frozen_.position = session_.position();
        frozen_.rate = session_.position_rate();
        frozen_.shuffle = q_.shuffle();
        frozen_.repeat = book_queue() ? music() : q_.repeat();
        frozen_.playing = false;
        frozen_.rev = q_.rev();
        frozen_.save = saved;
        bool from_book = book_queue();
        q_.set(std::vector<std::string>{}, 0, false);
        if (from_book)
            q_.set_repeat(music());
        row_ids_.clear();
        origin_ = {};
        fed(requeue_feeds(), [&]() { session_.requeue(); });
        seq_++;
        kept_rev_ = q_.rev();
        return false;
    };
    if (shelf_.books_unread())
        return fail("books.bin could not be read");
    std::optional<BookSpot> b = shelf_.book(v->album_id(album));
    if (!b || b->seq <= saved || (b->flags & kBookFinished))
        return true;
    std::vector<uint32_t> all = chapters(s, album);
    uint32_t index = 0, at = 0, slot = fd::kNone;
    bool unread = false;
    if (!locate(s, all, *b, index, at, &unread))
        return unread ? fail("a chapter's path record could not be read") : true;
    for (uint32_t i = 0; i < q_.count() && slot == fd::kNone; i++) {
        uint64_t id = id_at_row(q_.row_at(i));
        if (id && v->track_of(id) == all[index])
            slot = i;
    }
    if (slot != fd::kNone) {
        moved_ = true;
        fed(!session_.yielded(), [&]() { session_.play_slot(slot, at, true, 1000); });
        seq_++;
    }
    return true;
}

void Core::restore_modes(bool off)
{
    std::vector<uint8_t> b;
    fa::PlayState st;
    uint32_t rev = 0;
    if (fd::read_file(c_.files + "/" + kStateFile, b, kStateCap) &&
        fa::decode_state(std::string(b.begin(), b.end()), st, rev)) {
        q_.set_repeat(st.repeat);
        q_.set_shuffle(st.shuffle);
    }
    if (!off)
        return;
    unsave_queue();
    save_start_state(0, q_.shuffle(), q_.repeat(), q_.rev(), 0);
    fd::log_info("funeplayer: resume off, queue not restored\n");
}

void Core::save_start_state(uint32_t index, bool shuffle, fa::Repeat repeat, uint32_t rev, uint32_t save)
{
    fa::PlayState st;
    st.index = index;
    st.shuffle = shuffle;
    st.repeat = repeat;
    st.rev = rev;
    st.save = save;
    persist_.write(c_.files + "/" + kStateFile, text_bytes(fa::encode_state(st)));
}

void Core::resolve_rows()
{
    std::shared_ptr<const View> v;
    size_t prefix = c_.tree.size() + 1;
    for (uint32_t r = 0; r < row_ids_.size() && r < q_.count(); r++) {
        if (row_ids_[r])
            continue;
        if (!v)
            v = shelf_.current();
        const std::string& p = q_.path(r);
        if (p.size() <= prefix)
            continue;
        uint32_t t = v->track_at(p.substr(prefix), q_.span(r).begin_ms);
        if (t != fd::kNone)
            row_ids_[r] = v->track_id(t);
    }
    if (v) {
        rev_shown_ = false;
        queue_saved_ = false;
    }
}

void Core::save_queue()
{
    if (q_.empty() || (queue_saved_ && q_.rev() == saved_rev_))
        return;
    persist_.write(c_.files + "/" + kQueueFile, fa::encode_queue(q_));
    w::Writer o;
    o.i32(int32_t(q_.rev()));
    o.i32(int32_t(row_ids_.size()));
    for (uint64_t id : row_ids_)
        o.i64(int64_t(id));
    write_store(&persist_, c_.files + "/" + kIdsFile, seal_store(o));
    saved_rev_ = q_.rev();
    queue_saved_ = true;
}

void Core::unsave_queue()
{
    persist_.remove(c_.files + "/" + kQueueFile, c_.files);
    persist_.remove(c_.files + "/" + kIdsFile, c_.files);
}

void Core::save_state()
{
    last_save_ = now_ms();
    fa::PlayState st;
    bool kept = frozen_.save && q_.rev() == kept_rev_;
    if (kept) {
        st.index = frozen_.index;
        st.position = frozen_.position;
        st.rate = frozen_.rate;
        st.shuffle = frozen_.shuffle;
        st.repeat = frozen_.repeat;
        st.playing = frozen_.playing;
        st.rev = frozen_.rev;
    } else {
        bool stopped = session_.status() == fa::Session::Status::Stopped;
        st.index = q_.empty() ? 0 : q_.current_row();
        st.position = stopped ? 0 : session_.position();
        st.rate = stopped ? 0 : session_.position_rate();
        st.shuffle = q_.shuffle();
        st.repeat = book_queue() ? music() : q_.repeat();
        st.playing = session_.status() == fa::Session::Status::Playing;
        st.rev = q_.rev();
        frozen_.save = 0;
    }
    st.save = kept ? frozen_.save : ++save_;
    persist_.write(c_.files + "/" + kStateFile, text_bytes(fa::encode_state(st)));
    if (c_.boot.empty())
        save_play();
}

void Core::save_sound()
{
    sound_saves_++;
    w::Writer o;
    o.flag(sound_.gapless);
    o.i32(sound_.crossfade_ms);
    o.i32(int32_t(sound_.replay_gain));
    o.f32(sound_.preamp_db);
    o.i32(int32_t(sound_.crossfeed));
    o.i32(sound_.width);
    o.i32(int32_t(sound_.tube));
    o.i32(int32_t(sound_.output));
    const std::vector<DacRecord>& levels = volume_.levels();
    o.i32(int32_t(levels.size()));
    for (const DacRecord& d : levels) {
        o.i32(d.dac.vendor);
        o.i32(d.dac.product);
        o.str(d.dac.serial);
        o.i32(d.level);
    }
    int32_t cur = -1;
    for (size_t i = 0; i < levels.size(); i++)
        if (has_current_ && levels[i].dac == current_)
            cur = int32_t(i);
    o.i32(cur);
    for (const DacRecord& d : levels) {
        o.flag(d.dop);
        o.flag(d.dop_rates);
        o.flag(d.unit.present);
        o.i32(d.unit.id);
        o.i32(d.unit.min);
        o.i32(d.unit.max);
        o.i32(d.unit.res);
        o.i32(int32_t(d.unit.volume));
        o.i32(int32_t(d.unit.mute));
        o.flag(d.unit_live);
    }
    o.i32(int32_t(sound_.priority));
    o.i32(sound_.volume_step);
    o.i32(sound_.max_volume);
    o.i32(sound_.power_on_volume);
    o.i32(sound_.balance);
    write_store(&persist_, c_.files + "/" + kSoundFile, seal_store(o));
}

void Core::load_sound()
{
    std::vector<uint8_t> b;
    if (!read_store(c_.files + "/" + kSoundFile, b))
        return;
    w::Reader in(b.data(), b.size());
    w::Sound s;
    s.gapless = in.flag();
    s.crossfade_ms = in.i32();
    s.replay_gain = w::ReplayGain(in.tag(3));
    s.preamp_db = in.f32();
    s.crossfeed = w::Crossfeed(in.tag(4));
    s.width = in.i32();
    s.tube = w::Tube(in.tag(4));
    s.output = w::Output(in.tag(3));
    std::vector<DacRecord> levels;
    int32_t n = in.i32();
    for (int32_t i = 0; i < n && in.ok(); i++) {
        DacRecord d;
        d.dac.vendor = uint16_t(in.i32());
        d.dac.product = uint16_t(in.i32());
        d.dac.serial = in.str();
        d.level = in.i32();
        levels.push_back(d);
    }
    if (!in.ok())
        return;
    int32_t cur = -1;
    if (!in.done()) {
        std::vector<DacRecord> more = levels;
        int32_t c = in.i32();
        for (DacRecord& d : more) {
            d.dop = in.flag();
            d.dop_rates = in.flag();
            d.unit.present = in.flag();
            d.unit.id = uint8_t(in.i32());
            d.unit.min = in.i32();
            d.unit.max = in.i32();
            d.unit.res = in.i32();
            d.unit.volume = uint32_t(in.i32());
            d.unit.mute = uint32_t(in.i32());
            d.unit_live = in.flag();
        }
        if (in.ok()) {
            levels = more;
            cur = c;
        }
    }
    if (in.ok() && !in.done()) {
        w::Sound t = s;
        t.priority = w::Priority(in.tag(3));
        t.volume_step = in.i32();
        t.max_volume = in.i32();
        t.power_on_volume = in.i32();
        t.balance = in.i32();
        if (in.ok())
            s = t;
    }
    sound_ = s;
    volume_.restore(levels);
    if (cur >= 0 && size_t(cur) < levels.size()) {
        current_ = levels[size_t(cur)].dac;
        has_current_ = true;
    }
}

size_t Core::play_through()
{
    if (play_.through == w::Through::Off || q_.empty() || !shelf_.ready() || q_.repeat() != fa::Repeat::Off ||
        q_.next_slot() >= 0 || session_.status() != fa::Session::Status::Playing)
        return 0;
    uint32_t tail = q_.key(q_.current_row());
    if (tail == through_key_)
        return 0;
    uint32_t last = q_.count() - 1;
    std::shared_ptr<const View> now = shelf_.current();
    uint32_t album;
    if (fd::books_on() && chapter_of(now->snap(), now->track_of(id_at_row(last)), album)) {
        through_key_ = tail;
        return 0;
    }
    w::Listing songs;
    songs.tag = w::Listing::Songs;
    std::string library = hex(w::encode(songs));
    std::shared_ptr<const View> v;
    std::vector<uint32_t> tracks;
    w::Opt<w::Listing> origin;
    switch (play_.through) {
    case w::Through::Off:
        return 0;
    case w::Through::Playlist: {
        ThroughList got = shelf_.through_list(play_.list.v, tracks, v);
        if (got == ThroughList::Wait) {
            if (through_wait_ != tail)
                fd::log_info("funeplayer: play through: playlist %lld not read yet\n",
                             static_cast<long long>(play_.list.v.id));
            through_wait_ = tail;
            return 0;
        }
        if (got == ThroughList::Gone)
            fd::log_info("funeplayer: play through: playlist %lld not found\n", static_cast<long long>(play_.list.v.id));
        if (got != ThroughList::Ready || tracks.empty() || q_.origin(last) == hex(w::encode(play_.list.v))) {
            through_key_ = tail;
            return 0;
        }
        origin = play_.list.v;
        break;
    }
    case w::Through::Library: {
        for (uint32_t r = 0; r < q_.count(); r++)
            if (q_.origin(r) == library) {
                through_key_ = tail;
                return 0;
            }
        v = shelf_.current();
        const fd::Snapshot& s = v->snap();
        for (uint32_t i = 0; i < s.music_tracks(); i++)
            tracks.push_back(s.song_order(i));
        origin = songs;
        break;
    }
    case w::Through::Folders:
    case w::Through::Albums: {
        if (q_.origin(last) == library) {
            through_key_ = tail;
            return 0;
        }
        v = shelf_.current();
        uint64_t id = id_at_row(last);
        uint32_t t = id ? v->track_of(id) : fd::kNone;
        if (t == fd::kNone)
            return 0;
        const fd::Snapshot& s = v->snap();
        if (play_.through == w::Through::Albums) {
            uint32_t i = 0;
            while (i < s.music_albums() && s.album_order(i) != s.track(t).album)
                i++;
            while (++i < s.music_albums() && tracks.empty()) {
                const fd::LibAlbum& a = s.album(s.album_order(i));
                for (uint32_t k = 0; k < a.count; k++)
                    tracks.push_back(s.album_track(a.first + k));
            }
            break;
        }
        const fd::Folders* f = v->folders();
        std::string rel;
        if (!f || !v->path_of(t, rel))
            return 0;
        size_t slash = rel.rfind('/');
        uint32_t d = f->find(slash == std::string::npos ? std::string() : rel.substr(0, slash));
        uint32_t n = d == fd::kNone ? fd::kNone : f->next(d);
        for (uint32_t k = 0; n != fd::kNone && k < f->dir(n).own; k++)
            tracks.push_back(f->own_track(n, k));
        break;
    }
    }
    std::vector<Pick> picks;
    v->picks(tracks, picks);
    std::vector<uint32_t> out;
    for (const w::Root& r : shelf_.roots())
        if (!r.available)
            out.push_back(uint32_t(r.id));
    picks.erase(std::remove_if(picks.begin(), picks.end(), [&](const Pick& p) { return under_roots(p.path, out); }),
                picks.end());
    through_key_ = tail;
    if (picks.empty())
        return 0;
    std::vector<std::string> paths;
    std::vector<fa::Span> spans;
    std::vector<uint64_t> ids;
    for (Pick& p : picks) {
        paths.push_back(std::move(p.path));
        spans.push_back(p.span);
        ids.push_back(p.id);
    }
    size_t added = paths.size();
    q_.append_block(std::move(paths), spans, origin.on ? hex(w::encode(origin.v)) : std::string());
    row_ids_.insert(row_ids_.end(), ids.begin(), ids.end());
    fed(requeue_feeds(), [&]() { session_.requeue(); });
    seq_++;
    edited();
    return added;
}

w::Reply Core::set_play(const w::PlayPrefs& p)
{
    if (!play_ok(p))
        return w::Reply::failed(w::Fault::Argument, "play prefs");
    if (p.through != play_.through || p.list != play_.list || p.through == w::Through::Playlist)
        through_key_ = 0;
    play_ = p;
    save_play();
    return w::Reply::done();
}

void Core::save_play()
{
    w::Writer o;
    o.i32(int32_t(play_.through));
    o.flag(play_.list.on);
    if (play_.list.on)
        w::put(o, play_.list.v);
    o.i32(int32_t(play_.resume));
    o.str(c_.boot.empty() ? std::string(kNoBoot) : c_.boot);
    o.i64(c_.clock());
    write_store(&persist_, c_.files + "/" + kPlayFile, seal_store(o));
}

bool Core::load_play()
{
    std::vector<uint8_t> b;
    if (!read_store(c_.files + "/" + kPlayFile, b))
        return false;
    w::Reader in(b.data(), b.size());
    w::PlayPrefs p;
    p.through = w::Through(in.i32());
    if (in.flag()) {
        p.list.on = true;
        w::get(in, p.list.v);
    }
    p.resume = w::ResumeMode(in.i32());
    if (!in.ok() || !play_ok(p))
        return false;
    play_ = p;
    std::string boot = in.str();
    int64_t stamp = in.i64();
    if (!in.ok())
        return false;
    bool known = !boot.empty() && boot != kNoBoot && !c_.boot.empty();
    return (known && boot != c_.boot) || stamp > c_.clock();
}

}
