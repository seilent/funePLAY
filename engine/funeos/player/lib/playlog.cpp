#include "playlog.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>

#include "../board/board.h"
#include "../core/ifaces.h"
#include "persist.h"
#include "util.h"

namespace fd {

namespace {

constexpr size_t kHeadFixed = 8 + 8 + 4 + 4 + 4 + 1 + 4;
constexpr size_t kReadCap = 4u << 20;
constexpr size_t kSideReadCap = 64u << 10;
constexpr size_t kSideIdMax = 12;
constexpr size_t kRecordMax = 1u << 20;
constexpr int64_t kJobPollMs = 1000;
constexpr int64_t kRxLenMax = 86400000;
constexpr int64_t kRxBackMs = 600000;
constexpr int64_t kRxBackSlackMs = 5000;
constexpr int64_t kRxRepeatEndMs = 10000;
constexpr int64_t kRxRepeatStartMs = 5000;
constexpr std::string_view kRxUnknown = "<unknown>";

template <class T> void put(std::vector<uint8_t>& out, const T& v)
{
    const uint8_t* p = (const uint8_t*)&v;
    out.insert(out.end(), p, p + sizeof v);
}

void put_str(std::vector<uint8_t>& out, const std::string& s)
{
    put(out, (uint32_t)s.size());
    out.insert(out.end(), s.begin(), s.end());
}

struct Cursor {
    const uint8_t* p;
    size_t n, at = 0;
    bool ok = true;

    template <class T> T get()
    {
        T v{};
        if (!ok || n - at < sizeof v) {
            ok = false;
            return v;
        }
        memcpy(&v, p + at, sizeof v);
        at += sizeof v;
        return v;
    }
    std::string str()
    {
        uint32_t len = get<uint32_t>();
        if (!ok || n - at < len) {
            ok = false;
            return {};
        }
        std::string s((const char*)p + at, len);
        at += len;
        return s;
    }
};

bool write_side(const PlayLogIo& io, const std::string& path, const std::vector<uint8_t>& b)
{
    if (b.empty())
        return unlink(path.c_str()) == 0 || errno == ENOENT;
    return io.rewrite ? io.rewrite(path, b) : write_atomic(path, b.data(), b.size(), "", board::kDataMode);
}

void side_done(bool ok, const std::string& name, std::atomic<bool>& bad)
{
    if (ok)
        bad = false;
    else if (!bad.exchange(true))
        fprintf(stderr, "funeos: %s service table not saved\n", name.c_str());
}

uint32_t side_crc(PlayEntry e)
{
    e.timed = e.has_zone = false;
    e.start_local_s = 0;
    e.zone_s = 0;
    std::vector<uint8_t> r = play_record(e);
    uint32_t crc;
    memcpy(&crc, r.data() + r.size() - 4, 4);
    return crc;
}

bool rx_len_ok(int64_t dur) { return play_len_ok(dur) && dur <= kRxLenMax; }

}

std::string play_text(const std::string& s)
{
    if (s.size() <= kPlayTextMax)
        return s;
    size_t n = kPlayTextMax;
    while (n > 0 && ((uint8_t)s[n] & 0xC0) == 0x80)
        n--;
    return s.substr(0, n);
}

std::string_view play_trim(std::string_view s)
{
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ')
        a++;
    while (b > a && (unsigned char)s[b - 1] <= ' ')
        b--;
    return s.substr(a, b - a);
}

std::vector<uint8_t> play_record(const PlayEntry& e)
{
    std::vector<uint8_t> b;
    put(b, e.seq);
    put(b, (uint8_t)((e.timed ? 1 : 0) | (e.has_zone ? 2 : 0) | (e.live_seen ? 4 : 0) | (e.web ? 8 : 0)));
    put(b, e.start_local_s);
    put(b, e.zone_s);
    put(b, e.played_ms);
    put(b, e.dur_ms);
    put(b, e.track);
    put(b, e.track_no);
    for (const std::string* s : {&e.title, &e.artist, &e.album, &e.album_artist, &e.card})
        put_str(b, *s);
    for (const std::vector<std::string>* v : {&e.artists, &e.mbids}) {
        put(b, (uint32_t)v->size());
        for (const std::string& s : *v)
            put_str(b, s);
    }
    std::vector<uint8_t> out;
    put(out, (uint32_t)b.size());
    out.insert(out.end(), b.begin(), b.end());
    put(out, crc32(b.data(), b.size()));
    return out;
}

bool play_parse(const uint8_t* p, size_t n, PlayEntry& e)
{
    Cursor c{p, n};
    e = PlayEntry();
    e.seq = c.get<uint32_t>();
    uint8_t f = c.get<uint8_t>();
    e.timed = f & 1;
    e.has_zone = f & 2;
    e.live_seen = f & 4;
    e.web = f & 8;
    e.start_local_s = c.get<int64_t>();
    e.zone_s = c.get<int32_t>();
    e.played_ms = c.get<uint32_t>();
    e.dur_ms = c.get<uint32_t>();
    e.track = c.get<uint64_t>();
    e.track_no = c.get<uint16_t>();
    for (std::string* s : {&e.title, &e.artist, &e.album, &e.album_artist, &e.card})
        *s = c.str();
    for (std::vector<std::string>* v : {&e.artists, &e.mbids}) {
        uint32_t k = c.get<uint32_t>();
        for (uint32_t i = 0; c.ok && i < k; i++)
            v->push_back(c.str());
    }
    return c.ok && c.at == n;
}

PlayLog::PlayLog()
    : disk_(std::make_shared<Disk>()), durable_(std::make_shared<std::atomic<uint32_t>>(0)),
      landed_(std::make_shared<std::atomic<uint32_t>>(0)), dirty_(std::make_shared<std::atomic<bool>>(false)),
      ok_(std::make_shared<std::atomic<bool>>(false)), side_bad_(std::make_shared<std::atomic<bool>>(false))
{
}

PlayLog::~PlayLog() {}

void PlayLog::attach(Persist* p, const std::string& path, const char* name)
{
    persist_ = p;
    path_ = path;
    name_ = name;
}

bool PlayLog::new_log()
{
    uint64_t id;
    if (!urandom_read(&id, sizeof id))
        return false;
    id_ = id ? id : 1;
    next_ = 1;
    entries_.clear();
    edits_++;
    disk_->size = -1;
    dirty_->store(true);
    durable_->store(0);
    want_rewrite();
    return true;
}

void PlayLog::load()
{
    entries_.clear();
    edits_++;
    meta_.clear();
    zone_known_ = false;
    zone_ = 0;
    std::vector<uint8_t> in;
    bool have = !path_.empty() && read_file(path_, in, kReadCap);
    size_t at = 0;
    uint32_t first = 0, next = 0;
    bool head = have && in.size() >= kHeadFixed + 4 && memcmp(in.data(), kPlayLogMagic, 8) == 0;
    if (head) {
        Cursor c{in.data(), in.size()};
        c.at = 8;
        id_ = c.get<uint64_t>();
        first = c.get<uint32_t>();
        next = c.get<uint32_t>();
        zone_ = c.get<int32_t>();
        zone_known_ = c.get<uint8_t>() != 0;
        uint32_t ml = c.get<uint32_t>();
        head = c.ok && in.size() - c.at >= (size_t)ml + 4 && id_ != 0 && first != 0 && next >= first;
        if (head) {
            meta_.assign(in.begin() + (long)c.at, in.begin() + (long)(c.at + ml));
            c.at += ml;
            uint32_t crc;
            memcpy(&crc, in.data() + c.at, 4);
            head = crc == crc32(in.data(), c.at);
            at = c.at + 4;
        }
    }
    if (!head) {
        zone_known_ = false;
        zone_ = 0;
        meta_.clear();
        if (!new_log()) {
            id_ = 0;
            fprintf(stderr, "funeos: %s not started, no random bytes, plays are not logged\n", name_.c_str());
            return;
        }
        if (have)
            fprintf(stderr, "funeos: %s header bad, a new log starts\n", name_.c_str());
        bytes_ = header().size();
        return;
    }
    uint32_t low = first;
    while (in.size() - at >= 8) {
        uint32_t len;
        memcpy(&len, in.data() + at, 4);
        if (len > kRecordMax || in.size() - at - 8 < len)
            break;
        uint32_t crc;
        memcpy(&crc, in.data() + at + 4 + len, 4);
        PlayEntry e;
        if (crc != crc32(in.data() + at + 4, len) || !play_parse(in.data() + at + 4, len, e) || e.seq < low)
            break;
        low = e.seq + 1;
        entries_.push_back(std::move(e));
        at += 8 + len;
    }
    edits_++;
    load_side();
    next_ = std::max(next, low) + (uint32_t)((in.size() - at) / play_record(PlayEntry()).size());
    durable_->store(next_ - 1);
    if (at != in.size()) {
        fprintf(stderr, "funeos: %s cut at byte %zu of %zu, %zu entries kept\n", name_.c_str(), at, in.size(),
                entries_.size());
        disk_->size = -1;
        dirty_->store(true);
        want_rewrite();
    } else {
        disk_->size = (int64_t)in.size();
        dirty_->store(false);
    }
    bytes_ = at;
    cap();
}

void PlayLog::load_side()
{
    std::vector<uint8_t> in;
    std::string path = path_ + kPlayLogSide;
    if (!read_file(path, in, kSideReadCap)) {
        if (access(path.c_str(), F_OK) == 0)
            fprintf(stderr, "funeos: %s service table bad, ignored\n", name_.c_str());
        return;
    }
    uint32_t crc = 0;
    uint64_t id = 0;
    bool ok = in.size() >= 20 && memcmp(in.data(), kPlayLogSideMagic, 8) == 0;
    if (ok) {
        memcpy(&id, in.data() + 8, 8);
        memcpy(&crc, in.data() + in.size() - 4, 4);
        ok = crc == crc32(in.data(), in.size() - 4);
    }
    if (ok && id != id_) {
        fprintf(stderr, "funeos: %s service table of another log, ignored\n", name_.c_str());
        return;
    }
    Cursor c{in.data(), ok ? in.size() - 4 : 0};
    c.at = 16;
    while (ok && c.ok && c.at < c.n) {
        uint32_t seq = c.get<uint32_t>(), rc = c.get<uint32_t>();
        std::string svc = c.str();
        uint64_t key = c.get<uint64_t>();
        auto it = std::lower_bound(entries_.begin(), entries_.end(), seq,
                                   [](const PlayEntry& e, uint32_t s) { return e.seq < s; });
        if (c.ok && !svc.empty() && svc.size() <= kSideIdMax && it != entries_.end() && it->seq == seq &&
            side_crc(*it) == rc) {
            it->service = std::move(svc);
            it->service_key = key;
        }
    }
    if (!ok || !c.ok)
        fprintf(stderr, "funeos: %s service table bad, ignored\n", name_.c_str());
}

std::vector<uint8_t> PlayLog::header() const
{
    std::vector<uint8_t> h(kPlayLogMagic, kPlayLogMagic + 8);
    put(h, id_);
    put(h, entries_.empty() ? next_ : entries_.front().seq);
    put(h, next_);
    put(h, zone_);
    put(h, (uint8_t)(zone_known_ ? 1 : 0));
    put(h, (uint32_t)meta_.size());
    h.insert(h.end(), meta_.begin(), meta_.end());
    put(h, crc32(h.data(), h.size()));
    return h;
}

std::vector<uint8_t> PlayLog::image(uint32_t& newest) const
{
    std::vector<uint8_t> out = header();
    for (const PlayEntry& e : entries_) {
        std::vector<uint8_t> r = play_record(e);
        out.insert(out.end(), r.begin(), r.end());
    }
    newest = next_ - 1;
    return out;
}

std::vector<uint8_t> PlayLog::side() const
{
    std::vector<uint8_t> out;
    for (const PlayEntry& e : entries_) {
        if (e.service.empty())
            continue;
        if (out.empty()) {
            out.assign(kPlayLogSideMagic, kPlayLogSideMagic + 8);
            put(out, id_);
        }
        put(out, e.seq);
        put(out, side_crc(e));
        put_str(out, e.service);
        put(out, e.service_key);
    }
    if (!out.empty())
        put(out, crc32(out.data(), out.size()));
    return out;
}

void PlayLog::cap()
{
    if (entries_.size() <= cap_entries_ && bytes_ <= cap_bytes_)
        return;
    size_t drop = std::max<size_t>(1, entries_.size() / 10);
    while (entries_.size() > cap_entries_ + drop)
        drop++;
    entries_.erase(entries_.begin(), entries_.begin() + (long)std::min(drop, entries_.size()));
    edits_++;
    bytes_ = header().size();
    for (const PlayEntry& e : entries_)
        bytes_ += play_record(e).size();
    fprintf(stderr, "funeos: %s full, the oldest %zu entries dropped\n", name_.c_str(), drop);
    want_rewrite();
}

uint32_t PlayLog::append(PlayEntry e)
{
    if (!id_)
        return 0;
    e.seq = next_++;
    e.stamp = 0;
    std::vector<uint8_t> rec = play_record(e);
    bytes_ += rec.size();
    entries_.push_back(std::move(e));
    edits_++;
    uint32_t seq = entries_.back().seq;
    std::vector<uint8_t> svc = entries_.back().service.empty() || path_.empty() ? std::vector<uint8_t>() : side();
    auto job = [rec = std::move(rec), svc = std::move(svc), seq, path = path_, name = name_, io = io_, disk = disk_,
                durable = durable_, dirty = dirty_, side_bad = side_bad_]() {
        if (dirty->load())
            return;
        if (!svc.empty())
            side_done(write_side(io, path + kPlayLogSide, svc), name, *side_bad);
        int fd = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
        bool ok = fd >= 0 && disk->size >= 0 && lseek(fd, 0, SEEK_END) == (off_t)disk->size;
        if (ok) {
            ssize_t n = io.write ? io.write(fd, rec.data(), rec.size()) : ::write(fd, rec.data(), rec.size());
            ok = n == (ssize_t)rec.size() && fdatasync(fd) == 0;
            if (!ok && ftruncate(fd, (off_t)disk->size) != 0)
                disk->size = -1;
        }
        if (fd >= 0)
            ::close(fd);
        if (!ok) {
            dirty->store(true);
            return;
        }
        disk->size += (int64_t)rec.size();
        if (durable->load() < seq)
            durable->store(seq);
    };
    if (persist_)
        persist_->call(std::move(job));
    else
        job();
    cap();
    return seq;
}

void PlayLog::tick(int64_t now)
{
    if (!id_)
        return;
    if (job_ && (!persist_ || persist_->done_below() > job_)) {
        job_ = 0;
        if (ok_->load()) {
            if (failing_)
                fprintf(stderr, "funeos: %s written again\n", name_.c_str());
            failing_ = false;
            retry_ms_ = kPlayLogRetryMs;
            retry_at_ = -1;
        } else {
            if (!failing_)
                fprintf(stderr, "funeos: %s write failed, retry in %lld s\n", name_.c_str(),
                        (long long)(retry_ms_ / 1000));
            failing_ = true;
            retry_at_ = now + retry_ms_;
            retry_ms_ = std::min(retry_ms_ * 2, kPlayLogRetryMaxMs);
            want_ = true;
        }
    }
    if (dirty_->load() && !job_)
        want_ = true;
    if (!want_ || job_ || path_.empty() || (retry_at_ >= 0 && now < retry_at_))
        return;
    want_ = false;
    uint32_t newest;
    std::vector<uint8_t> img = image(newest), svc = side();
    bytes_ = img.size();
    ok_->store(false);
    auto job = [img = std::move(img), svc = std::move(svc), newest, gen = gen_, path = path_, name = name_, io = io_,
                disk = disk_, durable = durable_, landed = landed_, dirty = dirty_, ok = ok_, side_bad = side_bad_]() {
        bool done;
        if (io.rewrite) {
            side_done(write_side(io, path + kPlayLogSide, svc), name, *side_bad);
            done = io.rewrite(path, img);
        } else {
            errno = 0;
            done = mkdirs(dir_of(path), dir_mode(board::kDataMode));
            if (done) {
                side_done(write_side(io, path + kPlayLogSide, svc), name, *side_bad);
                done = write_atomic(path, img.data(), img.size(), "", board::kDataMode);
            }
        }
        if (!done) {
            ok->store(false);
            return;
        }
        disk->size = (int64_t)img.size();
        if (durable->load() < newest)
            durable->store(newest);
        if (landed->load() < gen)
            landed->store(gen);
        dirty->store(false);
        ok->store(true);
    };
    if (persist_) {
        job_ = persist_->call(std::move(job));
    } else {
        job();
        job_ = 1;
        tick(now);
    }
}

int64_t PlayLog::due(int64_t now) const
{
    if (!id_)
        return -1;
    if (job_)
        return now + kJobPollMs;
    if (want_ || dirty_->load())
        return retry_at_ >= 0 ? std::max(now, retry_at_) : now;
    return -1;
}

void PlayLog::zone(bool has, int32_t z)
{
    if (has == zone_known_ && (!has || z == zone_))
        return;
    zone_known_ = has;
    zone_ = has ? z : 0;
    want_rewrite();
}

void PlayLog::clock_set(int64_t wall_s, int64_t boot_ms, bool has_zone, int32_t z)
{
    zone(has_zone, z);
    uint32_t stamp = 0;
    for (PlayEntry& e : entries_) {
        if (!e.this_boot || e.timed || e.boot_open < 0)
            continue;
        if (!stamp)
            stamp = ++gen_;
        e.timed = true;
        e.start_local_s = wall_s - (boot_ms - e.boot_open) / 1000;
        e.has_zone = has_zone;
        e.zone_s = has_zone ? z : 0;
        e.stamp = stamp;
    }
    if (stamp) {
        edits_++;
        want_rewrite();
    }
}

size_t PlayLog::served_count() const
{
    uint32_t d = durable_->load(), l = landed_->load();
    if (served_ok_ && d == served_d_ && l == served_l_ && edits_ == served_edits_)
        return served_n_;
    size_t n = 0;
    for (const PlayEntry& x : entries_) {
        if (x.seq > d || (x.this_boot && (!x.timed || x.stamp > l)))
            break;
        n++;
    }
    served_ok_ = true;
    served_d_ = d;
    served_l_ = l;
    served_edits_ = edits_;
    served_n_ = n;
    return n;
}

bool PlayLog::served(const PlayEntry& e) const
{
    size_t n = served_count();
    return n && e.seq >= entries_.front().seq && e.seq <= entries_[n - 1].seq;
}

uint32_t PlayLog::newest() const
{
    size_t n = served_count();
    return n ? entries_[n - 1].seq : 0;
}

uint32_t PlayLog::first() const { return newest() ? entries_.front().seq : 0; }

PlayAck PlayLog::ack(uint64_t log, uint32_t up_to)
{
    if (log != id_)
        return PlayAck::WrongLog;
    uint32_t low = entries_.empty() ? next_ : entries_.front().seq, top = newest();
    if (up_to < low)
        return PlayAck::Ok;
    if (!top || up_to > top)
        return PlayAck::BadValue;
    while (!entries_.empty() && entries_.front().seq <= up_to)
        entries_.pop_front();
    edits_++;
    want_rewrite();
    return PlayAck::Ok;
}

void PlayLog::drop(const std::vector<uint32_t>& seqs)
{
    size_t n = entries_.size();
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(),
                                  [&](const PlayEntry& e) {
                                      return std::find(seqs.begin(), seqs.end(), e.seq) != seqs.end();
                                  }),
                   entries_.end());
    edits_++;
    if (entries_.size() != n)
        want_rewrite();
}

void PlayLog::set_meta(std::vector<uint8_t> m)
{
    if (m == meta_)
        return;
    meta_ = std::move(m);
    want_rewrite();
}

void PlayTracker::start(uint32_t key, uint64_t track, int64_t pos, int64_t boot)
{
    open_ = need_text_ = true;
    crossed_ = counting_ = rebase_ = seek_ = live_ = false;
    key_ = key;
    track_ = track;
    played_ = heard_ = 0;
    linked_ = 0;
    ran_ = 0;
    pos_ = pos;
    boot_ = boot;
    boot_open_ = boot;
    entry_ = PlayEntry();
    if (track)
        adopt(key, track);
}

void PlayTracker::adopt(uint32_t key, uint64_t track)
{
    if (!arm_.track || arm_.track != track || (arm_.key && arm_.key != key))
        return;
    played_ = arm_.played;
    heard_ = arm_.heard;
    crossed_ = arm_.crossed;
    boot_open_ = arm_.boot_open;
    linked_ = arm_.linked;
    if (total_)
        ran_ = played_;
    if (arm_.entry.track) {
        entry_ = std::move(arm_.entry);
        need_text_ = false;
    }
    arm_ = PlayCarry();
}

bool PlayTracker::carry(uint64_t track, PlayCarry& out)
{
    if (!open_ || !track_ || track_ != track)
        return arm_.track == track && disarm(out);
    out = PlayCarry();
    out.track = track_;
    out.played = played_;
    out.heard = heard_;
    out.crossed = crossed_;
    out.boot_open = boot_open_;
    out.linked = linked_;
    out.entry = entry_;
    open_ = false;
    return true;
}

void PlayTracker::arm(PlayCarry c, bool join)
{
    if (!c.track)
        return;
    if (join && open_ && track_ == c.track) {
        played_ += c.played;
        heard_ += c.heard;
        crossed_ = crossed_ || c.crossed;
        if (c.boot_open >= 0)
            boot_open_ = boot_open_ < 0 ? c.boot_open : std::min(boot_open_, c.boot_open);
        linked_ += c.linked;
        if (total_)
            ran_ += c.played;
        return;
    }
    arm_ = std::move(c);
}

bool PlayTracker::disarm(PlayCarry& out)
{
    if (!arm_.track)
        return false;
    out = std::exchange(arm_, PlayCarry());
    return true;
}

void PlayTracker::add(int64_t pos, int64_t boot, bool live, bool audible)
{
    if (total_ && counting_)
        ran_ += std::max<int64_t>(0, boot - boot_);
    int64_t room = total_ ? ran_ + kPlayTotalSlackMs - (int64_t)played_ : boot - boot_ + 50;
    int64_t n = std::clamp<int64_t>(pos - pos_, 0, std::max<int64_t>(0, room));
    played_ += (uint32_t)n;
    if (audible)
        heard_ += (uint32_t)n;
    if (live)
        linked_ += n;
}

void PlayTracker::cross(int64_t pos, bool live)
{
    if (crossed_ || !play_len_ok(dur_) || (int64_t)heard_ < play_rule_ms(dur_))
        return;
    crossed_ = true;
    PlayEntry e = entry_;
    e.played_ms = heard_;
    if (!e.dur_ms)
        e.dur_ms = (uint32_t)dur_;
    e.live_seen = live && linked_ + std::max<int64_t>(0, dur_ - pos) >= play_rule_ms(dur_);
    e.boot_open = boot_open_;
    done_.push_back(std::move(e));
}

void PlayTracker::edge(const PlayEdge& e)
{
    if (e.kind == PlayEdge::Ended)
        return;
    bool same = open_ && e.key == key_;
    if (open_ && counting_ && !rebase_ && (e.kind == PlayEdge::Seek ? same : true)) {
        int64_t to = e.kind == PlayEdge::Seek || (same && e.pos_ms >= 2000) ? e.pos_ms : dur_;
        add(to, e.boot_ms, live_, audible_);
        cross(to, live_);
    }
    if (e.kind == PlayEdge::Seek) {
        if (same) {
            rebase_ = true;
            seek_ = true;
        }
        return;
    }
    if (same && (e.pos_ms >= 2000 || seek_)) {
        seek_ = false;
        rebase_ = true;
        return;
    }
    start(e.key, 0, e.pos_ms, e.boot_ms);
}

void PlayTracker::sample(const PlaySample& s)
{
    bool was_audible = std::exchange(audible_, s.audible);
    if (!s.local || !s.key || !s.track) {
        open_ = false;
        return;
    }
    if (open_ && (s.key != key_ || (track_ && s.track != track_)))
        open_ = false;
    if (!open_) {
        if (!s.playing)
            return;
        start(s.key, s.track, s.pos_ms, s.boot_ms);
    }
    if (!track_)
        adopt(s.key, s.track);
    track_ = s.track;
    dur_ = s.dur_ms;
    live_ = s.live;
    if (s.held || rebase_ || s.seek) {
        rebase_ = s.held;
        pos_ = s.pos_ms;
        boot_ = s.boot_ms;
        counting_ = s.playing && !s.held;
        return;
    }
    if (s.playing || counting_)
        add(s.pos_ms, s.boot_ms, s.live, was_audible);
    pos_ = s.pos_ms;
    boot_ = s.boot_ms;
    counting_ = s.playing;
    cross(s.pos_ms, s.live);
}

int64_t PlayTracker::due(int64_t now) const
{
    if (!open_ || crossed_ || !counting_ || !audible_ || !play_len_ok(dur_))
        return -1;
    return now + std::max<int64_t>(0, play_rule_ms(dur_) - (int64_t)heard_);
}

bool RxPlays::same(const RxSample& s, std::string_view title, std::string_view artist) const
{
    return device_ == s.device && name_ == s.name && title_ == title && artist_ == artist;
}

bool RxPlays::back(const RxSample& s) const
{
    return s.boot_ms - left_boot_ <= kRxBackMs && (pos_ < 0 || s.pos_ms < 0 || s.pos_ms >= pos_ - kRxBackSlackMs);
}

bool RxPlays::repeat(const RxSample& s) const
{
    return dur_ > 0 && pos_ >= dur_ - kRxRepeatEndMs && s.pos_ms >= 0 && s.pos_ms < pos_ &&
           s.pos_ms < kRxRepeatStartMs;
}

void RxPlays::start(const RxSample& s, std::string_view title, std::string_view artist)
{
    open_ = true;
    crossed_ = false;
    played_ = 0;
    boot_open_ = s.boot_ms;
    device_.assign(s.device);
    name_.assign(s.name);
    title_.assign(title);
    artist_.assign(artist);
}

void RxPlays::cross()
{
    if (crossed_ || !rx_len_ok(dur_) || (int64_t)played_ < play_rule_ms(dur_))
        return;
    crossed_ = true;
    RxPlay p;
    p.entry.title = play_text(title_);
    p.entry.artist = play_text(artist_);
    p.entry.album = play_text(album_);
    p.entry.dur_ms = (uint32_t)dur_;
    p.entry.played_ms = played_;
    p.entry.boot_open = boot_open_;
    p.name = name_;
    done_.push_back(std::move(p));
}

void RxPlays::sample(const RxSample& s)
{
    if (open_ && counting_) {
        played_ += (uint32_t)std::max<int64_t>(0, s.mono_ms - mono_);
        cross();
    }
    mono_ = s.mono_ms;
    counting_ = false;
    if (!s.present) {
        if (open_ && !left_) {
            left_ = true;
            left_boot_ = s.boot_ms;
        }
        return;
    }
    std::string_view title = play_trim(s.title), artist = play_trim(s.artist), album = play_trim(s.album);
    if (title.empty() || artist.empty() || artist == kRxUnknown)
        return;
    if (open_ && !play_trim(name_).empty() && play_trim(s.name).empty())
        return;
    if (open_)
        open_ = same(s, title, artist) && (left_ ? back(s) : !repeat(s));
    left_ = false;
    bool counting = s.active && s.playing;
    if (!open_) {
        if (!counting)
            return;
        start(s, title, artist);
    }
    if (album_ != album)
        album_.assign(album);
    dur_ = s.dur_ms;
    pos_ = s.pos_ms;
    counting_ = counting && s.audible;
    cross();
}

int64_t RxPlays::due(int64_t now) const
{
    if (!open_ || crossed_ || !counting_ || !rx_len_ok(dur_))
        return -1;
    return now + std::max<int64_t>(0, play_rule_ms(dur_) - (int64_t)played_);
}

}
