#include "scan.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

#include "../board/board.h"
#include "../core/crashpath.h"
#include "../core/ifaces.h"
#include "../core/log.h"
#include "cue.h"
#include "library.h"
#include "persist.h"
#include "playlists.h"
#include "section.h"
#include "tags.h"
#include "treefs.h"
#include "util.h"

namespace fd {

namespace {

constexpr size_t kLineCap = 4200;

size_t not_read_at(const std::vector<std::string>& set, const std::string& rel)
{
    auto find = [&](const std::string& e) {
        auto it = std::lower_bound(set.begin(), set.end(), e);
        return it != set.end() && *it == e ? (size_t)(it - set.begin()) : SIZE_MAX;
    };
    if (set.empty())
        return SIZE_MAX;
    size_t i = find(rel);
    if (i == SIZE_MAX)
        i = find("/");
    for (size_t at = rel.find('/'); i == SIZE_MAX && at != std::string::npos; at = rel.find('/', at + 1))
        i = find(rel.substr(0, at + 1));
    return i;
}

std::string lone_tmp(const std::string& n)
{
    if (n.size() <= 9 || strcasecmp(n.c_str() + n.size() - 9, ".m3u8.tmp") != 0)
        return "";
    return n.substr(0, n.size() - 4);
}

constexpr uint64_t kKey2Salt = 0x5bd1e995;
constexpr uint32_t kKey2Sub = 0xFFFFu;
constexpr uint32_t kReparsed = 0x80000000u;

struct Pool {
    std::vector<char> data{'\0'};
    std::vector<uint64_t> slots;
    uint32_t used = 0;

    void grow()
    {
        std::vector<uint64_t> old;
        old.swap(slots);
        slots.assign(std::max<size_t>(1024, old.size() * 2), 0);
        size_t mask = slots.size() - 1;
        for (uint64_t v : old)
            if (v)
                for (size_t i = (v >> 32) & mask;; i = (i + 1) & mask)
                    if (!slots[i]) {
                        slots[i] = v;
                        break;
                    }
    }

    uint32_t add(std::string_view s)
    {
        if (s.empty())
            return 0;
        if ((used + 1) * 2 > slots.size())
            grow();
        uint32_t h = (uint32_t)hash64(s);
        size_t mask = slots.size() - 1;
        for (size_t i = h & mask;; i = (i + 1) & mask) {
            uint64_t v = slots[i];
            if (!v) {
                uint32_t off = (uint32_t)data.size();
                data.insert(data.end(), s.begin(), s.end());
                data.push_back(0);
                slots[i] = (uint64_t)h << 32 | (off + 1);
                used++;
                return off;
            }
            if ((uint32_t)(v >> 32) != h)
                continue;
            const char* e = data.data() + (uint32_t)v - 1;
            if (strncmp(e, s.data(), s.size()) == 0 && e[s.size()] == 0)
                return (uint32_t)v - 1;
        }
    }

    uint32_t append(std::string_view s)
    {
        if (s.empty())
            return 0;
        uint32_t off = (uint32_t)data.size();
        data.insert(data.end(), s.begin(), s.end());
        data.push_back(0);
        return off;
    }

    const char* at(uint32_t off) const { return data.data() + off; }
};

struct OldRec {
    uint64_t key;
    uint32_t key2, stamp, size, track;
};

static_assert(sizeof(OldRec) == 24, "OldRec layout");

struct OldTable {
    std::vector<OldRec> recs;
    std::vector<uint32_t> slots;
    std::vector<uint32_t> new_of;

    void build()
    {
        size_t n = 16;
        while (n * 3 < recs.size() * 4)
            n *= 2;
        slots.assign(n, kNone);
        size_t mask = slots.size() - 1;
        for (uint32_t r = 0; r < recs.size(); r++)
            for (size_t i = recs[r].key & mask;; i = (i + 1) & mask)
                if (slots[i] == kNone) {
                    slots[i] = r;
                    break;
                }
        new_of.assign(recs.size(), kNone);
    }

    const OldRec* find(uint64_t key, uint32_t key2, int sub) const
    {
        if (slots.empty())
            return nullptr;
        const OldRec* first = nullptr;
        size_t mask = slots.size() - 1;
        for (size_t i = key & mask; slots[i] != kNone; i = (i + 1) & mask) {
            const OldRec& r = recs[slots[i]];
            if (r.key != key || (r.key2 & ~kKey2Sub) != key2)
                continue;
            if (sub >= 0 && (int)(r.key2 & kKey2Sub) == sub)
                return &r;
            if (sub < 0 && (!first || r.track < first->track))
                first = &r;
        }
        return first;
    }
};

struct IdSet {
    std::vector<uint64_t> slots;
    size_t used = 0;

    void grow()
    {
        std::vector<uint64_t> old;
        old.swap(slots);
        slots.assign(std::max<size_t>(1024, old.size() * 2), 0);
        used = 0;
        for (uint64_t v : old)
            if (v)
                insert(v);
    }

    bool insert(uint64_t id)
    {
        if (id == 0)
            id = 1;
        if ((used + 1) * 4 > slots.size() * 3)
            grow();
        size_t mask = slots.size() - 1;
        for (size_t i = id & mask;; i = (i + 1) & mask) {
            if (slots[i] == id)
                return false;
            if (!slots[i]) {
                slots[i] = id;
                used++;
                return true;
            }
        }
    }
};

struct AlbumBuild {
    uint32_t title, artist, scope;
    uint16_t year = 0;
    bool embedded = false;
    LibAlbum rec{};
};

struct DirArt {
    std::string name;
    int rank = 0;
    int64_t mtime = 0, size = 0;
};

struct Dir {
    std::string rel;
    DirArt art;
    uint32_t scope = 0;
    uint16_t disc = 0;
    bool books = false;
};

struct Pend {
    uint32_t title, tag, dir, art, scope;
};

ArtKind art_kind_named(const std::string& n)
{
    return n.size() >= 4 && strcasecmp(n.c_str() + n.size() - 4, ".png") == 0 ? ArtKind::Png : ArtKind::Jpeg;
}

struct Sheet {
    std::string name;
    int64_t mtime = 0, size = 0;
    CueSheet cue;
};

constexpr size_t kTreeCap = 8u << 20;

struct TreeSum {
    uint64_t stamp = 0, mask = 0;
    uint32_t lib = 0, books = 0, dirs = 0;
    std::string rules, env;
    std::vector<std::pair<uint64_t, uint64_t>> keys;
    std::vector<std::string> playlists;
    std::vector<std::pair<std::string, uint64_t>> cues;
    std::vector<std::string> eq_files;
};

void put_u32(std::vector<uint8_t>& b, uint32_t v) { b.insert(b.end(), (const uint8_t*)&v, (const uint8_t*)&v + 4); }

void put_u64(std::vector<uint8_t>& b, uint64_t v) { b.insert(b.end(), (const uint8_t*)&v, (const uint8_t*)&v + 8); }

void put_str(std::vector<uint8_t>& b, const std::string& v)
{
    put_u32(b, (uint32_t)v.size());
    b.insert(b.end(), v.begin(), v.end());
}

std::vector<uint8_t> tree_bytes(const TreeSum& t)
{
    std::vector<uint8_t> b(kTreeMagic, kTreeMagic + 8);
    put_u32(b, kTreeVersion);
    put_u32(b, t.lib);
    put_u64(b, t.stamp);
    put_u64(b, t.mask);
    put_str(b, t.rules);
    put_str(b, t.env);
    put_u32(b, (uint32_t)t.keys.size());
    for (const auto& k : t.keys) {
        put_u64(b, k.first);
        put_u64(b, k.second);
    }
    put_u32(b, t.dirs);
    put_u32(b, (uint32_t)t.playlists.size());
    for (const std::string& p : t.playlists)
        put_str(b, p);
    put_u32(b, (uint32_t)t.cues.size());
    for (const auto& c : t.cues) {
        put_str(b, c.first);
        put_u64(b, c.second);
    }
    put_u32(b, (uint32_t)t.eq_files.size());
    for (const std::string& p : t.eq_files)
        put_str(b, p);
    put_u32(b, t.books);
    put_u32(b, crc32(b.data(), b.size()));
    return b;
}

bool tree_parse(const std::vector<uint8_t>& b, TreeSum& t)
{
    if (b.size() < 12 || memcmp(b.data(), kTreeMagic, 8) != 0)
        return false;
    uint32_t crc;
    memcpy(&crc, b.data() + b.size() - 4, 4);
    if (crc32(b.data(), b.size() - 4) != crc)
        return false;
    size_t at = 8, end = b.size() - 4;
    auto u32 = [&](uint32_t& v) {
        if (end - at < 4)
            return false;
        memcpy(&v, b.data() + at, 4);
        at += 4;
        return true;
    };
    auto u64 = [&](uint64_t& v) {
        if (end - at < 8)
            return false;
        memcpy(&v, b.data() + at, 8);
        at += 8;
        return true;
    };
    auto str = [&](std::string& v) {
        uint32_t n;
        if (!u32(n) || end - at < n)
            return false;
        v.assign((const char*)b.data() + at, n);
        at += n;
        return true;
    };
    uint32_t ver, n;
    if (!u32(ver) || ver != kTreeVersion || !u32(t.lib) || !u64(t.stamp) || !u64(t.mask) || !str(t.rules) ||
        !str(t.env) || !u32(n) || n > (end - at) / 16)
        return false;
    t.keys.resize(n);
    for (auto& k : t.keys)
        if (!u64(k.first) || !u64(k.second))
            return false;
    if (!u32(t.dirs) || !u32(n) || n > (end - at) / 4)
        return false;
    t.playlists.resize(n);
    for (std::string& p : t.playlists)
        if (!str(p))
            return false;
    if (!u32(n) || n > (end - at) / 12)
        return false;
    t.cues.resize(n);
    for (auto& c : t.cues)
        if (!str(c.first) || !u64(c.second))
            return false;
    if (!u32(n) || n > (end - at) / 4)
        return false;
    t.eq_files.resize(n);
    for (std::string& p : t.eq_files)
        if (!str(p))
            return false;
    return u32(t.books) && at == end;
}

std::vector<std::string> dir_names(const std::string& abs, bool& ok)
{
    std::vector<std::string> out;
    DIR* d = opendir(abs.c_str());
    ok = d != nullptr;
    while (dirent* e = d ? readdir(d) : nullptr)
        if (e->d_name[0] != '.')
            out.push_back(e->d_name);
    if (d)
        closedir(d);
    return out;
}

uint32_t cue_stamp(int64_t mtime, int64_t size)
{
    if (!mtime && !size)
        return 0;
    int64_t v[2] = {mtime, size};
    return (uint32_t)hash64(std::string_view((const char*)v, sizeof v)) | 1;
}

std::string stem(const std::string& name)
{
    size_t dot = name.rfind('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}

int sheet_target(const std::vector<const TreeEnt*>& files, const Sheet& sh)
{
    std::string want = sh.cue.file;
    size_t cut = want.find_last_of("/\\");
    if (cut != std::string::npos)
        want = want.substr(cut + 1);
    auto pick = [&](auto match) {
        for (size_t i = 0; i < files.size(); i++)
            if (match(files[i]->name))
                return (int)i;
        return -1;
    };
    int i = -1;
    if (!want.empty()) {
        i = pick([&](const std::string& n) { return n == want; });
        if (i < 0)
            i = pick([&](const std::string& n) { return strcasecmp(n.c_str(), want.c_str()) == 0; });
        if (i < 0)
            i = pick([&](const std::string& n) { return strcasecmp(stem(n).c_str(), stem(want).c_str()) == 0; });
    }
    if (i < 0)
        i = pick([&](const std::string& n) { return strcasecmp(stem(n).c_str(), stem(sh.name).c_str()) == 0; });
    return i;
}

bool new_stamp(uint64_t& stamp)
{
    uint64_t r;
    if (!urandom_read(&r, sizeof r))
        return false;
    timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    timespec m;
    clock_gettime(CLOCK_MONOTONIC, &m);
    std::string s = std::to_string(t.tv_sec) + ":" + std::to_string(t.tv_nsec) + ":" + std::to_string(m.tv_nsec) +
                    ":" + std::to_string(getpid());
    stamp = hash64(s, r) | 1;
    return true;
}

void read_lines(const std::string& path, std::vector<std::string>& out)
{
    FILE* f = fopen(path.c_str(), "r");
    if (!f)
        return;
    char line[kLineCap];
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        while (n && (line[n - 1] == '\n' || line[n - 1] == '\r'))
            line[--n] = 0;
        if (n)
            out.push_back(line);
    }
    fclose(f);
}

bool by_name(const TreeEnt& a, const TreeEnt& b) { return a.name < b.name; }

bool named(const std::vector<TreeEnt>& ents, const std::string& name)
{
    auto it = std::lower_bound(ents.begin(), ents.end(), name,
                               [](const TreeEnt& e, const std::string& n) { return e.name < n; });
    return it != ents.end() && it->name == name;
}

template <class Known, class Stop>
TreeRes posix_list(const std::string& abs, bool trust, std::vector<TreeEnt>& out, Known known, Stop stop)
{
    out.clear();
    DIR* d = opendir(abs.c_str());
    if (!d) {
        int err = errno;
        return {tree_class(err), err};
    }
    auto cut = [&](int err) {
        closedir(d);
        out.clear();
        return TreeRes{tree_class(err), err};
    };
    for (;;) {
        if (stop())
            return cut(ECANCELED);
        errno = 0;
        dirent* e = readdir(d);
        if (!e)
            break;
        if (e->d_name[0] != '.')
            out.push_back({e->d_name, e->d_type, 0, 0, {TreeErr::Ok, 0}});
    }
    int rerr = errno;
    if (rerr)
        return cut(rerr);
    std::sort(out.begin(), out.end(), by_name);
    int dfd = dirfd(d);
    for (size_t k = 0; k < out.size(); k++) {
        if (stop())
            return cut(ECANCELED);
        TreeEnt& t = out[k];
        uint8_t type = t.kind;
        t.kind = kEntOther;
        if (trust && type == DT_DIR) {
            t.kind = kEntDir;
            continue;
        }
        if (trust && type == DT_REG && format_of(t.name.c_str()) != Format::None && known(t)) {
            t.kind = kEntFile;
            continue;
        }
        struct stat sb;
        if (fstatat(dfd, t.name.c_str(), &sb, AT_SYMLINK_NOFOLLOW) != 0) {
            int err = errno;
            t.res = {tree_class(err), err};
            if (type == DT_DIR)
                t.kind = kEntDir;
            continue;
        }
        t.kind = S_ISDIR(sb.st_mode) ? kEntDir : S_ISREG(sb.st_mode) ? kEntFile : kEntOther;
        t.mtime = (int64_t)sb.st_mtime;
        t.size = (int64_t)sb.st_size;
    }
    closedir(d);
    return {TreeErr::Ok, 0};
}

TreeRes fs_list(const TreeFs& fs, const std::string& abs, std::vector<TreeEnt>& out)
{
    out.clear();
    TreeRes r = fs.list(abs, out);
    if (r.cls != TreeErr::Ok) {
        out.clear();
        return r;
    }
    auto dot = [](const TreeEnt& t) { return t.name.empty() || t.name[0] == '.'; };
    out.erase(std::remove_if(out.begin(), out.end(), dot), out.end());
    std::sort(out.begin(), out.end(), by_name);
    return r;
}

std::string dir_part(const std::string& rel)
{
    size_t cut = rel.rfind('/');
    return cut == std::string::npos ? std::string() : rel.substr(0, cut);
}

void log_pass(char name, const TreePass& p, const TreeCapture* c = nullptr, bool rest = true)
{
    log_info("funeos: scan pass %c read %llu dirs %zu clusters %llu faults %llu capture %llu bytes %llu entries%s%s\n",
             name, (unsigned long long)p.read_bytes, p.dirs.size(), (unsigned long long)p.clusters,
             (unsigned long long)p.faults, (unsigned long long)(c ? (c->capped ? c->stop_bytes : c->bytes()) : 0),
             (unsigned long long)(c ? c->held : 0), c && c->capped ? " capped" : "", rest ? "" : " not at rest");
}

bool raw_logic(const std::string& why)
{
    for (const char* w : {"sector", "cluster", "geometry", "short", "syncfs", "sub"})
        if (why == w)
            return true;
    return false;
}

bool walk_uses(const std::string& n)
{
    return format_of(n.c_str()) != Format::None || art_rank(n.c_str()) > 0 ||
           (n.size() > 4 && strcasecmp(n.c_str() + n.size() - 4, ".cue") == 0) || is_playlist(n.c_str()) ||
           !lone_tmp(n).empty() || eq_file_kind(n.c_str());
}

struct StageSpan {
    int64_t cpu = 0, wall = 0;
};

struct Stages {
    StageSpan load, walk, list, file, group, assign, splits, write, lib, commit, remap, sum;
};

int64_t stage_ns(clockid_t c)
{
    timespec t;
    clock_gettime(c, &t);
    return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

class StageTimer {
public:
    StageTimer(bool on, StageSpan& s) : s_(on ? &s : nullptr)
    {
        if (s_) {
            wall_ = stage_ns(CLOCK_MONOTONIC);
            cpu_ = stage_ns(CLOCK_THREAD_CPUTIME_ID);
        }
    }
    ~StageTimer() { stop(); }

    void stop()
    {
        if (!s_)
            return;
        s_->cpu += stage_ns(CLOCK_THREAD_CPUTIME_ID) - cpu_;
        s_->wall += stage_ns(CLOCK_MONOTONIC) - wall_;
        s_ = nullptr;
    }

private:
    StageSpan* s_;
    int64_t wall_ = 0, cpu_ = 0;
};

void log_stages(const Stages& s)
{
    const StageSpan* v[] = {&s.load,   &s.walk,  &s.list, &s.file,   &s.group, &s.assign,
                            &s.splits, &s.write, &s.lib,  &s.commit, &s.remap, &s.sum};
    long long u[24];
    for (int i = 0; i < 12; i++) {
        u[2 * i] = (long long)(v[i]->cpu / 1000);
        u[2 * i + 1] = (long long)(v[i]->wall / 1000);
    }
    log_info("funeos: scan stages load %lld/%lld walk %lld/%lld list %lld/%lld file %lld/%lld group %lld/%lld assign "
             "%lld/%lld splits %lld/%lld write %lld/%lld lib %lld/%lld commit %lld/%lld remap %lld/%lld sum %lld/%lld "
             "us\n",
             u[0], u[1], u[2], u[3], u[4], u[5], u[6], u[7], u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15],
             u[16], u[17], u[18], u[19], u[20], u[21], u[22], u[23]);
}

struct Put {
    const std::string& rel;
    int64_t mtime, size, cue_mtime, cue_size;
    uint32_t dir;
    bool first = true;
    int8_t book = -1;
};

class Scan {
public:
    Scan(const ScanOptions& o, const std::shared_ptr<const Snapshot>& old, ScanStats& st)
        : o_(o), old_(old), st_(st)
    {
        set_touched();
    }

    std::shared_ptr<const Snapshot> run(Persist* persist, std::atomic<int>* found);

private:
    enum class Act { Go, Drop, Unread, Stop };

    void set_touched();
    bool load_old();
    bool read_sum(const std::string& env, TreeSum& t) const;
    int raw_changed(const TreeSum& t, std::vector<std::string>& touched);
    bool cues_equal(const TreeSum& t) const;
    void close_window(uint64_t stamp, Persist* persist);
    uint64_t card_gen() const { return o_.card_gen ? o_.card_gen() : 0; }
    bool card_busy() const { return o_.card_busy && o_.card_busy(); }
    uint64_t card_mtp() const { return o_.card_mtp ? o_.card_mtp() : 0; }

    void raw_use(uint64_t mtp0)
    {
        use_cap_ = false;
        uint64_t n = 0;
        std::string d;
        for (int i = 0; i < kDropKinds; i++)
            if (pass_a_.dropped[i]) {
                n += pass_a_.dropped[i];
                d += std::string(" ") + kTreeDropWhy[i] + " " + std::to_string(pass_a_.dropped[i]);
            }
        if (n)
            fprintf(stderr, "funeos: scan: raw listing dropped %llu names:%s\n", (unsigned long long)n, d.c_str());
        const char* trig = busy0_ || card_busy() ? "mtp session"
                           : card_mtp() != mtp0  ? "mtp event"
                           : card_gen() != gen0_ ? "persist write"
                                                 : nullptr;
        rest_ = !trig;
        log_pass('A', pass_a_, &cap_, !trig);
        if (pass_a_.covered && pass_a_.bound)
            fprintf(stderr, "funeos: scan: raw listing bound: %s after %zu dirs, listing through the driver\n",
                    pass_a_.why.c_str(), pass_a_.dirs.size());
        else if (pass_a_.covered && have_a_ && cap_.capped)
            fprintf(stderr,
                    "funeos: scan: raw listing capture cap: %llu entries, %llu bytes, listing through the driver\n",
                    (unsigned long long)cap_.held, (unsigned long long)cap_.stop_bytes);
        else if (pass_a_.covered && trig)
            fprintf(stderr, "funeos: scan: raw listing not used: %s during pass A, listing through the driver\n", trig);
        else
            use_cap_ = pass_a_.covered && have_a_;
        if (use_cap_ || (pass_a_.covered && have_a_ && cap_.capped))
            st_.raw_faults = (uint32_t)pass_a_.faults;
        if (!use_cap_)
            cap_.clear();
    }

    TreeRes cap_list(const std::string& rel, std::vector<TreeEnt>& out)
    {
        int r = cap_.list(rel, out);
        if (r >= 0)
            return r ? TreeRes{TreeErr::Fail, r} : TreeRes{TreeErr::Ok, 0};
        cap_miss_ = true;
        st_.raw_defect = true;
        st_.error = "raw listing: " + rel + " not captured";
        fprintf(stderr, "funeos: scan: %s\n", st_.error.c_str());
        return {TreeErr::Fail, EIO};
    }
    bool touched(const std::string& rel) const;
    bool known(const std::string& rel, int64_t& mtime, int64_t& size) const;
    bool walk();
    void eq_file(const std::string& rel, const std::string& name, int kind);
    bool file(const std::string& rel, const char* name, int64_t mtime, int64_t size, uint32_t dir, const Sheet* sheet);
    bool add(Put& p, LibTrack& t, uint32_t old_track, bool reuse, uint32_t album_title, uint32_t album_artist_off,
             const std::vector<std::string>& artist_names);
    bool reuse(Put& p, uint32_t j0, uint32_t& n);
    TreeRes open_file(const std::string& abs, int& fd) const;
    bool root_answers() const;
    Act fault(TreeRes r, const std::string& rel);
    void unread(const std::string& rel, const std::string& entry, int err);
    bool old_cued(const std::string& rel);
    void count_not_read();
    uint32_t make_dir(const std::string& rel, uint32_t up);
    bool book_file(const std::string& rel, uint32_t dir, uint32_t genre, uint8_t flags) const;
    void group();
    void assign();
    void read_splits();
    void list_splits();
    void write_splits(Persist* persist);
    void move_rule(const Snapshot& next, std::vector<uint32_t>& new_of);
    void album_moves(const Snapshot& next, const std::vector<uint32_t>& new_of);
    void id_moves(const Snapshot& next, const std::vector<uint32_t>& new_of);
    uint32_t album_of(uint32_t title, uint32_t artist, uint32_t scope);
    uint32_t artist_of(uint32_t name);
    void spell(uint32_t row, uint32_t name);
    uint32_t shown_name(uint32_t row) const;
    void artist_rows();
    bool fills_artist(uint32_t j) const;
    bool flac_reread(uint32_t j, Format fmt, const char* name) const;
    LibParts serialize();
    void sample();
    bool unchanged() const;
    bool start_paths(uint32_t upto);
    bool cancelled()
    {
        if (!o_.cancel || !o_.cancel->load())
            return false;
        st_.error = "cancelled";
        return true;
    }
    template <class F> auto staged(StageSpan& s, F&& f)
    {
        StageTimer t(stage_log_, s);
        return f();
    }

    ScanOptions o_;
    std::shared_ptr<const Snapshot> old_;
    TreePass pass_a_;
    TreeCapture cap_;
    bool have_a_ = false, busy0_ = false, stage_log_ = false, use_cap_ = false, cap_miss_ = false;
    bool rest_ = true;
    Stages stages_;
    uint64_t gen0_ = 0;
    std::vector<std::pair<std::string, uint64_t>> cues_;
    size_t eq_seen_[2] = {};
    ScanStats& st_;
    std::vector<std::string> touched_, parents_;
    std::atomic<int>* found_ = nullptr;
    Pool pool_;
    OldTable oldt_;
    uint32_t old_at_ = 0;
    IdSet ids_;
    bool ids_ready_ = false, old_table_ = false, write_failed_ = false, writing_ = false, ours_ = false;
    dev_t dev0_ = 0;
    std::string paths_path_;
    PathsWriter paths_;
    uint64_t stamp_ = 0;
    std::vector<LibTrack> tracks_;
    std::vector<uint32_t> track_link_first_, links_;
    std::vector<AlbumBuild> albums_;
    std::vector<uint64_t> album_slots_;
    std::vector<Dir> dirs_;
    std::vector<Pend> pend_;
    std::vector<std::pair<int64_t, int64_t>> pend_art_;
    std::vector<uint32_t> artist_names_, artist_keys_;
    std::vector<std::vector<std::pair<uint32_t, uint32_t>>> artist_spells_;
    std::vector<uint32_t> album_rows_;
    bool rules_moved_ = false;
    Pool artist_folds_;
    std::vector<uint32_t> artist_slots_;
    std::vector<uint32_t> artist_ord_input_;
    std::vector<std::pair<int64_t, int64_t>> old_stat_;
    std::unordered_map<std::string, bool> splits_;
    std::vector<std::pair<uint32_t, std::string>> chaptered_;
    std::string splits_out_;
};

bool Scan::load_old()
{
    if (!old_ || old_->tracks() == 0)
        return true;
    PathsReader r;
    if (!r.open(o_.data_dir + "/" + kPathsFile, old_->head().paths_stamp))
        return false;
    PathRec rec;
    uint32_t off;
    uint32_t i = 0;
    oldt_.recs.reserve(old_->tracks());
    if (o_.partial)
        old_stat_.reserve(old_->tracks());
    while (r.next(rec, off)) {
        if (i >= old_->tracks() || old_->track(i).path != off || old_->track(i).id != rec.id) {
            oldt_.recs.clear();
            old_stat_.clear();
            return false;
        }
        uint64_t key = hash64(rec.path);
        uint32_t key2 = (uint32_t)hash64(rec.path, kKey2Salt) & ~kKey2Sub;
        uint32_t stamp = (uint32_t)rec.mtime ^ cue_stamp(rec.cue_mtime, rec.cue_size);
        for (; i < old_->tracks() && old_->track(i).path == off; i++) {
            oldt_.recs.push_back({key, key2 | track_sub(old_->track(i)), stamp, (uint32_t)rec.size, i});
            if (o_.partial)
                old_stat_.push_back({rec.mtime, rec.size});
        }
    }
    if (!r.verified() || i != old_->tracks()) {
        oldt_.recs.clear();
        old_stat_.clear();
        return false;
    }
    oldt_.build();
    old_table_ = true;
    return true;
}

uint32_t Scan::album_of(uint32_t title, uint32_t artist, uint32_t scope)
{
    auto slot = [](uint32_t a, uint32_t b, uint32_t c) {
        uint32_t key[3] = {a, b, c};
        return hash64(std::string_view((const char*)key, sizeof key));
    };
    if ((albums_.size() + 1) * 2 > album_slots_.size()) {
        album_slots_.assign(std::max<size_t>(256, album_slots_.size() * 2), 0);
        size_t mask = album_slots_.size() - 1;
        for (uint32_t a = 0; a < albums_.size(); a++)
            for (size_t i = slot(albums_[a].title, albums_[a].artist, albums_[a].scope) & mask;; i = (i + 1) & mask)
                if (!album_slots_[i]) {
                    album_slots_[i] = a + 1;
                    break;
                }
    }
    size_t mask = album_slots_.size() - 1;
    for (size_t i = slot(title, artist, scope) & mask;; i = (i + 1) & mask) {
        uint64_t v = album_slots_[i];
        if (!v) {
            AlbumBuild b;
            b.title = title;
            b.artist = artist;
            b.scope = scope;
            b.rec.art_track = kNone;
            b.rec.art_name = kNone;
            albums_.push_back(b);
            album_slots_[i] = albums_.size();
            return (uint32_t)albums_.size() - 1;
        }
        const AlbumBuild& a = albums_[v - 1];
        if (a.title == title && a.artist == artist && a.scope == scope)
            return (uint32_t)v - 1;
    }
}

uint32_t Scan::artist_of(uint32_t name)
{
    uint32_t key = artist_folds_.add(fold_lower(trim(pool_.at(name))));
    if ((artist_keys_.size() + 1) * 2 > artist_slots_.size()) {
        artist_slots_.assign(std::max<size_t>(256, artist_slots_.size() * 2), kNone);
        size_t mask = artist_slots_.size() - 1;
        for (uint32_t a = 0; a < artist_keys_.size(); a++)
            for (size_t i = (artist_keys_[a] * 2654435761u) & mask;; i = (i + 1) & mask)
                if (artist_slots_[i] == kNone) {
                    artist_slots_[i] = a;
                    break;
                }
    }
    size_t mask = artist_slots_.size() - 1;
    for (size_t i = (key * 2654435761u) & mask;; i = (i + 1) & mask) {
        uint32_t v = artist_slots_[i];
        if (v == kNone) {
            artist_names_.push_back(name);
            artist_keys_.push_back(key);
            artist_spells_.emplace_back();
            artist_slots_[i] = (uint32_t)artist_keys_.size() - 1;
            return artist_slots_[i];
        }
        if (artist_keys_[v] == key)
            return v;
    }
}

void Scan::spell(uint32_t row, uint32_t name)
{
    for (auto& n : artist_spells_[row])
        if (n.first == name) {
            n.second++;
            return;
        }
    artist_spells_[row].push_back({name, 1});
}

uint32_t Scan::shown_name(uint32_t row) const
{
    uint32_t best = artist_names_[row], held = 0;
    for (const auto& n : artist_spells_[row])
        if (n.second > held || (n.second == held && strcmp(pool_.at(n.first), pool_.at(best)) < 0)) {
            best = n.first;
            held = n.second;
        }
    return best;
}

void Scan::artist_rows()
{
    uint32_t nt = (uint32_t)tracks_.size(), na = (uint32_t)albums_.size();
    uint32_t various = artist_folds_.add(fold_lower(kVariousArtists)), unknown = artist_folds_.add(kUnknownArtist);
    std::vector<uint32_t> keys(na);
    for (uint32_t a = 0; a < na; a++)
        keys[a] = artist_folds_.add(fold_lower(trim(pool_.at(albums_[a].artist))));
    std::vector<uint8_t> sung(na, 0), fixed(na, 0);
    for (uint32_t t = 0; t < nt; t++) {
        uint32_t end = t + 1 < nt ? track_link_first_[t + 1] : (uint32_t)links_.size();
        fixed[tracks_[t].album] |= (tracks_[t].flags & kAlbumFixed) != 0;
        for (uint32_t k = track_link_first_[t]; k < end; k++)
            sung[tracks_[t].album] |= artist_keys_[links_[k]] == keys[tracks_[t].album];
        auto aa = pool_.at(albums_[tracks_[t].album].artist);
        if (tracks_[t].sub && end - track_link_first_[t] > 1 &&
            fold_lower(trim(pool_.at(tracks_[t].artist))) == fold_lower(trim(aa)))
            sung[tracks_[t].album] = 1;
    }
    album_rows_.assign(na, kNone);
    for (uint32_t a = 0; a < na; a++)
        if (fixed[a] && !sung[a] && keys[a] != various && keys[a] != unknown && albums_[a].artist)
            album_rows_[a] = artist_of(albums_[a].artist);
    for (uint32_t t = 0; t < nt; t++)
        if (album_rows_[tracks_[t].album] != kNone)
            spell(album_rows_[tracks_[t].album], albums_[tracks_[t].album].artist);
}

bool Scan::fills_artist(uint32_t j) const
{
    if (old_->head().version != 9)
        return false;
    const LibTrack& ot = old_->track(j);
    if (ot.sub || !(ot.flags & kAlbumFixed) || strcmp(old_->str(ot.artist), kUnknownArtist) != 0)
        return false;
    std::string aa = fold_lower(trim(old_->str(old_->album(ot.album).artist)));
    return aa != kUnknownArtist && aa != kVariousArtists;
}

bool Scan::flac_reread(uint32_t j, Format fmt, const char* name) const
{
    if (!rules_moved_ || fmt != Format::Flac)
        return false;
    const LibTrack& ot = old_->track(j);
    if (track_sub(ot))
        return false;
    if (ot.codec != (uint8_t)Codec::Flac || !ot.dur_ms)
        return true;
    return (ot.flags & kNoAlbumTag) && strcmp(old_->str(ot.artist), kUnknownArtist) == 0 &&
           stem(name) == old_->str(ot.title);
}

bool Scan::add(Put& p, LibTrack& t, uint32_t old_track, bool reuse, uint32_t album_title, uint32_t album_artist_off,
               const std::vector<std::string>& artist_names)
{
    if (!t.disc_no)
        t.disc_no = dirs_[p.dir].disc;
    if (old_track != kNone) {
        t.id = old_->track(old_track).id;
    } else {
        if (!ids_ready_) {
            ids_ready_ = true;
            for (uint32_t i = 0; old_ && old_table_ && i < old_->tracks(); i++)
                ids_.insert(old_->track(i).id & o_.id_mask);
        }
        std::string name_key = track_key(p.rel, track_sub(t));
        for (uint64_t salt = 0;; salt++) {
            t.id = hash64(name_key, salt) & o_.id_mask;
            if (t.id == 0)
                t.id = 1;
            if (ids_.insert(t.id))
                break;
        }
    }
    uint32_t idx = (uint32_t)tracks_.size();
    if (old_track != kNone)
        oldt_.new_of[old_track] = reuse ? idx : (idx | kReparsed);
    uint32_t art = kNone;
    if (t.art_kind) {
        art = (uint32_t)pend_art_.size();
        pend_art_.push_back({p.mtime, p.size});
    }
    if (p.book < 0)
        p.book = book_file(p.rel, p.dir, t.genre, t.flags);
    t.kind = (uint8_t)p.book;
    pend_.push_back({album_title, (t.flags & kAlbumFixed) ? album_artist_off : t.artist, p.dir, art, 0});
    if (p.first && ((t.flags & kChapterSplit) || (books_on() && (t.flags & kChaptered))))
        chaptered_.push_back({idx, p.rel});
    track_link_first_.push_back((uint32_t)links_.size());
    for (const std::string& n : artist_names) {
        uint32_t name = pool_.add(n), a = artist_of(name);
        if (std::find(links_.begin() + track_link_first_.back(), links_.end(), a) == links_.end()) {
            links_.push_back(a);
            spell(a, name);
        }
    }
    bool same_slot = reuse && old_track == idx;
    if (!writing_ && !same_slot && !start_paths(idx))
        return false;
    if (writing_ && !p.first) {
        t.path = tracks_.back().path;
    } else if (writing_) {
        PathRec pr{t.id, p.mtime, p.size, p.rel, p.cue_mtime, p.cue_size};
        if (!paths_.add(pr, t.path)) {
            write_failed_ = true;
            return false;
        }
    }
    p.first = false;
    tracks_.push_back(t);
    if (found_)
        found_->store((int)tracks_.size(), std::memory_order_relaxed);
    return true;
}

bool Scan::reuse(Put& p, uint32_t j0, uint32_t& n)
{
    uint32_t off = old_->track(j0).path;
    for (uint32_t j = j0; j < old_->tracks() && old_->track(j).path == off; j++) {
        const LibTrack& ot = old_->track(j);
        const LibAlbum& oa = old_->album(ot.album);
        LibTrack t = ot;
        t.title = pool_.append(old_->str(ot.title));
        t.artist = pool_.add(old_->str(ot.artist));
        t.genre = pool_.add(old_->str(ot.genre));
        t.mbid = pool_.add(old_->str(ot.mbid));
        uint32_t album_title = pool_.add((ot.flags & kNoAlbumTag) ? kUnknownAlbum : old_->str(oa.title));
        std::vector<std::string> names;
        if (old_->track_artists_end(j) == ot.artist_first + 1)
            names.push_back(old_->str(ot.artist));
        else
            for (uint32_t k = ot.artist_first; k < old_->track_artists_end(j); k++)
                names.push_back(old_->str(old_->artist(old_->track_artist(k)).name));
        n++;
        if (!add(p, t, j, true, album_title, (ot.flags & kAlbumFixed) ? pool_.add(old_->str(oa.artist)) : 0, names))
            return false;
    }
    return true;
}

TreeRes Scan::open_file(const std::string& abs, int& fd) const
{
    if (!o_.fs) {
        do
            fd = ::open(abs.c_str(), O_RDONLY | O_CLOEXEC);
        while (fd < 0 && errno == EINTR);
        int err = errno;
        return fd >= 0 ? TreeRes{TreeErr::Ok, 0} : TreeRes{tree_class(err), err};
    }
    fd = -1;
    TreeRes r = o_.fs->open(abs, fd);
    struct stat sb;
    if (fd >= 0 && (r.cls != TreeErr::Ok || fstat(fd, &sb) != 0 || !S_ISREG(sb.st_mode))) {
        ::close(fd);
        fd = -1;
    }
    return r;
}

bool Scan::file(const std::string& rel, const char* name, int64_t mtime, int64_t size, uint32_t dir, const Sheet* sheet)
{
    Format fmt = format_of(name);
    uint64_t key = hash64(rel);
    uint32_t key2 = (uint32_t)hash64(rel, kKey2Salt) & ~kKey2Sub;
    Put p{rel, mtime, size, sheet ? sheet->mtime : 0, sheet ? sheet->size : 0, dir};
    auto want = splits_.find(rel);
    bool fresh = o_.reparse || want != splits_.end();
    uint32_t old_version = old_ ? old_->head().version : 0;
    bool kept = old_version == 9 || old_version == kLibVersion;
    const OldRec* old = kept && !fresh ? oldt_.find(key, key2, -1) : nullptr;
    if (old && old->stamp == ((uint32_t)mtime ^ cue_stamp(p.cue_mtime, p.cue_size)) && old->size == (uint32_t)size &&
        !fills_artist(old->track) && !flac_reread(old->track, fmt, name))
        return reuse(p, old->track, st_.reused);

    Tags tags;
    bool ok = false;
    int fd = -1;
    TreeRes r = open_file(o_.root + "/" + rel, fd);
    if (fd >= 0) {
        int err = 0;
        bool stopped = false;
        {
            crash::PathScope at(rel.c_str());
            ok = read_tags(fd, (uint64_t)size, fmt, tags, &err, o_.cancel, &stopped);
        }
        posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
        ::close(fd);
        if (stopped) {
            st_.error = "cancelled";
            return false;
        }
        st_.walks += tags.walked;
        st_.walk_ms += tags.walk_ms;
        TreeErr c = tree_class(err);
        if (c == TreeErr::Fail || c == TreeErr::Ours)
            r = {c, err};
    }
    if (r.cls != TreeErr::Ok) {
        Act a = fault(r, rel);
        if (a == Act::Unread)
            unread(rel, rel, r.err);
        return a != Act::Stop;
    }
    if (!ok && !tags.unplayable.empty()) {
        if (!st_.unplayable++)
            st_.unplayable_first = rel + ": " + tags.unplayable;
        return true;
    }
    st_.parsed++;
    CueSheet cs;
    bool cued = false;
    if (sheet) {
        cs = sheet->cue;
        cued = true;
    } else if (!tags.cue_text.empty()) {
        cued = parse_cue((const uint8_t*)tags.cue_text.data(), tags.cue_text.size(), cs) && cs.files <= 1;
    }
    if (!cued && !tags.cue_block.empty())
        cued = parse_cue_block(tags.cue_block.data(), tags.cue_block.size(), tags.rate, cs);
    if (cued && !sheet && cs.tracks.size() == 1 && cs.tracks[0].begin_ms == 0 && cs.tracks[0].end_ms == 0)
        cued = false;
    if (cued && tags.dur_ms && !tags.dur_est) {
        cs.tracks.erase(std::remove_if(cs.tracks.begin(), cs.tracks.end(),
                                       [&](const CueTrack& k) { return k.begin_ms >= tags.dur_ms; }),
                        cs.tracks.end());
        if (!cs.tracks.empty() && cs.tracks.back().end_ms > tags.dur_ms)
            cs.tracks.back().end_ms = 0;
        cued = !cs.tracks.empty();
    }
    std::vector<std::string> artist_names = tags.artists;
    if (artist_names.empty() && !tags.album_artist.empty() &&
        fold_lower(trim(tags.album_artist)) != kVariousArtists)
        artist_names.push_back(tags.album_artist);
    if (artist_names.empty())
        artist_names.push_back(kUnknownArtist);
    auto join = [](const std::vector<std::string>& v) {
        std::string joined;
        for (size_t i = 0; i < v.size(); i++)
            joined += (i ? ", " : "") + v[i];
        return joined;
    };
    std::string mbids;
    for (size_t i = 0; i < tags.mbids.size(); i++)
        mbids += (i ? ";" : "") + tags.mbids[i];
    std::string album = tags.album.empty() ? kUnknownAlbum : tags.album;
    std::string album_artist = tags.album_artist.empty() ? join(artist_names) : tags.album_artist;
    LibTrack t{};
    t.flags = (uint8_t)((tags.album_artist.empty() ? 0 : kAlbumFixed) | (tags.compilation ? kCompilation : 0));
    t.genre = pool_.add(tags.genre);
    t.mbid = pool_.add(mbids);
    t.track_no = (uint16_t)std::min(tags.track, 65535);
    t.disc_no = (uint16_t)std::min(tags.disc, 65535);
    t.year = (uint16_t)std::min(tags.year, 65535);
    t.dur_ms = tags.dur_ms;
    t.rate = tags.rate;
    t.depth = tags.depth;
    t.channels = tags.channels;
    t.codec = (uint8_t)tags.codec;
    t.track_gain = tags.track_gain;
    t.album_gain = tags.album_gain;
    t.track_peak = tags.track_peak;
    t.album_peak = tags.album_peak;
    if (tags.art.kind != ArtKind::None && tags.art.off <= 0xFFFFFFFFu) {
        t.art_kind = (uint8_t)tags.art.kind;
        t.art_off = (uint32_t)tags.art.off;
        t.art_len = tags.art.len;
    }
    CueSheet chs;
    if (tags.stik2)
        t.flags |= kStik2;
    if (chapter_cue(tags.chapters, tags.dur_est ? 0 : tags.dur_ms, chs))
        t.flags |= kChaptered;
    const OldRec* was = oldt_.find(key, key2, -1);
    bool hint = want != splits_.end() ? want->second
                                      : book_file(rel, dir, t.genre, t.flags) || (was && old_->track(was->track).kind);
    bool split = !cued && (t.flags & kChaptered) && books_on() && hint;
    if (split) {
        cs = std::move(chs);
        cued = true;
        for (CueTrack& k : cs.tracks) {
            k.gain = tags.track_gain;
            k.peak = tags.track_peak;
        }
    }
    if (tags.album.empty() && (!cued || cs.title.empty()))
        t.flags |= kNoAlbumTag;
    auto link = [&](uint32_t j) {
        if (oldt_.new_of[j] == kNone)
            oldt_.new_of[j] = ((uint32_t)tracks_.size() - 1) | kReparsed;
    };
    if (!cued) {
        t.title = pool_.append(tags.title.empty() ? stem(name) : tags.title);
        t.artist = pool_.add(join(artist_names));
        uint32_t album_title = pool_.add(album);
        const OldRec* o = oldt_.find(key, key2, 0);
        if (!add(p, t, o ? o->track : kNone, false, album_title, pool_.add(album_artist), artist_names))
            return false;
        if (!o && was && (old_->track(was->track).flags & kChapterSplit))
            link(was->track);
        return true;
    }
    if (!split)
        t.flags |= kAlbumFixed;
    std::string album_tag = !cs.performer.empty() ? cs.performer : tags.album_artist;
    if (!cs.performer.empty())
        album_artist = cs.performer;
    uint32_t album_title = pool_.add(cs.title.empty() ? album : cs.title);
    uint32_t album_artist_off = pool_.add(album_artist);
    if (!cs.genre.empty())
        t.genre = pool_.add(cs.genre);
    if (cs.disc)
        t.disc_no = (uint16_t)cs.disc;
    if (cs.year)
        t.year = (uint16_t)cs.year;
    if (cs.album_gain != kNoGain) {
        t.album_gain = cs.album_gain;
        t.album_peak = cs.album_peak;
    }
    for (const CueTrack& k : cs.tracks) {
        LibTrack c = t;
        char num[16];
        snprintf(num, sizeof num, "%s %02d", split ? "chapter" : "track", k.number);
        std::vector<std::string> names = split                       ? artist_names
                                         : !k.performer.empty()       ? split_artists({k.performer}, album_tag)
                                         : !cs.performer.empty()      ? split_artists({cs.performer}, album_tag)
                                         : !tags.album_artist.empty() ? std::vector<std::string>{tags.album_artist}
                                                                      : artist_names;
        c.title = pool_.append(k.title.empty() ? std::string(num) : k.title);
        c.artist = pool_.add(join(names));
        c.mbid = names == artist_names ? t.mbid : 0;
        c.track_no = split ? t.track_no : (uint16_t)k.number;
        set_track_sub(c, (uint16_t)k.number);
        if (split)
            c.flags |= kChapterSplit;
        c.begin_ms = k.begin_ms;
        c.end_ms = k.end_ms;
        c.dur_ms = k.end_ms ? k.end_ms - k.begin_ms : tags.dur_ms > k.begin_ms ? tags.dur_ms - k.begin_ms : 0;
        c.track_gain = k.gain;
        c.track_peak = k.peak;
        const OldRec* o = oldt_.find(key, key2, k.number);
        if (!add(p, c, o ? o->track : kNone, false, album_title, album_artist_off, names))
            return false;
        if (split && !o && k.number == 1 && was && !track_sub(old_->track(was->track)))
            link(was->track);
    }
    return true;
}

void Scan::group()
{
    uint32_t nt = (uint32_t)tracks_.size();
    Pool folds;
    std::unordered_map<uint32_t, uint32_t> folded;
    auto fold = [&](uint32_t off) {
        auto it = folded.find(off);
        if (it != folded.end())
            return it->second;
        uint32_t f = folds.add(fold_lower(pool_.at(off)));
        folded.emplace(off, f);
        return f;
    };
    uint32_t unknown = folds.add(kUnknownAlbum);
    std::vector<uint32_t> gid(nt, kNone), start;
    {
        std::unordered_map<uint64_t, uint32_t> groups;
        for (uint32_t i = 0; i < nt; i++) {
            uint32_t ft = fold(pend_[i].title);
            if (ft == unknown && tracks_[i].kind) {
                const std::string& rel = dirs_[dirs_[pend_[i].dir].scope].rel;
                if (!rel.empty() && (tracks_[i].flags & kNoAlbumTag))
                    pend_[i].title = pool_.add(rel.substr(rel.rfind('/') + 1));
                pend_[i].scope = pool_.add("/" + rel);
            }
            if (ft == unknown)
                continue;
            uint64_t k = (uint64_t)dirs_[pend_[i].dir].scope << 32 | ft;
            gid[i] = groups.emplace(k, (uint32_t)groups.size()).first->second;
        }
        start.assign(groups.size() + 1, 0);
    }
    for (uint32_t g : gid)
        if (g != kNone)
            start[g + 1]++;
    for (size_t g = 1; g < start.size(); g++)
        start[g] += start[g - 1];
    std::vector<uint32_t> order(start.back()), at(start.begin(), start.end() - 1);
    for (uint32_t i = 0; i < nt; i++)
        if (gid[i] != kNone)
            order[at[gid[i]]++] = i;
    std::vector<uint32_t>().swap(gid);
    std::vector<uint32_t>().swap(at);
    uint32_t various = 0;
    std::vector<uint32_t> members, fixed, rest;
    std::vector<uint64_t> nums;
    std::vector<uint8_t> hit;
    std::unordered_map<uint32_t, uint32_t> taken;
    std::unordered_map<uint32_t, std::pair<uint32_t, uint32_t>> votes;
    auto lead = [&](uint32_t i) {
        uint16_t n = track_sub(tracks_[i]);
        return (tracks_[i].flags & kChapterSplit) && n > 1 && n <= i + 1 ? i + 1 - n : i;
    };
    for (size_t g = 0; g + 1 < start.size(); g++) {
        members.clear();
        fixed.clear();
        bool book = false, va = false;
        for (uint32_t k = start[g]; k < start[g + 1]; k++) {
            uint32_t i = order[k];
            book = book || tracks_[i].kind;
            if (lead(i) == i)
                (tracks_[i].flags & kAlbumFixed ? fixed : members).push_back(i);
        }
        uint32_t folder = book ? pool_.add("/" + dirs_[dirs_[pend_[order[start[g]]].dir].scope].rel) : 0;
        auto spread = [&] {
            for (uint32_t k = start[g]; k < start[g + 1]; k++) {
                tracks_[order[k]].kind = 1;
                pend_[order[k]].scope = folder;
            }
        };
        if (members.empty()) {
            if (book)
                spread();
            continue;
        }
        nums.clear();
        auto number = [&](uint32_t i, uint32_t j) {
            const LibTrack& t = tracks_[i];
            if (t.track_no)
                nums.push_back((uint64_t)((uint32_t)t.disc_no << 16 | t.track_no) << 32 | j);
        };
        for (uint32_t j = 0; j < members.size(); j++)
            number(members[j], j);
        for (uint32_t f : fixed)
            number(f, kNone);
        std::sort(nums.begin(), nums.end());
        hit.assign(members.size(), 0);
        for (size_t k = 1; k < nums.size(); k++)
            if (nums[k] >> 32 == nums[k - 1] >> 32)
                for (uint64_t v : {nums[k], nums[k - 1]})
                    if ((uint32_t)v != kNone)
                        hit[(uint32_t)v] = 1;
        taken.clear();
        for (uint32_t j = 0; j < members.size(); j++)
            if (hit[j])
                taken.emplace(pend_[members[j]].tag, pend_[members[j]].title);
        rest.clear();
        for (uint32_t j = 0; j < members.size(); j++) {
            if (hit[j])
                continue;
            Pend& p = pend_[members[j]];
            auto it = taken.find(p.tag);
            if (it != taken.end())
                p.title = it->second;
            else
                rest.push_back(members[j]);
        }
        if (rest.empty()) {
            if (book)
                spread();
            continue;
        }
        uint32_t tag = kNone;
        bool one_tag = !fixed.empty();
        for (uint32_t f : fixed) {
            if (tag == kNone)
                tag = fold(pend_[f].tag);
            else if (fold(pend_[f].tag) != tag)
                one_tag = false;
        }
        uint32_t title = pend_[rest[0]].title, artist = kNone, scope = 0;
        if (one_tag) {
            title = pend_[fixed[0]].title;
            artist = pend_[fixed[0]].tag;
        } else {
            bool flagged = false, same = true;
            for (uint32_t r : rest) {
                flagged = flagged || (tracks_[r].flags & kCompilation);
                same = same && pend_[r].tag == pend_[rest[0]].tag;
            }
            if (!flagged && same) {
                artist = pend_[rest[0]].tag;
            } else if (!flagged) {
                votes.clear();
                for (uint32_t r : rest) {
                    uint32_t name = track_link_first_[r] < (r + 1 < nt ? track_link_first_[r + 1] : links_.size())
                                        ? artist_names_[links_[track_link_first_[r]]]
                                        : tracks_[r].artist;
                    auto& v = votes.emplace(fold(name), std::make_pair(0u, name)).first->second;
                    if (++v.first * 2 > rest.size())
                        artist = v.second;
                }
            }
            if (artist == kNone) {
                if (!various)
                    various = pool_.add(kVariousArtists);
                artist = various;
                scope = pool_.add("/" + dirs_[dirs_[pend_[rest[0]].dir].scope].rel);
                va = true;
            }
        }
        for (uint32_t r : rest) {
            if (va && tracks_[r].kind)
                continue;
            pend_[r].title = title;
            pend_[r].tag = artist;
            pend_[r].scope = scope;
        }
        if (book && !va)
            spread();
        for (uint32_t k = start[g]; book && va && k < start[g + 1]; k++)
            if (tracks_[order[k]].kind)
                pend_[order[k]].scope = folder;
    }
    for (uint32_t i = 0; i < nt; i++) {
        uint32_t l = lead(i);
        if (l == i)
            continue;
        pend_[i].title = pend_[l].title;
        pend_[i].tag = pend_[l].tag;
        pend_[i].scope = pend_[l].scope;
        tracks_[i].kind = tracks_[l].kind;
    }
}

void Scan::assign()
{
    for (uint32_t i = 0; i < tracks_.size(); i++) {
        LibTrack& t = tracks_[i];
        const Pend& p = pend_[i];
        t.album = album_of(p.title, p.tag, p.scope);
        AlbumBuild& ab = albums_[t.album];
        if (!ab.year && t.year)
            ab.year = t.year;
        const Dir& d = dirs_[p.dir];
        const DirArt* da = d.art.rank ? &d.art : d.scope != p.dir && dirs_[d.scope].art.rank ? &dirs_[d.scope].art
                                                                                            : nullptr;
        if (t.art_kind && !ab.embedded) {
            ab.embedded = true;
            ab.rec.art_track = i;
            ab.rec.art_name = kNone;
            ab.rec.art_kind = t.art_kind;
            ab.rec.art_off = t.art_off;
            ab.rec.art_len = t.art_len;
            ab.rec.art_mtime = pend_art_[p.art].first;
            ab.rec.art_size = pend_art_[p.art].second;
        } else if (!ab.embedded && ab.rec.art_track == kNone && da) {
            ab.rec.art_track = i;
            ab.rec.art_name = pool_.add(da == &d.art ? da->name : "../" + da->name);
            ab.rec.art_kind = (uint8_t)art_kind_named(da->name);
            ab.rec.art_off = 0;
            ab.rec.art_len = (uint32_t)std::min<int64_t>(da->size, 0xFFFFFFFF);
            ab.rec.art_mtime = da->mtime;
            ab.rec.art_size = da->size;
        }
    }
    std::vector<Pend>().swap(pend_);
    std::vector<std::pair<int64_t, int64_t>>().swap(pend_art_);
    std::vector<Dir>().swap(dirs_);
}

void Scan::set_touched()
{
    touched_ = o_.touched;
    parents_.clear();
    for (const std::string& t : touched_) {
        size_t cut = t.rfind('/');
        parents_.push_back(cut == std::string::npos ? std::string() : t.substr(0, cut));
    }
    std::sort(touched_.begin(), touched_.end());
    std::sort(parents_.begin(), parents_.end());
}

bool Scan::read_sum(const std::string& env, TreeSum& t) const
{
    std::vector<uint8_t> b;
    char rules[17] = {};
    strncpy(rules, scan_rules(), 16);
    return read_file(o_.data_dir + "/" + kTreeFile, b, kTreeCap) && tree_parse(b, t) && t.lib == kLibVersion &&
           t.books == (uint32_t)books_on() && splits_.empty() &&
           (old_->head().version == 9 || old_->head().version == kLibVersion) && t.stamp == old_->head().paths_stamp &&
           t.mask == o_.id_mask && t.rules == rules && t.env == env;
}

int Scan::raw_changed(const TreeSum& t, std::vector<std::string>& touched)
{
    const std::vector<TreeDir>& d = pass_a_.dirs;
    std::vector<std::string> rel(d.size());
    std::vector<bool> made(d.size(), false);
    std::function<const std::string&(uint32_t)> path = [&](uint32_t i) -> const std::string& {
        if (!made[i]) {
            made[i] = true;
            if (d[i].parent != ~0u) {
                const std::string& up = path(d[i].parent);
                rel[i] = up.empty() ? d[i].name : up + "/" + d[i].name;
            }
        }
        return rel[i];
    };
    std::vector<uint32_t> changed;
    for (uint32_t i = 0; i < d.size(); i++) {
        auto it = std::lower_bound(t.keys.begin(), t.keys.end(), std::make_pair(d[i].key, (uint64_t)0));
        if (it == t.keys.end() || it->first != d[i].key || it->second != d[i].digest)
            changed.push_back(i);
    }
    st_.changed_dirs = (uint32_t)changed.size();
    if (changed.empty())
        return d.size() == t.keys.size() ? 0 : 2;
    if (changed.size() > o_.raw_touched_max)
        return 2;
    std::vector<int8_t> checked(d.size(), 0);
    auto names_ok = [&](uint32_t i) {
        if (!checked[i]) {
            bool ok;
            std::vector<std::string> names = dir_names(path(i).empty() ? o_.root : o_.root + "/" + path(i), ok);
            checked[i] = ok && tree_names_hash(std::move(names)) == d[i].names ? 1 : -1;
        }
        return checked[i] > 0;
    };
    for (uint32_t i : changed) {
        for (uint32_t up = d[i].parent; up != ~0u; up = d[up].parent)
            if (!names_ok(up))
                return 2;
        touched.push_back(path(i));
    }
    return 1;
}

bool Scan::cues_equal(const TreeSum& t) const
{
    std::vector<uint8_t> raw;
    for (const auto& c : t.cues)
        if (!read_file(o_.root + "/" + c.first, raw, kCueCap + 3) ||
            hash64(std::string_view((const char*)raw.data(), raw.size())) != c.second)
            return false;
    return true;
}

void Scan::close_window(uint64_t stamp, Persist* persist)
{
    auto no = [this](std::string why) { st_.sum_why = std::move(why); };
    if (!have_a_)
        return;
    if (!st_.not_read.empty())
        return no("not read");
    if (!st_.error.empty())
        return no("error");
    if (pass_a_.faults)
        return no("faults");
    if (busy0_)
        return no("mtp at start");
    TreePass b;
    bool ok = o_.tree_pass(o_.root, o_.cancel, b);
    log_pass('B', b);
    StageTimer timer(stage_log_, stages_.sum);
    st_.raw_ms += b.ms;
    st_.raw_sync_ms += b.sync_ms;
    uint64_t gen = card_gen();
    if (!ok && b.failed) {
        st_.raw_why = b.why;
        st_.raw_failed = true;
        st_.raw_fails++;
        fprintf(stderr, "funeos: scan: raw pass failed: %s\n", b.why.c_str());
    }
    if (!ok)
        return no("pass b: " + b.why);
    if (o_.cancel && o_.cancel->load())
        return no("cancel");
    if (b.env != pass_a_.env)
        return no("env");
    if (gen != gen0_)
        return no("card write +" + std::to_string(gen - gen0_));
    if (card_busy())
        return no("mtp");
    if (b.dirs.size() != pass_a_.dirs.size())
        return no("dirs");
    for (size_t i = 0; i < b.dirs.size(); i++)
        if (b.dirs[i].key != pass_a_.dirs[i].key || b.dirs[i].digest != pass_a_.dirs[i].digest)
            return no("digest");
    TreeSum t;
    char rules[17] = {};
    strncpy(rules, scan_rules(), 16);
    t.stamp = stamp;
    t.mask = o_.id_mask;
    t.lib = kLibVersion;
    t.books = books_on();
    t.rules = rules;
    t.env = pass_a_.env;
    for (const TreeDir& d : pass_a_.dirs)
        t.keys.push_back({d.key, d.digest});
    std::sort(t.keys.begin(), t.keys.end());
    t.dirs = st_.dirs;
    t.playlists = st_.playlists;
    t.cues = cues_;
    t.eq_files = st_.eq_files;
    std::vector<uint8_t> bytes = tree_bytes(t);
    std::string path = o_.data_dir + "/" + kTreeFile;
    if (persist)
        persist->write(path, std::move(bytes), "", board::kDataMode);
    else if (!write_atomic(path, bytes.data(), bytes.size(), "", board::kDataMode))
        return no("write");
    st_.sum_written = true;
}

bool Scan::touched(const std::string& rel) const
{
    if (std::binary_search(parents_.begin(), parents_.end(), rel) ||
        std::binary_search(touched_.begin(), touched_.end(), rel))
        return true;
    for (size_t at = rel.find('/'); at != std::string::npos; at = rel.find('/', at + 1))
        if (std::binary_search(touched_.begin(), touched_.end(), rel.substr(0, at)))
            return true;
    return false;
}

bool Scan::known(const std::string& rel, int64_t& mtime, int64_t& size) const
{
    if (old_stat_.empty())
        return false;
    const OldRec* r = oldt_.find(hash64(rel), (uint32_t)hash64(rel, kKey2Salt) & ~kKey2Sub, -1);
    if (!r || r->track >= old_stat_.size())
        return false;
    mtime = old_stat_[r->track].first;
    size = old_stat_[r->track].second;
    return true;
}

bool Scan::root_answers() const
{
    if (o_.fs)
        return o_.fs->root(o_.root).cls == TreeErr::Ok;
    struct stat rs;
    return stat(o_.root.c_str(), &rs) == 0 && S_ISDIR(rs.st_mode) && rs.st_dev == dev0_ &&
           (!o_.require_mount || is_mount(o_.mount_root.empty() ? o_.root : o_.mount_root));
}

Scan::Act Scan::fault(TreeRes r, const std::string& rel)
{
    if (r.cls == TreeErr::Ok)
        return Act::Go;
    if (cancelled())
        return Act::Stop;
    if (!root_answers()) {
        st_.error = o_.root + " not mounted";
        return Act::Stop;
    }
    if (r.cls == TreeErr::Ours) {
        st_.error = (rel.empty() ? o_.root : rel) + ": " + strerror(r.err);
        ours_ = true;
        return Act::Stop;
    }
    if (o_.fs && r.cls != TreeErr::Keep && o_.fs->root(o_.root + "/" + rel).cls != TreeErr::Ok)
        r.cls = TreeErr::Keep;
    return r.cls == TreeErr::Gone ? Act::Drop : Act::Unread;
}

void Scan::unread(const std::string& rel, const std::string& entry, int err)
{
    fprintf(stderr, "funeos: scan: %s: %s, not read\n", rel.c_str(), strerror(err));
    if (st_.not_read.empty())
        st_.not_read_first = rel + ": " + strerror(err);
    st_.not_read.push_back(entry);
}

bool Scan::old_cued(const std::string& rel)
{
    PathRec r;
    if (!oldt_.slots.empty()) {
        const OldRec* o = oldt_.find(hash64(rel), (uint32_t)hash64(rel, kKey2Salt) & ~kKey2Sub, -1);
        return o && read_path_rec(old_->paths_fd(), old_->track(o->track).path, r) && r.path == rel &&
               (r.cue_mtime != 0 || r.cue_size > 0);
    }
    uint32_t n = old_ ? old_->tracks() : 0;
    for (uint32_t k = 0; k < n; k++) {
        uint32_t i = (old_at_ + k) % n;
        if ((i == 0 || old_->track(i).path != old_->track(i - 1).path) &&
            read_path_rec(old_->paths_fd(), old_->track(i).path, r) && r.path == rel) {
            old_at_ = i + 1;
            return r.cue_mtime != 0 || r.cue_size > 0;
        }
    }
    return false;
}

uint32_t Scan::make_dir(const std::string& rel, uint32_t up)
{
    uint32_t di = (uint32_t)dirs_.size();
    Dir dr;
    dr.rel = rel;
    dr.scope = up != kNone && disc_dir(rel, dr.disc) ? up : di;
    if (books_on()) {
        std::string name = fold_lower(rel.substr(rel.rfind('/') + 1));
        dr.books = (up != kNone && dirs_[up].books) || name == "audiobooks" || name == "audio books";
    }
    dirs_.push_back(std::move(dr));
    return di;
}

bool Scan::book_file(const std::string& rel, uint32_t dir, uint32_t genre, uint8_t flags) const
{
    if (!books_on())
        return false;
    bool m4b = rel.size() > 4 && strcasecmp(rel.c_str() + rel.size() - 4, ".m4b") == 0;
    if (dirs_[dir].books || (flags & kStik2) || m4b)
        return true;
    std::string g = fold_lower(trim(pool_.at(genre)));
    return g == "audiobook" || g == "audiobooks" || g == "audio book" || g == "audio books";
}

void Scan::eq_file(const std::string& rel, const std::string& name, int kind)
{
    size_t cap = kind == 1 ? o_.eq_param_max : o_.eq_graphic_max;
    size_t& seen = eq_seen_[kind - 1];
    if (seen++ < cap)
        st_.eq_files.push_back(rel.empty() ? name : rel + "/" + name);
    else if (seen == cap + 1)
        fprintf(stderr, "funeos: scan: more than %zu %s eq files, the first %zu kept\n", cap,
                kind == 1 ? "parametric" : "graphic", cap);
}

bool Scan::walk()
{
    st_.side_lrc = !use_cap_;
    st_.lrc_all = use_cap_ && !o_.partial;
    st_.lrc_dirs = use_cap_ && o_.partial ? touched_ : std::vector<std::string>();
    std::vector<std::pair<std::string, uint32_t>> stack{{"", kNone}};
    std::vector<TreeEnt> ents;
    std::vector<const TreeEnt*> files, cues;
    std::vector<std::string> subdirs;
    std::vector<Sheet> sheets;
    std::vector<const Sheet*> sheet_of;
    std::vector<uint8_t> raw;
    while (!stack.empty()) {
        if (cancelled())
            return false;
        std::string rel = stack.back().first;
        uint32_t parent = stack.back().second;
        stack.pop_back();
        std::string abs = rel.empty() ? o_.root : o_.root + "/" + rel;
        TreeRes lr{TreeErr::Gone, 0};
        bool stopped = false;
        if (std::count(rel.begin(), rel.end(), '/') >= kTreeDepth)
            fprintf(stderr, "funeos: scan: %s: more than %d dirs deep, not read\n", rel.c_str(), kTreeDepth);
        else if (o_.fs)
            lr = staged(stages_.list, [&] { return fs_list(*o_.fs, abs, ents); });
        else if (use_cap_)
            lr = staged(stages_.list, [&] { return cap_list(rel, ents); });
        else
            lr = staged(stages_.list, [&] {
                return posix_list(
                    abs, o_.partial && !touched(rel), ents,
                    [&](TreeEnt& t) { return known(rel.empty() ? t.name : rel + "/" + t.name, t.mtime, t.size); },
                    [&] { return stopped = cancelled(); });
            });
        if (stopped || cap_miss_)
            return false;
        if (lr.cls != TreeErr::Ok) {
            Act a = fault(lr, rel);
            if (a == Act::Stop)
                return false;
            if (rel.empty() || a == Act::Unread)
                unread(rel.empty() ? o_.root : rel, rel + "/", lr.err);
            continue;
        }
        st_.dirs++;
        st_.walked.push_back(rel);
        for (const TreeEnt& t : ents) {
            if (t.res.cls == TreeErr::Ok)
                continue;
            std::string er = rel.empty() ? t.name : rel + "/" + t.name;
            Act a = fault(t.res, er);
            if (a == Act::Stop)
                return false;
            if (a == Act::Unread && t.kind == kEntDir) {
                unread(er, er + "/", t.res.err);
            } else if (a == Act::Unread) {
                unread(er, er, t.res.err);
                st_.not_read.push_back(er + "/");
            }
        }
        files.clear();
        cues.clear();
        subdirs.clear();
        DirArt art;
        for (const TreeEnt& t : ents) {
            const std::string& n = t.name;
            if (t.res.cls != TreeErr::Ok)
                continue;
            if (t.kind == kEntDir) {
                subdirs.push_back(rel.empty() ? n : rel + "/" + n);
            } else if (t.kind == kEntFile) {
                int r = art_rank(n.c_str());
                if (r > art.rank) {
                    art.rank = r;
                    art.name = n;
                    art.mtime = t.mtime;
                    art.size = t.size;
                }
                bool cue = n.size() > 4 && strcasecmp(n.c_str() + n.size() - 4, ".cue") == 0;
                if (cue || (n.size() > 4 && strcasecmp(n.c_str() + n.size() - 4, ".lrc") == 0))
                    st_.side.push_back({rel.empty() ? n : rel + "/" + n, t.size, t.mtime});
                if (format_of(n.c_str()) != Format::None)
                    files.push_back(&t);
                else if (cue)
                    cues.push_back(&t);
                else if (is_playlist(n.c_str()))
                    st_.playlists.push_back(rel.empty() ? n : rel + "/" + n);
                else if (!lone_tmp(n).empty() && !named(ents, lone_tmp(n)))
                    st_.playlists.push_back((rel.empty() ? "" : rel + "/") + lone_tmp(n));
                else if (int k = eq_file_kind(n.c_str()))
                    if (k == 1 || !named(ents, n.substr(0, n.size() - 14) + " ParametricEQ" + n.substr(n.size() - 4)))
                        eq_file(rel, n, k);
            }
        }
        uint32_t di = make_dir(rel, parent);
        dirs_[di].art = art;
        for (auto it = subdirs.rbegin(); it != subdirs.rend(); ++it)
            stack.push_back({*it, di});
        sheets.clear();
        bool cue_unread = false;
        int cue_err = 0;
        for (const TreeEnt* c : cues) {
            if (cancelled())
                return false;
            Sheet sh;
            sh.name = c->name;
            sh.mtime = c->mtime;
            sh.size = c->size;
            if (files.empty())
                continue;
            std::string cr = rel.empty() ? c->name : rel + "/" + c->name, ca = abs + "/" + c->name;
            TreeRes rr{TreeErr::Ok, 0};
            bool got;
            if (o_.fs) {
                rr = o_.fs->read(ca, raw, kCueCap + 3);
                got = rr.cls == TreeErr::Ok && raw.size() <= kCueCap + 3;
            } else {
                errno = 0;
                got = read_file(ca, raw, kCueCap + 3);
                int err = errno;
                if (!got && err)
                    rr = {tree_class(err), err};
            }
            if (rr.cls != TreeErr::Ok) {
                Act a = fault(rr, cr);
                if (a == Act::Stop)
                    return false;
                if (a == Act::Unread) {
                    unread(cr, cr, rr.err);
                    cue_unread = true;
                    cue_err = rr.err;
                }
                continue;
            }
            if (!got)
                continue;
            cues_.push_back({cr, hash64(std::string_view((const char*)raw.data(), raw.size()))});
            if (!parse_cue(raw.data(), raw.size(), sh.cue))
                continue;
            if (sh.cue.files > 1)
                fprintf(stderr, "funeos: scan: %s/%s names %d files, not used\n", rel.c_str(), c->name.c_str(),
                        sh.cue.files);
            else
                sheets.push_back(std::move(sh));
        }
        sheet_of.assign(files.size(), nullptr);
        for (const Sheet& sh : sheets) {
            int i = sheet_target(files, sh);
            if (i >= 0 && !sheet_of[i])
                sheet_of[i] = &sh;
        }
        for (size_t k = 0; k < files.size(); k++) {
            const TreeEnt& f = *files[k];
            if (o_.on_file && o_.cancel)
                o_.on_file(*o_.cancel);
            if (cancelled())
                return false;
            std::string fr = rel.empty() ? f.name : rel + "/" + f.name;
            if (cue_unread && old_cued(fr)) {
                unread(fr, fr, cue_err);
                continue;
            }
            if (!staged(stages_.file, [&] { return file(fr, f.name.c_str(), f.mtime, f.size, di, sheet_of[k]); })) {
                if (st_.error.empty())
                    st_.error = rel + "/" + f.name + ": read failed";
                return false;
            }
        }
    }
    return true;
}

struct Keys {
    std::vector<char> data;
    std::vector<uint32_t> off;

    uint8_t add(std::string_view s, bool the)
    {
        SectionKey k = section_key(s, the);
        off.push_back((uint32_t)data.size());
        data.insert(data.end(), k.sort.begin(), k.sort.end());
        data.push_back(0);
        return (uint8_t)k.letter;
    }

    std::vector<uint32_t> order() const
    {
        std::vector<uint32_t> o(off.size());
        for (uint32_t i = 0; i < o.size(); i++)
            o[i] = i;
        std::sort(o.begin(), o.end(), [&](uint32_t a, uint32_t b) {
            int c = strcmp(data.data() + off[a], data.data() + off[b]);
            return c != 0 ? c < 0 : a < b;
        });
        return o;
    }
};

LibParts Scan::serialize()
{
    uint32_t nt = (uint32_t)tracks_.size(), na = (uint32_t)albums_.size(), nr = (uint32_t)artist_names_.size();
    track_link_first_.push_back((uint32_t)links_.size());

    std::vector<uint32_t> album_tracks(nt);
    for (uint32_t i = 0; i < nt; i++)
        album_tracks[i] = i;
    std::sort(album_tracks.begin(), album_tracks.end(), [&](uint32_t a, uint32_t b) {
        const LibTrack& x = tracks_[a];
        const LibTrack& y = tracks_[b];
        if (x.album != y.album)
            return x.album < y.album;
        if (x.disc_no != y.disc_no)
            return x.disc_no < y.disc_no;
        if (x.track_no != y.track_no)
            return x.track_no < y.track_no;
        return a < b;
    });
    std::vector<LibAlbum> albums(na);
    for (uint32_t i = 0; i < nt; i++) {
        LibAlbum& a = albums[tracks_[album_tracks[i]].album];
        if (a.count == 0)
            a.first = i;
        a.count++;
    }

    std::vector<std::pair<uint32_t, uint32_t>> pairs;
    pairs.reserve(links_.size());
    for (uint32_t t = 0; t < nt; t++) {
        tracks_[t].artist_first = track_link_first_[t];
        for (uint32_t k = track_link_first_[t]; k < track_link_first_[t + 1]; k++)
            pairs.push_back({links_[k], t});
        if (album_rows_[tracks_[t].album] != kNone)
            pairs.push_back({album_rows_[tracks_[t].album], t});
    }
    std::vector<uint32_t>().swap(album_rows_);
    std::vector<uint32_t> track_artists;
    track_artists.swap(links_);
    std::vector<uint32_t>().swap(track_link_first_);
    std::sort(pairs.begin(), pairs.end(), [&](const auto& p, const auto& q) {
        if (p.first != q.first)
            return p.first < q.first;
        const LibTrack& x = tracks_[p.second];
        const LibTrack& y = tracks_[q.second];
        if (x.kind != y.kind)
            return x.kind < y.kind;
        uint16_t xy = albums_[x.album].year, yy = albums_[y.album].year;
        if (xy != yy)
            return xy < yy;
        if (x.album != y.album)
            return x.album < y.album;
        if (x.disc_no != y.disc_no)
            return x.disc_no < y.disc_no;
        if (x.track_no != y.track_no)
            return x.track_no < y.track_no;
        return p.second < q.second;
    });
    std::vector<LibArtist> artists(nr);
    std::vector<uint32_t> artist_tracks(pairs.size());
    for (uint32_t i = 0; i < pairs.size(); i++) {
        LibArtist& a = artists[pairs[i].first];
        if (a.count == 0)
            a.first = i;
        else if (tracks_[pairs[i].second].album != tracks_[pairs[i - 1].second].album)
            a.albums++;
        if (a.count == 0)
            a.albums = 1;
        a.count++;
        artist_tracks[i] = pairs[i].second;
    }
    std::vector<std::pair<uint32_t, uint32_t>>().swap(pairs);

    std::vector<uint32_t> songs, album_ord, artist_ord;
    bool books = books_on();
    {
        Keys k;
        k.off.reserve(nt);
        for (LibTrack& t : tracks_)
            t.section = k.add(pool_.at(t.title), false);
        songs = k.order();
        if (books)
            std::stable_partition(songs.begin(), songs.end(), [&](uint32_t t) { return !tracks_[t].kind; });
        sample();
    }
    {
        Keys k;
        for (uint32_t i = 0; i < na; i++)
            albums[i].section = k.add(pool_.at(albums_[i].title), false);
        album_ord = k.order();
        if (books)
            std::stable_partition(album_ord.begin(), album_ord.end(), [&](uint32_t a) {
                return !albums[a].count || !tracks_[album_tracks[albums[a].first]].kind;
            });
    }
    {
        Keys k;
        for (uint32_t i = 0; i < nr; i++) {
            artists[i].name = shown_name(i);
            artists[i].section = k.add(pool_.at(artists[i].name), true);
        }
        artist_ord = k.order();
        if (books)
            std::stable_partition(artist_ord.begin(), artist_ord.end(), [&](uint32_t a) {
                return !artists[a].count || !tracks_[artist_tracks[artists[a].first]].kind;
            });
    }
    for (uint32_t i = 0; i < na; i++) {
        LibAlbum& a = albums[i];
        const AlbumBuild& b = albums_[i];
        uint32_t first = a.first, count = a.count;
        uint8_t section = a.section;
        a = b.rec;
        a.title = b.title;
        a.artist = b.artist;
        a.scope = b.scope;
        a.first = first;
        a.count = count;
        a.section = section;
        a.year = b.year;
    }

    sample();
    LibParts q;
    q.pool.swap(pool_.data);
    std::vector<uint64_t>().swap(pool_.slots);
    q.tracks.swap(tracks_);
    q.albums.swap(albums);
    q.artists.swap(artists);
    q.album_tracks.swap(album_tracks);
    q.artist_tracks.swap(artist_tracks);
    q.songs.swap(songs);
    q.album_order.swap(album_ord);
    q.artist_order.swap(artist_ord);
    q.track_artists.swap(track_artists);
    return q;
}

bool Scan::start_paths(uint32_t upto)
{
    writing_ = true;
    if (!paths_.open(paths_path_, stamp_, board::kDataMode)) {
        write_failed_ = true;
        st_.error = paths_path_ + ": cannot write";
        return false;
    }
    PathRec r;
    for (uint32_t i = 0; i < upto; i++) {
        if (i && old_->track(i).path == old_->track(i - 1).path) {
            tracks_[i].path = tracks_[i - 1].path;
            continue;
        }
        if (!read_path_rec(old_->paths_fd(), old_->track(i).path, r) || !paths_.add(r, tracks_[i].path)) {
            write_failed_ = true;
            st_.error = paths_path_ + ": copy failed";
            return false;
        }
    }
    return true;
}

bool Scan::unchanged() const
{
    if (!old_ || rules_moved_ || old_->head().version != kLibVersion || st_.parsed || st_.removed ||
        tracks_.size() != old_->tracks() || albums_.size() != old_->albums() || oldt_.new_of.size() != tracks_.size() ||
        artist_names_.size() != old_->artists())
        return false;
    for (uint32_t i = 0; i < artist_names_.size(); i++)
        if (strcmp(pool_.at(shown_name(i)), old_->str(old_->artist(i).name)) != 0)
            return false;
    for (uint32_t i = 0; i < oldt_.new_of.size(); i++)
        if (oldt_.new_of[i] != i || tracks_[i].kind != old_->track(i).kind)
            return false;
    for (uint32_t i = 0; i < albums_.size(); i++) {
        const LibAlbum& o = old_->album(i);
        const AlbumBuild& n = albums_[i];
        const LibAlbum& r = n.rec;
        bool name = (r.art_name == kNone) == (o.art_name == kNone) &&
                    (r.art_name == kNone || strcmp(pool_.at(r.art_name), old_->str(o.art_name)) == 0);
        if (!name || n.year != o.year || r.art_kind != o.art_kind || r.art_off != o.art_off || r.art_len != o.art_len ||
            r.art_mtime != o.art_mtime || r.art_size != o.art_size || r.art_track != o.art_track ||
            strcmp(pool_.at(n.title), old_->str(o.title)) != 0 ||
            strcmp(pool_.at(n.artist), old_->str(o.artist)) != 0 || strcmp(pool_.at(n.scope), old_->str(o.scope)) != 0)
            return false;
    }
    return true;
}

void Scan::move_rule(const Snapshot& next, std::vector<uint32_t>& new_of)
{
    if (!old_ || new_of.size() != old_->tracks())
        return;
    struct File {
        std::string path;
        int64_t size = 0, mtime = 0;
        std::vector<uint32_t> tracks;
        bool paired = false;
    };
    auto group = [](const Snapshot& s, const std::vector<uint32_t>& tracks) {
        std::vector<File> out;
        std::unordered_map<std::string, size_t> at;
        PathRec pr;
        for (uint32_t t : tracks) {
            if (!s.path(t, pr) || pr.size <= 0)
                continue;
            auto it = at.find(pr.path);
            if (it == at.end()) {
                at.emplace(pr.path, out.size());
                out.push_back({pr.path, pr.size, pr.mtime, {t}});
            } else {
                out[it->second].tracks.push_back(t);
            }
        }
        return out;
    };
    std::vector<uint8_t> taken(next.tracks(), 0);
    std::vector<uint32_t> gone_t, added_t;
    for (uint32_t j = 0; j < new_of.size(); j++)
        if (new_of[j] == kNone)
            gone_t.push_back(j);
        else if ((new_of[j] & ~kReparsed) < taken.size())
            taken[new_of[j] & ~kReparsed] = 1;
    if (gone_t.empty())
        return;
    for (uint32_t i = 0; i < next.tracks(); i++)
        if (!taken[i])
            added_t.push_back(i);
    if (added_t.empty())
        return;
    std::vector<File> gone = group(*old_, gone_t), added = group(next, added_t);
    auto key = [](const File& f, bool base) {
        return std::to_string(f.size) + ":" + std::to_string(f.mtime) + ":" + (base ? base_of(f.path) : dir_of(f.path));
    };
    for (bool base : {true, false}) {
        std::unordered_map<std::string, std::pair<int, size_t>> from, to;
        for (size_t g = 0; g < gone.size(); g++)
            if (!gone[g].paired) {
                auto& c = from[key(gone[g], base)];
                c.first++;
                c.second = g;
            }
        for (size_t a = 0; a < added.size(); a++)
            if (!added[a].paired) {
                auto& c = to[key(added[a], base)];
                c.first++;
                c.second = a;
            }
        for (const auto& f : from) {
            auto t = to.find(f.first);
            if (f.second.first != 1 || t == to.end() || t->second.first != 1)
                continue;
            File& g = gone[f.second.second];
            File& a = added[t->second.second];
            g.paired = a.paired = true;
            for (uint32_t j : g.tracks)
                for (uint32_t i : a.tracks)
                    if (track_sub(old_->track(j)) == track_sub(next.track(i))) {
                        new_of[j] = i | kReparsed;
                        st_.moved.push_back({old_->track(j).id, next.track(i).id});
                        break;
                    }
        }
    }
}

void Scan::album_moves(const Snapshot& next, const std::vector<uint32_t>& new_of)
{
    if (!old_ || new_of.size() != old_->tracks())
        return;
    std::vector<uint64_t> keys(next.albums());
    for (uint32_t a = 0; a < next.albums(); a++)
        keys[a] = album_key(next, a);
    std::sort(keys.begin(), keys.end());
    for (uint32_t a = 0; a < old_->albums(); a++) {
        const LibAlbum& oa = old_->album(a);
        uint64_t k = album_key(*old_, a);
        if (!oa.count || std::binary_search(keys.begin(), keys.end(), k))
            continue;
        for (uint32_t j = 0; j < oa.count; j++) {
            uint32_t v = new_of[old_->album_track(oa.first + j)];
            if (v == kNone)
                continue;
            st_.moves.push_back({k, album_key(next, next.track(v & ~kReparsed).album)});
            break;
        }
    }
}

void Scan::id_moves(const Snapshot& next, const std::vector<uint32_t>& new_of)
{
    if (!old_ || new_of.size() != old_->tracks())
        return;
    for (uint32_t j = 0; j < new_of.size(); j++)
        if (new_of[j] != kNone && old_->track(j).id != next.track(new_of[j] & ~kReparsed).id)
            st_.ids.push_back({old_->track(j).id, next.track(new_of[j] & ~kReparsed).id});
}

void Scan::read_splits()
{
    std::vector<std::string> lines;
    read_lines(o_.data_dir + "/" + kReparseFile, lines);
    for (const std::string& l : lines)
        if (l.size() > 2 && (l[0] == '0' || l[0] == '1') && l[1] == '\t')
            splits_[l.substr(2)] = l[0] == '1';
}

void Scan::list_splits()
{
    for (const auto& c : chaptered_) {
        const LibTrack& t = tracks_[c.first];
        bool chapters = t.flags & kChapterSplit;
        bool want = t.kind && (t.flags & kChaptered) && (chapters || !track_sub(t));
        if (want == chapters || c.second.find('\n') != std::string::npos)
            continue;
        splits_out_ += (want ? "1\t" : "0\t") + c.second + "\n";
        st_.reparse++;
    }
    if (st_.not_read.empty())
        return;
    std::vector<std::string> held;
    for (const auto& s : splits_)
        if (not_read_has(st_.not_read, s.first))
            held.push_back((s.second ? "1\t" : "0\t") + s.first);
    PathRec r;
    for (uint32_t i = 0; old_ && i < old_->tracks(); i++) {
        const LibTrack& t = old_->track(i);
        if (!(t.flags & kChapterSplit) || (i && old_->track(i - 1).path == t.path) ||
            !read_path_rec(old_->paths_fd(), t.path, r))
            continue;
        if (r.path.find('\n') == std::string::npos && !splits_.count(r.path) && not_read_has(st_.not_read, r.path))
            held.push_back("1\t" + r.path);
    }
    std::sort(held.begin(), held.end());
    for (const std::string& l : held) {
        splits_out_ += l + "\n";
        st_.reparse++;
    }
}

void Scan::count_not_read()
{
    st_.not_read_held.assign(st_.not_read.size(), 0);
    if (st_.not_read.empty() || !old_)
        return;
    size_t root = not_read_at(st_.not_read, "/");
    PathRec r;
    uint32_t last = kNone;
    size_t at = SIZE_MAX;
    for (uint32_t j = 0; j < old_->tracks(); j++) {
        if (j < oldt_.new_of.size() && oldt_.new_of[j] != kNone)
            continue;
        if (root == SIZE_MAX && old_->track(j).path != last) {
            last = old_->track(j).path;
            at = read_path_rec(old_->paths_fd(), last, r) ? not_read_at(st_.not_read, r.path) : SIZE_MAX;
        }
        if (root != SIZE_MAX || at != SIZE_MAX)
            st_.not_read_held[root != SIZE_MAX ? root : at]++;
    }
}

void Scan::write_splits(Persist* persist)
{
    std::string path = o_.data_dir + "/" + kReparseFile;
    if (splits_out_.empty() && splits_.empty() && access(path.c_str(), F_OK) != 0)
        return;
    if (splits_out_.empty() && persist)
        persist->remove(path, o_.data_dir);
    else if (splits_out_.empty())
        unlink(path.c_str());
    else if (persist)
        persist->write(path, std::vector<uint8_t>(splits_out_.begin(), splits_out_.end()), "", board::kDataMode);
    else if (!write_atomic(path, splits_out_.data(), splits_out_.size(), "", board::kDataMode))
        fprintf(stderr, "funeos: scan: %s not written\n", path.c_str());
}

void Scan::sample()
{
    long a = anon_kb();
    if (a > st_.peak_anon_kb)
        st_.peak_anon_kb = a;
}

std::shared_ptr<const Snapshot> Scan::run(Persist* persist, std::atomic<int>* found)
{
    found_ = found;
    stage_log_ = log_info_on();
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    auto done = [&](ScanStatus s) {
        struct timespec t1;
        clock_gettime(CLOCK_MONOTONIC, &t1);
        st_.status = s;
        st_.ms = (t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000;
        sample();
        if (stage_log_)
            log_stages(stages_);
    };
    struct stat rs {};
    bool up = o_.fs ? o_.fs->root(o_.root).cls == TreeErr::Ok
                    : stat(o_.root.c_str(), &rs) == 0 && S_ISDIR(rs.st_mode) &&
                          (!o_.require_mount || is_mount(o_.mount_root.empty() ? o_.root : o_.mount_root));
    if (!up) {
        st_.error = o_.root + " not mounted";
        done(ScanStatus::CardOut);
        return nullptr;
    }
    dev0_ = rs.st_dev;
    if (!mkdirs(o_.data_dir, dir_mode(board::kDataMode))) {
        st_.error = o_.data_dir + ": cannot create";
        done(ScanStatus::Failed);
        return nullptr;
    }
    bool unread = false;
    std::string left = finish_pair(o_.data_dir, &unread);
    if (!left.empty() && !unread) {
        st_.error = o_.data_dir + "/" + left + ": not finished";
        done(ScanStatus::Failed);
        return nullptr;
    }
    read_splits();
    int loaded = -1;
    {
        std::vector<uint8_t> sum;
        TreeSum was;
        rules_moved_ = old_ && read_file(o_.data_dir + "/" + kTreeFile, sum, kTreeCap) && tree_parse(sum, was) &&
                       was.rules != std::string(scan_rules()).substr(0, 16);
    }
    st_.raw_fails = o_.raw_fails;
    if (o_.confirm && o_.tree_pass && !o_.fs && !o_.partial) {
        gen0_ = card_gen();
        busy0_ = card_busy();
        uint64_t mtp0 = card_mtp();
        if (found_ && old_)
            found_->store((int)old_->tracks(), std::memory_order_relaxed);
        cap_.keep = [](const std::string& n, uint8_t kind) { return kind == kEntDir || walk_uses(n); };
        pass_a_.capture = &cap_;
        have_a_ = o_.tree_pass(o_.root, o_.cancel, pass_a_);
        pass_a_.capture = nullptr;
        raw_use(mtp0);
        if (!have_a_ && pass_a_.covered && !pass_a_.bound && rest_ && !cancelled() && !raw_logic(pass_a_.why)) {
            struct stat bs;
            if (!root_answers() || (!pass_a_.src.empty() && (stat(pass_a_.src.c_str(), &bs) != 0 ||
                                                             !S_ISBLK(bs.st_mode) || bs.st_rdev != dev0_))) {
                st_.error = o_.root + " not mounted";
                fprintf(stderr, "funeos: scan: raw listing: %s, card gone\n", pass_a_.why.c_str());
                done(ScanStatus::CardOut);
                return nullptr;
            }
            st_.error = "raw listing: " + pass_a_.why;
            st_.raw_defect = true;
            fprintf(stderr, "funeos: scan: %s\n", st_.error.c_str());
            done(ScanStatus::Failed);
            return nullptr;
        }
        st_.raw_ms = pass_a_.ms;
        st_.raw_sync_ms = pass_a_.sync_ms;
        if (cancelled()) {
            done(ScanStatus::CardOut);
            return nullptr;
        }
        if (!have_a_) {
            st_.raw_why = pass_a_.why;
            st_.raw_failed = pass_a_.failed;
            if (pass_a_.failed)
                fprintf(stderr, "funeos: scan: raw pass failed: %s\n", pass_a_.why.c_str());
        }
        st_.raw_fails += pass_a_.failed && !have_a_;
        TreeSum t;
        std::vector<std::string> touched;
        if (have_a_ && old_ && read_sum(pass_a_.env, t)) {
            int r = raw_changed(t, touched);
            if (r == 1 && o_.raw_partial) {
                o_.partial = true;
                o_.touched = std::move(touched);
                set_touched();
            } else if (r == 0 && cues_equal(t)) {
                loaded = staged(stages_.load, [&] { return load_old(); });
                if (loaded) {
                    st_.tracks = old_->tracks();
                    st_.dirs = t.dirs;
                    st_.playlists = t.playlists;
                    st_.eq_files = t.eq_files;
                    st_.unchanged = st_.confirmed = true;
                    done(ScanStatus::Done);
                    return old_;
                }
            }
        }
    }
    st_.partial = o_.partial;
    if (loaded < 0)
        loaded = staged(stages_.load, [&] { return load_old(); });
    if (!loaded)
        fprintf(stderr, "funeos: scan: old paths.bin unusable, parsing every file\n");
    if (!new_stamp(stamp_)) {
        st_.error = std::string("scan stamp: no random bytes: ") + strerror(errno);
        fprintf(stderr, "funeos: scan: %s\n", st_.error.c_str());
        done(ScanStatus::Failed);
        return nullptr;
    }
    paths_path_ = o_.data_dir + "/" + kPathsFile;
    if (old_) {
        tracks_.reserve(old_->tracks() + 256);
        pool_.data.reserve(old_->head().n_pool + 4096);
    }
    bool ok = staged(stages_.walk, [&] { return walk(); });
    cap_.clear();
    use_cap_ = false;
    sample();
    if (!ok) {
        paths_.abort();
        if (!write_failed_ && !cap_miss_ && st_.error != "cancelled")
            fprintf(stderr, "funeos: scan stopped: %s\n", st_.error.c_str());
        done(write_failed_ || ours_ || cap_miss_ ? ScanStatus::Failed : ScanStatus::CardOut);
        return nullptr;
    }
    std::sort(st_.not_read.begin(), st_.not_read.end());
    st_.not_read.erase(std::unique(st_.not_read.begin(), st_.not_read.end()), st_.not_read.end());
    staged(stages_.group, [&] { group(); });
    staged(stages_.assign, [&] { assign(); });
    staged(stages_.splits, [&] { list_splits(); });
    staged(stages_.assign, [&] { artist_rows(); });
    sample();
    st_.tracks = (uint32_t)tracks_.size();
    count_not_read();
    for (uint32_t v : oldt_.new_of)
        if (v == kNone)
            st_.removed++;
    if (old_ && oldt_.recs.empty())
        st_.removed = old_->tracks() > st_.reused ? old_->tracks() - st_.reused : 0;
    if (!writing_ && unchanged()) {
        st_.unchanged = true;
        staged(stages_.splits, [&] { write_splits(persist); });
        close_window(old_->head().paths_stamp, persist);
        done(ScanStatus::Done);
        return old_;
    }
    StageTimer written(stage_log_, stages_.write);
    if (!writing_ && !start_paths((uint32_t)tracks_.size())) {
        paths_.abort();
        written.stop();
        done(ScanStatus::Failed);
        return nullptr;
    }
    std::vector<OldRec>().swap(oldt_.recs);
    std::vector<uint32_t>().swap(oldt_.slots);
    std::vector<uint32_t> new_of;
    new_of.swap(oldt_.new_of);
    oldt_ = OldTable{};
    ids_ = IdSet{};
    LibParts parts = serialize();
    std::vector<AlbumBuild>().swap(albums_);
    sample();
    std::string lib_path = o_.data_dir + "/" + kLibFile, lib_tmp = lib_path + ".tmp";
    bool lib_staged = false;
    auto unsaved = [&](std::string why) -> std::shared_ptr<const Snapshot> {
        st_.error = std::move(why);
        fprintf(stderr, "funeos: scan: %s\n", st_.error.c_str());
        paths_.abort();
        if (lib_staged)
            unlink(lib_tmp.c_str());
        written.stop();
        done(ScanStatus::Failed);
        return nullptr;
    };
    if (!paths_.seal())
        return unsaved(paths_path_ + ": write failed");
    int fd = ::open((paths_path_ + ".tmp").c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return unsaved(paths_path_ + ".tmp: cannot open: " + strerror(errno));
    std::shared_ptr<const Snapshot> snap = Snapshot::build(std::move(parts), stamp_, fd);
    if (!snap)
        return unsaved(lib_path + ": inconsistent artist lists");
    uint64_t need = (uint64_t)snap->head().body_bytes + sizeof(LibHeader);
    if (need > kLibCap)
        return unsaved(lib_path + ": " + std::to_string(need >> 10) + " kB, over the " + std::to_string(kLibCap >> 20) +
                       " MiB cap");
    if (persist && o_.drop_seq)
        persist->wait_done(o_.drop_seq);
    uint64_t free = 0;
    if (!fs_free(o_.data_dir, free))
        return unsaved(o_.data_dir + ": free room not read: " + strerror(errno));
    if (free < need + kCardMargin)
        return unsaved(o_.data_dir + ": " + std::to_string(free >> 10) + " kB free of " +
                       std::to_string((need + kCardMargin) >> 10) + " kB wanted for " + kLibFile);
    written.stop();
    if (!staged(stages_.lib, [&] { return write_staged(lib_tmp, snap->segments(), board::kDataMode); }))
        return unsaved(lib_path + ": write failed: " + strerror(errno));
    lib_staged = true;
    bool synced = true;
    size_t landed = staged(stages_.commit, [&] {
        return rename_in(o_.data_dir,
                         {{std::string(kPathsFile) + ".tmp", kPathsFile}, {std::string(kLibFile) + ".tmp", kLibFile}},
                         synced);
    });
    int e = errno;
    if (!landed)
        return unsaved(paths_path_ + ": rename failed: " + strerror(e));
    paths_.landed();
    if (landed == 1) {
        st_.error = lib_path + ": rename failed: " + strerror(e);
        fprintf(stderr, "funeos: scan: %s\n", st_.error.c_str());
    } else if (!synced) {
        fprintf(stderr, "funeos: scan: %s not synced after the library commit: %s\n", o_.data_dir.c_str(), strerror(e));
    }
    staged(stages_.splits, [&] { write_splits(persist); });
    close_window(snap->head().paths_stamp, persist);
    staged(stages_.remap, [&] {
        move_rule(*snap, new_of);
        album_moves(*snap, new_of);
        id_moves(*snap, new_of);
    });
    done(ScanStatus::Done);
    return snap;
}

}

int art_rank(const char* n)
{
    if (strcasecmp(n, "cover.jpg") == 0)
        return 3;
    if (strcasecmp(n, "folder.jpg") == 0)
        return 2;
    if (strncasecmp(n, "front.", 6) == 0 &&
        (strcasecmp(n + 6, "jpg") == 0 || strcasecmp(n + 6, "jpeg") == 0 || strcasecmp(n + 6, "png") == 0))
        return 1;
    return 0;
}

int eq_file_kind(const char* name)
{
    size_t n = strlen(name);
    if (n < 4 || strcasecmp(name + n - 4, ".txt") != 0)
        return 0;
    n -= 4;
    const char* const tails[] = {" ParametricEQ", " GraphicEQ"};
    for (int k = 0; k < 2; k++) {
        size_t t = strlen(tails[k]);
        if (n > t && memcmp(name + n - t, tails[k], t) == 0)
            return k + 1;
    }
    return 0;
}

bool disc_dir(const std::string& rel, uint16_t& disc)
{
    std::string n = fold_lower(rel.substr(rel.rfind('/') + 1));
    size_t i = n.compare(0, 2, "cd") == 0 ? 2 : n.compare(0, 4, "disc") == 0 || n.compare(0, 4, "disk") == 0 ? 4 : 0;
    if (!i)
        return false;
    if (i < n.size() && (n[i] == ' ' || n[i] == '.' || n[i] == '_' || n[i] == '-'))
        i++;
    if (i == n.size())
        return false;
    uint32_t v = 0;
    for (; i < n.size(); i++) {
        if (n[i] < '0' || n[i] > '9')
            return false;
        v = std::min<uint32_t>(v * 10 + (uint32_t)(n[i] - '0'), 65535);
    }
    disc = (uint16_t)v;
    return true;
}

TreeErr tree_class(int errno_value)
{
    switch (errno_value) {
    case 0:
        return TreeErr::Ok;
    case EIO:
    case ENODEV:
    case ENXIO:
    case ESTALE:
    case EUCLEAN:
    case EBADMSG:
        return TreeErr::Fail;
    case ENOENT:
    case ENOTDIR:
    case ELOOP:
    case ENAMETOOLONG:
        return TreeErr::Gone;
    case EMFILE:
    case ENFILE:
    case ENOMEM:
        return TreeErr::Ours;
    case EACCES:
        return board::kHosted ? TreeErr::Keep : TreeErr::Ours;
    default:
        return TreeErr::Keep;
    }
}

bool not_read_has(const std::vector<std::string>& set, const std::string& rel)
{
    return not_read_at(set, rel) != SIZE_MAX;
}

bool not_read_tracks(const Snapshot& s, const std::vector<uint32_t>& tracks, const std::vector<std::string>& set)
{
    PathRec pr;
    uint32_t last = kNone;
    for (uint32_t t : tracks) {
        if (t >= s.tracks() || s.track(t).path == last)
            continue;
        last = s.track(t).path;
        if (!s.path(t, pr)) {
            fprintf(stderr, "funeos: library: track %u has no path record, its marks are kept\n", t);
            return true;
        }
        if (not_read_has(set, pr.path))
            return true;
    }
    return false;
}

bool not_read_scope(const std::vector<std::string>& set, const std::string& dir)
{
    for (const std::string& e : set) {
        std::string d = !e.empty() && e.back() == '/' ? e.substr(0, e.size() - 1) : dir_part(e);
        uint16_t disc;
        if (!d.empty() && disc_dir(d, disc))
            d = dir_part(d);
        if (d == dir)
            return true;
    }
    return false;
}

uint32_t not_read_count(const std::vector<std::string>& set, const std::vector<uint32_t>& held)
{
    auto of = [&](const std::string& e) -> int64_t {
        auto it = std::lower_bound(set.begin(), set.end(), e);
        if (it == set.end() || *it != e)
            return -1;
        size_t i = (size_t)(it - set.begin());
        return i < held.size() ? held[i] : 0;
    };
    uint32_t n = 0;
    for (size_t i = 0; i < set.size(); i++) {
        const std::string& e = set[i];
        if (e.size() > 1 && e.back() == '/' && of(e.substr(0, e.size() - 1)) >= 0)
            continue;
        int64_t h = (i < held.size() ? held[i] : 0) + std::max<int64_t>(of(e + "/"), 0);
        size_t cut = e.rfind('/');
        bool dir = !e.empty() && e.back() == '/';
        bool track = dir || format_of(e.c_str() + (cut == std::string::npos ? 0 : cut + 1)) != Format::None;
        n += (uint32_t)(h > 0 ? h : track ? 1 : 0);
    }
    return n;
}

bool is_mount(const std::string& root)
{
    struct stat a, b;
    if (stat(root.c_str(), &a) != 0 || stat(dir_of(root).c_str(), &b) != 0)
        return false;
    return a.st_dev != b.st_dev;
}

std::shared_ptr<const Snapshot> scan_library(const ScanOptions& o, const std::shared_ptr<const Snapshot>& old,
                                             Persist* persist, std::atomic<int>* found, ScanStats& st)
{
    st = ScanStats{};
    Scan s(o, old, st);
    return s.run(persist, found);
}

}
