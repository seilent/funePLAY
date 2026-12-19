#include "artstore.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../board/board.h"
#include "../core/ifaces.h"
#include "../core/jpeg.h"
#include "../core/log.h"
#include "render.h"
#include "section.h"
#include "treefs.h"
#include "util.h"

#ifndef FUNEOS_ART_RULES
#define FUNEOS_ART_RULES "dev"
#endif

namespace fd {

namespace {

constexpr size_t kMaxParts = 4, kSumCap = 1u << 20;
constexpr const char* kTiers[2] = {"artist", "source"};
constexpr char kMadeMagic[6] = {'F', 'D', 'S', 'M', 'D', '1'};
constexpr const char* kMadeFile = "/source/made.bin";
constexpr size_t kMadeHead = sizeof kMadeMagic + 4 + 8 + 4;
constexpr int64_t kUntimedMade = kTouchFrom - 2;

std::string hex16(uint64_t key)
{
    char b[24];
    snprintf(b, sizeof b, "%016llx", (unsigned long long)key);
    return b;
}

std::string bucket(uint64_t key)
{
    char sub[8];
    snprintf(sub, sizeof sub, "%02x", (unsigned)(key & 0xFF));
    return sub;
}

void add_key(std::vector<uint64_t>& keys, uint64_t key, size_t cap)
{
    keys.erase(std::remove(keys.begin(), keys.end(), key), keys.end());
    keys.push_back(key);
    while (keys.size() > cap)
        keys.erase(keys.begin());
}

void put_str(std::vector<uint8_t>& b, const std::string& s)
{
    b.push_back((uint8_t)(s.size() & 0xFF));
    b.push_back((uint8_t)(s.size() >> 8));
    b.insert(b.end(), s.begin(), s.end());
}

template <class T> void put_le(std::vector<uint8_t>& b, T v)
{
    for (size_t i = 0; i < sizeof v; i++)
        b.push_back((uint8_t)((uint64_t)v >> (8 * i)));
}

template <class V> auto find_key(V& v, uint64_t key)
{
    auto it = std::lower_bound(v.begin(), v.end(), key, [](const ArtistEntry& e, uint64_t k) { return e.key < k; });
    return it != v.end() && it->key == key ? it : v.end();
}

void put_entry(std::vector<ArtistEntry>& v, const ArtistEntry& e)
{
    auto it = std::lower_bound(v.begin(), v.end(), e.key, [](const ArtistEntry& x, uint64_t k) { return x.key < k; });
    if (it != v.end() && it->key == e.key)
        *it = e;
    else
        v.insert(it, e);
}

bool erase_key(std::vector<ArtistEntry>& v, uint64_t key)
{
    auto it = find_key(v, key);
    if (it == v.end())
        return false;
    v.erase(it);
    return true;
}

}

std::string info_bytes(const ArtistEntry& e, bool src)
{
    std::string b(src ? kArtSrcMagic : kArtInfoMagic, sizeof kArtInfoMagic);
    auto put16 = [&](size_t n) {
        b.push_back((char)(n & 0xFF));
        b.push_back((char)(n >> 8 & 0xFF));
    };
    auto put32 = [&](uint32_t v) {
        for (int i = 0; i < 4; i++)
            b.push_back((char)(v >> (8 * i) & 0xFF));
    };
    put32(e.crc);
    put32(e.size);
    put16(e.name.size());
    b += e.name;
    put16(e.mbid.size());
    b += e.mbid;
    b.push_back(e.wrong ? 1 : 0);
    put16(e.source.size());
    b += e.source;
    put16(e.credit.size());
    b += e.credit;
    if (src) {
        put16(e.fx);
        put16(e.fy);
        b.push_back((char)e.origin);
        put32(e.art_crc);
        put32(e.art_size);
        b.push_back(e.aside ? 1 : 0);
    }
    return b;
}

bool parse_info(const std::vector<uint8_t>& b, ArtistEntry& e, bool src)
{
    if (b.size() < sizeof kArtInfoMagic + 12)
        return false;
    bool v3 = memcmp(b.data(), src ? kArtSrcMagic : kArtInfoMagic, sizeof kArtInfoMagic) == 0;
    if (!v3 && (src || memcmp(b.data(), kArtInfoMagic2, sizeof kArtInfoMagic2) != 0))
        return false;
    size_t at = sizeof kArtInfoMagic;
    auto get32 = [&] {
        uint32_t v = (uint32_t)b[at] | (uint32_t)b[at + 1] << 8 | (uint32_t)b[at + 2] << 16 | (uint32_t)b[at + 3] << 24;
        at += 4;
        return v;
    };
    e.crc = get32();
    e.size = get32();
    auto take = [&](std::string& out) {
        if (at + 2 > b.size())
            return false;
        size_t n = (size_t)b[at] | (size_t)b[at + 1] << 8;
        at += 2;
        if (at + n > b.size())
            return false;
        out.assign((const char*)b.data() + at, n);
        at += n;
        return true;
    };
    if (!take(e.name) || !take(e.mbid))
        return false;
    if (!v3)
        return at == b.size();
    if (at >= b.size())
        return false;
    e.wrong = b[at++] != 0;
    if (!take(e.source) || !take(e.credit))
        return false;
    if (!src)
        return at == b.size();
    if (at + 14 != b.size())
        return false;
    e.fx = (uint16_t)(b[at] | b[at + 1] << 8);
    e.fy = (uint16_t)(b[at + 2] | b[at + 3] << 8);
    at += 4;
    e.origin = b[at++] & (kOriginLibrary | kOriginPhone);
    e.art_crc = get32();
    e.art_size = get32();
    e.aside = b[at] != 0;
    return true;
}

std::vector<uint8_t> index_bytes(const std::vector<ArtistEntry>& entries, bool src)
{
    std::vector<uint8_t> b(src ? kArtSrcIndexMagic : kArtIndexMagic,
                           (src ? kArtSrcIndexMagic : kArtIndexMagic) + sizeof kArtIndexMagic);
    put_le(b, (uint32_t)entries.size());
    for (const ArtistEntry& e : entries) {
        put_le(b, e.key);
        put_le(b, e.size);
        put_le(b, e.mtime);
        put_le(b, e.crc);
        b.push_back(e.wrong ? 1 : 0);
        put_str(b, cap_meta(e.name));
        put_str(b, cap_meta(e.mbid));
        put_str(b, cap_meta(e.source));
        put_str(b, cap_meta(e.credit));
        if (src) {
            put_le(b, e.fx);
            put_le(b, e.fy);
            put_le(b, e.art_crc);
            put_le(b, e.art_size);
            b.push_back(e.aside ? 1 : 0);
        }
    }
    put_le(b, crc32(b.data(), b.size()));
    return b;
}

bool parse_index(const std::vector<uint8_t>& b, std::vector<ArtistEntry>& out, bool src)
{
    out.clear();
    const char* magic = src ? kArtSrcIndexMagic : kArtIndexMagic;
    if (b.size() < sizeof kArtIndexMagic + 8 || b.size() > kIndexCap || memcmp(b.data(), magic, sizeof kArtIndexMagic))
        return false;
    size_t end = b.size() - 4, at = sizeof kArtIndexMagic;
    uint32_t want;
    memcpy(&want, b.data() + end, 4);
    if (crc32(b.data(), end) != want)
        return false;
    auto get = [&](void* v, size_t n) {
        if (at + n > end)
            return false;
        memcpy(v, b.data() + at, n);
        at += n;
        return true;
    };
    auto str = [&](std::string& s) {
        uint16_t n;
        if (!get(&n, 2) || n > kArtMetaBytes || at + n > end)
            return false;
        s.assign((const char*)b.data() + at, n);
        at += n;
        return true;
    };
    uint32_t count;
    if (!get(&count, 4) || count > kIndexEntries)
        return false;
    size_t least = 8 + 4 + 8 + 4 + 1 + 4 * 2 + (src ? 2 + 2 + 4 + 4 + 1 : 0);
    out.reserve(std::min<size_t>(count, (end - at) / least));
    for (uint32_t i = 0; i < count; i++) {
        ArtistEntry e;
        uint8_t wrong, aside = 0;
        bool ok = get(&e.key, 8) && get(&e.size, 4) && get(&e.mtime, 8) && get(&e.crc, 4) && get(&wrong, 1) &&
                  str(e.name) && str(e.mbid) && str(e.source) && str(e.credit) && (!i || e.key > out.back().key);
        if (ok && src)
            ok = get(&e.fx, 2) && get(&e.fy, 2) && get(&e.art_crc, 4) && get(&e.art_size, 4) && get(&aside, 1);
        if (!ok) {
            out.clear();
            return false;
        }
        e.wrong = wrong != 0;
        e.aside = aside != 0;
        out.push_back(std::move(e));
    }
    if (at != end) {
        out.clear();
        return false;
    }
    return true;
}

namespace {

bool same_meta(const ArtistEntry& e, const ImgHead& h)
{
    return e.wrong == h.wrong && e.source == h.source && e.credit == h.credit;
}

bool pwrite_all(int fd, const uint8_t* p, size_t n, off_t off)
{
    while (n > 0) {
        ssize_t r = pwrite_at(fd, p, n, off);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0) {
            if (r == 0)
                errno = EIO;
            return false;
        }
        p += r;
        n -= (size_t)r;
        off += r;
    }
    return true;
}

bool pread_all(int fd, uint8_t* p, size_t n, off_t off)
{
    while (n > 0) {
        ssize_t r = pread(fd, p, n, off);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return false;
        p += r;
        n -= (size_t)r;
        off += r;
    }
    return true;
}

std::vector<uint8_t> made_bytes(const std::vector<uint8_t>& index, const std::vector<ArtistEntry>& v)
{
    std::vector<uint8_t> b(kMadeMagic, kMadeMagic + sizeof kMadeMagic);
    put_le(b, (uint32_t)index.size());
    put_le(b, hash64(std::string_view((const char*)index.data(), index.size())));
    put_le(b, (uint32_t)v.size());
    for (const ArtistEntry& e : v)
        put_le(b, e.made);
    put_le(b, crc32(b.data(), b.size()));
    return b;
}

bool take_made(const std::vector<uint8_t>& b, const std::vector<uint8_t>& index, std::vector<ArtistEntry>& v)
{
    if (b.size() != kMadeHead + v.size() * 8 + 4 || memcmp(b.data(), kMadeMagic, sizeof kMadeMagic) != 0)
        return false;
    size_t end = b.size() - 4;
    uint32_t want, size, count;
    uint64_t key;
    memcpy(&want, b.data() + end, 4);
    memcpy(&size, b.data() + sizeof kMadeMagic, 4);
    memcpy(&key, b.data() + sizeof kMadeMagic + 4, 8);
    memcpy(&count, b.data() + sizeof kMadeMagic + 12, 4);
    if (crc32(b.data(), end) != want || size != index.size() || count != v.size() ||
        key != hash64(std::string_view((const char*)index.data(), index.size())))
        return false;
    for (size_t i = 0; i < v.size(); i++)
        memcpy(&v[i].made, b.data() + kMadeHead + i * 8, 8);
    return true;
}

bool same_head(const ImgHead& a, const ImgHead& b)
{
    return a.name == b.name && a.total == b.total && a.crc == b.crc && a.w == b.w && a.h == b.h;
}

std::string focus8(const ArtistEntry& e)
{
    char b[16];
    snprintf(b, sizeof b, "%04x%04x", (unsigned)e.fx, (unsigned)e.fy);
    return b;
}

bool dot(std::string_view name) { return !name.empty() && name[0] == '.'; }

int byte_of(const std::string& name)
{
    auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    if (name.size() != 2 || hex(name[0]) < 0 || hex(name[1]) < 0)
        return -1;
    return hex(name[0]) << 4 | hex(name[1]);
}

void entry_hashes(const std::vector<ArtistEntry>& v, bool src, uint64_t* out)
{
    std::fill(out, out + 256, 0);
    std::vector<uint8_t> b;
    for (const ArtistEntry& e : v) {
        b.clear();
        put_le(b, e.key);
        put_le(b, e.size);
        put_le(b, e.crc);
        b.push_back(e.wrong ? 1 : 0);
        put_str(b, cap_meta(e.name));
        put_str(b, cap_meta(e.mbid));
        put_str(b, cap_meta(e.source));
        put_str(b, cap_meta(e.credit));
        if (src) {
            put_le(b, e.fx);
            put_le(b, e.fy);
            put_le(b, e.art_crc);
            put_le(b, e.art_size);
            b.push_back(e.aside ? 1 : 0);
            put_le(b, e.made);
        }
        uint64_t& h = out[e.key & 0xFF];
        h = hash64(std::string_view((const char*)b.data(), b.size()), h + 1);
    }
}

void tier_tops(const TreePass& p, uint32_t* top)
{
    top[0] = top[1] = ~0u;
    for (uint32_t i = 0; i < p.dirs.size(); i++)
        for (int t = 0; t < 2; t++)
            if (p.dirs[i].parent == ~0u && p.dirs[i].key == tree_path_key(kTiers[t]))
                top[t] = i;
}

}

const char* art_rules() { return FUNEOS_ART_RULES; }

std::string cap_meta(const std::string& s)
{
    if (s.size() <= kArtMetaBytes)
        return s;
    size_t n = kArtMetaBytes;
    while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80)
        n--;
    return s.substr(0, n);
}

bool svc_source(std::string_view source) { return source.compare(0, 4, "svc:") == 0; }

bool unit_source(std::string_view source) { return source.compare(0, 5, "unit:") == 0; }

bool jpeg_frame(const uint8_t* b, size_t n, int& w, int& h)
{
    bool progressive = false;
    return jpeg_info(b, n, w, h, progressive) && !progressive;
}

void ArtistStore::open(const std::string& art, int w, int h, uint32_t chunk, uint32_t max_bytes, uint32_t src_max,
                       ArtFs& fs)
{
    drop_held();
    art_ = art;
    fs_ = &fs;
    w_ = w;
    h_ = h;
    blocks_.clear();
    unit_blocks_.clear();
    blocks_loaded_ = unit_loaded_ = unit_said_ = svc_said_ = unit_fail_said_ = false;
    bans_.clear();
    bans_loaded_ = false;
    chunk_ = std::max<uint32_t>(1, chunk);
    max_ = max_bytes;
    src_max_ = src_max;
}

void ArtistStore::close()
{
    if (fd_ >= 0)
        ::close(fd_);
    fd_ = -1;
    cur_ = 0;
    cur_full_ = false;
}

bool ArtistStore::start_walk(const std::atomic<bool>* stop)
{
    close();
    walk_stop();
    settled_ = false;
    parts_.clear();
    std::string dir = art_ + "/push";
    bool cut = false;
    fs_->list(dir, [&](std::string_view e) {
        if (stop && stop->load()) {
            cut = true;
            return false;
        }
        if (!dot(e))
            remove_file(dir + "/" + std::string(e), false);
        return true;
    });
    sync_gone();
    if (cut)
        return false;
    return walk_begin(stop);
}

Rebuild ArtistStore::reset(const std::atomic<bool>* stop, const ArtOptions* o)
{
    if (start_walk(stop))
        while (walk_step(stop, o)) {
        }
    return walk_end(stop);
}

void ArtistStore::clear()
{
    entries_.clear();
    sources_.clear();
    origins_.clear();
    origins_dirty_ = origins_failed_ = index_dirty_ = index_failed_ = trusted_ = src_dirty_ = walk_failed_ = false;
    src_trusted_ = true;
    blocks_loaded_ = bans_loaded_ = unit_loaded_ = unit_said_ = svc_said_ = unit_fail_said_ = false;
    drop_held();
    have_a_ = mtimes_stale_ = sum_ok_ = sum_due_ = false;
    pass_a_ = TreePass{};
    fresh_.clear();
    sum_path_.clear();
    for (int t = 0; t < 2; t++) {
        sum_[t].clear();
        marks_[t].clear();
        std::fill(file_[t], file_[t] + 256, 0);
    }
}

std::string ArtistStore::image_path(uint64_t key) const
{
    return art_ + "/artist/" + bucket(key) + "/" + hex16(key) + ".jpg";
}

std::string ArtistStore::source_path(uint64_t key) const
{
    return art_ + "/source/" + bucket(key) + "/" + hex16(key) + ".jpg";
}

std::string ArtistStore::part_path(uint64_t key, bool full) const
{
    return art_ + "/push/" + hex16(key) + (full ? ".full.part" : ".part");
}

const ArtistEntry* ArtistStore::source(uint64_t key) const
{
    auto it = find_key(sources_, key);
    return it == sources_.end() ? nullptr : &*it;
}

bool ArtistStore::demoted(const ArtistEntry& src) const
{
    auto a = find_key(entries_, src.key);
    uint32_t crc = a == entries_.end() ? 0 : a->crc, size = a == entries_.end() ? 0 : a->size;
    return src.art_crc != crc || src.art_size != size;
}

bool ArtistStore::shows_source(uint64_t key) const
{
    const ArtistEntry* s = source(key);
    return s && !s->aside && !demoted(*s);
}

ArtistEntry ArtistStore::drawn(uint64_t key, std::string* path) const
{
    if (shows_source(key)) {
        if (path)
            *path = shown_path(source_path(key));
        ArtistEntry e = *source(key);
        e.full = true;
        return e;
    }
    auto a = find_key(entries_, key);
    if (a == entries_.end())
        return ArtistEntry{};
    if (path)
        *path = shown_path(image_path(key));
    return *a;
}

std::vector<std::pair<uint64_t, uint32_t>> ArtistStore::keys() const
{
    std::vector<std::pair<uint64_t, uint32_t>> k;
    k.reserve(entries_.size() + sources_.size());
    for (const ArtistEntry& e : entries_)
        k.push_back({e.key, shows_source(e.key) ? source(e.key)->crc : e.crc});
    for (const ArtistEntry& s : sources_)
        if (find_key(entries_, s.key) == entries_.end() && shows_source(s.key))
            k.push_back({s.key, s.crc});
    std::sort(k.begin(), k.end());
    return k;
}

uint64_t ArtistStore::bytes() const
{
    uint64_t n = 0;
    for (const ArtistEntry& e : entries_)
        n += e.size;
    return n;
}

uint64_t ArtistStore::svc_bytes() const
{
    uint64_t n = 0;
    for (const ArtistEntry& e : entries_)
        if (svc_source(e.source))
            n += e.size;
    return n;
}

void ArtistStore::load_blocks(bool unit)
{
    bool& loaded = unit ? unit_loaded_ : blocks_loaded_;
    std::vector<uint64_t>& keys = unit ? unit_blocks_ : blocks_;
    if (loaded)
        return;
    keys.clear();
    std::vector<uint8_t> b;
    std::string path = art_ + (unit ? "/unitblock.bin" : "/svcblock.bin");
    size_t cap = 6 + (unit ? kUnitBlocks : kSvcBlocks) * 8;
    errno = 0;
    bool got = read_any(path, b, cap);
    int err = errno;
    ArtStat st;
    bool over = !got && !err && stat_any(path, st) && st.size > cap;
    bool& said = unit ? unit_said_ : svc_said_;
    if (!got && err != ENOENT && !over) {
        if (!said)
            fprintf(stderr, "funeos: art %s not read: %s\n", path.c_str(), err ? strerror(err) : "shrank");
        said = true;
        errno = err;
        return;
    }
    loaded = true;
    said = false;
    bool ours = got && b.size() >= 6 && (unit || (b.size() - 6) % 8 == 0) && memcmp(b.data(), kArtBlockMagic, 6) == 0;
    size_t n = ours ? (b.size() - 6) / 8 : 0;
    if (n) {
        keys.resize(n);
        memcpy(keys.data(), b.data() + 6, n * 8);
    }
    bool fault = unit && (over || (got && !(ours && (b.size() - 6) % 8 == 0)));
    if (!unit || (!fault && unit_held_.empty()))
        return;
    std::vector<uint64_t> held;
    held.swap(unit_held_);
    for (uint64_t k : held)
        add_key(keys, k, kUnitBlocks);
    bool aside = true;
    if (fault) {
        if (!unit_fail_said_)
            fprintf(stderr, "funeos: art %s %s, %zu blocks kept\n", path.c_str(),
                    over ? "over its cap" : ours ? "torn" : "not a block list", n);
        aside = fs_->replace(path, path + ".bad") || (errno == ENOENT && fs_->replace(path + ".old", path + ".bad")) ||
                errno == ENOENT;
        if (!aside && !unit_fail_said_)
            fprintf(stderr, "funeos: art %s not set aside: %s\n", path.c_str(), strerror(errno));
        unit_fail_said_ = unit_fail_said_ || !aside;
        held = keys;
    }
    if (aside && save_blocks(true))
        return;
    unit_held_ = std::move(held);
    keys.clear();
    loaded = false;
}

bool ArtistStore::save_blocks(bool unit)
{
    const std::vector<uint64_t>& keys = unit ? unit_blocks_ : blocks_;
    std::string path = art_ + (unit ? "/unitblock.bin" : "/svcblock.bin");
    bool ok = false, landed = false;
    if (keys.empty()) {
        remove_file(path);
        ArtStat st;
        ok = landed = !stat_any(path, st) && errno == ENOENT;
    } else {
        std::vector<uint8_t> b(kArtBlockMagic, kArtBlockMagic + 6);
        b.resize(6 + keys.size() * 8);
        memcpy(b.data() + 6, keys.data(), keys.size() * 8);
        changes_.wrote(b.size());
        ok = fs_->mkdirs(art_) && fs_->write_atomic(path, b.data(), b.size(), 0644, WriteForm::Replace, &landed);
    }
    if (!landed) {
        int err = errno;
        if (!unit || !unit_fail_said_)
            fprintf(stderr, "funeos: art %s not written: %s\n", path.c_str(), strerror(err));
        unit_fail_said_ = unit_fail_said_ || unit;
        if (keys.empty())
            (unit ? unit_loaded_ : blocks_loaded_) = false;
        errno = err;
        return false;
    }
    if (unit)
        unit_fail_said_ = false;
    if (!ok)
        fprintf(stderr, "funeos: fsync %s: %s\n", art_.c_str(), strerror(errno));
    return true;
}

void ArtistStore::drop_held()
{
    if (!unit_held_.empty())
        fprintf(stderr, "funeos: art %s/unitblock.bin not read or written, %zu blocks dropped\n", art_.c_str(),
                unit_held_.size());
    unit_held_.clear();
}

bool ArtistStore::add_block(uint64_t key, bool unit)
{
    load_blocks(unit);
    if (!(unit ? unit_loaded_ : blocks_loaded_)) {
        if (unit)
            add_key(unit_held_, key, kUnitBlocks);
        return false;
    }
    std::vector<uint64_t>& keys = unit ? unit_blocks_ : blocks_;
    std::vector<uint64_t> was = keys;
    add_key(keys, key, unit ? kUnitBlocks : kSvcBlocks);
    if (save_blocks(unit))
        return true;
    keys = std::move(was);
    return false;
}

int ArtistStore::svc_block(uint64_t key)
{
    load_blocks();
    if (!blocks_loaded_)
        return -1;
    return std::find(blocks_.begin(), blocks_.end(), key) != blocks_.end() ? 1 : 0;
}

int ArtistStore::unit_block(uint64_t key)
{
    load_blocks(true);
    if (!unit_loaded_)
        return std::find(unit_held_.begin(), unit_held_.end(), key) != unit_held_.end() ? 1 : -1;
    return std::find(unit_blocks_.begin(), unit_blocks_.end(), key) != unit_blocks_.end() ? 1 : 0;
}

const std::vector<uint64_t>& ArtistStore::blocks()
{
    load_blocks();
    return blocks_;
}

void ArtistStore::unblock(uint64_t key)
{
    load_blocks();
    auto it = std::find(blocks_.begin(), blocks_.end(), key);
    if (it == blocks_.end())
        return;
    std::vector<uint64_t> was = blocks_;
    blocks_.erase(it);
    if (!save_blocks() && blocks_loaded_)
        blocks_ = std::move(was);
}

bool ArtistStore::block(uint64_t key, PushCode& code)
{
    auto it = find_key(entries_, key);
    bool unit = it != entries_.end() && unit_source(it->source);
    bool gone = it != entries_.end() && (unit || svc_source(it->source));
    if (gone) {
        std::string jpg = image_path(key);
        mark(false, key);
        remove_file(jpg, false);
        remove_file(jpg.substr(0, jpg.size() - 4) + ".inf");
        drop(key);
    }
    code = add_block(key, unit) ? PushCode::Ok : PushCode::WriteError;
    return gone;
}

void ArtistStore::load_bans()
{
    if (bans_loaded_)
        return;
    bans_loaded_ = true;
    bans_bad_ = false;
    bans_.clear();
    std::string path = art_ + "/phoneblock.bin";
    std::vector<uint8_t> b;
    errno = 0;
    bool got = read_any(path, b, 6 + kPhoneBlocks * sizeof(Ban));
    int err = errno;
    if (!got && err == ENOENT)
        return;
    if (!got || b.size() < 6 || (b.size() - 6) % sizeof(Ban) || memcmp(b.data(), kArtPhoneBlockMagic, 6) != 0) {
        bans_bad_ = true;
        fprintf(stderr, "funeos: art %s not read: %s\n", path.c_str(),
                got ? "not a phone block list" : err ? strerror(err) : "too big or short");
        return;
    }
    bans_.resize((b.size() - 6) / sizeof(Ban));
    memcpy(bans_.data(), b.data() + 6, bans_.size() * sizeof(Ban));
}

bool ArtistStore::banned(uint64_t key, uint32_t crc, uint32_t size)
{
    load_bans();
    return std::any_of(bans_.begin(), bans_.end(),
                       [&](const Ban& b) { return b.key == key && b.crc == crc && b.size == size; });
}

PushCode ArtistStore::ban(const std::string& name, uint32_t crc, std::vector<ArtBan>* added,
                         std::vector<ArtBan>* dropped)
{
    uint64_t key = artist_key(name);
    auto art = find_key(entries_, key);
    auto src = find_key(sources_, key);
    if (!(art != entries_.end() && art->crc == crc) && !(src != sources_.end() && src->crc == crc))
        return PushCode::NotFound;
    load_bans();
    std::vector<Ban> was = bans_;
    std::vector<ArtBan> in, out;
    auto add = [&](const ArtistEntry& e, uint8_t tier) {
        Ban n{key, e.crc, e.size};
        bans_.erase(std::remove_if(bans_.begin(), bans_.end(),
                                   [&](const Ban& b) { return b.key == n.key && b.crc == n.crc && b.size == n.size; }),
                    bans_.end());
        bans_.push_back(n);
        in.push_back({key, e.crc, e.size, tier});
    };
    if (art != entries_.end())
        add(*art, 0);
    if (src != sources_.end())
        add(*src, 1);
    while (bans_.size() > kPhoneBlocks) {
        out.push_back({bans_.front().key, bans_.front().crc, bans_.front().size, 0});
        bans_.erase(bans_.begin());
    }
    std::string path = art_ + "/phoneblock.bin";
    std::vector<uint8_t> b(kArtPhoneBlockMagic, kArtPhoneBlockMagic + 6);
    b.resize(6 + bans_.size() * sizeof(Ban));
    memcpy(b.data() + 6, bans_.data(), bans_.size() * sizeof(Ban));
    if (bans_bad_ && !fs_->replace(path, path + ".bad") && errno != ENOENT) {
        int err = errno;
        bans_ = std::move(was);
        fprintf(stderr, "funeos: art %s not set aside: %s\n", path.c_str(), strerror(err));
        errno = err;
        return PushCode::WriteError;
    }
    bans_bad_ = false;
    changes_.wrote(b.size());
    bool landed = false;
    bool ok = fs_->write_atomic(path, b.data(), b.size(), 0644, WriteForm::Replace, &landed);
    if (!ok && !landed) {
        int err = errno;
        bans_ = std::move(was);
        fprintf(stderr, "funeos: art %s not written\n", path.c_str());
        errno = err;
        return PushCode::WriteError;
    }
    if (!ok)
        fprintf(stderr, "funeos: fsync %s: %s\n", art_.c_str(), strerror(errno));
    remove(name);
    if (added)
        *added = std::move(in);
    if (dropped)
        *dropped = std::move(out);
    return PushCode::Ok;
}

std::vector<ArtBan> ArtistStore::bans()
{
    load_bans();
    std::vector<ArtBan> v;
    for (const Ban& b : bans_)
        v.push_back({b.key, b.crc, b.size, 0});
    return v;
}

uint32_t ArtistStore::drop_svc(const std::string& source, std::vector<uint64_t>* gone)
{
    std::vector<uint64_t> keys;
    for (const ArtistEntry& e : entries_)
        if (e.source == source)
            keys.push_back(e.key);
    std::sort(keys.begin(), keys.end(), [](uint64_t a, uint64_t b) { return bucket(a) < bucket(b); });
    if (gone)
        *gone = keys;
    for (uint64_t key : keys) {
        std::string jpg = image_path(key);
        mark(false, key);
        remove_file(jpg, false);
        remove_file(jpg.substr(0, jpg.size() - 4) + ".inf", false);
    }
    sync_gone();
    for (uint64_t key : keys)
        drop(key);
    load_blocks();
    if (!blocks_.empty() || !blocks_loaded_) {
        blocks_.clear();
        save_blocks();
    }
    return (uint32_t)keys.size();
}

uint64_t ArtistStore::src_bytes() const
{
    uint64_t n = 0;
    for (const ArtistEntry& e : sources_)
        n += e.size;
    return n;
}

void ArtistStore::fail(int e, const std::string& path)
{
    if (error_.empty())
        error_ = path + ": " + strerror(e);
    ours_ = ours_ || tree_class(e) == TreeErr::Ours;
}

bool ArtistStore::read_any(const std::string& path, std::vector<uint8_t>& out, size_t cap)
{
    int was = errno;
    errno = 0;
    bool ok = fs_->read(path, out, cap);
    if (!ok && errno == ENOENT) {
        errno = 0;
        ok = fs_->read(path + ".old", out, cap);
    }
    if (ok || !errno)
        errno = was;
    return ok;
}

bool ArtistStore::exists_any(const std::string& path)
{
    return fs_->exists(path) || (errno == ENOENT && fs_->exists(path + ".old"));
}

bool ArtistStore::stat_any(const std::string& path, ArtStat& st)
{
    return fs_->stat(path, st) || (errno == ENOENT && fs_->stat(path + ".old", st));
}

bool ArtistStore::touch_any(const std::string& path, int64_t seconds)
{
    return fs_->touch(path, seconds) || (errno == ENOENT && fs_->touch(path + ".old", seconds));
}

void ArtistStore::remove_file(const std::string& path, bool now)
{
    std::string dir = dir_of(path);
    if (dir != gone_)
        sync_gone();
    int was = errno;
    bool old = fs_->remove(path + ".old");
    errno = was;
    if ((fs_->remove(path) || old) && path.compare(0, art_.size() + 1, art_ + "/") == 0) {
        gone_ = dir;
        changes_.wrote(0);
    }
    if (now)
        sync_gone();
}

void ArtistStore::remove_dir(const std::string& path)
{
    std::string up = dir_of(path);
    if (up != gone_)
        sync_gone();
    if (fs_->rmdir(path)) {
        gone_ = up;
        changes_.wrote(0);
    }
    sync_gone();
}

void ArtistStore::sync_gone()
{
    if (gone_.empty())
        return;
    int was = errno;
    fs_->sync_dir(gone_);
    errno = was;
    gone_.clear();
}

bool ArtistStore::write_fresh(const std::string& path, const std::vector<uint8_t>& b)
{
    changes_.wrote(b.size());
    return fs_->write_atomic(path, b.data(), b.size(), 0644, WriteForm::Fresh);
}

void ArtistStore::take_changes(ArtChanges& into)
{
    into.files += changes_.files;
    into.bytes += changes_.bytes;
    changes_ = ArtChanges{};
}

int64_t ArtistStore::file_mtime(const std::string& path)
{
    ArtStat st;
    return stat_any(path, st) ? st.mtime : 0;
}

std::string ArtistStore::shown_path(std::string path) const
{
    if (!fs_->exists(path) && errno == ENOENT && fs_->exists(path + ".old"))
        path += ".old";
    return path;
}

bool ArtistStore::walk_begin(const std::atomic<bool>* stop)
{
    walk_stop();
    walking_ = true;
    have_a_ = false;
    pass_a_ = TreePass{};
    error_.clear();
    ours_ = false;
    for (int t = 0; t < 2; t++) {
        std::string root = art_ + "/" + kTiers[t];
        std::vector<std::string> names;
        tier_names_[t] = 0;
        int n = 0;
        bool ok = fs_->list(root, [&](std::string_view e) {
            if (e.size() == 2 && !dot(e)) {
                walk_names_.emplace_back(e);
                names.emplace_back(e);
            }
            if (++n % 32 == 31 && stop && stop->load()) {
                walk_cut_ = true;
                return false;
            }
            return true;
        });
        tier_gone_[t] = !ok && !n && errno == ENOENT;
        if (!ok && (n || errno != ENOENT))
            fail(errno, root);
        if (!ok && !n)
            continue;
        if (walk_cut_)
            break;
        tier_names_[t] = tree_names_hash(std::move(names));
    }
    std::sort(walk_names_.begin(), walk_names_.end());
    walk_names_.erase(std::unique(walk_names_.begin(), walk_names_.end()), walk_names_.end());
    walk_all_ = walk_names_.size();
    return !walk_cut_;
}

bool ArtistStore::walk_step(const std::atomic<bool>* stop, const ArtOptions* o)
{
    auto cut = [&] { return stop && stop->load(); };
    if (!walking_ || walk_cut_ || walk_at_ >= walk_names_.size())
        return false;
    if (cut()) {
        walk_cut_ = true;
        return false;
    }
    std::string name = walk_names_[walk_at_++];
    if (o && o->on_dir && stop)
        o->on_dir(*stop);
    if (cut()) {
        walk_cut_ = true;
        return false;
    }
    bool again = false, full = false;
    for (int tier = 0; tier < 2 && !walk_cut_ && !again && !full; tier++) {
        bool src = tier == 1;
        std::string sub = art_ + (src ? "/source/" : "/artist/") + name;
        int fe = !src && o && o->fail_dir ? o->fail_dir(name) : 0;
        if (fe) {
            if (fe != ENOENT && fe != ENOTDIR)
                fail(fe, sub);
            continue;
        }
        auto step = [&](const std::string& fn) {
            if (fn.size() == 20 && fn.compare(16, 4, ".inf") == 0) {
                if (!exists_any(sub + "/" + fn.substr(0, 16) + ".jpg")) {
                    if (errno == ENOENT) {
                        mark_name(src, name);
                        remove_file(sub + "/" + fn, false);
                    } else {
                        fail(errno, sub + "/" + fn.substr(0, 16) + ".jpg");
                    }
                }
                return true;
            }
            if (fn.size() > 4 && fn.compare(fn.size() - 4, 4, ".tmp") == 0) {
                mark_name(src, name);
                remove_file(sub + "/" + fn, false);
                return true;
            }
            bool old = fn.size() == 24 && fn.compare(16, 8, ".jpg.old") == 0;
            if (!old && (fn.size() != 20 || fn.compare(16, 4, ".jpg") != 0))
                return true;
            ArtistEntry e;
            char* end = nullptr;
            std::string hex = fn.substr(0, 16);
            e.key = strtoull(hex.c_str(), &end, 16);
            if (!end || *end)
                return true;
            if (old && fs_->exists(sub + "/" + hex + ".jpg"))
                return true;
            if (old && errno != ENOENT) {
                fail(errno, sub + "/" + hex + ".jpg");
                return true;
            }
            if (partial_ && bucket(e.key) != name) {
                again = true;
                return false;
            }
            ArtStat st;
            if (!fs_->stat(sub + "/" + fn, st)) {
                if (errno != ENOENT)
                    fail(errno, sub + "/" + fn);
                return true;
            }
            e.size = (uint32_t)st.size;
            e.mtime = st.mtime;
            std::vector<uint8_t> b;
            ArtistEntry info;
            std::string inf = sub + "/" + hex + ".inf";
            bool read = read_any(inf, b, 4096);
            bool got = read && parse_info(b, info, src);
            if (got) {
                e.name = info.name;
                e.mbid = info.mbid;
                e.source = info.source;
                e.credit = info.credit;
                e.wrong = info.wrong;
                e.crc = info.size == e.size ? info.crc : 0;
                if (src) {
                    e.fx = info.fx;
                    e.fy = info.fy;
                    e.origin = info.origin;
                    e.art_crc = info.art_crc;
                    e.art_size = info.art_size;
                    e.aside = info.aside;
                }
            }
            if (src && !got) {
                if (!old && (read || (!exists_any(inf) && errno == ENOENT))) {
                    mark_name(src, name);
                    remove_file(sub + "/" + fn, false);
                    remove_file(inf, false);
                }
                return true;
            }
            if (src) {
                if (stat_any(inf, st)) {
                    e.made = st.mtime;
                } else if (errno != EOVERFLOW) {
                    if (errno != ENOENT)
                        fail(errno, inf);
                    return true;
                }
            }
            (src ? found_src_ : found_).push_back(e);
            if ((src ? found_src_ : found_).size() > kIndexEntries) {
                fail(EFBIG, art_ + "/" + kTiers[tier]);
                walk_at_ = walk_names_.size();
                full = true;
                return false;
            }
            return true;
        };
        int m = 0;
        bool ok = fs_->list(sub, [&](std::string_view f) {
            if (!step(std::string(f)))
                return false;
            if (++m % 32 == 31 && cut()) {
                walk_cut_ = true;
                return false;
            }
            return true;
        });
        if (!ok && (m || (errno != ENOENT && errno != ENOTDIR)))
            fail(errno, sub);
    }
    sync_gone();
    if (again) {
        partial_ = false;
        walk_names_.swap(walk_full_);
        std::vector<std::string>().swap(walk_full_);
        walk_at_ = 0;
        found_.clear();
        found_src_.clear();
    }
    if (cut())
        walk_cut_ = true;
    return !walk_cut_ && walk_at_ < walk_names_.size();
}

Rebuild ArtistStore::walk_end(const std::atomic<bool>* stop)
{
    bool cut = walk_cut_ || (stop && stop->load()), part = partial_;
    std::vector<ArtistEntry> found, src;
    std::vector<uint64_t> touched;
    std::vector<std::string> walked;
    found.swap(found_);
    src.swap(found_src_);
    touched.swap(touched_);
    if (part)
        walked.swap(walk_names_);
    walk_stop();
    if (cut)
        return Rebuild::Cut;
    if (!error_.empty()) {
        walk_failed_ = true;
        fail_err_ = 0;
        return ours_ ? Rebuild::Failed : Rebuild::Incomplete;
    }
    if (part) {
        auto out = [&](const ArtistEntry& e) {
            return !std::binary_search(walked.begin(), walked.end(), bucket(e.key));
        };
        std::copy_if(entries_.begin(), entries_.end(), std::back_inserter(found), out);
        std::copy_if(sources_.begin(), sources_.end(), std::back_inserter(src), out);
    }
    auto by_key = [](const ArtistEntry& a, const ArtistEntry& b) { return a.key < b.key; };
    std::sort(found.begin(), found.end(), by_key);
    std::sort(src.begin(), src.end(), by_key);
    auto keep_touch = [&](std::vector<ArtistEntry>& now, const std::vector<ArtistEntry>& had) {
        for (ArtistEntry& f : now) {
            auto at = find_key(had, f.key);
            if (at != had.end() && std::count(touched.begin(), touched.end(), f.key))
                f.mtime = std::max(f.mtime, at->mtime);
        }
    };
    keep_touch(found, entries_);
    keep_touch(src, sources_);
    auto same = [](const ArtistEntry& a, const ArtistEntry& b) {
        return a.key == b.key && a.size == b.size && a.crc == b.crc && a.wrong == b.wrong && a.name == b.name &&
               a.mbid == b.mbid && a.source == b.source && a.credit == b.credit;
    };
    auto same_src = [&](const ArtistEntry& a, const ArtistEntry& b) {
        return same(a, b) && a.fx == b.fx && a.fy == b.fy && a.art_crc == b.art_crc && a.art_size == b.art_size &&
               a.aside == b.aside && a.made == b.made;
    };
    bool same_art = std::equal(found.begin(), found.end(), entries_.begin(), entries_.end(), same);
    bool same_srcs = std::equal(src.begin(), src.end(), sources_.begin(), sources_.end(), same_src);
    if (!same_art)
        index_dirty_ = true;
    if (!same_srcs)
        src_dirty_ = true;
    walk_kept_ = same_art && same_srcs;
    entries_.swap(found);
    sources_.swap(src);
    trusted_ = src_trusted_ = true;
    mtimes_stale_ = part;
    fresh_.swap(walked);
    walk_failed_ = index_failed_ = origins_failed_ = false;
    if (!origins_dirty_)
        load_origins();
    else if (flush_origins())
        load_origins();
    walk_moved_ = heal_origins() || !walk_kept_;
    settled_ = true;
    return Rebuild::Complete;
}

bool ArtistStore::heal_origins()
{
    bool healed = false;
    for (const ArtistEntry& s : sources_)
        if (s.origin && !origin(s.key)) {
            add_origin(s.key, s.origin);
            healed = true;
        }
    return healed;
}

void ArtistStore::walk_stop()
{
    walking_ = walk_cut_ = partial_ = false;
    walk_at_ = walk_all_ = 0;
    touched_.clear();
    std::vector<std::string>().swap(walk_names_);
    std::vector<std::string>().swap(walk_full_);
    std::vector<ArtistEntry>().swap(found_);
    std::vector<ArtistEntry>().swap(found_src_);
}

bool ArtistStore::drop(uint64_t key)
{
    auto it = find_key(entries_, key);
    if (it == entries_.end())
        return false;
    uint32_t crc = it->crc;
    entries_.erase(it);
    drop_renders(key, &crc);
    if (!source(key))
        drop_origin(key);
    index_dirty_ = true;
    return true;
}

void ArtistStore::drop_full(uint64_t key)
{
    drop_source(key);
    drop_part(key, true);
    drop_renders(key);
    if (find_key(entries_, key) == entries_.end())
        drop_origin(key);
}

void ArtistStore::drop_source(uint64_t key)
{
    std::string jpg = source_path(key);
    mark(true, key);
    remove_file(jpg, false);
    remove_file(jpg.substr(0, jpg.size() - 4) + ".inf");
    if (erase_key(sources_, key))
        src_dirty_ = true;
}

std::string ArtistStore::index_path() const { return art_ + "/artist/index.bin"; }

std::string ArtistStore::source_index_path() const { return art_ + "/source/index.bin"; }

bool ArtistStore::load_index()
{
    std::string path = index_path();
    remove_file(path + ".tmp");
    entries_.clear();
    sources_.clear();
    index_dirty_ = index_failed_ = src_dirty_ = made_failed_ = false;
    std::vector<uint8_t> b;
    ArtStat st;
    if (stat_any(path, st) && st.size > kIndexCap)
        fprintf(stderr, "funeos: art index %s: %lld bytes, over the %zu byte cap\n", path.c_str(), (long long)st.size,
                kIndexCap);
    bool ok = read_any(path, b, kIndexCap);
    if (ok && !parse_index(b, entries_)) {
        fprintf(stderr, "funeos: art index %s: %zu bytes, not an FDAIX1 index\n", path.c_str(), b.size());
        entries_.clear();
        ok = false;
    }
    std::string sp = source_index_path(), mp = art_ + kMadeFile;
    remove_file(sp + ".tmp");
    remove_file(mp + ".tmp");
    if (!fs_->exists(art_ + "/source")) {
        src_trusted_ = true;
    } else {
        b.clear();
        src_trusted_ = read_any(sp, b, kIndexCap) && parse_index(b, sources_, true);
        if (!src_trusted_) {
            if (!b.empty())
                fprintf(stderr, "funeos: art index %s: %zu bytes, not an FDSIX1 index\n", sp.c_str(), b.size());
            sources_.clear();
        } else {
            std::vector<uint8_t> m;
            if (read_any(mp, m, kMadeHead + sources_.size() * 8 + 4) && !take_made(m, b, sources_))
                log_info("funeos: art source times %s: %zu bytes, not for this index\n", mp.c_str(), m.size());
        }
    }
    load_origins(true);
    trusted_ = ok;
    entry_hashes(entries_, false, file_[0]);
    entry_hashes(sources_, true, file_[1]);
    return ok && src_trusted_;
}

bool ArtistStore::flush_sources()
{
    if (!src_dirty_)
        return true;
    std::string path = source_index_path();
    if (sources_.empty() && !exists_any(path) && !fs_->exists(art_ + "/source")) {
        src_dirty_ = false;
        rehash(true);
        return true;
    }
    std::vector<uint8_t> b = index_bytes(sources_, true);
    if (sources_.size() > kIndexEntries || b.size() > kIndexCap) {
        errno = EFBIG;
        return false;
    }
    if (!fs_->mkdirs(art_ + "/source") || !write_fresh(path, b))
        return false;
    std::string mp = art_ + kMadeFile;
    std::vector<uint8_t> m = made_bytes(b, sources_);
    changes_.wrote(m.size());
    errno = 0;
    if (fs_->write_atomic(mp, m.data(), m.size())) {
        made_failed_ = false;
    } else {
        if (!made_failed_)
            fprintf(stderr, "funeos: art source times %s not written: %s\n", mp.c_str(), strerror(errno ? errno : EIO));
        made_failed_ = true;
        remove_file(mp);
    }
    src_dirty_ = false;
    rehash(true);
    return true;
}

bool ArtistStore::flush_index(bool sum)
{
    bool ok = write_index();
    if (sum)
        flush_sum();
    return ok;
}

bool ArtistStore::write_index()
{
    if (!index_dirty_ && !src_dirty_)
        return true;
    errno = 0;
    if (!flush_sources()) {
        int e = errno ? errno : EIO;
        if (!index_failed_)
            fprintf(stderr, "funeos: art source index write failed: %s\n", strerror(e));
        index_failed_ = walk_failed_ = true;
        fail_err_ = e;
        return false;
    }
    if (!index_dirty_)
        return true;
    std::string path = index_path();
    if (entries_.empty() && !exists_any(path)) {
        index_dirty_ = false;
        rehash(false);
        return true;
    }
    std::vector<uint8_t> b = index_bytes(entries_);
    if (entries_.size() > kIndexEntries || b.size() > kIndexCap) {
        if (!index_failed_)
            fprintf(stderr, "funeos: art index not written: %zu entries, %zu bytes over the cap\n", entries_.size(),
                    b.size());
        index_failed_ = walk_failed_ = true;
        fail_err_ = EFBIG;
        return false;
    }
    errno = 0;
    if (!fs_->mkdirs(art_ + "/artist") || !write_fresh(path, b)) {
        int e = errno ? errno : EIO;
        if (!index_failed_)
            fprintf(stderr, "funeos: art index write failed: %s\n", strerror(e));
        index_failed_ = walk_failed_ = true;
        fail_err_ = e;
        return false;
    }
    index_dirty_ = index_failed_ = false;
    rehash(false);
    return true;
}

void ArtistStore::load_origins(bool all)
{
    origins_.clear();
    origins_dirty_ = origins_failed_ = false;
    std::vector<uint8_t> b;
    std::string path = art_ + "/origin.bin";
    if (!read_any(path, b, 1u << 22)) {
        if (exists_any(path))
            fprintf(stderr, "funeos: art origin read failed: %s\n", strerror(errno ? errno : EIO));
        return;
    }
    uint32_t n = 0;
    if (b.size() >= 10)
        memcpy(&n, b.data() + 6, 4);
    if (b.size() < 10 || memcmp(b.data(), kArtOriginMagic, 6) != 0 || b.size() != 10 + (size_t)n * 9) {
        fprintf(stderr, "funeos: art origin read failed: %zu bytes, not an FDORG1 table\n", b.size());
        return;
    }
    for (uint32_t i = 0; i < n; i++) {
        uint64_t key;
        memcpy(&key, b.data() + 10 + (size_t)i * 9, 8);
        uint8_t bits = b[10 + (size_t)i * 9 + 8] & (kOriginLibrary | kOriginPhone);
        bool stored = find_key(entries_, key) != entries_.end() || source(key);
        if (!bits || (!stored && !all)) {
            origins_dirty_ = true;
            continue;
        }
        origins_.push_back({key, bits});
    }
    std::sort(origins_.begin(), origins_.end());
}

void ArtistStore::add_origin(uint64_t key, uint8_t bits)
{
    if (!bits)
        return;
    auto it = std::lower_bound(origins_.begin(), origins_.end(), std::make_pair(key, (uint8_t)0));
    if (it != origins_.end() && it->first == key) {
        if ((it->second | bits) == it->second)
            return;
        it->second |= bits;
    } else {
        origins_.insert(it, {key, bits});
    }
    origins_dirty_ = true;
}

void ArtistStore::drop_origin(uint64_t key)
{
    auto it = std::lower_bound(origins_.begin(), origins_.end(), std::make_pair(key, (uint8_t)0));
    if (it == origins_.end() || it->first != key)
        return;
    origins_.erase(it);
    origins_dirty_ = true;
}

uint8_t ArtistStore::origin(uint64_t key) const
{
    auto it = std::lower_bound(origins_.begin(), origins_.end(), std::make_pair(key, (uint8_t)0));
    return it != origins_.end() && it->first == key ? it->second : 0;
}

std::vector<ArtistEntry> ArtistStore::listed() const
{
    std::vector<ArtistEntry> v;
    v.reserve(entries_.size() + sources_.size());
    size_t a = 0, s = 0;
    while (a < entries_.size() || s < sources_.size()) {
        uint64_t key = s >= sources_.size() || (a < entries_.size() && entries_[a].key <= sources_[s].key)
                           ? entries_[a].key
                           : sources_[s].key;
        const ArtistEntry* art = a < entries_.size() && entries_[a].key == key ? &entries_[a] : nullptr;
        const ArtistEntry* src = s < sources_.size() && sources_[s].key == key ? &sources_[s] : nullptr;
        bool shown = src && shows_source(key);
        ArtistEntry e = shown ? *src : art ? *art : *src;
        e.origin = origin(key);
        e.full = shown;
        e.drawn = shown || art;
        e.held = src && !shown;
        e.held_crc = e.held ? src->crc : 0;
        e.made = src ? src->made : 0;
        if (!e.drawn)
            e.crc = 0;
        v.push_back(std::move(e));
        if (art)
            a++;
        if (src)
            s++;
    }
    return v;
}

bool ArtistStore::flush_origins()
{
    if (!origins_dirty_)
        return true;
    std::vector<uint8_t> b(kArtOriginMagic, kArtOriginMagic + 6);
    uint32_t n = (uint32_t)origins_.size();
    b.resize(10 + (size_t)n * 9);
    memcpy(b.data() + 6, &n, 4);
    for (uint32_t i = 0; i < n; i++) {
        memcpy(b.data() + 10 + (size_t)i * 9, &origins_[i].first, 8);
        b[10 + (size_t)i * 9 + 8] = origins_[i].second;
    }
    std::string path = art_ + "/origin.bin";
    changes_.wrote(b.size());
    errno = 0;
    if (!fs_->mkdirs(art_) || !fs_->write_atomic(path, b.data(), b.size())) {
        int e = errno ? errno : EIO;
        if (!origins_failed_)
            fprintf(stderr, "funeos: art origin write failed: %s\n", strerror(e));
        origins_failed_ = walk_failed_ = true;
        fail_err_ = e;
        return false;
    }
    origins_dirty_ = origins_failed_ = false;
    return true;
}

bool ArtistStore::tag(const std::string& name, uint8_t bits)
{
    uint64_t key = artist_key(name);
    bool art = find_key(entries_, key) != entries_.end();
    auto src = find_key(sources_, key);
    if (!art && src == sources_.end())
        return false;
    add_origin(key, bits);
    if (src != sources_.end() && (src->origin | bits) != src->origin) {
        ArtistEntry n = *src;
        n.origin |= bits & (kOriginLibrary | kOriginPhone);
        bool landed = false;
        write_src_info(n, true, &landed);
        if (landed) {
            *src = n;
            src_dirty_ = true;
        }
    }
    return true;
}

uint32_t ArtistStore::prune(std::vector<uint64_t> keep, const std::vector<uint64_t>& old,
                           const std::vector<uint64_t>& left, uint64_t& bytes, std::vector<uint64_t>* gone)
{
    uint32_t n = 0;
    bytes = 0;
    std::vector<uint64_t> keys;
    for (const ArtistEntry& e : entries_)
        keys.push_back(e.key);
    for (const ArtistEntry& e : sources_)
        keys.push_back(e.key);
    std::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    for (uint64_t key : keys) {
        auto art = find_key(entries_, key);
        const ArtistEntry* src = source(key);
        const std::string& name = art != entries_.end() ? art->name : src->name;
        uint8_t bits = origin(key);
        bool kept = std::binary_search(keep.begin(), keep.end(), key);
        bool pruned = !trim(name).empty() && !kept &&
                      ((bits == kOriginLibrary && std::binary_search(left.begin(), left.end(), key)) ||
                       (!bits && std::binary_search(old.begin(), old.end(), key)));
        if (!pruned)
            continue;
        if (art != entries_.end()) {
            std::string jpg = image_path(key);
            mark(false, key);
            remove_file(jpg, false);
            remove_file(jpg.substr(0, jpg.size() - 4) + ".inf");
            bytes += art->size;
            entries_.erase(art);
            index_dirty_ = true;
        }
        if (src) {
            bytes += src->size;
            drop_source(key);
        }
        drop_renders(key);
        drop_origin(key);
        if (gone)
            gone->push_back(key);
        n++;
    }
    return n;
}

ArtistStore::Part* ArtistStore::part(uint64_t key, bool full)
{
    for (Part& p : parts_)
        if (p.key == key && p.head.full == full)
            return &p;
    return nullptr;
}

void ArtistStore::drop_part(uint64_t key, bool full, bool now)
{
    if (cur_ == key && cur_full_ == full)
        close();
    remove_file(part_path(key, full), now);
    parts_.erase(std::remove_if(parts_.begin(), parts_.end(),
                                [&](const Part& p) { return p.key == key && p.head.full == full; }),
                 parts_.end());
}

bool ArtistStore::make_dirs(const std::string& path)
{
    if (int e = fail_mkdirs_ ? fail_mkdirs_(path) : 0) {
        errno = e;
        return false;
    }
    return fs_->mkdirs(path);
}

bool ArtistStore::pushing_full() const { return cur_ != 0 && cur_full_; }

bool ArtistStore::cut(Part& p, uint32_t len)
{
    if (ftruncate(fd_, (off_t)len) != 0 || fsync(fd_) != 0)
        return false;
    p.len = len;
    p.crc = 0;
    if (p.scan > len) {
        p.scan = 0;
        p.sof = false;
    }
    std::vector<uint8_t> b(std::min<uint32_t>(len, 65536));
    for (uint32_t at = 0; at < len;) {
        size_t n = std::min<size_t>(b.size(), len - at);
        ssize_t r = pread(fd_, b.data(), n, (off_t)at);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return false;
        p.crc = crc32(b.data(), (size_t)r, p.crc);
        at += (uint32_t)r;
    }
    return true;
}

bool ArtistStore::write_info(const ArtistEntry& e, bool* landed)
{
    if (landed)
        *landed = false;
    std::string jpg = image_path(e.key), info = jpg.substr(0, jpg.size() - 4) + ".inf";
    std::string ib = info_bytes(e);
    mark(false, e.key);
    remove_file(info);
    changes_.wrote(ib.size());
    bool put = false;
    bool dir = fs_->write_atomic(info, ib.data(), ib.size(), 0644, WriteForm::Replace, &put);
    if (!put)
        return false;
    if (landed)
        *landed = true;
    if (!dir) {
        int err = errno;
        fprintf(stderr, "funeos: fsync %s: %s\n", dir_of(info).c_str(), strerror(err));
        errno = err;
        return false;
    }
    return fs_->sync_file(info);
}

bool ArtistStore::write_made(const std::string& path, const std::string& b, const timespec& at, bool* landed)
{
    if (landed)
        *landed = false;
    std::string tmp = path + ".tmp";
    remove_file(tmp);
    changes_.wrote(b.size());
    int fd = fs_->open_new(tmp);
    if (fd < 0)
        return false;
    struct stat fs;
    struct timespec ts[2] = {{0, UTIME_OMIT}, at};
    bool ok = fstat(fd, &fs) == 0 && fs.st_uid == geteuid() && S_ISREG(fs.st_mode) && fs.st_nlink == 1 &&
              pwrite_all(fd, (const uint8_t*)b.data(), b.size(), 0) && futimens(fd, ts) == 0 && fsync(fd) == 0;
    ok = ::close(fd) == 0 && ok;
    if (ok)
        remove_file(path);
    if (!ok || !fs_->replace(tmp, path)) {
        remove_file(tmp);
        return false;
    }
    if (landed)
        *landed = true;
    bool dir = fs_->sync_dir(dir_of(path));
    int err = errno;
    bool synced = fs_->sync_file(path);
    if (!dir) {
        fprintf(stderr, "funeos: fsync %s: %s\n", dir_of(path).c_str(), strerror(err));
        errno = err;
    }
    return dir && synced;
}

bool ArtistStore::write_src_info(ArtistEntry& e, bool keep, bool* landed)
{
    if (landed)
        *landed = false;
    std::string jpg = source_path(e.key), info = jpg.substr(0, jpg.size() - 4) + ".inf";
    std::string ib = info_bytes(e, true);
    mark(true, e.key);
    timespec at = {(time_t)(e.made ? e.made : kUntimedMade), 0};
    ArtStat st;
    if (keep && stat_any(info, st))
        at = {(time_t)st.mtime, 0};
    else if (keep && errno != ENOENT && errno != EOVERFLOW)
        return false;
    e.made = (int64_t)at.tv_sec;
    return write_made(info, ib, at, landed);
}

void ArtistStore::set_aside(uint64_t key)
{
    auto src = find_key(sources_, key);
    if (src == sources_.end() || src->aside)
        return;
    auto art = find_key(entries_, key);
    ArtistEntry n = *src;
    n.aside = true;
    n.art_crc = art != entries_.end() ? art->crc : 0;
    n.art_size = art != entries_.end() ? art->size : 0;
    bool landed = false;
    write_src_info(n, true, &landed);
    if (landed) {
        *src = n;
        src_dirty_ = true;
    }
}

uint64_t ArtistStore::take_stored()
{
    uint64_t k = stored_;
    stored_ = 0;
    return k;
}

PushCode ArtistStore::begin(const ImgHead& in, uint32_t& offset, uint32_t& prefix_crc, const PushGate* gate)
{
    offset = prefix_crc = 0;
    close();
    ImgHead h = in;
    h.source = cap_meta(in.source);
    h.credit = cap_meta(in.credit);
    if (trim(h.name).empty() || h.total == 0)
        return PushCode::BadValue;
    uint64_t key = artist_key(h.name);
    if (!h.full) {
        if (h.total > max_)
            return PushCode::TooBig;
        if (h.w != w_ || h.h != h_)
            return PushCode::BadValue;
    } else {
        if (h.total > src_max_)
            return PushCode::TooBig;
        if (h.w < 1 || h.h < 1 || h.w > kSrcMaxSide || h.h > kSrcMaxSide ||
            (h.fx == kNoFocus) != (h.fy == kNoFocus) || (h.fx != kNoFocus && (h.fx > 1000 || h.fy > 1000)))
            return PushCode::BadValue;
    }
    if (banned(key, h.crc, h.total))
        return PushCode::Refused;
    auto art = find_key(entries_, key);
    auto src = find_key(sources_, key);
    if (art != entries_.end() || src != sources_.end())
        add_origin(key, h.origin);
    if (!h.full && art != entries_.end() && art->crc == h.crc && art->size == h.total) {
        if (!same_meta(*art, h)) {
            ArtistEntry n = *art;
            n.wrong = h.wrong;
            n.source = h.source;
            n.credit = h.credit;
            bool landed = false;
            write_info(n, &landed);
            if (landed) {
                *art = n;
                index_dirty_ = true;
            }
        }
        set_aside(key);
        offset = h.total;
        prefix_crc = h.crc;
        return PushCode::Ok;
    }
    if (h.full && src != sources_.end() && src->crc == h.crc && src->size == h.total) {
        ArtistEntry n = *src;
        n.wrong = h.wrong;
        n.source = h.source;
        n.credit = h.credit;
        n.fx = h.fx;
        n.fy = h.fy;
        n.origin |= h.origin;
        n.art_crc = art != entries_.end() ? art->crc : 0;
        n.art_size = art != entries_.end() ? art->size : 0;
        n.aside = false;
        bool changed = !same_meta(*src, h) || n.fx != src->fx || n.fy != src->fy || n.origin != src->origin ||
                       n.art_crc != src->art_crc || n.art_size != src->art_size || src->aside;
        bool landed = false;
        if (changed)
            write_src_info(n, true, &landed);
        if (landed) {
            bool focus = n.fx != src->fx || n.fy != src->fy;
            *src = n;
            src_dirty_ = true;
            if (focus)
                stored_ = key;
        }
        offset = h.total;
        prefix_crc = h.crc;
        return PushCode::Ok;
    }
    if (h.full && gate && *gate) {
        PushCode g = (*gate)();
        if (g != PushCode::Ok)
            return g;
    }
    if (!make_dirs(art_ + "/push"))
        return errno == ENOSPC ? PushCode::NoSpace : PushCode::Busy;
    Part* p = part(key, h.full);
    if (p && !same_head(p->head, h)) {
        drop_part(key, h.full);
        p = nullptr;
    }
    if (p)
        p->head = h;
    bool fresh = !p;
    changes_.wrote(0);
    fd_ = fs_->open_rw(part_path(key, h.full), fresh);
    if (fd_ < 0) {
        if (p)
            drop_part(key, h.full);
        return errno == ENOSPC ? PushCode::NoSpace : PushCode::Busy;
    }
    if (fresh) {
        Part np;
        np.key = key;
        np.head = h;
        parts_.push_back(np);
        p = &parts_.back();
    }
    p->seq = ++seq_;
    struct stat st;
    if (fstat(fd_, &st) != 0 || (uint64_t)st.st_size != p->len) {
        p->len = 0;
        p->crc = 0;
        p->scan = 0;
        p->sof = false;
        if (ftruncate(fd_, 0) != 0 || fsync(fd_) != 0) {
            drop_part(key, h.full);
            return PushCode::WriteError;
        }
    }
    uint32_t whole = p->len / chunk_ * chunk_;
    if (whole >= h.total)
        whole = (h.total - 1) / chunk_ * chunk_;
    if (whole != p->len && !cut(*p, whole)) {
        drop_part(key, h.full);
        return PushCode::WriteError;
    }
    cur_ = key;
    cur_full_ = h.full;
    while (parts_.size() > kMaxParts) {
        auto oldest = std::min_element(parts_.begin(), parts_.end(),
                                       [](const Part& a, const Part& b) { return a.seq < b.seq; });
        drop_part(oldest->key, oldest->head.full);
    }
    p = part(key, h.full);
    if (!p) {
        close();
        return PushCode::Busy;
    }
    offset = p->len;
    prefix_crc = p->len ? p->crc : 0;
    return PushCode::Ok;
}

PushCode ArtistStore::sof_scan(Part& p)
{
    uint8_t b[10];
    while (!p.sof) {
        if (p.scan == 0) {
            if (p.len < 2)
                return PushCode::Ok;
            if (!pread_all(fd_, b, 2, 0))
                return PushCode::WriteError;
            if (b[0] != 0xFF || b[1] != 0xD8)
                return PushCode::BadValue;
            p.scan = 2;
            continue;
        }
        if ((uint64_t)p.scan + 4 > p.len)
            return PushCode::Ok;
        if (!pread_all(fd_, b, 4, (off_t)p.scan))
            return PushCode::WriteError;
        if (b[0] != 0xFF)
            return PushCode::BadValue;
        if (b[1] == 0xFF) {
            p.scan++;
            continue;
        }
        int m = b[1];
        if (m == 0xC0 || m == 0xC1) {
            if ((uint64_t)p.scan + 10 > p.len)
                return PushCode::Ok;
            if (!pread_all(fd_, b, 10, (off_t)p.scan))
                return PushCode::WriteError;
            int hh = b[5] << 8 | b[6], ww = b[7] << 8 | b[8];
            if (b[4] != 8 || (b[9] != 1 && b[9] != 3) || ww != p.head.w || hh != p.head.h)
                return PushCode::BadValue;
            p.sof = true;
            break;
        }
        if ((m >= 0xC2 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) || m == 0xDA || m == 0xD9)
            return PushCode::BadValue;
        p.scan += 2 + ((uint32_t)b[2] << 8 | b[3]);
    }
    return PushCode::Ok;
}

PushCode ArtistStore::data(uint32_t offset, const uint8_t* b, size_t n)
{
    Part* p = cur_ ? part(cur_, cur_full_) : nullptr;
    if (!p || fd_ < 0)
        return PushCode::Busy;
    if (offset == 0 && p->len > 0 && !cut(*p, 0))
        return PushCode::WriteError;
    if (offset != p->len)
        return PushCode::WriteError;
    if ((uint64_t)p->len + n > p->head.total)
        return PushCode::BadValue;
    changes_.bytes += n;
    if (!pwrite_all(fd_, b, n, (off_t)p->len)) {
        int e = errno;
        if (ftruncate(fd_, (off_t)p->len) != 0 || fsync(fd_) != 0)
            p->len = 0;
        return e == ENOSPC ? PushCode::NoSpace : PushCode::WriteError;
    }
    p->len += (uint32_t)n;
    p->crc = crc32(b, n, p->crc);
    if (p->head.full && !p->sof) {
        PushCode c = sof_scan(*p);
        if (c != PushCode::Ok) {
            drop_part(p->key, true);
            return c;
        }
    }
    return PushCode::Ok;
}

PushCode ArtistStore::end_source(Part& part, int64_t made)
{
    uint64_t key = part.key;
    ImgHead head = part.head;
    if (!hdr_.cap() && !hdr_.init(kHdrArena)) {
        close();
        return PushCode::Busy;
    }
    JpegInfo info;
    bool ok = jpeg_check(fd_, head.w, head.h, hdr_, info);
    if (info.size != head.total || info.crc != head.crc) {
        drop_part(key, true);
        return PushCode::Crc;
    }
    if (!ok) {
        drop_part(key, true);
        return PushCode::BadValue;
    }
    std::string jpg = source_path(key), inf = jpg.substr(0, jpg.size() - 4) + ".inf";
    mark(true, key);
    if (!make_dirs(dir_of(jpg))) {
        int err = errno;
        close();
        return err == ENOSPC ? PushCode::NoSpace : PushCode::Busy;
    }
    auto art = find_key(entries_, key);
    ArtistEntry e;
    e.key = key;
    e.name = head.name;
    e.mbid = head.mbid;
    e.source = head.source;
    e.credit = head.credit;
    e.wrong = head.wrong;
    e.crc = head.crc;
    e.size = head.total;
    e.fx = head.fx;
    e.fy = head.fy;
    e.origin = (uint8_t)(origin(key) | head.origin);
    e.art_crc = art != entries_.end() ? art->crc : 0;
    e.art_size = art != entries_.end() ? art->size : 0;
    e.aside = false;
    e.made = made >= kTouchFrom ? made : kUntimedMade;
    remove_file(inf, false);
    remove_file(jpg);
    if (fsync(fd_) != 0 || !fs_->replace(part_path(key, true), jpg)) {
        int err = errno;
        close();
        if (erase_key(sources_, key))
            src_dirty_ = true;
        return err == ENOSPC ? PushCode::NoSpace : PushCode::WriteError;
    }
    errno = 0;
    if (!fs_->sync_dir(dir_of(part_path(key, true))) || !fs_->sync_dir(dir_of(jpg)) || !fs_->sync_file(jpg) ||
        !write_src_info(e, false)) {
        int err = errno;
        close();
        remove_file(jpg, false);
        remove_file(inf);
        parts_.erase(std::remove_if(parts_.begin(), parts_.end(),
                                    [&](const Part& q) { return q.key == key && q.head.full; }),
                     parts_.end());
        if (erase_key(sources_, key))
            src_dirty_ = true;
        return err == ENOSPC ? PushCode::NoSpace : PushCode::WriteError;
    }
    e.mtime = file_mtime(jpg);
    close();
    parts_.erase(
        std::remove_if(parts_.begin(), parts_.end(), [&](const Part& q) { return q.key == key && q.head.full; }),
        parts_.end());
    put_entry(sources_, e);
    add_origin(key, head.origin);
    src_dirty_ = true;
    drop_renders(key);
    stored_ = key;
    unblock(key);
    return PushCode::Ok;
}

PushCode ArtistStore::end(uint32_t crc, int64_t made)
{
    Part* p = cur_ ? part(cur_, cur_full_) : nullptr;
    if (!p || fd_ < 0) {
        close();
        return PushCode::Refused;
    }
    uint64_t key = p->key;
    ImgHead head = p->head;
    if (p->len != head.total) {
        close();
        return PushCode::BadValue;
    }
    if (crc != head.crc || p->crc != head.crc) {
        drop_part(key, head.full);
        return PushCode::Crc;
    }
    if (head.full)
        return end_source(*p, made);
    bool svc = svc_source(head.source);
    std::vector<uint8_t> b(head.total);
    bool got = pread_all(fd_, b.data(), b.size(), 0);
    int w = 0, h = 0;
    if (!got || crc32(b.data(), b.size()) != head.crc) {
        drop_part(key, false);
        return PushCode::Crc;
    }
    if (!jpeg_frame(b.data(), b.size(), w, h) || w != w_ || h != h_) {
        drop_part(key, false);
        return PushCode::BadValue;
    }
    std::string jpg = image_path(key), info = jpg.substr(0, jpg.size() - 4) + ".inf";
    mark(false, key);
    if (!make_dirs(dir_of(jpg))) {
        int err = errno;
        close();
        return err == ENOSPC ? PushCode::NoSpace : PushCode::Busy;
    }
    ArtistEntry e;
    e.key = key;
    e.name = head.name;
    e.mbid = head.mbid;
    e.source = head.source;
    e.credit = head.credit;
    e.wrong = head.wrong;
    e.crc = head.crc;
    e.size = head.total;
    remove_file(info, false);
    remove_file(jpg);
    if (fsync(fd_) != 0 || !fs_->replace(part_path(key, false), jpg)) {
        int err = errno;
        close();
        if (erase_key(entries_, key))
            index_dirty_ = true;
        return err == ENOSPC ? PushCode::NoSpace : PushCode::WriteError;
    }
    errno = 0;
    if (!fs_->sync_dir(dir_of(part_path(key, false))) || !fs_->sync_dir(dir_of(jpg)) || !fs_->sync_file(jpg) ||
        !write_info(e)) {
        int err = errno;
        close();
        remove_file(jpg, false);
        remove_file(info);
        parts_.erase(std::remove_if(parts_.begin(), parts_.end(),
                                    [&](const Part& q) { return q.key == key && !q.head.full; }),
                     parts_.end());
        if (erase_key(entries_, key))
            index_dirty_ = true;
        return err == ENOSPC ? PushCode::NoSpace : PushCode::WriteError;
    }
    e.mtime = file_mtime(jpg);
    close();
    parts_.erase(
        std::remove_if(parts_.begin(), parts_.end(), [&](const Part& q) { return q.key == key && !q.head.full; }),
        parts_.end());
    put_entry(entries_, e);
    add_origin(key, head.origin);
    index_dirty_ = true;
    set_aside(key);
    stored_ = key;
    if (!svc)
        unblock(key);
    return PushCode::Ok;
}

void ArtistStore::touch(uint64_t key, int64_t now_s)
{
    if (now_s < kTouchFrom)
        return;
    bool hit = false;
    auto art = find_key(entries_, key);
    if (art != entries_.end() && touch_any(image_path(key), now_s)) {
        art->mtime = now_s;
        hit = true;
    }
    auto src = find_key(sources_, key);
    if (src != sources_.end() && shows_source(key) && touch_any(source_path(key), now_s)) {
        src->mtime = now_s;
        hit = true;
    }
    if (hit && walking_)
        touched_.push_back(key);
}

bool ArtistStore::remove(const std::string& name, PushCode* code)
{
    uint64_t key = artist_key(name);
    drop_part(key, false, false);
    drop_part(key, true);
    bool had = false;
    auto it = find_key(entries_, key);
    if (it != entries_.end()) {
        if (unit_source(it->source) && !add_block(key, true) && code)
            *code = errno == ENOSPC ? PushCode::NoSpace : PushCode::WriteError;
        std::string jpg = image_path(key);
        mark(false, key);
        remove_file(jpg, false);
        remove_file(jpg.substr(0, jpg.size() - 4) + ".inf");
        entries_.erase(it);
        index_dirty_ = true;
        had = true;
    }
    if (source(key)) {
        drop_source(key);
        had = true;
    }
    if (!had)
        return false;
    drop_renders(key);
    drop_origin(key);
    return true;
}

std::string ArtistStore::render_path(const ArtistEntry& d) const
{
    char dir[32], crc8[16];
    snprintf(dir, sizeof dir, "%dx%d-", w_, h_);
    snprintf(crc8, sizeof crc8, "%08x", d.crc);
    return art_ + "/backdrop/" + dir + render_rules() + "/" + bucket(d.key) + "/" + hex16(d.key) + "-" + crc8 + "-" +
           focus8(d) + ".jpg";
}

bool ArtistStore::write_render(const ArtistEntry& d, const std::vector<uint8_t>& b)
{
    std::string path = render_path(d), dir = dir_of(path), prefix = hex16(d.key) + "-";
    if (!fs_->mkdirs(dir))
        return false;
    fs_->list(dir, [&](std::string_view f) {
        std::string fn(f);
        bool tmp = fn.size() > 4 && fn.compare(fn.size() - 4, 4, ".tmp") == 0;
        if (tmp || (fn.compare(0, prefix.size(), prefix) == 0 && dir + "/" + fn != path))
            remove_file(dir + "/" + fn, false);
        return true;
    });
    sync_gone();
    changes_.wrote(b.size());
    return fs_->write_atomic(path, b.data(), b.size());
}

void ArtistStore::drop_renders(uint64_t key, const uint32_t* crc)
{
    std::string root = art_ + "/backdrop", prefix = hex16(key) + "-";
    if (crc) {
        char c8[16];
        snprintf(c8, sizeof c8, "%08x-", *crc);
        prefix += c8;
    }
    fs_->list(root, [&](std::string_view e) {
        if (dot(e))
            return true;
        std::string sub = root + "/" + std::string(e) + "/" + bucket(key);
        fs_->list(sub, [&](std::string_view f) {
            if (f.compare(0, prefix.size(), prefix) == 0)
                remove_file(sub + "/" + std::string(f), false);
            return true;
        });
        return true;
    });
    sync_gone();
}

bool ArtistStore::sweep_step()
{
    char own[32];
    snprintf(own, sizeof own, "%dx%d-", w_, h_);
    std::string root = art_ + "/backdrop", keep = std::string(own) + render_rules();
    std::string stale;
    fs_->list(root, [&](std::string_view e) {
        std::string n(e);
        if (!dot(n) && n.compare(0, strlen(own), own) == 0 && n != keep) {
            stale = n;
            return false;
        }
        return true;
    });
    if (stale.empty())
        return false;
    std::string dir = root + "/" + stale;
    std::string sub;
    fs_->list(dir, [&](std::string_view e) {
        if (dot(e))
            return true;
        sub = dir + "/" + std::string(e);
        return false;
    });
    if (sub.empty()) {
        remove_dir(dir);
        return true;
    }
    fs_->list(sub, [&](std::string_view f) {
        if (!dot(f))
            remove_file(sub + "/" + std::string(f), false);
        return true;
    });
    remove_dir(sub);
    return true;
}

void ArtistStore::mark(bool src, uint64_t key) { mark_name(src, bucket(key)); }

void ArtistStore::mark_name(bool src, const std::string& name)
{
    std::vector<std::string>& m = marks_[src];
    auto it = std::lower_bound(m.begin(), m.end(), name);
    if (it != m.end() && *it == name)
        return;
    m.insert(it, name);
    sum_due_ = sum_due_ || sum_ok_;
}

bool ArtistStore::marked(bool src, const std::string& name) const
{
    return std::binary_search(marks_[src].begin(), marks_[src].end(), name);
}

void ArtistStore::rehash(bool src)
{
    uint64_t h[256];
    entry_hashes(src ? sources_ : entries_, src, h);
    if (std::equal(h, h + 256, file_[src]))
        return;
    std::copy(h, h + 256, file_[src]);
    sum_due_ = sum_due_ || sum_ok_;
}

void ArtistStore::set_sum(const std::string& path)
{
    sum_path_ = path;
    sum_ok_ = sum_due_ = false;
    sum_[0].clear();
    sum_[1].clear();
    std::vector<uint8_t> b;
    if (path.empty() || !read_any(path, b, kSumCap) || b.size() < sizeof kArtSumMagic + 4 ||
        memcmp(b.data(), kArtSumMagic, sizeof kArtSumMagic) != 0)
        return;
    size_t end = b.size() - 4, at = sizeof kArtSumMagic;
    uint32_t want;
    memcpy(&want, b.data() + end, 4);
    if (crc32(b.data(), end) != want)
        return;
    auto get = [&](void* v, size_t n) {
        if (at + n > end)
            return false;
        memcpy(v, b.data() + at, n);
        at += n;
        return true;
    };
    auto str = [&](std::string& out, uint32_t cap) {
        uint32_t n;
        if (!get(&n, 4) || n > cap || at + n > end)
            return false;
        out.assign((const char*)b.data() + at, n);
        at += n;
        return true;
    };
    std::vector<SumDir> got[2];
    bool ok = str(sum_rules_, 64) && str(sum_env_, 65536);
    for (int t = 0; ok && t < 2; t++) {
        uint32_t n = 0;
        ok = get(&n, 4) && n <= 4096;
        for (uint32_t i = 0; ok && i < n; i++) {
            SumDir d;
            uint8_t m = 0;
            ok = str(d.name, 255) && get(&m, 1) && get(&d.digest, 8) && get(&d.entries, 8) && m <= 1 &&
                 (got[t].empty() || got[t].back().name < d.name);
            d.mark = m != 0;
            got[t].push_back(std::move(d));
        }
    }
    if (!ok || at != end)
        return;
    sum_[0].swap(got[0]);
    sum_[1].swap(got[1]);
    sum_ok_ = true;
}

bool ArtistStore::write_sum()
{
    sum_due_ = false;
    std::vector<uint8_t> b(kArtSumMagic, kArtSumMagic + sizeof kArtSumMagic);
    auto str = [&](const std::string& v) {
        put_le(b, (uint32_t)v.size());
        b.insert(b.end(), v.begin(), v.end());
    };
    str(sum_rules_);
    str(sum_env_);
    for (int t = 0; t < 2; t++) {
        put_le(b, (uint32_t)sum_[t].size());
        for (const SumDir& d : sum_[t]) {
            str(d.name);
            b.push_back(d.mark ? 1 : 0);
            put_le(b, d.digest);
            put_le(b, d.entries);
        }
    }
    put_le(b, crc32(b.data(), b.size()));
    if (sum_path_.empty() || !fs_->exists(dir_of(sum_path_))) {
        sum_ok_ = false;
        return false;
    }
    errno = 0;
    if (!fs_->write_atomic(sum_path_, b.data(), b.size(), board::kDataMode)) {
        fprintf(stderr, "funeos: art sum %s not written: %s\n", sum_path_.c_str(), strerror(errno ? errno : EIO));
        remove_file(sum_path_);
        sum_ok_ = false;
        return false;
    }
    sum_ok_ = true;
    return true;
}

ArtWalk ArtistStore::plan(const TreePass& a, std::string& why)
{
    have_a_ = false;
    if (!walking_ || walk_cut_ || walk_at_ || !error_.empty())
        return ArtWalk::Full;
    if (!a.why.empty()) {
        why = a.why;
        return ArtWalk::Full;
    }
    uint32_t top[2];
    tier_tops(a, top);
    std::vector<std::pair<std::string, uint64_t>> got[2];
    for (uint32_t i = 0; i < a.dirs.size(); i++) {
        const TreeDir& d = a.dirs[i];
        if (i == top[0] || i == top[1])
            continue;
        int t = d.parent == ~0u ? -1 : d.parent == top[0] ? 0 : d.parent == top[1] ? 1 : -1;
        if (t < 0 || d.key != tree_path_key(std::string(kTiers[t]) + "/" + d.name)) {
            why = "tree";
            return ArtWalk::Full;
        }
        got[t].push_back({d.name, d.digest});
    }
    for (int t = 0; t < 2; t++) {
        if ((top[t] == ~0u) != tier_gone_[t]) {
            why = "sub";
            return ArtWalk::Full;
        }
        if (top[t] != ~0u && a.dirs[top[t]].names != tier_names_[t]) {
            why = "names";
            return ArtWalk::Full;
        }
        std::sort(got[t].begin(), got[t].end());
    }
    have_a_ = true;
    pass_a_ = a;
    if (!sum_ok_ || sum_rules_ != art_rules() || sum_env_ != a.env)
        return ArtWalk::Full;
    std::vector<std::string> walk;
    for (int t = 0; t < 2; t++) {
        std::vector<std::string> names;
        for (const auto& g : got[t])
            names.push_back(g.first);
        for (const SumDir& d : sum_[t])
            names.push_back(d.name);
        for (uint64_t k = 0; k < 256; k++)
            if (file_[t][k])
                names.push_back(bucket(k));
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
        for (const std::string& n : names) {
            auto g = std::lower_bound(got[t].begin(), got[t].end(), std::make_pair(n, (uint64_t)0));
            bool here = g != got[t].end() && g->first == n;
            auto sd = std::lower_bound(sum_[t].begin(), sum_[t].end(), n,
                                       [](const SumDir& x, const std::string& v) { return x.name < v; });
            const SumDir* d = sd != sum_[t].end() && sd->name == n ? &*sd : nullptr;
            int k = byte_of(n);
            uint64_t f = k < 0 ? 0 : file_[t][k];
            bool stale =
                marked(t, n) || (here ? !d || d->mark || d->digest != g->second || d->entries != f : d || f);
            if (stale)
                walk.push_back(n);
        }
    }
    std::sort(walk.begin(), walk.end());
    walk.erase(std::unique(walk.begin(), walk.end()), walk.end());
    if (walk.empty())
        return ArtWalk::Confirmed;
    if (walk.size() > kArtSumBuckets)
        return ArtWalk::Full;
    walk_full_.swap(walk_names_);
    walk_names_.swap(walk);
    partial_ = true;
    return ArtWalk::Partial;
}

void ArtistStore::confirm()
{
    walk_stop();
    have_a_ = false;
    pass_a_ = TreePass{};
    trusted_ = src_trusted_ = settled_ = true;
    walk_failed_ = index_failed_ = origins_failed_ = false;
    mtimes_stale_ = true;
    fresh_.clear();
    if (!origins_dirty_)
        load_origins();
    else if (flush_origins())
        load_origins();
}

bool ArtistStore::pass_sum(const TreePass& b)
{
    bool same = have_a_ && b.why.empty() && b.env == pass_a_.env && b.dirs.size() == pass_a_.dirs.size();
    for (size_t i = 0; same && i < b.dirs.size(); i++) {
        const TreeDir &x = b.dirs[i], &y = pass_a_.dirs[i];
        same = x.key == y.key && x.digest == y.digest && x.names == y.names && x.parent == y.parent &&
               x.name == y.name;
    }
    have_a_ = false;
    pass_a_ = TreePass{};
    if (!same) {
        flush_sum();
        return false;
    }
    uint64_t mem[2][256];
    entry_hashes(entries_, false, mem[0]);
    entry_hashes(sources_, true, mem[1]);
    uint32_t top[2];
    tier_tops(b, top);
    for (int t = 0; t < 2; t++) {
        std::vector<SumDir> next;
        for (const TreeDir& d : b.dirs) {
            if (top[t] == ~0u || d.parent != top[t])
                continue;
            int k = byte_of(d.name);
            SumDir s;
            s.name = d.name;
            s.entries = k < 0 ? 0 : file_[t][k];
            s.mark = (k < 0 ? 0 : mem[t][k]) != s.entries;
            s.digest = s.mark ? 0 : d.digest;
            next.push_back(s);
        }
        std::sort(next.begin(), next.end(), [](const SumDir& x, const SumDir& y) { return x.name < y.name; });
        std::vector<std::string> keep;
        for (const std::string& n : marks_[t]) {
            auto it = std::lower_bound(next.begin(), next.end(), n,
                                       [](const SumDir& x, const std::string& v) { return x.name < v; });
            if (it != next.end() && it->name == n && it->mark)
                keep.push_back(n);
        }
        marks_[t].swap(keep);
        sum_[t].swap(next);
    }
    sum_rules_ = art_rules();
    sum_env_ = b.env;
    return write_sum();
}

void ArtistStore::flush_sum()
{
    if (!sum_due_)
        return;
    sum_due_ = false;
    if (!sum_ok_)
        return;
    for (int t = 0; t < 2; t++) {
        std::vector<std::string> names = marks_[t];
        for (const SumDir& d : sum_[t])
            names.push_back(d.name);
        for (uint64_t k = 0; k < 256; k++)
            if (file_[t][k])
                names.push_back(bucket(k));
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
        std::vector<SumDir> next;
        for (const std::string& n : names) {
            auto sd = std::lower_bound(sum_[t].begin(), sum_[t].end(), n,
                                       [](const SumDir& x, const std::string& v) { return x.name < v; });
            const SumDir* old = sd != sum_[t].end() && sd->name == n ? &*sd : nullptr;
            int k = byte_of(n);
            SumDir s;
            s.name = n;
            s.entries = k < 0 ? 0 : file_[t][k];
            s.mark = !old || old->mark || marked(t, n) || old->entries != s.entries;
            s.digest = s.mark ? 0 : old->digest;
            next.push_back(s);
        }
        sum_[t].swap(next);
    }
    write_sum();
}

void ArtistStore::refresh_mtimes()
{
    timespec a, z;
    clock_gettime(CLOCK_MONOTONIC, &a);
    size_t n = 0;
    auto stale = [&](uint64_t key) { return !std::binary_search(fresh_.begin(), fresh_.end(), bucket(key)); };
    for (int t = 0; t < 2; t++)
        for (ArtistEntry& e : t ? sources_ : entries_) {
            if (!stale(e.key))
                continue;
            ArtStat st;
            if (stat_any(t ? source_path(e.key) : image_path(e.key), st))
                e.mtime = st.mtime;
            n++;
        }
    mtimes_stale_ = false;
    fresh_.clear();
    clock_gettime(CLOCK_MONOTONIC, &z);
    log_info("funeos: art mtimes from disk: %zu entries in %lld ms\n", n,
             (long long)((z.tv_sec - a.tv_sec) * 1000 + (z.tv_nsec - a.tv_nsec) / 1000000));
}

}
