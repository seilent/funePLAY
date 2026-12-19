#include "cards.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../board/board.h"
#include "../core/ifaces.h"
#include "../core/log.h"
#include "index.h"
#include "persist.h"
#include "scan.h"
#include "util.h"

namespace fd {

const char* const kCardFiles[13] = {"library.bin", "playlists.bin", "history.bin", "pins.bin",
                                    "queue.bin",   kSpotFile,       "paths.bin",   kTreeFile,
                                    kArtSumFile,   kEqFilesFile,    kReparseFile,  "seekidx.bin",
                                    kBooksFile};

namespace {

bool exists(const std::string& p) { return access(p.c_str(), F_OK) == 0; }

uint64_t size_of(const std::string& p)
{
    struct stat st;
    return stat(p.c_str(), &st) == 0 ? (uint64_t)st.st_size : 0;
}

std::vector<std::string> names_in(const std::string& dir, bool dirs)
{
    std::vector<std::string> out;
    DIR* d = opendir(dir.c_str());
    if (!d)
        return out;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.')
            continue;
        struct stat st;
        std::string p = dir + "/" + e->d_name;
        if (stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode) == dirs)
            out.push_back(e->d_name);
    }
    closedir(d);
    std::sort(out.begin(), out.end());
    return out;
}

bool ends_with(const std::string& s, const char* tail)
{
    size_t n = strlen(tail);
    return s.size() >= n && s.compare(s.size() - n, n, tail) == 0;
}

uint64_t dev_bytes(const std::string& path, dev_t on)
{
    struct stat st;
    if (lstat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 022) ||
        !(st.st_mode & 0111) || st.st_nlink != 1 || st.st_dev != on)
        return 0;
    return (uint64_t)st.st_size;
}

uint64_t tree_bytes(const std::string& dir)
{
    uint64_t n = 0;
    for (const std::string& f : names_in(dir, false))
        n += size_of(dir + "/" + f);
    return n;
}

void rm_flat(const std::string& dir)
{
    for (const std::string& f : names_in(dir, false))
        ::unlink((dir + "/" + f).c_str());
    if (::rmdir(dir.c_str()) != 0 && errno != ENOENT)
        fprintf(stderr, "funeos: cards: remove %s: %s\n", dir.c_str(), strerror(errno));
    fsync_dir(dir_of(dir));
}

bool line_of(const std::string& text, const char* key, std::string& out)
{
    std::string k = std::string(key) + " ";
    for (size_t a = 0; a < text.size();) {
        size_t b = text.find('\n', a);
        if (b == std::string::npos)
            b = text.size();
        if (text.compare(a, k.size(), k) == 0) {
            out = text.substr(a + k.size(), b - a - k.size());
            return true;
        }
        if (b - a == k.size() - 1 && text.compare(a, k.size() - 1, key) == 0) {
            out.clear();
            return true;
        }
        a = b + 1;
    }
    return false;
}

}

std::string card_key(const CardId& c)
{
    if (c.fs.empty())
        return "noid";
    char b[32];
    uint32_t h = (uint32_t)hash64(c.fs + " " + std::to_string(c.sectors) + " " + c.cid);
    if (c.has_serial)
        snprintf(b, sizeof b, "%08x-%08x", c.serial, h);
    else
        snprintf(b, sizeof b, "none-%08x", h);
    return b;
}

bool card_same(const CardId& a, const CardId& b)
{
    return a.fs == b.fs && a.has_serial == b.has_serial && (!a.has_serial || a.serial == b.serial) &&
           a.sectors == b.sectors && a.cid == b.cid;
}

std::string card_text(const CardId& c)
{
    char serial[16] = "none", card[32] = "";
    if (c.has_serial)
        snprintf(serial, sizeof serial, "%08x", c.serial);
    if (c.card)
        snprintf(card, sizeof card, "cardid %016llx\n", (unsigned long long)c.card);
    return "fs " + c.fs + "\nserial " + serial + "\nsectors " + std::to_string(c.sectors) + "\ncid " + c.cid +
           "\nlabel " + c.label + "\nnames " + c.names + "\nused " + std::to_string(c.used) + "\n" + card;
}

bool card_parse(const std::string& text, CardId& c)
{
    std::string serial, sectors, used, card;
    c = CardId{};
    if (!line_of(text, "fs", c.fs) || !line_of(text, "serial", serial) || !line_of(text, "sectors", sectors))
        return false;
    line_of(text, "cid", c.cid);
    line_of(text, "label", c.label);
    line_of(text, "names", c.names);
    line_of(text, "used", used);
    line_of(text, "cardid", card);
    c.has_serial = serial != "none";
    c.serial = c.has_serial ? (uint32_t)strtoul(serial.c_str(), nullptr, 16) : 0;
    c.sectors = strtoull(sectors.c_str(), nullptr, 10);
    c.used = strtoull(used.c_str(), nullptr, 10);
    c.card = strtoull(card.c_str(), nullptr, 16);
    return true;
}

int card_sample(const std::string& dir, const std::string& card_root)
{
    std::string path = dir + "/" + kPathsFile;
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    uint8_t h[24];
    uint64_t stamp = 0;
    bool head = pread(fd, h, sizeof h, 0) == (ssize_t)sizeof h;
    if (head)
        memcpy(&stamp, h + 16, 8);
    PathsReader r;
    std::vector<uint32_t> offs;
    PathRec rec;
    uint32_t off;
    if (head && r.open(path, stamp))
        while (r.next(rec, off))
            offs.push_back(off);
    size_t n = std::min(kCardSample, offs.size()), hits = 0;
    bool unsure = false;
    for (size_t i = 0; i < n && !unsure; i++) {
        struct stat st;
        if (!read_path_rec(fd, offs[i * offs.size() / n], rec))
            continue;
        if (stat((card_root + "/" + rec.path).c_str(), &st) != 0)
            unsure = errno != ENOENT && errno != ENOTDIR;
        else if ((int64_t)st.st_mtime == rec.mtime && (int64_t)st.st_size == rec.size)
            hits++;
    }
    ::close(fd);
    if (!n)
        return -1;
    if (unsure)
        return -2;
    return hits * kCardSample >= kCardSampleHits * n ? 1 : 0;
}

uint64_t card_need(const std::string& dir, uint64_t floor, uint64_t margin)
{
    uint64_t files = size_of(dir + "/" + kLibFile) + size_of(dir + "/" + kPathsFile) + size_of(dir + "/queue.bin") +
                     size_of(dir + "/seekidx.bin") + size_of(dir + "/" + kBooksFile);
    return std::max(floor, files + margin) + kLauncherMargin;
}

uint64_t cards_need(const std::string& data_dir)
{
    uint64_t need = 0;
    std::string root = data_dir + "/" + kCardsDir;
    for (const std::string& e : names_in(root, true))
        need = std::max(need, card_need(root + "/" + e, kCardFloor, kCardMargin));
    return need;
}

uint64_t slot_reserve(const std::string& data_dir, bool pkg)
{
    return pkg && exists(data_dir + "/player") ? kStageReserve : 0;
}

uint64_t card_floor(const std::string& data_dir, const std::string& dir, uint64_t floor, uint64_t margin, bool pkg)
{
    return card_need(dir, floor, margin) + slot_reserve(data_dir, pkg);
}

namespace {

std::atomic<bool> cardfw_here{false};

}

void cardfw_hold(bool on) { cardfw_here = on; }

std::string cardfw_run_dir() { return "/tmp/funeos"; }

int cardfw_run_open()
{
    std::string run = cardfw_run_dir();
    int fd = ::open(run.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "funeos: card writer lock run dir %s: %s\n", run.c_str(), strerror(errno));
        return -1;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_uid != 0 || st.st_gid != 0 || (st.st_mode & 07777) != 0755) {
        fprintf(stderr, "funeos: card writer lock run dir %s is not a root owned 755 directory\n", run.c_str());
        ::close(fd);
        return -1;
    }
    return fd;
}

std::string cardfw_aside_name(const std::string& lock, const char* kind)
{
    static std::atomic<uint32_t> count{0};
    return base_of(lock) + "." + kind + "." + std::to_string(getpid()) + "." + std::to_string(count.fetch_add(1));
}

int cardfw_lock_gate(int run, const std::string& lock)
{
    std::string name = base_of(lock) + ".gate";
    int fd = ::openat(run, name.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        fprintf(stderr, "funeos: card writer lock gate %s: %s\n", name.c_str(), strerror(errno));
        return -1;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != 0 || (st.st_mode & 077) != 0) {
        fprintf(stderr, "funeos: card writer lock gate %s is not a root owned private file\n", name.c_str());
        ::close(fd);
        return -1;
    }
    for (int i = 0; i < 50; i++) {
        if (flock(fd, LOCK_EX | LOCK_NB) == 0)
            return fd;
        if (errno != EWOULDBLOCK && errno != EINTR)
            break;
        usleep(20000);
    }
    fprintf(stderr, "funeos: card writer lock gate %s busy\n", name.c_str());
    ::close(fd);
    return -1;
}

static bool cardfw_seize(int fd)
{
    struct stat st;
    if (fstat(fd, &st) != 0)
        return false;
    return st.st_uid == 0 || (fchown(fd, 0, 0) == 0 && fchmod(fd, 0700) == 0);
}

static void cardfw_rm_at(int fd, int depth, int& left)
{
    int again = dup(fd);
    DIR* d = again >= 0 ? fdopendir(again) : nullptr;
    if (!d) {
        if (again >= 0)
            ::close(again);
        return;
    }
    while (left > 0) {
        dirent* e = readdir(d);
        if (!e)
            break;
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
            continue;
        left--;
        if (unlinkat(fd, e->d_name, 0) == 0 || depth >= 8)
            continue;
        if (errno != EISDIR && errno != EPERM)
            continue;
        int sub = ::openat(fd, e->d_name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (sub >= 0) {
            cardfw_seize(sub);
            cardfw_rm_at(sub, depth + 1, left);
            ::close(sub);
            unlinkat(fd, e->d_name, AT_REMOVEDIR);
        }
    }
    closedir(d);
}

bool cardfw_lock_rm(int dirfd, const std::string& name, bool own)
{
    int fd = ::openat(dirfd, name.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return false;
    struct stat st;
    if (fstat(fd, &st) != 0 || (own && st.st_uid != 0)) {
        ::close(fd);
        return false;
    }
    int left = 4096;
    cardfw_rm_at(fd, 0, left);
    ::close(fd);
    return unlinkat(dirfd, name.c_str(), AT_REMOVEDIR) == 0;
}

bool cardfw_lock_gone(int dirfd, const std::string& name)
{
    struct stat st;
    if (fstatat(dirfd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0)
        return errno == ENOENT;
    return S_ISDIR(st.st_mode) ? cardfw_lock_rm(dirfd, name, false) : unlinkat(dirfd, name.c_str(), 0) == 0;
}

bool cardfw_lock_root(int dirfd, const std::string& name)
{
    struct stat st;
    return fstatat(dirfd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(st.st_mode) && st.st_uid == 0;
}

bool cardfw_put_back(int run, const std::string& aside, int dirfd, const std::string& name)
{
    return renameat_noreplace(run, aside.c_str(), dirfd, name.c_str()) == 0;
}

static std::string cardfw_lock_path(int dirfd, const std::string& name, int run)
{
    return dirfd == run ? cardfw_run_dir() + "/" + name : name;
}

bool cardfw_lock_clear(int dirfd, const std::string& name, int run)
{
    std::string path = cardfw_lock_path(dirfd, name, run);
    struct stat st;
    if (fstatat(dirfd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0)
        return errno == ENOENT;
    if (S_ISDIR(st.st_mode) && st.st_uid == 0)
        return true;
    if (!S_ISDIR(st.st_mode)) {
        bool gone = unlinkat(dirfd, name.c_str(), 0) == 0 || errno == ENOENT;
        fprintf(stderr, "funeos: card writer lock %s is not a directory, %s\n", path.c_str(),
                gone ? "removed" : "not removed");
        return gone;
    }
    std::string aside = cardfw_aside_name(name, "foreign");
    if (renameat(dirfd, name.c_str(), run, aside.c_str()) != 0) {
        if (errno == ENOENT)
            return true;
        fprintf(stderr, "funeos: card writer lock %s is owned by uid %u, not moved to %s: %s\n", path.c_str(),
                (unsigned)st.st_uid, aside.c_str(), strerror(errno));
        return false;
    }
    struct stat moved;
    if (fstatat(run, aside.c_str(), &moved, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(moved.st_mode) && moved.st_uid == 0) {
        fprintf(stderr, "funeos: card writer lock %s was a real lock, %s\n", path.c_str(),
                cardfw_put_back(run, aside, dirfd, name) ? "put back" : "left aside");
        return false;
    }
    fprintf(stderr, "funeos: card writer lock %s was owned by uid %u, moved to %s\n", path.c_str(), (unsigned)st.st_uid,
            aside.c_str());
    int fd = ::openat(run, aside.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0 || !cardfw_seize(fd))
        fprintf(stderr, "funeos: card writer lock %s moved to %s not made root 0700: %s\n", path.c_str(), aside.c_str(),
                strerror(errno));
    if (fd >= 0)
        ::close(fd);
    if (!cardfw_lock_gone(run, aside))
        fprintf(stderr, "funeos: card writer lock %s not removed, left for the next start\n", aside.c_str());
    return true;
}

void cardfw_lock_sweep(int run)
{
    int fd = dup(run);
    DIR* d = fd >= 0 ? fdopendir(fd) : nullptr;
    if (!d) {
        if (fd >= 0)
            ::close(fd);
        return;
    }
    std::vector<std::string> names;
    while (dirent* e = readdir(d))
        if (strstr(e->d_name, ".lock.foreign.") != nullptr || strstr(e->d_name, ".lock.stale.") != nullptr)
            names.push_back(e->d_name);
    closedir(d);
    for (const std::string& n : names) {
        int fd = ::openat(run, n.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd >= 0) {
            cardfw_seize(fd);
            ::close(fd);
        }
        if (!cardfw_lock_gone(run, n))
            fprintf(stderr, "funeos: lock %s not removed, left for the next start\n", n.c_str());
    }
}

bool cardfw_lock_live(int dirfd, const std::string& name, const std::string& proc)
{
    if (cardfw_here.load())
        return true;
    std::string pid = lock_pid(dirfd, name);
    if (pid.empty() || pid.find_first_not_of("0123456789") != std::string::npos ||
        pid.find_first_not_of('0') == std::string::npos)
        return false;
    std::vector<uint8_t> raw;
    if (!read_file(proc + "/" + pid + "/cmdline", raw, 4096))
        return false;
    std::string text(raw.begin(), raw.end());
    std::replace(text.begin(), text.end(), '\0', ' ');
    std::vector<std::string> words;
    for (size_t at = 0; at < text.size() && words.size() < 2;) {
        size_t a = text.find_first_not_of(" \t\n", at);
        if (a == std::string::npos)
            break;
        size_t b = std::min(text.find_first_of(" \t\n", a), text.size());
        words.push_back(text.substr(a, b - a));
        at = b;
    }
    for (const std::string& w : words)
        if (base_of(w) == "funeos-cardfw" || base_of(w) == "funeos")
            return true;
    return false;
}

bool web_cardfw_held(const std::string& proc)
{
    return cardfw_lock_live(AT_FDCWD, kCardfwLock, proc) || cardfw_lock_live(AT_FDCWD, kCardfwLockOld, proc);
}

bool card_lock_gated(int dirfd, const std::string& name, int run)
{
    std::string me = std::to_string(getpid()), line = me + "\n", tmp = "pid." + me;
    std::string path = cardfw_lock_path(dirfd, name, run);
    bool root = true;
    for (int i = 0; i < 4; i++) {
        if (!cardfw_lock_clear(dirfd, name, run))
            return false;
        if (mkdirat(dirfd, name.c_str(), 0755) == 0) {
            int d = ::openat(dirfd, name.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            int f = d >= 0 ? ::openat(d, tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644) : -1;
            bool ok = f >= 0;
            const char* at = line.data();
            size_t left = line.size();
            while (ok && left > 0) {
                ssize_t w = write(f, at, left);
                if (w < 0 && errno == EINTR)
                    continue;
                if (w <= 0) {
                    ok = false;
                    break;
                }
                at += w;
                left -= (size_t)w;
            }
            if (f >= 0)
                ok = ::close(f) == 0 && ok;
            ok = ok && renameat(d, tmp.c_str(), d, "pid") == 0;
            if (d >= 0)
                ::close(d);
            if (ok)
                return true;
            cardfw_lock_rm(dirfd, name, true);
            fprintf(stderr, "funeos: card writer lock not written\n");
            return false;
        }
        if (errno != EEXIST) {
            fprintf(stderr, "funeos: card writer lock %s not made: %s\n", path.c_str(), strerror(errno));
            return false;
        }
        root = cardfw_lock_root(dirfd, name);
        if (!root)
            continue;
        std::string p = lock_pid(dirfd, name);
        struct stat st;
        if (cardfw_lock_live(dirfd, name) ||
            (p.empty() && (fstatat(dirfd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0 ||
                           (int64_t)st.st_mtime > (int64_t)time(nullptr) - 120)))
            return false;
        std::string s = cardfw_aside_name(name, "stale");
        if (renameat(dirfd, name.c_str(), run, s.c_str()) != 0)
            return false;
        if (lock_pid(run, s) != p) {
            cardfw_put_back(run, s, dirfd, name);
            return false;
        }
        bool gone = cardfw_lock_gone(run, s);
        bool digits = !p.empty() && p.find_first_not_of("0123456789") == std::string::npos;
        fprintf(stderr, "funeos: stale card writer lock %s of %s %s\n", path.c_str(), digits ? p.c_str() : "no pid",
                gone ? "removed" : "moved aside");
    }
    if (!root)
        fprintf(stderr, "funeos: card writer lock %s is not a root owned directory, not taken\n", path.c_str());
    return false;
}

bool card_lock()
{
    std::string name = base_of(kCardfwLock);
    int run = cardfw_run_open();
    if (run < 0)
        return false;
    int gate = cardfw_lock_gate(run, name);
    bool ok = gate >= 0 && card_lock_gated(run, name, run);
    if (ok && !card_lock_gated(AT_FDCWD, kCardfwLockOld, run)) {
        cardfw_lock_rm(run, name, true);
        ok = false;
    }
    if (gate >= 0)
        ::close(gate);
    ::close(run);
    return ok;
}

void card_unlock()
{
    std::string me = std::to_string(getpid());
    for (const char* lk : {kCardfwLockOld, kCardfwLock})
        if (lock_pid(AT_FDCWD, lk) == me)
            cardfw_lock_rm(AT_FDCWD, lk, true);
}

bool cardfw_counts()
{
    static const bool counts = [] {
        std::vector<uint8_t> b;
        bool on = read_file("/usr/libexec/funeos-cardfw", b, 1u << 20, O_NOFOLLOW) &&
                  std::string(b.begin(), b.end()).find("    named \"$1\" funeos-cardfw funeos\n") != std::string::npos;
        if (!on)
            fprintf(stderr, "funeos: cardfw does not count the player, sent images stored with no card writer lock\n");
        return on;
    }();
    return counts;
}

void CardStore::attach(const std::string& data_dir, Persist* p, bool pkg)
{
    data_ = data_dir;
    root_ = data_dir + "/" + kCardsDir;
    persist_ = p;
    pkg_ = pkg;
}

void CardStore::keep_spot()
{
    std::vector<uint8_t> b;
    std::string kept = root_ + "/" + kLegacySpot;
    spot_.clear();
    if (!exists(data_ + "/queue.bin")) {
        ::unlink(kept.c_str());
        return;
    }
    if (read_file(kept, b, 4096) || read_file(data_ + "/state.json", b, 4096))
        spot_.assign(b.begin(), b.end());
    if (!spot_.empty() && !exists(kept) &&
        (!mkdirs(root_, dir_mode(board::kDataMode)) ||
         !write_atomic(kept, spot_.data(), spot_.size(), "", board::kDataMode)))
        fprintf(stderr, "funeos: cards: %s not written\n", kept.c_str());
}

bool CardStore::read(const std::string& dir, CardId& c) const
{
    std::vector<uint8_t> b;
    return read_file(dir + "/" + kCardIdFile, b, 4096) && card_parse(std::string(b.begin(), b.end()), c);
}

std::string CardStore::find(const CardId& c) const
{
    std::string key = card_key(c);
    if (c.fs.empty())
        return root_ + "/" + key;
    for (int n = 1; n < 100; n++) {
        std::string d = root_ + "/" + key + (n > 1 ? "-" + std::to_string(n) : "");
        CardId have;
        if (!exists(d) || !exists(d + "/" + kCardIdFile) || (read(d, have) && card_same(have, c)))
            return d;
    }
    return root_ + "/" + key + "-99";
}

std::vector<std::string> CardStore::entries() const
{
    std::vector<std::string> out;
    for (const std::string& e : names_in(root_, true))
        if (!ends_with(e, ".tmp"))
            out.push_back(e);
    return out;
}

bool CardStore::claim(const std::string& dir, CardId& c)
{
    uint64_t used = 0;
    for (const std::string& e : entries()) {
        CardId o;
        if (read(root_ + "/" + e, o))
            used = std::max(used, o.used);
    }
    c.used = used + 1;
    std::string text = card_text(c);
    if (!mkdirs(dir, dir_mode(board::kDataMode)) ||
        !write_atomic(dir + "/" + kCardIdFile, text.data(), text.size(), "", board::kDataMode)) {
        fprintf(stderr, "funeos: cards: %s/%s not written\n", dir.c_str(), kCardIdFile);
        return false;
    }
    return true;
}

bool CardStore::move_in(const std::string& from, const std::string& to, bool spot)
{
    bool moved = false;
    if (spot && exists(from + "/queue.bin") && !exists(from + "/" + kSpotFile) && !spot_.empty())
        write_atomic(to + "/" + kSpotFile, spot_.data(), spot_.size(), "", board::kDataMode);
    if (spot && exists(from + "/" + kLibFile) && !exists(from + "/queue.bin")) {
        ::unlink((to + "/queue.bin").c_str());
        ::unlink((to + "/" + kSpotFile).c_str());
    }
    for (const char* f : kCardFiles) {
        std::string a = from + "/" + f, b = to + "/" + f;
        if (!exists(a))
            continue;
        if (::rename(a.c_str(), b.c_str()) == 0)
            moved = true;
        else
            fprintf(stderr, "funeos: cards: move %s: %s\n", a.c_str(), strerror(errno));
    }
    if (spot && !exists(from + "/queue.bin"))
        ::unlink((root_ + "/" + kLegacySpot).c_str());
    fsync_dir(to);
    fsync_dir(from);
    return moved;
}

std::string CardStore::orphan_name() const
{
    for (int n = 1;; n++) {
        std::string d = root_ + "/orphan-" + std::to_string(n);
        if (!exists(d) && !exists(d + ".tmp"))
            return d;
    }
}

void CardStore::finish_tmp()
{
    for (const std::string& e : names_in(root_, true)) {
        if (!ends_with(e, ".tmp"))
            continue;
        std::string t = root_ + "/" + e, to = t.substr(0, t.size() - 4);
        CardId id;
        if (read(t, id) && !exists(to) && ::rename(t.c_str(), to.c_str()) == 0) {
            fsync_dir(root_);
            log_info("funeos: cards: %s finished\n", to.c_str());
            continue;
        }
        if (read(t, id) && exists(to)) {
            move_in(t, to, false);
        } else {
            for (const char* f : kCardFiles) {
                std::string a = t + "/" + f, b = data_ + "/" + f;
                if (exists(a) && (exists(b) || ::rename(a.c_str(), b.c_str()) != 0))
                    ::unlink(a.c_str());
            }
            fsync_dir(data_);
            fprintf(stderr, "funeos: cards: %s had no %s, files back in %s\n", t.c_str(), kCardIdFile, data_.c_str());
        }
        ::unlink((t + "/" + kCardIdFile).c_str());
        rm_flat(t);
    }
}

bool CardStore::adopt(const std::string& dir, const CardId& c, const std::string& card_root)
{
    auto into = [&](const std::string& from, bool spot) {
        if (exists(dir))
            return move_in(from, dir, spot);
        std::string t = dir + ".tmp", text = card_text(c);
        if (!mkdirs(t, dir_mode(board::kDataMode)) ||
            !write_atomic(t + "/" + kCardIdFile, text.data(), text.size(), "", board::kDataMode))
            return false;
        bool moved = move_in(from, t, spot);
        if (::rename(t.c_str(), dir.c_str()) != 0) {
            move_in(t, dir, false);
            ::unlink((t + "/" + kCardIdFile).c_str());
            rm_flat(t);
        }
        fsync_dir(root_);
        return moved;
    };
    bool got = false, any = false;
    for (const char* f : kCardFiles)
        any = any || exists(data_ + "/" + f);
    if (any) {
        int m = card_sample(data_, card_root);
        if (m == -2) {
            fprintf(stderr, "funeos: cards: the card did not answer the sample, library files in %s left\n",
                    data_.c_str());
        } else if (m == 1) {
            got = into(data_, true);
            log_info("funeos: cards: library files in %s adopted by %s\n", data_.c_str(), dir.c_str());
        } else {
            std::string o = orphan_name(), t = o + ".tmp";
            if (mkdirs(t, dir_mode(board::kDataMode))) {
                move_in(data_, t, true);
                if (::rename(t.c_str(), o.c_str()) != 0)
                    fprintf(stderr, "funeos: cards: rename %s: %s\n", t.c_str(), strerror(errno));
                fsync_dir(root_);
            }
            fprintf(stderr, "funeos: cards: library files in %s do not match the card, kept in %s\n", data_.c_str(),
                    o.c_str());
        }
    }
    for (const std::string& e : entries()) {
        std::string o = root_ + "/" + e;
        if (e.compare(0, 7, "orphan-") != 0 || o == dir || card_sample(o, card_root) != 1)
            continue;
        got = into(o, false) || got;
        rm_flat(o);
        log_info("funeos: cards: %s adopted by %s\n", o.c_str(), dir.c_str());
    }
    return got;
}

void CardStore::remove(const std::string& dir)
{
    if (persist_)
        drop_seq_ = persist_->call([dir] { rm_flat(dir); });
    else
        rm_flat(dir);
}

void CardStore::prune(const std::string& keep)
{
    auto stale = [this](const std::string& g) { return !exists(root_ + "/" + g); };
    gone_.erase(std::remove_if(gone_.begin(), gone_.end(), stale), gone_.end());
    uint64_t free = 0;
    if (!fs_free(data_, free)) {
        fprintf(stderr, "funeos: cards: free room of %s not read: %s, no card dir dropped\n", data_.c_str(),
                strerror(errno));
        return;
    }
    bool slot = pkg_ && exists(data_ + "/player");
    uint64_t need = floor_for(keep);
    if (free >= need) {
        low_ = false;
        return;
    }
    if (slot) {
        if (drop_cache)
            free += drop_cache();
        low_ = free < need;
        if (low_)
            fprintf(stderr, "funeos: cards: %llu kB short with a player package, no card dir dropped\n",
                    (unsigned long long)((need - free) >> 10));
        return;
    }
    uint64_t dev = 0;
    struct stat ds;
    if (!dev_bin.empty() && stat(data_.c_str(), &ds) == 0)
        dev = dev_bytes(dev_bin, ds.st_dev) + dev_bytes(dev_bin + ".tmp", ds.st_dev);
    free += dev;
    if (drop_cache && free < need)
        free += drop_cache();
    struct Entry {
        uint64_t used;
        std::string name;
    };
    std::vector<Entry> all;
    for (const std::string& e : entries()) {
        std::string d = root_ + "/" + e;
        if (d == keep || std::find(gone_.begin(), gone_.end(), e) != gone_.end())
            continue;
        CardId id;
        all.push_back({read(d, id) ? id.used : 0, e});
    }
    std::stable_sort(all.begin(), all.end(), [](const Entry& a, const Entry& b) { return a.used < b.used; });
    for (const Entry& e : all) {
        if (free >= need)
            break;
        std::string d = root_ + "/" + e.name;
        uint64_t n = tree_bytes(d);
        remove(d);
        gone_.push_back(e.name);
        free += n;
        std::string counted = dev ? ", " + std::to_string(dev >> 10) + " kB dev binary counted" : "";
        fprintf(stderr, "funeos: cards: %s dropped, %llu kB, %llu kB free of %llu kB wanted%s\n", d.c_str(),
                (unsigned long long)(n >> 10), (unsigned long long)((free - dev) >> 10),
                (unsigned long long)(need >> 10), counted.c_str());
    }
    if (dev && free - dev < need)
        log_info("funeos: cards: %s %llu kB counted as free, %llu kB short of %llu kB wanted\n", dev_bin.c_str(),
                 (unsigned long long)(dev >> 10), (unsigned long long)((need - (free - dev)) >> 10),
                 (unsigned long long)(need >> 10));
}

void CardStore::drop(const CardId& c)
{
    std::string d = find(c);
    CardId have;
    if (!exists(d) || (!c.fs.empty() && !(read(d, have) && card_same(have, c))))
        return;
    remove(d);
    log_info("funeos: cards: %s dropped, the card was formatted\n", d.c_str());
}

void CardStore::tidy()
{
    for (const std::string& e : entries()) {
        std::string d = root_ + "/" + e;
        remove_tmp(d, finish_pair(d));
    }
}

void CardStore::wipe(const std::string& dir)
{
    for (const std::string& f : names_in(dir, false))
        if (f != kCardIdFile)
            ::unlink((dir + "/" + f).c_str());
    fsync_dir(dir);
}

}
