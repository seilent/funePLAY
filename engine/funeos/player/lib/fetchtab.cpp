#include "fetchtab.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "util.h"

namespace fd {

namespace {

constexpr size_t kHead = 12;
constexpr uint32_t kChunk = 64;
constexpr const char* kSrcNames[] = {"lrclib",     "netease", "lrcred", "musicbrainz", "wikimedia",
                                     "theaudiodb", "discogs", "deezer", "hand"};

void put_le(uint8_t* b, uint64_t v, int n)
{
    for (int i = 0; i < n; i++)
        b[i] = (uint8_t)(v >> (8 * i));
}

uint64_t get_le(const uint8_t* b, int n)
{
    uint64_t v = 0;
    for (int i = 0; i < n; i++)
        v |= (uint64_t)b[i] << (8 * i);
    return v;
}

bool pread_all(int fd, void* p, size_t n, uint64_t at)
{
    uint8_t* b = (uint8_t*)p;
    while (n) {
        ssize_t r = pread(fd, b, n, (off_t)at);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return false;
        b += r;
        n -= (size_t)r;
        at += (uint64_t)r;
    }
    return true;
}

bool pwrite_all(int fd, const void* p, size_t n, uint64_t at)
{
    const uint8_t* b = (const uint8_t*)p;
    while (n) {
        ssize_t w = pwrite(fd, b, n, (off_t)at);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            return false;
        b += w;
        n -= (size_t)w;
        at += (uint64_t)w;
    }
    return true;
}

}

const char* fetch_src_name(FetchSrc s)
{
    return (size_t)s < sizeof kSrcNames / sizeof kSrcNames[0] ? kSrcNames[(size_t)s] : "";
}

FetchSrc fetch_src_of(std::string_view name)
{
    for (size_t i = 0; i < sizeof kSrcNames / sizeof kSrcNames[0]; i++)
        if (name == kSrcNames[i])
            return (FetchSrc)i;
    return FetchSrc::None;
}

int fetch_day(int64_t wall_s)
{
    if (wall_s < kFetchEpochS)
        return -1;
    return (int)std::min<int64_t>((wall_s - kFetchEpochS) / 86400, 65535);
}

bool fetch_mark_live(const FetchRec& m, int today, bool library, bool play)
{
    if (today < 0 || (library && (m.flags & kMarkEvicted)))
        return true;
    if (!(m.flags & kMarkMiss))
        return false;
    int age = today - (int)m.day;
    return age < (play ? kFetchPlayDays : kFetchStepDays[std::min<int>(m.step, kFetchStepLast)]);
}

bool fetch_req_live(const FetchRec& r, int today)
{
    return today < 0 || today - (int)r.day < ((r.flags & kReqRejected) ? kFetchRejectDays : kFetchSkipDays);
}

void FetchTable::encode(const FetchRec& r, uint8_t* b) const
{
    put_le(b, r.key, 8);
    size_t at = 8;
    if (form_ == Form::Row) {
        put_le(b + at, r.req, 8);
        at += 8;
    }
    b[at] = r.kind;
    b[at + 1] = form_ == Form::Mark ? r.step : r.src;
    b[at + 2] = r.flags;
    b[at + 3] = 0;
    put_le(b + at + 4, r.day, 2);
    put_le(b + at + 6, 0, 2);
}

FetchRec FetchTable::decode(const uint8_t* b) const
{
    FetchRec r;
    r.key = get_le(b, 8);
    size_t at = 8;
    if (form_ == Form::Row) {
        r.req = get_le(b + at, 8);
        at += 8;
    }
    r.kind = b[at];
    if (form_ == Form::Mark)
        r.step = b[at + 1];
    else
        r.src = b[at + 1];
    r.flags = b[at + 2];
    r.day = (uint16_t)get_le(b + at + 4, 2);
    return r;
}

int FetchTable::cmp(const FetchRec& a, uint8_t kind, uint64_t key, uint64_t req) const
{
    if (a.kind != kind)
        return a.kind < kind ? -1 : 1;
    if (a.key != key)
        return a.key < key ? -1 : 1;
    if (by_req_ && a.req != req)
        return a.req < req ? -1 : 1;
    return 0;
}

bool FetchTable::read_at(const Layer& l, uint32_t i, FetchRec& out) const
{
    uint8_t b[24];
    if (fd_ < 0 || !pread_all(fd_, b, rec_bytes(), l.at + (uint64_t)i * rec_bytes()))
        return false;
    out = decode(b);
    return true;
}

uint32_t FetchTable::lower(const Layer& l, uint8_t kind, uint64_t key, uint64_t req) const
{
    uint32_t lo = 0, hi = l.n;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        FetchRec r;
        if (!read_at(l, mid, r))
            return l.n;
        if (cmp(r, kind, key, req) < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

bool FetchTable::find(uint8_t kind, uint64_t key, uint64_t req, FetchRec& out) const
{
    auto it = std::lower_bound(tail_.begin(), tail_.end(), 0, [&](const FetchRec& r, int) {
        return cmp(r, kind, key, req) < 0;
    });
    if (it != tail_.end() && cmp(*it, kind, key, req) == 0) {
        out = *it;
        return !(out.flags & kFetchGone);
    }
    for (size_t s = layers_.size(); s-- > 0;) {
        const Layer& l = layers_[s];
        uint32_t i = lower(l, kind, key, req);
        FetchRec r;
        if (i < l.n && read_at(l, i, r) && cmp(r, kind, key, req) == 0) {
            out = r;
            return !(r.flags & kFetchGone);
        }
    }
    return false;
}

bool FetchTable::get(uint8_t kind, uint64_t key, uint64_t req, FetchRec& out) { return find(kind, key, req, out); }

void FetchTable::range(uint8_t kind, uint64_t key, std::vector<FetchRec>& out)
{
    out.clear();
    std::vector<FetchRec> seen;
    auto take = [&](const FetchRec& r) {
        for (const FetchRec& x : seen)
            if (x.req == r.req)
                return;
        seen.push_back(r);
    };
    for (const FetchRec& r : tail_)
        if (r.kind == kind && r.key == key)
            take(r);
    for (size_t s = layers_.size(); s-- > 0;) {
        const Layer& l = layers_[s];
        FetchRec r;
        for (uint32_t i = lower(l, kind, key, 0); i < l.n && read_at(l, i, r) && r.kind == kind && r.key == key; i++)
            take(r);
    }
    for (const FetchRec& r : seen)
        if (!(r.flags & kFetchGone))
            out.push_back(r);
}

bool FetchTable::open(const std::string& path)
{
    close();
    path_ = path;
    fd_ = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
    if (fd_ < 0 && errno == EROFS) {
        fd_ = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        ro_ = true;
    }
    struct stat st;
    uint64_t size = fd_ >= 0 && fstat(fd_, &st) == 0 ? (uint64_t)st.st_size : 0;
    size_t rb = rec_bytes();
    std::vector<uint8_t> b(kChunk * rb);
    uint64_t at = 0, total = 0;
    while (at + kHead <= size && layers_.size() <= kFetchRunCap) {
        uint8_t h[kHead];
        if (!pread_all(fd_, h, kHead, at))
            break;
        uint32_t n = (uint32_t)get_le(h, 4), live = (uint32_t)get_le(h + 4, 4), want = (uint32_t)get_le(h + 8, 4);
        if (at + kHead + (uint64_t)n * rb > size)
            break;
        uint32_t crc = 0;
        bool read = true;
        for (uint32_t i = 0; i < n && read; i += kChunk) {
            size_t m = std::min(kChunk, n - i) * rb;
            read = pread_all(fd_, b.data(), m, at + kHead + (uint64_t)i * rb);
            crc = crc32(b.data(), m, crc);
        }
        if (!read || crc32(h, 8, crc) != want)
            break;
        layers_.push_back({at + kHead, n});
        total += n;
        count_ = (size_t)std::min<uint64_t>(live, total);
        at += kHead + (uint64_t)n * rb;
    }
    end_ = at;
    if (at < size && !ro_ && ftruncate(fd_, (off_t)at) != 0 && errno == EROFS)
        ro_ = true;
    return fd_ >= 0 || errno == ENOENT;
}

void FetchTable::close()
{
    if (fd_ >= 0)
        ::close(fd_);
    fd_ = -1;
    path_.clear();
    end_ = 0;
    layers_.clear();
    tail_.clear();
    count_ = 0;
    squeezed_ = -1;
    freed_ = 0;
    ro_ = false;
}

bool FetchTable::put(const FetchRec& r, int today)
{
    if (ro_ || path_.empty() || tail_.size() >= kFetchTail)
        return false;
    FetchRec was;
    bool had = find(r.kind, r.key, r.req, was);
    if (!had)
        squeeze(today);
    if (!had && full())
        return false;
    FetchRec v = r;
    v.flags &= (uint8_t)~kFetchGone;
    auto it = std::lower_bound(tail_.begin(), tail_.end(), 0, [&](const FetchRec& x, int) {
        return cmp(x, v.kind, v.key, v.req) < 0;
    });
    if (it != tail_.end() && cmp(*it, v.kind, v.key, v.req) == 0)
        *it = v;
    else
        tail_.insert(it, v);
    if (!had)
        count_++;
    return tail_.size() < kFetchTail || flush(today);
}

void FetchTable::squeeze(int today)
{
    if (!squeeze_due(today))
        return;
    size_t before = count_;
    squeezed_ = today;
    merge(today);
    freed_ = before > count_ ? before - count_ : 0;
}

void FetchTable::drop(uint8_t kind, uint64_t key, uint64_t req)
{
    FetchRec was;
    if (ro_ || path_.empty() || tail_.size() >= kFetchTail || !find(kind, key, req, was))
        return;
    FetchRec g = was;
    g.flags = kFetchGone;
    auto it = std::lower_bound(tail_.begin(), tail_.end(), 0, [&](const FetchRec& x, int) {
        return cmp(x, kind, key, req) < 0;
    });
    if (it != tail_.end() && cmp(*it, kind, key, req) == 0)
        *it = g;
    else
        tail_.insert(it, g);
    if (count_)
        count_--;
    if (tail_.size() >= kFetchTail)
        flush(-1);
}

bool FetchTable::flush(int today)
{
    if (tail_.empty())
        return true;
    if (ro_ || path_.empty())
        return false;
    size_t runs = tail_.size();
    for (size_t s = 1; s < layers_.size(); s++)
        runs += layers_[s].n;
    if (fd_ < 0 || layers_.empty() || layers_.size() > kFetchRunCap || runs > kFetchRuns * kFetchTail)
        return merge(today);
    return append();
}

bool FetchTable::write_fail()
{
    if (errno == EROFS)
        ro_ = true;
    return false;
}

bool FetchTable::append()
{
    size_t rb = rec_bytes();
    std::vector<uint8_t> b(kHead + tail_.size() * rb);
    for (size_t i = 0; i < tail_.size(); i++)
        encode(tail_[i], b.data() + kHead + i * rb);
    put_le(b.data(), tail_.size(), 4);
    put_le(b.data() + 4, count_, 4);
    put_le(b.data() + 8, crc32(b.data(), 8, crc32(b.data() + kHead, b.size() - kHead)), 4);
    if (!pwrite_all(fd_, b.data(), b.size(), end_) || fdatasync(fd_) != 0) {
        int err = errno;
        if (ftruncate(fd_, (off_t)end_) != 0 && errno == EROFS)
            ro_ = true;
        errno = err;
        return write_fail();
    }
    layers_.push_back({end_ + kHead, (uint32_t)tail_.size()});
    end_ += b.size();
    tail_.clear();
    return true;
}

bool FetchTable::expired(const FetchRec& r, int today) const
{
    if (form_ == Form::Mark)
        return !(r.flags & kMarkEvicted) && !fetch_mark_live(r, today, false, false);
    return by_req_ && !fetch_req_live(r, today);
}

bool FetchTable::walk(const std::function<void(const FetchRec&)>& fn) const
{
    struct Cur {
        uint32_t pos = 0, n = 0, base = 0;
        uint64_t at = 0;
        std::vector<FetchRec> buf;
        const std::vector<FetchRec>* mem = nullptr;
    };
    size_t rb = rec_bytes();
    std::vector<Cur> cs(layers_.size() + 1);
    for (size_t s = 0; s < layers_.size(); s++) {
        cs[s].n = layers_[s].n;
        cs[s].at = layers_[s].at;
    }
    cs.back().mem = &tail_;
    cs.back().n = (uint32_t)tail_.size();
    std::vector<uint8_t> raw(kChunk * rb);
    bool ok = true;
    auto cur = [&](Cur& c) -> const FetchRec* {
        if (c.pos >= c.n)
            return nullptr;
        if (c.mem)
            return &(*c.mem)[c.pos];
        if (c.pos >= c.base + c.buf.size()) {
            uint32_t m = std::min(kChunk, c.n - c.pos);
            if (!pread_all(fd_, raw.data(), m * rb, c.at + (uint64_t)c.pos * rb)) {
                ok = false;
                c.pos = c.n;
                return nullptr;
            }
            c.buf.resize(m);
            for (uint32_t j = 0; j < m; j++)
                c.buf[j] = decode(raw.data() + j * rb);
            c.base = c.pos;
        }
        return &c.buf[c.pos - c.base];
    };
    for (;;) {
        const FetchRec* best = nullptr;
        for (Cur& c : cs) {
            const FetchRec* r = cur(c);
            if (r && (!best || cmp(*best, r->kind, r->key, r->req) >= 0))
                best = r;
        }
        if (!ok)
            return false;
        if (!best)
            return true;
        FetchRec v = *best;
        for (Cur& c : cs) {
            const FetchRec* r = cur(c);
            if (r && cmp(*r, v.kind, v.key, v.req) == 0)
                c.pos++;
        }
        if (!(v.flags & kFetchGone))
            fn(v);
    }
}

bool FetchTable::merge(int today)
{
    size_t need = cap_ && today >= 0 && count_ + kFetchTail > cap_ ? count_ + kFetchTail - cap_ : 0;
    size_t old = 0, second = 0, at_cut = 0;
    int cut = kFetchRejectDays + 1;
    std::vector<uint32_t> days(kFetchRejectDays + 1);
    if (need) {
        bool ok = walk([&](const FetchRec& r) {
            if (expired(r, today))
                old++;
            else if (form_ == Form::Mark && (r.flags & kMarkEvicted))
                second++;
            else if (form_ == Form::Row)
                days[std::clamp(today - (int)r.day, 0, kFetchRejectDays)]++;
        });
        if (!ok)
            return false;
        size_t left = need > old ? need - old : 0;
        if (form_ == Form::Mark) {
            second = std::min(second, left);
        } else {
            size_t acc = 0;
            while (cut > 0 && acc < left)
                acc += days[--cut];
            at_cut = cut <= kFetchRejectDays ? std::min<size_t>(days[cut], left - (acc - days[cut])) : 0;
        }
    }
    std::string part = path_ + ".part";
    if (!mkdirs(dir_of(path_)))
        return write_fail();
    int out = ::open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (out < 0)
        return write_fail();
    size_t rb = rec_bytes();
    std::vector<uint8_t> b(kChunk * rb);
    uint32_t n = 0, crc = 0, fill = 0;
    uint64_t at = kHead;
    bool wrote = true;
    auto spill = [&] {
        if (fill && wrote) {
            wrote = pwrite_all(out, b.data(), fill * rb, at);
            crc = crc32(b.data(), fill * rb, crc);
            at += fill * rb;
        }
        fill = 0;
    };
    bool read = walk([&](const FetchRec& r) {
        if (need && expired(r, today))
            return;
        if (second && form_ == Form::Mark && (r.flags & kMarkEvicted)) {
            second--;
            return;
        }
        int age = std::clamp(today - (int)r.day, 0, kFetchRejectDays);
        if (need && form_ == Form::Row && (age > cut || (age == cut && at_cut))) {
            at_cut -= age == cut;
            return;
        }
        encode(r, b.data() + fill * rb);
        n++;
        if (++fill == kChunk)
            spill();
    });
    spill();
    uint8_t h[kHead];
    put_le(h, n, 4);
    put_le(h + 4, n, 4);
    put_le(h + 8, crc32(h, 8, crc), 4);
    bool ok = read && wrote && pwrite_all(out, h, kHead, 0) && fsync(out) == 0;
    int err = errno;
    ok = ::close(out) == 0 && ok;
    if (!ok || rename(part.c_str(), path_.c_str()) != 0) {
        err = ok ? errno : err;
        unlink(part.c_str());
        errno = err;
        return write_fail();
    }
    fsync_dir(dir_of(path_));
    if (fd_ >= 0)
        ::close(fd_);
    fd_ = ::open(path_.c_str(), O_RDWR | O_CLOEXEC);
    layers_.assign(1, Layer{kHead, n});
    end_ = kHead + (uint64_t)n * rb;
    tail_.clear();
    count_ = n;
    return fd_ >= 0 || write_fail();
}

bool FetchTabs::open(const std::string& card_dir)
{
    std::string dir = card_dir + "/fetch/";
    bool ok = marks.open(dir + "marks.bin");
    ok = kept.open(dir + "kept.bin") && ok;
    ok = reqs.open(dir + "reqs.bin") && ok;
    on = true;
    return ok;
}

void FetchTabs::close()
{
    marks.close();
    kept.close();
    reqs.close();
    on = false;
}

bool FetchTabs::flush(int today)
{
    bool ok = marks.flush(today);
    ok = kept.flush(today) && ok;
    return reqs.flush(today) && ok;
}

}
