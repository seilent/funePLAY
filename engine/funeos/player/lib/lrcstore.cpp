#include "lrcstore.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

#include "lrc.h"
#include "util.h"

namespace fd {

namespace {

constexpr const char kProv[] = "[funeos:";
constexpr size_t kProvLen = sizeof kProv - 1;

bool hex_key(const char* s, uint64_t& out)
{
    uint64_t v = 0;
    for (int i = 0; i < 16; i++) {
        char c = s[i];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0)
            return false;
        v = v << 4 | (uint64_t)d;
    }
    out = v;
    return true;
}

uint64_t file_size(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 ? (uint64_t)st.st_size : 0;
}

std::string store_file(uint64_t key, const std::string& suffix)
{
    char b[40];
    snprintf(b, sizeof b, "/%02x/%016llx", (unsigned)(key & 0xFF), (unsigned long long)key);
    return b + suffix;
}

}

std::string lrc_store_dir(const std::string& dir) { return dir + "/lyrics"; }

uint64_t lrc_store_key(const std::string& rel) { return hash64(rel); }

std::string lrc_store_path(const std::string& dir, const std::string& rel)
{
    return lrc_store_dir(dir) + store_file(lrc_store_key(rel), ".lrc");
}

uint64_t lrc_store_cap(uint32_t card_mib) { return std::max<uint64_t>(kLrcStoreCap, (uint64_t)card_mib << 10); }

LrcCode lrc_store_write(const std::string& dir, const std::string& rel, const std::string& text, uint64_t* was,
                        uint64_t* now, bool* landed)
{
    if (landed)
        *landed = false;
    std::vector<std::string> plain;
    bool cut = false;
    std::vector<LrcLine> lines = lrc_parse((const uint8_t*)text.data(), text.size(), &plain, &cut);
    if (cut)
        return LrcCode::TooBig;
    if (lines.empty() && plain.empty())
        return LrcCode::BadValue;
    std::string path = lrc_store_path(dir, rel);
    std::vector<uint8_t> old;
    std::vector<LrcLine> had;
    if (read_file(path, old, kLrcCap))
        had = lrc_parse(old.data(), old.size());
    if (lines.empty() && !had.empty())
        return LrcCode::Synced;
    if (!lines.empty() && lrc_level(lines) < lrc_level(had))
        return LrcCode::Syllable;
    if (was)
        *was = file_size(path);
    errno = 0;
    if (!mkdirs(dir_of(path)) ||
        !write_atomic(path, text.data(), text.size(), path + ".part", 0644, WriteForm::Replace, landed)) {
        int err = errno;
        unlink((path + ".part").c_str());
        return err == EROFS ? LrcCode::ReadOnly : err == ENOSPC ? LrcCode::NoSpace : LrcCode::WriteError;
    }
    if (now)
        *now = text.size();
    return LrcCode::Ok;
}

LrcCode lrc_store_put(const std::string& dir, const std::string& rel, const std::string& text, uint64_t cap,
                      int64_t now_s)
{
    LrcCode c = lrc_store_write(dir, rel, text, nullptr, nullptr);
    if (c == LrcCode::Ok)
        lrc_store_evict(dir, cap, lrc_store_path(dir, rel), now_s);
    return c;
}

LrcCode lrc_store_del(const std::string& dir, const std::string& rel, uint64_t* was)
{
    std::string path = lrc_store_path(dir, rel);
    if (was)
        *was = file_size(path);
    if (unlink(path.c_str()) != 0)
        return errno == ENOENT ? LrcCode::Ok : errno == EROFS ? LrcCode::ReadOnly : LrcCode::WriteError;
    fsync_dir(dir_of(path));
    return LrcCode::Ok;
}

void lrc_store_evict(const std::string& dir, uint64_t cap, const std::string& keep, int64_t now_s)
{
    struct Entry {
        std::string path;
        uint64_t bytes;
        int64_t mtime;
    };
    std::vector<Entry> all;
    uint64_t total = 0;
    std::string top = lrc_store_dir(dir);
    DIR* d = opendir(top.c_str());
    if (!d)
        return;
    while (dirent* s = readdir(d)) {
        if (strlen(s->d_name) != 2)
            continue;
        std::string sub = top + "/" + s->d_name;
        DIR* sd = opendir(sub.c_str());
        if (!sd)
            continue;
        while (dirent* f = readdir(sd)) {
            std::string fn = f->d_name, p = sub + "/" + fn;
            struct stat st;
            if (fn.size() < 4 || fn.compare(fn.size() - 4, 4, ".lrc") != 0 || stat(p.c_str(), &st) != 0)
                continue;
            Entry e{p, (uint64_t)st.st_blocks * 512, std::min<int64_t>((int64_t)st.st_mtime, now_s)};
            total += e.bytes;
            all.push_back(std::move(e));
        }
        closedir(sd);
    }
    closedir(d);
    std::sort(all.begin(), all.end(), [](const Entry& a, const Entry& b) { return a.mtime < b.mtime; });
    for (const Entry& e : all) {
        if (total <= cap)
            break;
        if (e.path == keep)
            continue;
        if (unlink(e.path.c_str()) == 0)
            total -= e.bytes;
    }
}

std::string cover_store_dir(const std::string& dir) { return dir + "/covers"; }

std::string cover_store_path(const std::string& dir, uint64_t key)
{
    return cover_store_dir(dir) + store_file(key, ".jpg");
}

uint64_t cover_store_cap(uint32_t card_mib) { return std::max<uint64_t>(kCoverStoreCap, (uint64_t)card_mib << 10); }

std::string lrc_prov_line(FetchSrc src, bool ro)
{
    return std::string(kProv) + fetch_src_name(src) + (ro ? " ro" : "") + "]\n";
}

bool lrc_prov(const uint8_t* p, size_t n, FetchSrc& src, bool& ro)
{
    src = FetchSrc::None;
    ro = false;
    if (n < kProvLen || memcmp(p, kProv, kProvLen) != 0)
        return false;
    size_t e = kProvLen;
    while (e < n && p[e] != ']' && p[e] != '\n')
        e++;
    if (e >= n || p[e] != ']')
        return false;
    std::string_view body((const char*)p + kProvLen, e - kProvLen);
    if (body.size() >= 3 && body.compare(body.size() - 3, 3, " ro") == 0) {
        ro = true;
        body.remove_suffix(3);
    }
    src = fetch_src_of(body);
    return true;
}

bool lrc_prov_strip(std::string& text)
{
    if (text.find(kProv) == std::string::npos)
        return false;
    std::string out;
    out.reserve(text.size());
    bool cut = false;
    for (size_t a = 0; a < text.size();) {
        size_t b = text.find('\n', a);
        size_t e = b == std::string::npos ? text.size() : b + 1;
        size_t i = a;
        while (i < e && (text[i] == ' ' || text[i] == '\t'))
            i++;
        if (text.compare(i, kProvLen, kProv) == 0)
            cut = true;
        else
            out.append(text, a, e - a);
        a = e;
    }
    text = std::move(out);
    return cut;
}

void StoreIndex::start(const std::string& top, const char* suffix, bool meta)
{
    reset();
    meta_on_ = meta;
    root_ = top;
    suffix_ = suffix;
    top_ = opendir(top.c_str());
    if (!top_)
        ready_ = true;
}

void StoreIndex::reset()
{
    stop();
    root_.clear();
    keys_.clear();
    late_.clear();
    meta_.clear();
    late_meta_.clear();
    tracks_.clear();
    sizes_.clear();
    late_sizes_.clear();
    bytes_ = 0;
    ready_ = meta_on_ = false;
}

void StoreIndex::stop()
{
    if (dir_)
        closedir(dir_);
    if (top_)
        closedir(top_);
    dir_ = top_ = nullptr;
}

bool StoreIndex::step(size_t n)
{
    while (top_ && n) {
        n--;
        if (!dir_) {
            dirent* s = readdir(top_);
            if (!s) {
                closedir(top_);
                top_ = nullptr;
            } else if (strlen(s->d_name) == 2) {
                sub_ = root_ + "/" + s->d_name;
                dir_ = opendir(sub_.c_str());
            }
            continue;
        }
        dirent* f = readdir(dir_);
        if (!f) {
            closedir(dir_);
            dir_ = nullptr;
            continue;
        }
        std::string fn = f->d_name;
        uint64_t key = 0;
        if (fn.size() != 16 + suffix_.size() || fn.compare(16, suffix_.size(), suffix_) != 0 ||
            !hex_key(fn.data(), key) || std::find(late_.begin(), late_.end(), key) != late_.end())
            continue;
        std::string p = sub_ + "/" + fn;
        struct stat st;
        if (p != path(key) || stat(p.c_str(), &st) != 0 || st.st_size == 0)
            continue;
        keys_.push_back(key);
        sizes_.push_back((uint32_t)st.st_size);
        if (meta_on_)
            meta_.push_back((uint64_t)st.st_size << 32 | (uint32_t)st.st_mtime);
        bytes_ += (uint64_t)st.st_size;
    }
    if (!top_ && !ready_) {
        keys_.insert(keys_.end(), late_.begin(), late_.end());
        sizes_.insert(sizes_.end(), late_sizes_.begin(), late_sizes_.end());
        meta_.insert(meta_.end(), late_meta_.begin(), late_meta_.end());
        late_.clear();
        late_sizes_.clear();
        late_meta_.clear();
        std::vector<size_t> o(keys_.size());
        for (size_t i = 0; i < o.size(); i++)
            o[i] = i;
        std::stable_sort(o.begin(), o.end(), [this](size_t a, size_t b) { return keys_[a] < keys_[b]; });
        std::vector<uint64_t> k, m;
        std::vector<uint32_t> z;
        for (size_t i : o)
            if (k.empty() || k.back() != keys_[i]) {
                k.push_back(keys_[i]);
                z.push_back(sizes_[i]);
                if (meta_on_)
                    m.push_back(meta_[i]);
            }
        keys_.swap(k);
        sizes_.swap(z);
        meta_.swap(m);
        tracks_.assign(keys_.size(), kStoreNoTrack);
        ready_ = true;
    }
    return top_ != nullptr;
}

size_t StoreIndex::at(uint64_t key) const
{
    if (!ready_) {
        auto it = std::find(keys_.begin(), keys_.end(), key);
        return it == keys_.end() ? SIZE_MAX : (size_t)(it - keys_.begin());
    }
    auto it = std::lower_bound(keys_.begin(), keys_.end(), key);
    return it == keys_.end() || *it != key ? SIZE_MAX : (size_t)(it - keys_.begin());
}

bool StoreIndex::has(uint64_t key) const
{
    return at(key) != SIZE_MAX || std::find(late_.begin(), late_.end(), key) != late_.end();
}

uint64_t StoreIndex::size_of(uint64_t key) const
{
    size_t i = at(key);
    if (i != SIZE_MAX)
        return sizes_[i];
    auto it = std::find(late_.begin(), late_.end(), key);
    return it == late_.end() ? UINT64_MAX : late_sizes_[(size_t)(it - late_.begin())];
}

bool StoreIndex::meta_of(uint64_t key, uint32_t& size, uint32_t& mtime) const
{
    if (!meta_on_)
        return false;
    size_t i = at(key);
    auto it = i == SIZE_MAX ? std::find(late_.begin(), late_.end(), key) : late_.end();
    if (i == SIZE_MAX && it == late_.end())
        return false;
    uint64_t m = i != SIZE_MAX ? meta_[i] : late_meta_[(size_t)(it - late_.begin())];
    size = (uint32_t)(m >> 32);
    mtime = (uint32_t)m;
    return true;
}

void StoreIndex::add(uint64_t key, uint64_t was, uint64_t now, uint32_t track, uint32_t mtime)
{
    uint64_t m = (uint64_t)(uint32_t)now << 32 | mtime;
    size_t l = ready_ ? late_.size() : (size_t)(std::find(late_.begin(), late_.end(), key) - late_.begin());
    bool late = l < late_.size();
    size_t i = late ? SIZE_MAX : at(key);
    if (late || i != SIZE_MAX) {
        bytes_ = bytes_ + now - std::min(bytes_ + now, was);
        (late ? late_sizes_[l] : sizes_[i]) = (uint32_t)now;
        if (ready_)
            tracks_[i] = track;
        if (meta_on_)
            (late ? late_meta_[l] : meta_[i]) = m;
        return;
    }
    bytes_ += now;
    if (!ready_) {
        late_.push_back(key);
        late_sizes_.push_back((uint32_t)now);
        if (meta_on_)
            late_meta_.push_back(m);
        return;
    }
    auto it = std::lower_bound(keys_.begin(), keys_.end(), key);
    size_t p = (size_t)(it - keys_.begin());
    tracks_.insert(tracks_.begin() + (std::ptrdiff_t)p, track);
    sizes_.insert(sizes_.begin() + (std::ptrdiff_t)p, (uint32_t)now);
    if (meta_on_)
        meta_.insert(meta_.begin() + (it - keys_.begin()), m);
    keys_.insert(it, key);
}

void StoreIndex::remove(uint64_t key, uint64_t bytes)
{
    size_t i = at(key);
    if (i != SIZE_MAX) {
        keys_.erase(keys_.begin() + (std::ptrdiff_t)i);
        sizes_.erase(sizes_.begin() + (std::ptrdiff_t)i);
        if (ready_)
            tracks_.erase(tracks_.begin() + (std::ptrdiff_t)i);
        if (meta_on_)
            meta_.erase(meta_.begin() + (std::ptrdiff_t)i);
    } else {
        auto it = std::find(late_.begin(), late_.end(), key);
        if (it == late_.end())
            return;
        late_sizes_.erase(late_sizes_.begin() + (it - late_.begin()));
        if (meta_on_)
            late_meta_.erase(late_meta_.begin() + (it - late_.begin()));
        late_.erase(it);
    }
    bytes_ -= std::min(bytes_, bytes);
}

void StoreIndex::unname() { tracks_.assign(ready_ ? keys_.size() : 0, kStoreNoTrack); }

void StoreIndex::name(uint64_t key, uint32_t track)
{
    size_t i = ready_ ? at(key) : SIZE_MAX;
    if (i != SIZE_MAX)
        tracks_[i] = track;
}

bool StoreIndex::orphan(size_t& from, uint64_t& key) const
{
    for (; ready_ && from < keys_.size(); from++)
        if (tracks_[from] == kStoreNoTrack) {
            key = keys_[from];
            return true;
        }
    return false;
}

std::string StoreIndex::path(uint64_t key) const { return root_ + store_file(key, suffix_); }

}
