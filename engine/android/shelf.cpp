#include "shelf.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <tuple>
#include <unistd.h>
#include <unordered_set>

#include "../funeos/player/audio/src/stretch.h"
#include "../funeos/player/board/board.h"
#include "../funeos/player/core/log.h"
#include "../funeos/player/lib/index.h"
#include "../funeos/player/lib/lrc.h"
#include "../funeos/player/lib/lrcstore.h"
#include "../funeos/player/lib/section.h"
#include "../funeos/player/lib/tags.h"
#include "../funeos/player/lib/util.h"
#include "crashrec.h"

namespace fp {

namespace {

constexpr char kPinsFile[] = "pins.bin";
constexpr char kArtistsFile[] = "artists.bin";
constexpr char kHistoryFile[] = "history.bin";
constexpr char kBooksFile[] = "books.bin";
constexpr int32_t kBooksVersion = 1;
constexpr size_t kBooksHead = 24, kBookRec = 76, kBooksMax = kBooksHead + kBooksCap * kBookRec + 4;
constexpr uint32_t kSaveMax = 0x7fffffff;
constexpr int kAsideTries = 100;
constexpr char kFavoritesFile[] = "favorites.bin";
constexpr char kListsFile[] = "lists.bin";
constexpr char kNamesFile[] = "list-names.bin";
constexpr char kAliasFile[] = "list-alias.bin";
constexpr char kFavCardFile[] = "favorites-card.bin";
constexpr size_t kAliasCap = 4096;
constexpr char kOffsetsFile[] = "lyroff.bin";
constexpr char kCuesFile[] = "cues.bin";
constexpr char kSameFile[] = "art-same.bin";
constexpr size_t kSameMax = 16384;
constexpr size_t kSameWindow = 64;
constexpr char kLibDir[] = "lib";
constexpr char kHandDir[] = "hand";
constexpr char kListName[] = "playlist ";
constexpr char kListStem[] = "playlist";
constexpr char kNoWrite[] = "no write access";
constexpr char kNoWriteHint[] = "settings > library > library folders";
constexpr char kFavUnread[] = "favorites not readable";
constexpr char kFavStem[] = "favorites";
constexpr uint64_t kFavTag = ~uint64_t(0);
constexpr int64_t kNsPerMs = 1000000;
constexpr size_t kStoreCap = 64u << 20;
constexpr size_t kPictureCap = 16u << 20;
constexpr size_t kArtCap = 32u << 20;
constexpr char kArtDir[] = "art";
constexpr char kPhotoDir[] = "photo";
constexpr char kFetchId[] = "fetch ";
constexpr size_t kArtKeyCap = 4096;
constexpr size_t kArtNameLen = 16;
constexpr size_t kArtWindow = 64u << 10;
constexpr size_t kPlainKeep = 256;
constexpr char kOldOggDir[] = "ogg";
constexpr char kTreesDir[] = "trees";
constexpr char kRulesFile[] = "scan-rules";
constexpr size_t kListCap = 1u << 20;
constexpr char kListUnread[] = "playlist not readable";

std::string over_cap()
{
    return "over the " + std::to_string(kPictureCap >> 20) + " MiB picture cap";
}

fd::TreeRes res_of(int err)
{
    return fd::TreeRes{fd::tree_class(err), err};
}

#ifdef SF_DATALESS
bool dataless(const struct stat& sb)
{
    return (sb.st_flags & SF_DATALESS) != 0;
}

bool dataless_at(const std::string& path)
{
    struct stat sb;
    return stat(path.c_str(), &sb) == 0 && dataless(sb);
}
#endif

fd::TreeRes posix_root(const std::string& path)
{
    struct stat sb;
    if (stat(path.c_str(), &sb) != 0)
        return res_of(errno);
    return S_ISDIR(sb.st_mode) ? fd::TreeRes{fd::TreeErr::Ok, 0} : res_of(ENOTDIR);
}

fd::TreeRes posix_list(const std::string& dir, std::vector<fd::TreeEnt>& out)
{
    out.clear();
    DIR* d = opendir(dir.c_str());
    if (!d)
        return res_of(errno);
    int dfd = dirfd(d);
    for (;;) {
        errno = 0;
        dirent* e = readdir(d);
        if (!e)
            break;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        fd::TreeEnt t;
        t.name = e->d_name;
        struct stat sb;
        if (fstatat(dfd, e->d_name, &sb, AT_SYMLINK_NOFOLLOW) != 0) {
            t.res = res_of(errno);
        } else {
            t.kind = S_ISDIR(sb.st_mode) ? fd::kEntDir : S_ISREG(sb.st_mode) ? fd::kEntFile : fd::kEntOther;
            t.mtime = int64_t(sb.st_mtime);
            t.size = int64_t(sb.st_size);
#ifdef SF_DATALESS
            if (t.kind == fd::kEntDir && dataless(sb))
                t.res = res_of(kDataless);
#endif
        }
        out.push_back(std::move(t));
    }
    int err = errno;
    closedir(d);
    if (err) {
        out.clear();
        return res_of(err);
    }
    return fd::TreeRes{fd::TreeErr::Ok, 0};
}

fd::TreeRes posix_open(const std::string& path, int& fd)
{
#ifdef SF_DATALESS
    if (dataless_at(path)) {
        fd = -1;
        return res_of(kDataless);
    }
#endif
    fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    return fd >= 0 ? fd::TreeRes{fd::TreeErr::Ok, 0} : res_of(errno);
}

fd::TreeRes posix_read(const std::string& path, std::vector<uint8_t>& out, size_t cap)
{
    out.clear();
#ifdef SF_DATALESS
    if (dataless_at(path))
        return res_of(kDataless);
#endif
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return res_of(errno);
    uint8_t buf[16384];
    while (out.size() <= cap) {
        ssize_t n = ::read(fd, buf, sizeof buf);
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0) {
            int err = errno;
            ::close(fd);
            out.clear();
            return res_of(err);
        }
        if (n == 0)
            break;
        out.insert(out.end(), buf, buf + n);
    }
    ::close(fd);
    return fd::TreeRes{fd::TreeErr::Ok, 0};
}

int open_under(const std::string& root, const std::string& dir)
{
    if (dir.compare(0, root.size(), root) != 0 || (dir.size() > root.size() && dir[root.size()] != '/')) {
        errno = EINVAL;
        return -1;
    }
    int fd = ::open(root.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    for (size_t at = root.size() + 1; fd >= 0 && at <= dir.size();) {
        size_t end = std::min(dir.find('/', at), dir.size());
        std::string part = dir.substr(at, end - at);
        int next = -1;
        if (part.empty())
            errno = EINVAL;
        else
            next = ::openat(fd, part.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        int e = errno;
        ::close(fd);
        errno = e;
        fd = next;
        at = end + 1;
    }
    return fd;
}

bool one_folder(const std::vector<std::string>& rel, const std::vector<uint8_t>& ok)
{
    if (rel.empty() || std::find(ok.begin(), ok.end(), 0) != ok.end())
        return false;
    std::string top;
    for (size_t i = 0; i < rel.size(); i++) {
        size_t k = rel[i].rfind('/');
        std::string dir = k == std::string::npos ? "" : rel[i].substr(0, k);
        uint16_t disc = 0;
        if (!dir.empty() && fd::disc_dir(dir, disc)) {
            size_t up = dir.rfind('/');
            dir = up == std::string::npos ? "" : dir.substr(0, up);
        }
        if (i > 0 && dir != top)
            return false;
        top = dir;
    }
    return true;
}

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
    return s;
}

bool list_name_ok(const std::string& n)
{
    if (n.empty() || n.size() > 64 || !fd::utf8_valid(n.data(), n.size()) || n.front() == ' ' || n.front() == '.' ||
        n.back() == ' ' || n.back() == '.')
        return false;
    const char* p = n.data();
    const char* end = p + n.size();
    while (p < end) {
        uint32_t c = fd::utf8_next(p, end);
        if (fd::text_hidden(c) || (c < 0x80 && strchr("/\\:*?\"<>|", int(c))))
            return false;
    }
    std::string stem = lower(n.substr(0, n.find('.')));
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul")
        return false;
    return !(stem.size() == 4 && (stem.compare(0, 3, "com") == 0 || stem.compare(0, 3, "lpt") == 0) && stem[3] >= '1' &&
             stem[3] <= '9');
}

int hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

std::string unescape(const std::string& s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        int hi = s[i] == '%' && i + 2 < s.size() ? hex_digit(s[i + 1]) : -1;
        int lo = hi >= 0 ? hex_digit(s[i + 2]) : -1;
        if (lo >= 0) {
            out.push_back(char(hi * 16 + lo));
            i += 2;
        } else {
            out.push_back(s[i] == '+' ? ' ' : s[i]);
        }
    }
    return out;
}

uint8_t letter_of(const std::string& title, bool the)
{
    return uint8_t(fd::section_key(title, the).letter);
}

uint32_t root_number(const std::string& rel)
{
    if (rel.size() < 2 || rel[0] != 'r')
        return UINT32_MAX;
    uint32_t n = 0;
    size_t i = 1;
    for (; i < rel.size() && rel[i] != '/'; i++) {
        if (rel[i] < '0' || rel[i] > '9')
            return UINT32_MAX;
        n = n * 10 + uint32_t(rel[i] - '0');
    }
    return i > 1 ? n : UINT32_MAX;
}

bool cover_name(const std::string& name)
{
    std::string base = name.compare(0, 3, "../") == 0 ? name.substr(3) : name;
    return !base.empty() && base != "." && base != ".." && base.find('/') == std::string::npos;
}

std::string art_key(const std::string& path, int64_t offset, int64_t length, const struct stat& sb)
{
    return path + "\n" + std::to_string(offset) + ":" + std::to_string(length) + ":" + std::to_string(int64_t(sb.st_size)) +
           ":" + std::to_string(int64_t(sb.st_mtim.tv_sec)) + "." + std::to_string(int64_t(sb.st_mtim.tv_nsec));
}

std::string box_key(const std::string& key, int side)
{
    return key + "\n" + std::to_string(side) + "\nbox";
}

std::vector<std::string> mbids_of(const std::string& joined, size_t artists)
{
    std::vector<std::string> ids;
    size_t a = 0;
    for (size_t b = 0; b <= joined.size(); b++)
        if (b == joined.size() || joined[b] == ';') {
            if (b > a)
                ids.push_back(joined.substr(a, b - a));
            a = b + 1;
        }
    if (ids.size() != artists || !std::all_of(ids.begin(), ids.end(), fd::uuid_ok))
        ids.clear();
    return ids;
}

std::string photo_key(const std::string& id, uint32_t crc, int w, int h)
{
    return id + "\n" + std::to_string(crc) + "\n" + std::to_string(w) + "x" + std::to_string(h);
}

std::string cover_path(const std::string& dir, const std::string& name)
{
    if (name.compare(0, 3, "../") == 0)
        return fd::dir_of(dir) + "/" + name.substr(3);
    return dir + "/" + name;
}

bool read_at(int f, int64_t at, uint8_t* p, size_t n)
{
    size_t got = 0;
    while (got < n) {
        ssize_t r = pread(f, p + got, n - got, off_t(at + int64_t(got)));
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return false;
        got += size_t(r);
    }
    return true;
}

bool same_picture(int a, int64_t a_off, int b, int64_t b_off, int64_t len)
{
    if (len <= 0)
        return false;
    size_t n = size_t(std::min<int64_t>(int64_t(kSameWindow), len));
    uint8_t x[kSameWindow], y[kSameWindow];
    for (int64_t k = 1; k <= 3; k++) {
        int64_t at = (len - int64_t(n)) * k / 4;
        if (!read_at(a, a_off + at, x, n) || !read_at(b, b_off + at, y, n) || memcmp(x, y, n) != 0)
            return false;
    }
    return true;
}

SamePair same_pair(const fd::Snapshot& s, uint32_t t, const SameSide& track)
{
    const fd::LibAlbum& al = s.album(s.track(t).album);
    return SamePair{track, {s.track(al.art_track).id, al.art_mtime, al.art_size}};
}

bool write_all(int f, const std::vector<uint8_t>& b)
{
    size_t done = 0;
    while (done < b.size()) {
        ssize_t r = ::write(f, b.data() + done, b.size() - done);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return false;
        done += size_t(r);
    }
    return true;
}

class Window {
public:
    Window(int f, int64_t off, int64_t len) : f_(f), off_(off), len_(len) {}
    const uint8_t* at(int64_t i, size_t n)
    {
        if (i < 0 || n > kArtWindow || i + int64_t(n) > len_)
            return nullptr;
        if (i < base_ || i + int64_t(n) > base_ + int64_t(b_.size())) {
            b_.resize(size_t(std::min<int64_t>(int64_t(kArtWindow), len_ - i)));
            base_ = i;
            if (!read_at(f_, off_ + i, b_.data(), b_.size())) {
                b_.clear();
                return nullptr;
            }
        }
        return b_.data() + (i - base_);
    }

private:
    int f_;
    int64_t off_, len_, base_ = 0;
    std::vector<uint8_t> b_;
};

}

bool picture_size(int f, int64_t off, int64_t len, int& w, int& h)
{
    static const uint8_t kPng[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    Window win(f, off, len);
    const uint8_t* b = win.at(0, 24);
    if (b && !memcmp(b, kPng, 8) && !memcmp(b + 12, "IHDR", 4)) {
        w = int(uint32_t(b[16]) << 24 | uint32_t(b[17]) << 16 | uint32_t(b[18]) << 8 | b[19]);
        h = int(uint32_t(b[20]) << 24 | uint32_t(b[21]) << 16 | uint32_t(b[22]) << 8 | b[23]);
        return w > 0 && h > 0;
    }
    b = win.at(0, 2);
    if (!b || b[0] != 0xFF || b[1] != 0xD8)
        return false;
    int64_t i = 2;
    while ((b = win.at(i, 4)) != nullptr) {
        if (b[0] != 0xFF)
            return false;
        int m = b[1];
        if (m == 0xFF) {
            i++;
            continue;
        }
        if (m == 0x01 || (m >= 0xD0 && m <= 0xD7)) {
            i += 2;
            continue;
        }
        if (m == 0xD9 || m == 0xDA)
            return false;
        int64_t n = int64_t(b[2]) << 8 | b[3];
        if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) {
            const uint8_t* sof = win.at(i + 5, 4);
            if (!sof)
                return false;
            h = int(sof[0]) << 8 | sof[1];
            w = int(sof[2]) << 8 | sof[3];
            return w > 0 && h > 0;
        }
        if (n < 2)
            return false;
        i += 2 + n;
    }
    return false;
}

bool read_store(const std::string& path, std::vector<uint8_t>& body)
{
    std::vector<uint8_t> b;
    if (!fd::read_file(path, b, kStoreCap) || b.size() < 4)
        return false;
    uint32_t crc = 0;
    for (int i = 0; i < 4; i++)
        crc |= uint32_t(b[b.size() - 4 + size_t(i)]) << (8 * i);
    if (crc != fd::crc32(b.data(), b.size() - 4))
        return false;
    b.resize(b.size() - 4);
    body = std::move(b);
    return true;
}

std::vector<uint8_t> seal_store(w::Writer& o)
{
    std::vector<uint8_t> b = std::move(o.bytes());
    uint32_t crc = fd::crc32(b.data(), b.size());
    for (int i = 0; i < 4; i++)
        b.push_back(uint8_t(crc >> (8 * i)));
    return b;
}

namespace {

enum class BooksAt { Ok, Bad, Newer, Absent, Unread };

void settle_books(std::vector<BookSpot>& books)
{
    std::sort(books.begin(), books.end(), [](const BookSpot& a, const BookSpot& b) {
        return a.key != b.key ? a.key < b.key : a.seq > b.seq;
    });
    books.erase(std::unique(books.begin(), books.end(),
                            [](const BookSpot& a, const BookSpot& b) { return a.key == b.key; }),
                books.end());
}

BooksAt read_books(const std::string& path, std::vector<BookSpot>& out, uint32_t& save, uint8_t& repeat,
                   uint64_t& queue, int& err)
{
    out.clear();
    err = 0;
    uint8_t head[4];
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        err = errno;
        return err == ENOENT ? BooksAt::Absent : BooksAt::Unread;
    }
    struct stat st;
    ssize_t got = ::fstat(fd, &st) == 0 ? ::read(fd, head, sizeof head) : -1;
    err = got < 0 ? errno : 0;
    ::close(fd);
    if (got < 0)
        return BooksAt::Unread;
    if (size_t(got) != sizeof head)
        return BooksAt::Bad;
    int32_t version = w::Reader(head, sizeof head).i32();
    if (version > kBooksVersion && version <= 0xff)
        return BooksAt::Newer;
    if (st.st_size > off_t(kBooksMax))
        return BooksAt::Bad;
    std::vector<uint8_t> b;
    errno = 0;
    if (!fd::read_file(path, b, kBooksMax)) {
        err = errno ? errno : EIO;
        return BooksAt::Unread;
    }
    if (b.size() < 4)
        return BooksAt::Bad;
    uint32_t crc = 0;
    for (int i = 0; i < 4; i++)
        crc |= uint32_t(b[b.size() - 4 + size_t(i)]) << (8 * i);
    if (crc != fd::crc32(b.data(), b.size() - 4))
        return BooksAt::Bad;
    w::Reader in(b.data(), b.size() - 4);
    bool current = in.i32() == kBooksVersion;
    int32_t n = in.i32();
    uint32_t saved = std::min(uint32_t(in.i32()), kSaveMax);
    uint8_t rep = uint8_t(in.i32());
    uint64_t qkey = uint64_t(in.i64());
    if (!current || !in.ok() || n < 0 || size_t(n) > kBooksCap)
        return BooksAt::Bad;
    out.resize(size_t(n));
    for (BookSpot& s : out) {
        s.key = uint64_t(in.i64());
        s.name = uint64_t(in.i64());
        s.path = uint64_t(in.i64());
        s.size = uint64_t(in.i64());
        s.mtime = in.i64();
        s.base = uint64_t(in.i64());
        s.file_ms = uint32_t(in.i32());
        s.book_ms = uint32_t(in.i32());
        uint32_t speed = uint32_t(in.i32());
        s.speed = uint16_t(speed >= fa::kStretchMin && speed <= fa::kStretchMax ? speed : fa::kStretchUnity);
        s.flags = uint8_t(in.i32());
        s.paused = in.i64();
        s.seq = std::min(uint32_t(in.i32()), kSaveMax);
    }
    if (!in.done()) {
        out.clear();
        return BooksAt::Bad;
    }
    save = saved;
    repeat = rep;
    queue = qkey;
    settle_books(out);
    return BooksAt::Ok;
}

enum class ArtistsAt { Ok, Bad, Absent, Unread };

ArtistsAt read_artists(const std::string& path, bool& by_album, int& err)
{
    err = 0;
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        err = errno;
        return err == ENOENT ? ArtistsAt::Absent : ArtistsAt::Unread;
    }
    uint8_t b[16];
    ssize_t got = ::read(fd, b, sizeof b);
    err = got < 0 ? errno : 0;
    ::close(fd);
    if (got < 0)
        return ArtistsAt::Unread;
    if (got < 4)
        return ArtistsAt::Bad;
    size_t n = size_t(got) - 4;
    uint32_t crc = 0;
    for (int i = 0; i < 4; i++)
        crc |= uint32_t(b[n + size_t(i)]) << (8 * i);
    if (crc != fd::crc32(b, n))
        return ArtistsAt::Bad;
    w::Reader in(b, n);
    bool on = in.flag();
    if (!in.done())
        return ArtistsAt::Bad;
    by_album = on;
    return ArtistsAt::Ok;
}

bool keep_aside(fd::Persist& p, const std::string& dir, std::string& name, int& err)
{
    std::string from = dir + "/" + kBooksFile;
    std::string stamp = std::string(kBooksFile) + "." + std::to_string(int64_t(::time(nullptr)));
    for (int n = 1; n < kAsideTries; n++) {
        name = stamp + (n > 1 ? "-" + std::to_string(n) : "");
        if (p.rename_at(AT_FDCWD, from.c_str(), (dir + "/" + name).c_str(), true) == 0) {
            fd::fsync_dir(dir);
            return true;
        }
        err = errno;
        if (err != EEXIST)
            return false;
    }
    return false;
}

}

uint64_t book_name(const fd::Snapshot& s, uint32_t album)
{
    const fd::LibAlbum& a = s.album(album);
    return fd::hash64_join(s.str(a.title), '\n', s.str(a.artist));
}

uint64_t write_store(fd::Persist* persist, const std::string& path, std::vector<uint8_t> b)
{
    if (persist)
        return persist->write(path, std::move(b));
    fd::write_atomic(path, b.data(), b.size());
    return 0;
}

int section_first(const std::vector<uint8_t>& sections, int letter)
{
    int best = 0;
    int cost = INT32_MAX;
    for (size_t i = 0; i < sections.size(); i++) {
        int l = sections[i];
        int c = std::abs(l - letter) * 2 + (l < letter ? 1 : 0);
        if (c < cost) {
            cost = c;
            best = int(i);
        }
    }
    return best;
}

FileRoots::FileRoots(std::string path, std::string tree) : path_(std::move(path)), tree_(std::move(tree))
{
    std::vector<uint8_t> b;
    if (!read_store(path_, b))
        return;
    w::Reader in(b.data(), b.size());
    next_ = uint32_t(in.i32());
    int32_t n = in.i32();
    for (int32_t i = 0; i < n && in.ok(); i++) {
        uint32_t k = uint32_t(in.i32());
        std::string uri = in.str();
        if (in.ok())
            roots_.push_back({k, uri});
    }
    if (!in.ok())
        roots_.clear();
}

std::vector<w::Root> FileRoots::list(bool) const
{
    std::vector<std::pair<uint32_t, std::string>> rs;
    {
        std::lock_guard<std::mutex> l(mu_);
        rs = roots_;
    }
    std::vector<w::Root> out;
    for (const auto& r : rs) {
        w::Root x;
        x.id = r.first;
        x.uri = r.second;
        x.available = posix_root(tree_ + "/r" + std::to_string(r.first)).cls == fd::TreeErr::Ok;
        out.push_back(std::move(x));
    }
    return out;
}

RootAdd FileRoots::add(const std::string& uri, std::string& err)
{
    if (uri.empty()) {
        err = "empty root";
        return RootAdd::Rejected;
    }
    std::lock_guard<std::mutex> l(mu_);
    for (const auto& r : roots_)
        if (r.second == uri)
            return RootAdd::Added;
    roots_.push_back({next_++, uri});
    save();
    return RootAdd::Added;
}

bool FileRoots::remove(const std::string& uri)
{
    std::lock_guard<std::mutex> l(mu_);
    auto it = std::find_if(roots_.begin(), roots_.end(), [&](const auto& r) { return r.second == uri; });
    if (it == roots_.end())
        return false;
    roots_.erase(it);
    save();
    return true;
}

void FileRoots::save() const
{
    w::Writer o;
    o.i32(int32_t(next_));
    o.i32(int32_t(roots_.size()));
    for (const auto& r : roots_) {
        o.i32(int32_t(r.first));
        o.str(r.second);
    }
    write_store(nullptr, path_, seal_store(o));
}

RootFs::RootFs(std::string tree, const RootTable& roots, std::function<int(const std::string&)> writable)
    : tree_(std::move(tree)), roots_(roots), writable_(std::move(writable))
{
    if (!writable_)
        writable_ = [](const std::string& p) { return ::access(p.c_str(), W_OK) == 0 ? 0 : errno; };
}

bool RootFs::held(const std::string& path) const
{
    if (path.size() <= tree_.size() + 1 || path.compare(0, tree_.size(), tree_) != 0 || path[tree_.size()] != '/')
        return false;
    uint32_t n = root_number(path.substr(tree_.size() + 1));
    for (const w::Root& r : roots_.list())
        if (uint32_t(r.id) == n)
            return true;
    return false;
}

fd::TreeRes RootFs::root(const std::string& path) const
{
    if (path == tree_)
        return fd::TreeRes{fd::TreeErr::Ok, 0};
    if (!held(path))
        return fd::TreeRes{fd::TreeErr::Gone, ENOENT};
    return posix_root(path);
}

fd::TreeRes RootFs::list(const std::string& dir, std::vector<fd::TreeEnt>& out) const
{
    out.clear();
    if (dir == tree_) {
        for (const w::Root& r : roots_.list())
            out.push_back({"r" + std::to_string(r.id), fd::kEntDir, 0, 0, {fd::TreeErr::Ok, 0}});
        return fd::TreeRes{fd::TreeErr::Ok, 0};
    }
    if (!held(dir))
        return fd::TreeRes{fd::TreeErr::Gone, ENOENT};
    return posix_list(dir, out);
}

fd::TreeRes RootFs::open(const std::string& path, int& fd) const
{
    fd = -1;
    if (!held(path))
        return fd::TreeRes{fd::TreeErr::Gone, ENOENT};
    return posix_open(path, fd);
}

fd::TreeRes RootFs::read(const std::string& path, std::vector<uint8_t>& out, size_t cap) const
{
    out.clear();
    if (!held(path))
        return fd::TreeRes{fd::TreeErr::Gone, ENOENT};
    return posix_read(path, out, cap);
}

RootAccess RootFs::access(const std::string& root) const
{
    if (!held(root))
        return RootAccess::NoGrant;
    int err = writable_(root);
    return err == 0 ? RootAccess::Write : err == EROFS ? RootAccess::ReadOnly : RootAccess::NoGrant;
}

int RootFs::unlink(const std::string& path, int64_t) const
{
    if (!held(path))
        return ESTALE;
    size_t top = path.find('/', tree_.size() + 1);
    if (top == std::string::npos || top + 1 >= path.size())
        return EPERM;
    int fd = open_under(path.substr(0, top), fd::dir_of(path));
    if (fd < 0)
        return errno;
    int err = ::unlinkat(fd, path.c_str() + path.rfind('/') + 1, 0) == 0 ? 0 : errno;
    if (err == 0)
        fsync(fd);
    ::close(fd);
    return err == ENOENT ? 0 : err;
}

bool SameArt::held(const SamePair& p) const
{
    auto it = same_.find(p.track.id);
    return it != same_.end() && it->second == p;
}

bool SameArt::has(uint64_t track) const
{
    std::lock_guard<std::mutex> l(mu_);
    return same_.count(track) != 0;
}

bool SameArt::same_as(const SamePair& p) const
{
    std::lock_guard<std::mutex> l(mu_);
    return held(p);
}

void SameArt::mark_same(const SamePair& p)
{
    std::lock_guard<std::mutex> l(mu_);
    if (held(p))
        return;
    if (same_.size() >= kSameMax && !same_.count(p.track.id))
        same_.erase(same_.begin());
    same_[p.track.id] = p;
    dirty_ = true;
}

void SameArt::load(w::Reader& in)
{
    std::lock_guard<std::mutex> l(mu_);
    int32_t n = in.i32();
    for (int32_t i = 0; i < n && in.ok() && same_.size() < kSameMax; i++) {
        SamePair p;
        p.track.id = uint64_t(in.i64());
        p.track.mtime = in.i64();
        p.track.size = in.i64();
        p.album.id = uint64_t(in.i64());
        p.album.mtime = in.i64();
        p.album.size = in.i64();
        if (in.ok())
            same_[p.track.id] = p;
    }
}

bool SameArt::take(std::vector<uint8_t>& out)
{
    w::Writer o;
    {
        std::lock_guard<std::mutex> l(mu_);
        if (!dirty_)
            return false;
        dirty_ = false;
        o.i32(int32_t(same_.size()));
        for (const auto& e : same_) {
            o.i64(int64_t(e.second.track.id));
            o.i64(e.second.track.mtime);
            o.i64(e.second.track.size);
            o.i64(int64_t(e.second.album.id));
            o.i64(e.second.album.mtime);
            o.i64(e.second.album.size);
        }
    }
    out = seal_store(o);
    return true;
}

View::View(uint32_t gen, std::shared_ptr<const fd::Snapshot> snap, std::shared_ptr<const SameArt> same,
           std::shared_ptr<const fd::Folders> folders, std::shared_ptr<const fd::PlaylistSet> lists,
           std::vector<uint32_t> newest, std::string tree, std::shared_ptr<const fd::AlbumArtistList> artists)
    : gen_(gen), snap_(std::move(snap)), same_(std::move(same)), folders_(std::move(folders)),
      lists_(std::move(lists)), newest_(std::move(newest)), tree_(std::move(tree))
{
    const fd::Snapshot& s = *snap_;
    tracks_.reserve(s.tracks());
    for (uint32_t t = 0; t < s.tracks(); t++)
        tracks_.emplace(s.track(t).id, t);
    for (uint32_t a = 0; a < s.albums(); a++)
        albums_.emplace(fd::album_key(s, a), a);
    artist_albums_.resize(s.artists());
    for (uint32_t r = 0; r < s.artists(); r++) {
        artists_.emplace(fd::artist_key(s.str(s.artist(r).name)), r);
        artist_albums_[r] = fd::artist_albums(s, r);
    }
    genres_ = fd::genre_list(snap_);
    for (size_t g = 0; g < genres_->rows.size(); g++)
        genre_rows_.emplace(fd::hash64(s.str(genres_->rows[g].name)), uint32_t(g));
    if (folders_) {
        dir_ids_.assign(folders_->count(), 0);
        for (uint32_t d = 1; d < folders_->count(); d++) {
            dir_ids_[d] = fd::hash64(folders_->path(d));
            dirs_.emplace(dir_ids_[d], d);
        }
    }
    if (lists_ && lists_->stamp != s.head().paths_stamp)
        lists_.reset();
    if (artists && artists->of(snap_))
        list_ = std::move(artists);
}

uint32_t View::track_of(uint64_t id) const
{
    auto it = tracks_.find(id);
    return it == tracks_.end() ? fd::kNone : it->second;
}

uint32_t View::album_of(uint64_t id) const
{
    auto it = albums_.find(id);
    return it == albums_.end() ? fd::kNone : it->second;
}

uint32_t View::artist_of(uint64_t id) const
{
    auto it = artists_.find(id);
    if (it != artists_.end())
        return it->second;
    bool various = list_ && list_->various != fd::kNone && id == fd::artist_key(fd::kVariousArtists);
    return various ? fd::kVariousRow : fd::kNone;
}

uint32_t View::dir_of_id(uint64_t id) const
{
    if (id == 0)
        return 0;
    auto it = dirs_.find(id);
    return it == dirs_.end() ? fd::kNone : it->second;
}

uint64_t View::album_id(uint32_t a) const
{
    return fd::album_key(*snap_, a);
}

uint64_t View::artist_id(uint32_t r) const
{
    if (r == fd::kVariousRow)
        return fd::artist_key(fd::kVariousArtists);
    return fd::artist_key(snap_->str(snap_->artist(r).name));
}

uint64_t View::folder_id(uint32_t d) const
{
    return d < dir_ids_.size() ? dir_ids_[d] : 0;
}

namespace {

std::string tree_rel(const std::string& source)
{
    size_t i = 1;
    while (i < source.size() && source[i] >= '0' && source[i] <= '9')
        i++;
    bool rooted = source.size() > 2 && source[0] == 'r' && i > 1 && i < source.size() && source[i] == '/';
    return rooted ? source.substr(i + 1) : source;
}

bool tree_writable(const std::string& source)
{
    return fd::writable_list(tree_rel(source));
}

bool tree_favorites(const std::string& source)
{
    return fd::m3u_fold(tree_rel(source)) == fd::m3u_fold(fd::kFavoritesFile);
}

bool list_gone(const fd::TreeFs& fs, const std::string& path)
{
    for (const std::string& p : {path, path + ".tmp"}) {
        int f = -1;
        fd::TreeRes r = fs.open(p, f);
        if (f >= 0)
            close(f);
        if (r.cls != fd::TreeErr::Gone)
            return false;
    }
    return true;
}

bool same_set(const fd::PlaylistSet& a, const fd::PlaylistSet& b)
{
    auto same = [](const fd::Playlist& x, const fd::Playlist& y) {
        return x.name == y.name && x.source == y.source && x.skipped == y.skipped && x.tracks == y.tracks;
    };
    return a.stamp == b.stamp && a.lists.size() == b.lists.size() &&
           std::equal(a.lists.begin(), a.lists.end(), b.lists.begin(), same);
}

bool favorites_name(const std::string& source, const std::string& name)
{
    std::string rel = tree_rel(source), base = fd::base_of(rel), fav = fd::kFavoritesFile;
    size_t dot = base.rfind('.');
    std::string ext = dot == std::string::npos ? "" : base.substr(dot);
    return fd::m3u_fold(rel.substr(0, rel.size() - base.size())) == fd::m3u_fold(fd::dir_of(fav) + "/") &&
           fd::m3u_fold(name + ext) == fd::m3u_fold(fd::base_of(fav));
}

std::string file_name(const std::string& source)
{
    std::string base = fd::base_of(source);
    return base.substr(0, base.rfind('.'));
}

void edit_init(fd::ListDoc& d, const std::string& source)
{
    d.dir = source.find('/') == std::string::npos ? "" : fd::dir_of(source);
    d.expand = true;
    d.list.source = source;
    d.list.name = file_name(source);
}

bool absent(const std::string& path)
{
    struct stat sb;
    return stat(path.c_str(), &sb) != 0 && errno == ENOENT;
}

bool read_favorites(const std::string& path, int64_t& rev, std::vector<uint64_t>& out)
{
    std::vector<uint8_t> b;
    if (!read_store(path, b))
        return false;
    w::Reader in(b.data(), b.size());
    rev = in.i64();
    int32_t n = in.i32();
    for (int32_t i = 0; i < n && in.ok(); i++) {
        uint64_t id = uint64_t(in.i64());
        if (in.ok())
            out.push_back(id);
    }
    return true;
}

bool read_lists(const std::string& path, int64_t& rev, int64_t& next, std::vector<UserList>& out)
{
    std::vector<uint8_t> b;
    if (!read_store(path, b))
        return false;
    w::Reader in(b.data(), b.size());
    rev = in.i64();
    next = in.i64();
    int32_t n = in.i32();
    for (int32_t i = 0; i < n && in.ok(); i++) {
        UserList u;
        u.id = in.i64();
        u.name = in.str();
        u.rev = in.i64();
        int32_t m = in.i32();
        for (int32_t k = 0; k < m && in.ok(); k++)
            u.tracks.push_back(uint64_t(in.i64()));
        if (in.ok())
            out.push_back(std::move(u));
    }
    return true;
}

}

uint64_t tree_list_id(const std::string& source)
{
    return fd::hash64_join("playlist", '\n', source);
}

const fd::SearchIndex& View::search() const
{
    std::call_once(search_once_, [this]() { search_ = fd::SearchIndex::build(snap_); });
    return *search_;
}

bool View::pin_tracks(w::Kind k, uint64_t id, std::vector<uint32_t>& out) const
{
    out.clear();
    const fd::Snapshot& s = *snap_;
    uint32_t i = k == w::Kind::Song     ? track_of(id)
                 : k == w::Kind::Album  ? album_of(id)
                 : k == w::Kind::Artist ? artist_of(id)
                                        : fd::kNone;
    if (i == fd::kNone)
        return false;
    if (k == w::Kind::Artist && listed(i)) {
        out = fd::artist_songs(s, list_.get(), i);
        return true;
    }
    if (k == w::Kind::Song)
        out.push_back(i);
    for (uint32_t j = 0; k == w::Kind::Album && j < s.album(i).count; j++)
        out.push_back(s.album_track(s.album(i).first + j));
    for (uint32_t j = 0; k == w::Kind::Artist && j < s.artist(i).count; j++)
        out.push_back(s.artist_track(s.artist(i).first + j));
    return true;
}

bool View::album_deletable(uint32_t a) const
{
    const fd::Snapshot& s = *snap_;
    if (a >= s.albums() || !strcmp(s.str(s.album(a).title), fd::kUnknownAlbum))
        return false;
    std::vector<uint32_t> tracks;
    for (uint32_t j = 0; j < s.album(a).count; j++)
        tracks.push_back(s.album_track(s.album(a).first + j));
    std::vector<std::string> rel;
    std::vector<uint8_t> ok;
    return !tracks.empty() && s.paths(tracks, rel, ok) && one_folder(rel, ok);
}

bool View::delete_offer(uint64_t id, w::DeleteOffer& out) const
{
    uint32_t a = album_of(id);
    if (a == fd::kNone || !album_deletable(a))
        return false;
    const fd::Snapshot& s = *snap_;
    const fd::LibAlbum& al = s.album(a);
    uint64_t artist = fd::artist_key(s.str(al.artist));
    out.songs = int32_t(al.count);
    out.artist = artist_of(artist) == fd::kNone ? w::Opt<int64_t>{} : w::Opt<int64_t>(int64_t(artist));
    std::vector<uint32_t> files;
    for (uint32_t j = 0; j < al.count; j++) {
        uint32_t path = s.track(s.album_track(al.first + j)).path;
        if (std::find(files.begin(), files.end(), path) == files.end())
            files.push_back(path);
    }
    out.files = int32_t(files.size());
    return true;
}

bool View::chapter_offer(uint64_t id, w::DeleteOffer& out) const
{
    const fd::Snapshot& s = *snap_;
    uint32_t t = track_of(id);
    fd::PathRec rec;
    if (!fd::books_on() || t == fd::kNone || !s.track(t).kind || s.track(t).album >= s.albums() ||
        !s.book_album(s.track(t).album) || !s.path(t, rec))
        return false;
    const fd::LibTrack& f = s.track(t);
    const fd::LibAlbum& a = s.album(f.album);
    uint32_t n = 0;
    for (uint32_t i = 0; i < a.count; i++)
        n += s.track(s.album_track(a.first + i)).path == f.path;
    out.songs = 1;
    out.files = 1;
    out.chapters = int32_t(n);
    out.file = rec.path.substr(rec.path.rfind('/') + 1);
    return true;
}

bool View::has(w::Kind k, uint64_t id) const
{
    switch (k) {
    case w::Kind::Song:
        return track_of(id) != fd::kNone;
    case w::Kind::Album:
        return album_of(id) != fd::kNone;
    case w::Kind::Artist:
        return artist_of(id) != fd::kNone;
    case w::Kind::Genre:
    case w::Kind::Folder:
    case w::Kind::Playlist:
    case w::Kind::Service:
        return false;
    }
    return false;
}

bool View::fixed(const w::Listing& l, std::vector<Ent>& out) const
{
    const fd::Snapshot& s = *snap_;
    out.clear();
    switch (l.tag) {
    case w::Listing::Artists:
        if (list_)
            for (uint32_t r : list_->rows)
                out.push_back({w::Kind::Artist, r});
        else
            for (uint32_t i = 0; i < s.music_artists(); i++)
                out.push_back({w::Kind::Artist, s.artist_order(i)});
        return true;
    case w::Listing::Albums:
        for (uint32_t i = 0; i < s.music_albums(); i++)
            if (s.album(s.album_order(i)).count)
                out.push_back({w::Kind::Album, s.album_order(i)});
        return true;
    case w::Listing::Songs:
        for (uint32_t i = 0; i < s.music_tracks(); i++)
            out.push_back({w::Kind::Song, s.song_order(i)});
        return true;
    case w::Listing::Genres:
        for (uint32_t g = 0; g < genres_->rows.size(); g++)
            out.push_back({w::Kind::Genre, g});
        return true;
    case w::Listing::ArtistAlbums: {
        uint32_t r = artist_of(uint64_t(l.id));
        if (listed(r))
            for (uint32_t a : fd::artist_albums(s, list_.get(), r))
                out.push_back({w::Kind::Album, a});
        else if (r != fd::kNone)
            for (uint32_t a : artist_albums_[r])
                out.push_back({w::Kind::Album, a});
        return true;
    }
    case w::Listing::ArtistTracks: {
        uint32_t r = artist_of(uint64_t(l.id));
        if (r != fd::kNone)
            for (uint32_t t : fd::artist_songs(s, list_.get(), r))
                out.push_back({w::Kind::Song, t});
        return true;
    }
    case w::Listing::AlbumTracks: {
        uint32_t a = album_of(uint64_t(l.id));
        if (a != fd::kNone)
            for (uint32_t k = 0; k < s.album(a).count; k++)
                out.push_back({w::Kind::Song, s.album_track(s.album(a).first + k)});
        return true;
    }
    case w::Listing::GenreAlbums: {
        auto it = genre_rows_.find(uint64_t(l.id));
        if (it != genre_rows_.end())
            for (uint32_t a : genres_->albums[it->second])
                out.push_back({w::Kind::Album, a});
        return true;
    }
    case w::Listing::GenreTracks: {
        auto it = genre_rows_.find(uint64_t(l.id));
        if (it != genre_rows_.end())
            for (uint32_t t : fd::genre_tracks(s, genres_->rows[it->second].name))
                out.push_back({w::Kind::Song, t});
        return true;
    }
    case w::Listing::Folder: {
        uint32_t d = dir_of_id(uint64_t(l.id));
        if (!folders_ || d == fd::kNone)
            return true;
        const fd::FolderDir& x = folders_->dir(d);
        for (uint32_t k = 0; k < x.children; k++)
            out.push_back({w::Kind::Folder, x.child + k});
        if (d)
            for (uint32_t k = 0; k < x.own; k++)
                out.push_back({w::Kind::Song, folders_->own_track(d, k)});
        return true;
    }
    case w::Listing::FolderTracks: {
        uint32_t d = dir_of_id(uint64_t(l.id));
        if (folders_ && d != fd::kNone)
            for (uint32_t t : folders_->tracks(d))
                out.push_back({w::Kind::Song, t});
        return true;
    }
    case w::Listing::Search: {
        std::shared_ptr<const fd::SearchHits> h = search().find(s, l.query);
        bool any = !l.has_kind;
        if (any || l.kind == w::Kind::Artist)
            for (uint32_t r : h->artists)
                out.push_back({w::Kind::Artist, r});
        if (any || l.kind == w::Kind::Album)
            for (uint32_t a : h->albums)
                if (s.album(a).count)
                    out.push_back({w::Kind::Album, a});
        if (any || l.kind == w::Kind::Song)
            for (uint32_t t : h->songs)
                out.push_back({w::Kind::Song, t});
        return true;
    }
    case w::Listing::NewAlbums:
        for (uint32_t a : newest_)
            out.push_back({w::Kind::Album, a});
        return true;
    case w::Listing::Books:
        for (uint32_t i = s.music_albums(); i < s.albums(); i++)
            if (s.album(s.album_order(i)).count)
                out.push_back({w::Kind::Album, s.album_order(i)});
        return true;
    case w::Listing::Playlists:
    case w::Listing::PlaylistTracks:
    case w::Listing::Favorites:
    case w::Listing::Pins:
    case w::Listing::History:
    case w::Listing::Queue:
        return false;
    }
    return false;
}

w::Opt<w::ArtRef> View::art_of_album(uint32_t a) const
{
    const fd::Snapshot& s = *snap_;
    if (a >= s.albums())
        return {};
    const fd::LibAlbum& al = s.album(a);
    if (al.art_track >= s.tracks())
        return {};
    w::ArtRef r;
    r.track = int64_t(s.track(al.art_track).id);
    if (al.art_name != fd::kNone && *s.str(al.art_name)) {
        r.embedded = false;
        r.name = s.str(al.art_name);
        return r;
    }
    if (!al.art_kind || !al.art_len)
        return {};
    r.offset = int64_t(al.art_off);
    r.length = int64_t(al.art_len);
    return r;
}

bool View::shares_album(uint32_t t, const fd::PathRec* rec) const
{
    const fd::Snapshot& s = *snap_;
    const fd::LibTrack& tr = s.track(t);
    w::Opt<w::ArtRef> al = art_of_album(tr.album);
    if (!al.on || !al.v.embedded)
        return false;
    const fd::LibAlbum& a = s.album(tr.album);
    if (s.track(a.art_track).path == tr.path && tr.art_off == a.art_off)
        return true;
    if (!same_->has(tr.id))
        return false;
    SameSide side;
    bool known = false;
    {
        std::lock_guard<std::mutex> l(sides_mu_);
        auto it = sides_.find(t);
        known = it != sides_.end();
        if (known)
            side = it->second;
    }
    if (!known) {
        fd::PathRec read;
        if (!rec) {
            if (!s.path(t, read))
                return false;
            rec = &read;
        }
        side = SameSide{tr.id, rec->mtime, rec->size};
        std::lock_guard<std::mutex> l(sides_mu_);
        sides_.emplace(t, side);
    }
    return same_->same_as(same_pair(s, t, side));
}

w::Opt<w::ArtRef> View::art_of_track(uint32_t t) const
{
    const fd::LibTrack& tr = snap_->track(t);
    if (tr.art_kind && tr.art_len && !shares_album(t)) {
        w::ArtRef r;
        r.track = int64_t(tr.id);
        r.offset = int64_t(tr.art_off);
        r.length = int64_t(tr.art_len);
        return r;
    }
    return art_of_album(tr.album);
}

w::Row View::song_row(uint32_t t) const
{
    const fd::Snapshot& s = *snap_;
    const fd::LibTrack& tr = s.track(t);
    w::Row r;
    r.id = int64_t(tr.id);
    r.kind = w::Kind::Song;
    r.title = s.str(tr.title);
    r.sub = s.str(tr.artist);
    r.art = art_of_track(t);
    if (tr.track_no)
        r.no = int32_t(tr.track_no);
    r.duration_ms = int64_t(tr.dur_ms);
    if (tr.album < s.albums()) {
        const fd::LibAlbum& al = s.album(tr.album);
        if (al.year)
            r.year = int32_t(al.year);
        r.album = std::string(s.str(al.title));
    }
    r.book = fd::books_on() && tr.kind && tr.album < s.albums() && s.book_album(tr.album);
    return r;
}

w::Row View::album_row(uint32_t a) const
{
    const fd::Snapshot& s = *snap_;
    const fd::LibAlbum& al = s.album(a);
    w::Row r;
    r.id = int64_t(album_id(a));
    r.kind = w::Kind::Album;
    r.title = s.str(al.title);
    r.sub = s.str(al.artist);
    r.art = art_of_album(a);
    if (al.year)
        r.year = int32_t(al.year);
    r.count = int32_t(al.count);
    r.book = fd::books_on() && s.book_album(a);
    return r;
}

w::Row View::artist_row(uint32_t a) const
{
    const fd::Snapshot& s = *snap_;
    w::Row r;
    r.id = int64_t(artist_id(a));
    r.kind = w::Kind::Artist;
    r.title = fd::artist_name(s, a);
    if (listed(a)) {
        std::vector<uint32_t> albums = fd::artist_albums(s, list_.get(), a);
        uint32_t songs = 0;
        for (uint32_t al : albums)
            songs += s.album(al).count;
        r.count = int32_t(albums.size());
        r.count2 = int32_t(songs);
    } else {
        r.count = int32_t(artist_albums_[a].size());
        r.count2 = int32_t(s.artist_music(a));
    }
    return r;
}

w::Row View::row(const Ent& e, const std::map<uint32_t, std::string>& names) const
{
    const fd::Snapshot& s = *snap_;
    switch (e.kind) {
    case w::Kind::Song:
        return song_row(e.at);
    case w::Kind::Album:
        return album_row(e.at);
    case w::Kind::Artist:
        return artist_row(e.at);
    case w::Kind::Genre: {
        w::Row r;
        r.kind = w::Kind::Genre;
        r.title = s.str(genres_->rows[e.at].name);
        r.id = int64_t(fd::hash64(r.title));
        return r;
    }
    case w::Kind::Folder: {
        const fd::FolderDir& x = folders_->dir(e.at);
        w::Row r;
        r.kind = w::Kind::Folder;
        r.id = int64_t(folder_id(e.at));
        r.title = folders_->name(e.at);
        if (x.parent == 0) {
            auto it = names.find(root_number(r.title));
            if (it != names.end())
                r.title = it->second;
        }
        r.count = int32_t(x.total);
        uint32_t d = e.at;
        while (folders_->dir(d).children)
            d = folders_->dir(d).child;
        if (folders_->dir(d).own)
            r.art = art_of_track(folders_->own_track(d, 0));
        return r;
    }
    case w::Kind::Playlist:
    case w::Kind::Service:
        break;
    }
    return w::Row{};
}

uint64_t View::ent_id(const Ent& e) const
{
    switch (e.kind) {
    case w::Kind::Song:
        return track_id(e.at);
    case w::Kind::Album:
        return album_id(e.at);
    case w::Kind::Artist:
        return artist_id(e.at);
    case w::Kind::Genre:
        return fd::hash64(snap_->str(genres_->rows[e.at].name));
    case w::Kind::Folder:
        return folder_id(e.at);
    case w::Kind::Playlist:
    case w::Kind::Service:
        break;
    }
    return 0;
}

uint8_t View::section(const Ent& e) const
{
    const fd::Snapshot& s = *snap_;
    switch (e.kind) {
    case w::Kind::Song:
        return s.track(e.at).section;
    case w::Kind::Album:
        return s.album(e.at).section;
    case w::Kind::Artist:
        return e.at == fd::kVariousRow ? list_->various_section : s.artist(e.at).section;
    case w::Kind::Genre:
        return genres_->rows[e.at].section;
    case w::Kind::Folder:
        return folders_->dir(e.at).section;
    case w::Kind::Playlist:
    case w::Kind::Service:
        break;
    }
    return 0;
}

bool View::tracks(const w::Listing& l, std::vector<uint32_t>& out) const
{
    const fd::Snapshot& s = *snap_;
    std::vector<Ent> ents;
    out.clear();
    if (!fixed(l, ents))
        return false;
    for (const Ent& e : ents)
        switch (e.kind) {
        case w::Kind::Song:
            out.push_back(e.at);
            break;
        case w::Kind::Artist:
            for (uint32_t t : fd::artist_songs(s, list_.get(), e.at))
                out.push_back(t);
            break;
        case w::Kind::Album:
            for (uint32_t k = 0; k < s.album(e.at).count; k++)
                out.push_back(s.album_track(s.album(e.at).first + k));
            break;
        default:
            break;
        }
    return true;
}

bool View::picks(const std::vector<uint32_t>& tracks, std::vector<Pick>& out) const
{
    const fd::Snapshot& s = *snap_;
    std::vector<std::string> paths;
    std::vector<uint8_t> ok;
    out.clear();
    if (!s.paths(tracks, paths, ok, nullptr, tree_ + "/"))
        return false;
    for (size_t i = 0; i < tracks.size(); i++) {
        if (!ok[i])
            continue;
        const fd::LibTrack& tr = s.track(tracks[i]);
        Pick p;
        p.path = std::move(paths[i]);
        p.span = fa::Span{tr.begin_ms, tr.end_ms};
        p.id = tr.id;
        out.push_back(std::move(p));
    }
    return true;
}

bool View::path_of(uint32_t t, std::string& out) const
{
    fd::PathRec rec;
    if (!snap_->path(t, rec))
        return false;
    out = rec.path;
    return true;
}

uint32_t View::track_at(const std::string& rel, uint32_t begin_ms) const
{
    std::call_once(paths_once_, [this]() {
        fd::PathRec rec;
        for (uint32_t t = 0; t < snap_->tracks(); t++)
            if (snap_->path(t, rec))
                by_path_.emplace(rec.path + "\n" + std::to_string(snap_->track(t).begin_ms), t);
    });
    auto it = by_path_.find(rel + "\n" + std::to_string(begin_ms));
    return it == by_path_.end() ? fd::kNone : it->second;
}

bool View::track_info(uint64_t id, const std::map<uint32_t, std::string>& names, w::TrackInfo& out) const
{
    uint32_t t = track_of(id);
    if (t == fd::kNone)
        return false;
    std::string path;
    out.lines = fd::track_info(*snap_, t, path);
    size_t slash = path.find('/');
    auto it = names.find(root_number(path));
    if (slash != std::string::npos && it != names.end())
        path = it->second + path.substr(slash);
    out.path = path;
    return true;
}

bool View::track_ids(uint64_t id, w::TrackIds& out) const
{
    const fd::Snapshot& s = *snap_;
    uint32_t t = track_of(id);
    if (t == fd::kNone)
        return false;
    const fd::LibTrack& tr = s.track(t);
    out = w::TrackIds{};
    for (uint32_t k = tr.artist_first; k < s.track_artists_end(t); k++)
        out.artists.push_back(int64_t(artist_id(s.track_artist(k))));
    if (list_) {
        for (uint32_t h : fd::album_heads(*list_, tr.album)) {
            int64_t at = int64_t(artist_id(h));
            out.lit.push_back(at);
            if (std::find(out.artists.begin(), out.artists.end(), at) == out.artists.end())
                out.artists.push_back(at);
        }
        for (uint32_t k = tr.artist_first; k < s.track_artists_end(t); k++)
            if (!list_->has(s.track_artist(k)))
                out.lit.push_back(int64_t(artist_id(s.track_artist(k))));
    } else {
        out.lit = out.artists;
        std::string aa = tr.album < s.albums() ? fd::fold_lower(fd::trim(s.str(s.album(tr.album).artist))) : "";
        auto row =
            aa != fd::kVariousArtists && aa != fd::kUnknownArtist ? artists_.find(fd::hash64(aa)) : artists_.end();
        if (row != artists_.end()) {
            const fd::LibArtist& a = s.artist(row->second);
            int64_t at = int64_t(artist_id(row->second));
            bool holds = false;
            for (uint32_t k = a.first; k < a.first + a.count && !holds; k++)
                holds = s.artist_track(k) == t;
            if (holds && std::find(out.lit.begin(), out.lit.end(), at) == out.lit.end())
                out.lit.push_back(at);
        }
    }
    if (tr.album < s.albums())
        out.album = int64_t(album_id(tr.album));
    if (tr.genre && *s.str(tr.genre))
        out.genre = int64_t(fd::hash64(s.str(tr.genre)));
    std::string path;
    if (path_of(t, path))
        for (size_t at = path.find('/'); at != std::string::npos; at = path.find('/', at + 1))
            out.folders.push_back(int64_t(fd::hash64(path.substr(0, at))));
    return true;
}

Shelf::Shelf(ShelfConfig c)
    : c_(std::move(c)), own_roots_(c_.roots ? nullptr : std::make_unique<FileRoots>(c_.dir + "/roots.bin", c_.tree)),
      roots_(c_.roots ? c_.roots : own_roots_.get()), posix_(c_.tree, *roots_),
      ghost_(c_.tree, c_.fs ? *c_.fs : static_cast<const fd::TreeFs&>(posix_),
             [this]() { return lib_.scan_done(); }),
      card_(c_.tree, c_.fs ? *c_.fs : static_cast<const fd::TreeFs&>(posix_)),
      pics_(c_.cache.empty() ? std::string() : c_.cache + "/" + kArtDir, kArtCap),
      photos_(c_.cache.empty() ? std::string() : c_.cache + "/" + kPhotoDir, kArtCap)
{
}

Shelf::~Shelf()
{
    stop();
}

bool Shelf::start(fd::Persist* persist)
{
    persist_ = persist;
    if (!fd::mkdirs(c_.dir) || !fd::mkdirs(c_.dir + "/" + kLibDir) || !fd::mkdirs(c_.dir + "/" + kTreesDir))
        return false;
    pics_.start();
    photos_.start();
    if (!c_.cache.empty()) {
        std::string old = c_.cache + "/" + kOldOggDir;
        if (DIR* d = opendir(old.c_str())) {
            while (dirent* e = readdir(d))
                if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
                    unlink((old + "/" + e->d_name).c_str());
            closedir(d);
            rmdir(old.c_str());
        }
    }
    load();
    if (c_.card)
        writer_ = std::make_unique<ListWriter>(c_.fs ? *c_.fs : static_cast<const fd::TreeFs&>(posix_), *c_.card,
                                               remover(), c_.tree);
    load_edits();
    for (auto& e : edits_)
        card_put(e.second);
    refresh_names();
    {
        std::lock_guard<std::mutex> l(log_mu_);
        log_.attach(persist_, c_.dir + "/" + fd::kPlayLogFile);
        log_.load();
    }
    if (access((c_.dir + "/" + kHistoryFile).c_str(), F_OK) != 0)
        history_from_log();
    publish(std::make_shared<View>(1, fd::Snapshot::empty(), same_, nullptr, nullptr, std::vector<uint32_t>{},
                                   c_.tree, nullptr));
    fd::ScanOptions o;
    o.root = c_.tree;
    o.data_dir = c_.dir + "/" + kLibDir;
    o.fs = &ghost_;
    std::string err;
    ghost_.load(persist_, c_.dir + "/" + kCuesFile);
    std::shared_ptr<const fd::Snapshot> snap = fd::Snapshot::load(o.data_dir, &err);
    ghost_.set_snapshot(snap);
    std::vector<w::Root> listed = roots_->list();
    reread_flac(snap, o.data_dir, err, listed);
    bool scan_now = !listed.empty() || access((o.data_dir + "/" + fd::kLibFile).c_str(), F_OK) == 0;
    {
        std::lock_guard<std::mutex> l(mu_);
        start_scan_ = scan_now;
        ready_ = !scan_now;
        scan_done0_ = lib_.scan_done();
    }
    lib_.set_artists(by_album_);
    if (!lib_.start(o, persist_, scan_now, false))
        return false;
    started_ = true;
    return true;
}

void Shelf::reread_flac(const std::shared_ptr<const fd::Snapshot>& s, const std::string& data_dir,
                        const std::string& err, const std::vector<w::Root>& listed)
{
    const char* rules = fd::scan_rules();
    std::string had = fd::read_small(c_.dir + "/" + kRulesFile);
    while (!had.empty() && (had.back() == '\n' || had.back() == '\r'))
        had.pop_back();
    if (had == rules)
        return;
    if (!s) {
        if (access((data_dir + "/" + fd::kLibFile).c_str(), F_OK) != 0 && errno == ENOENT) {
            rules_due_ = rules;
            fd::log_info("funeplayer: scan rules %s: 0 flac lines queued, 0 dropped, 0 roots held\n", rules);
        } else {
            fd::log_info("funeplayer: scan rules %s: %s/%s did not load: %s, held\n", rules, data_dir.c_str(),
                         fd::kLibFile, err.c_str());
        }
        return;
    }
    std::map<uint32_t, bool> up;
    for (const w::Root& x : listed)
        up[uint32_t(x.id)] = x.available;
    std::set<uint32_t> held;
    std::vector<std::pair<std::string, bool>> kept;
    unsigned dropped = 0;
    fd::PathRec r;
    for (uint32_t i = 0; i < s->tracks(); i++) {
        const fd::LibTrack& t = s->track(i);
        if (fd::track_sub(t) || (i && s->track(i - 1).path == t.path))
            continue;
        bool bare = t.codec != uint8_t(fd::Codec::Flac) || !t.dur_ms;
        if (!bare && !((t.flags & fd::kNoAlbumTag) && strcmp(s->str(t.artist), fd::kUnknownArtist) == 0))
            continue;
        if (!s->path(i, r) || r.path.find_first_of("\r\n") != std::string::npos)
            continue;
        size_t slash = r.path.rfind('/');
        std::string name = slash == std::string::npos ? r.path : r.path.substr(slash + 1);
        if (fd::format_of(name.c_str()) != fd::Format::Flac)
            continue;
        size_t dot = name.rfind('.');
        if (!bare && (dot == std::string::npos || dot == 0 ? name : name.substr(0, dot)) != s->str(t.title))
            continue;
        auto at = up.find(root_number(r.path));
        if (at == up.end()) {
            dropped++;
            continue;
        }
        if (at->second)
            kept.emplace_back(r.path, t.kind != 0);
        else
            held.insert(at->first);
    }
    if (!kept.empty()) {
        std::string path = data_dir + "/" + fd::kReparseFile;
        std::vector<uint8_t> bytes;
        if (access(path.c_str(), F_OK) == 0 ? !fd::read_file(path, bytes, fd::kLibCap) : errno != ENOENT) {
            fd::log_info("funeplayer: scan rules %s: %s unreadable, held\n", rules, path.c_str());
            return;
        }
        std::string out(bytes.begin(), bytes.end());
        std::unordered_set<std::string> named;
        for (size_t at = 0; at < out.size();) {
            size_t end = out.find('\n', at);
            std::string l = out.substr(at, end == std::string::npos ? std::string::npos : end - at);
            at = end == std::string::npos ? out.size() : end + 1;
            while (!l.empty() && l.back() == '\r')
                l.pop_back();
            if (l.size() > 2 && (l[0] == '0' || l[0] == '1') && l[1] == '\t')
                named.insert(l.substr(2));
        }
        if (!out.empty() && out.back() != '\n')
            out += '\n';
        bool added = false;
        for (const auto& k : kept)
            if (named.insert(k.first).second) {
                out += (k.second ? "1\t" : "0\t") + k.first + "\n";
                added = true;
            }
        if (added && !fd::write_atomic(path, out.data(), out.size(), "", fd::board::kDataMode)) {
            fd::log_info("funeplayer: scan rules %s: %s not written: %s, held\n", rules, path.c_str(),
                         strerror(errno));
            return;
        }
    }
    if (held.empty() && !(listed.empty() && dropped))
        rules_due_ = rules;
    fd::log_info("funeplayer: scan rules %s: %u flac lines queued, %u dropped, %u roots held%s\n", rules,
                 unsigned(kept.size()), dropped, unsigned(held.size()), listed.empty() ? ", no roots listed" : "");
}

void Shelf::stop()
{
    if (!started_)
        return;
    started_ = false;
    if (writer_)
        writer_->stop();
    lib_.stop();
    flush_same();
    crashrec::scan_clear();
}

void Shelf::load()
{
    std::vector<uint8_t> b;
    std::lock_guard<std::mutex> l(mu_);
    shared_.reset();
    if (read_store(c_.dir + "/" + kPinsFile, b)) {
        w::Reader in(b.data(), b.size());
        live_.qp_rev = in.i64();
        int32_t n = in.i32();
        for (int32_t i = 0; i < n && in.ok(); i++) {
            w::Kind k = w::Kind(in.tag(w::kKinds));
            uint64_t id = uint64_t(in.i64());
            if (in.ok())
                live_.pins.push_back({k, id});
        }
    }
    int err = 0;
    std::string artists = c_.dir + "/" + kArtistsFile;
    by_album_ = true;
    ArtistsAt at = read_artists(artists, by_album_, err);
    artists_ok_ = at == ArtistsAt::Ok;
    if (at == ArtistsAt::Unread)
        fd::log_info("funeplayer: %s: %s, the artists list starts by album artist\n", artists.c_str(), strerror(err));
    else if (at == ArtistsAt::Bad)
        fd::log_info("funeplayer: %s is bad, the artists list starts by album artist\n", artists.c_str());
    if (read_store(c_.dir + "/" + kHistoryFile, b)) {
        w::Reader in(b.data(), b.size());
        int32_t n = in.i32();
        for (int32_t i = 0; i < n && in.ok(); i++) {
            uint64_t id = uint64_t(in.i64());
            if (in.ok())
                live_.history.push_back(id);
        }
    }
    load_books();
    read_favorites(c_.dir + "/" + kFavoritesFile, live_.fav_rev, live_.favorites);
    read_lists(c_.dir + "/" + kListsFile, live_.lists_rev, live_.next_list, live_.lists);
    read_names(c_.dir + "/" + kNamesFile, live_.list_names);
    if (read_store(c_.dir + "/" + kFavCardFile, b)) {
        w::Reader in(b.data(), b.size());
        std::string src = in.str();
        if (in.ok())
            live_.fav_source = src;
    }
    if (read_store(c_.dir + "/" + kAliasFile, b)) {
        w::Reader in(b.data(), b.size());
        int32_t n = in.i32();
        for (int32_t i = 0; i < n && in.ok(); i++) {
            int64_t from = in.i64(), to = in.i64();
            if (in.ok())
                live_.aliases[from] = to;
        }
    }
    if (read_store(c_.dir + "/" + kOffsetsFile, b)) {
        w::Reader in(b.data(), b.size());
        int32_t n = in.i32();
        for (int32_t i = 0; i < n && in.ok(); i++) {
            uint64_t id = uint64_t(in.i64());
            int32_t ms = in.i32();
            if (in.ok())
                live_.offsets.push_back({id, ms});
        }
    }
    std::string same = c_.dir + "/" + kSameFile;
    if (read_store(same, b)) {
        w::Reader in(b.data(), b.size());
        same_->load(in);
    } else if (access(same.c_str(), F_OK) == 0) {
        fd::log_info("funeplayer: %s is bad, the same picture record starts empty\n", same.c_str());
    }
}

void Shelf::refresh_names(bool mount, bool fresh)
{
    std::vector<w::Root> rs = roots_->list(fresh);
    std::vector<uint32_t> drops;
    {
        std::lock_guard<std::mutex> l(mu_);
        shared_.reset();
        live_.names.clear();
        for (const w::Root& r : rs) {
            live_.names[uint32_t(r.id)] = root_name(r.uri);
            auto was = std::find_if(shown_roots_.begin(), shown_roots_.end(),
                                    [&](const w::Root& o) { return o.id == r.id; });
            if ((mount && r.available) || was == shown_roots_.end() || was->available != r.available)
                drops.push_back(uint32_t(r.id));
        }
        for (const w::Root& o : shown_roots_)
            if (std::none_of(rs.begin(), rs.end(), [&](const w::Root& r) { return r.id == o.id; }))
                drops.push_back(uint32_t(o.id));
        shown_roots_ = std::move(rs);
    }
    for (uint32_t r : drops) {
        if (c_.drop_root)
            c_.drop_root(r);
        card_.drop(r);
        std::string pre = "card r" + std::to_string(r) + " ";
        auto of_root = [&](const std::string& id) { return id.compare(0, pre.size(), pre) == 0; };
        std::lock_guard<std::mutex> l(plain_mu_);
        undecodable_.erase(std::remove_if(undecodable_.begin(), undecodable_.end(), of_root), undecodable_.end());
        stale_.erase(std::remove_if(stale_.begin(), stale_.end(), of_root), stale_.end());
    }
}

void Shelf::save_pins()
{
    w::Writer o;
    o.i64(live_.qp_rev);
    o.i32(int32_t(live_.pins.size()));
    for (const PinRec& p : live_.pins) {
        o.i32(int32_t(p.kind));
        o.i64(int64_t(p.id));
    }
    write_store(persist_, c_.dir + "/" + kPinsFile, seal_store(o));
}

void Shelf::save_artists()
{
    w::Writer o;
    o.flag(by_album_);
    write_store(persist_, c_.dir + "/" + kArtistsFile, seal_store(o));
}

void Shelf::load_books()
{
    books_.clear();
    books_save_ = 0;
    books_repeat_ = 0;
    book_key_ = 0;
    books_ro_ = false;
    books_unread_ = false;
    rekey_seen_ = 0;
    int err = 0;
    std::string kept;
    std::string path = c_.dir + "/" + kBooksFile;
    BooksAt at = read_books(path, books_, books_save_, books_repeat_, book_key_, err);
    if (at == BooksAt::Bad && persist_ && keep_aside(*persist_, c_.dir, kept, err)) {
        fd::log_info("funeplayer: %s is bad, kept as %s, book spots start empty\n", path.c_str(), kept.c_str());
    } else if (at == BooksAt::Bad && persist_) {
        books_ro_ = books_unread_ = true;
        fd::log_info("funeplayer: %s is bad, not kept aside: %s, no book spots loaded and nothing written over it\n",
                     path.c_str(), strerror(err));
    } else if (at == BooksAt::Bad) {
        books_ro_ = books_unread_ = true;
        fd::log_info("funeplayer: %s is bad, no book spots loaded and nothing written over it\n", path.c_str());
    } else if (at == BooksAt::Unread) {
        books_ro_ = books_unread_ = true;
        fd::log_info("funeplayer: %s: %s, no book spots loaded and nothing written over it\n", path.c_str(),
                     strerror(err));
    } else if (at == BooksAt::Newer) {
        books_ro_ = true;
        fd::log_info("funeplayer: %s is a newer version, book spots kept in memory only\n", path.c_str());
    }
}

void Shelf::save_books()
{
    if (!persist_ || books_ro_)
        return;
    w::Writer o;
    o.i32(kBooksVersion);
    o.i32(int32_t(books_.size()));
    o.i32(int32_t(books_save_));
    o.i32(books_repeat_);
    o.i64(int64_t(book_key_));
    for (const BookSpot& b : books_) {
        o.i64(int64_t(b.key));
        o.i64(int64_t(b.name));
        o.i64(int64_t(b.path));
        o.i64(int64_t(b.size));
        o.i64(b.mtime);
        o.i64(int64_t(b.base));
        o.i32(int32_t(b.file_ms));
        o.i32(int32_t(b.book_ms));
        o.i32(b.speed);
        o.i32(b.flags);
        o.i64(b.paused);
        o.i32(int32_t(b.seq));
    }
    write_store(persist_, c_.dir + "/" + kBooksFile, seal_store(o));
}

BookSpot* Shelf::find_book(uint64_t key)
{
    auto it = std::lower_bound(books_.begin(), books_.end(), key,
                               [](const BookSpot& b, uint64_t k) { return b.key < k; });
    return it != books_.end() && it->key == key ? &*it : nullptr;
}

std::optional<BookSpot> Shelf::book(uint64_t key) const
{
    std::lock_guard<std::mutex> l(mu_);
    if (const BookSpot* b = const_cast<Shelf*>(this)->find_book(key))
        return *b;
    return std::nullopt;
}

void Shelf::set_book(BookSpot b, uint32_t save)
{
    std::lock_guard<std::mutex> l(mu_);
    put_book(b, save);
}

void Shelf::put_book(BookSpot b, uint32_t save)
{
    b.seq = save;
    books_save_ = std::max(books_save_, save);
    if (BookSpot* was = find_book(b.key)) {
        b.flags = uint8_t((b.flags & ~kBookPinned) | (was->flags & kBookPinned));
        *was = b;
    } else {
        books_.insert(std::lower_bound(books_.begin(), books_.end(), b.key,
                                       [](const BookSpot& x, uint64_t k) { return x.key < k; }),
                      b);
        if (books_.size() > kBooksCap) {
            auto low = books_.end();
            for (auto it = books_.begin(); it != books_.end(); ++it)
                if (!(it->flags & kBookPinned) && (low == books_.end() || it->seq < low->seq))
                    low = it;
            if (low == books_.end())
                low = std::min_element(books_.begin(), books_.end(),
                                       [](const BookSpot& x, const BookSpot& y) { return x.seq < y.seq; });
            books_.erase(low);
        }
    }
    save_books();
}

uint32_t Shelf::books_save() const
{
    std::lock_guard<std::mutex> l(mu_);
    return books_save_;
}

uint8_t Shelf::kept_repeat() const
{
    std::lock_guard<std::mutex> l(mu_);
    return books_repeat_;
}

void Shelf::set_kept_repeat(uint8_t r, uint32_t save)
{
    std::lock_guard<std::mutex> l(mu_);
    if (r == books_repeat_)
        return;
    books_repeat_ = r;
    books_save_ = std::max(books_save_, save);
    save_books();
}

uint64_t Shelf::book_queue() const
{
    std::lock_guard<std::mutex> l(mu_);
    return book_key_;
}

void Shelf::set_book_queue(uint64_t key, uint32_t save)
{
    std::lock_guard<std::mutex> l(mu_);
    if (key == book_key_)
        return;
    book_key_ = key;
    books_save_ = std::max(books_save_, save);
    save_books();
}

bool Shelf::books_unread() const
{
    std::lock_guard<std::mutex> l(mu_);
    return books_unread_;
}

bool Shelf::book_open(const fd::Snapshot& s, uint32_t album) const
{
    std::lock_guard<std::mutex> l(mu_);
    const char* scope = s.str(s.album(album).scope);
    return !not_read_.empty() && scope[0] == '/' && fd::not_read_scope(not_read_, scope + 1);
}

void Shelf::repin_books(const fd::Snapshot& s)
{
    auto pinned = [this](uint64_t key) {
        return std::any_of(live_.pins.begin(), live_.pins.end(),
                           [&](const PinRec& p) { return p.kind == w::Kind::Album && p.id == key; });
    };
    auto owed = [&](const BookSpot& b) { return (b.flags & kBookPinned) && !pinned(b.key); };
    if (!fd::books_on() || std::none_of(books_.begin(), books_.end(), owed))
        return;
    std::unordered_set<uint64_t> keys;
    for (uint32_t i = s.music_albums(); i < s.albums(); i++)
        keys.insert(fd::album_key(s, s.album_order(i)));
    bool moved = false;
    for (const BookSpot& b : books_)
        if (owed(b) && keys.count(b.key)) {
            live_.pins.push_back({w::Kind::Album, b.key});
            moved = true;
        }
    if (!moved)
        return;
    shared_.reset();
    live_.qp_rev++;
    save_pins();
}

void Shelf::rekey_books(const fd::Snapshot& s, const fd::Snapshot* was, const std::vector<std::string>& not_read)
{
    if (!fd::books_on() || books_.empty() || s.music_albums() >= s.albums())
        return;
    std::unordered_map<uint64_t, uint32_t> keys, before;
    for (uint32_t i = s.music_albums(); i < s.albums(); i++) {
        uint32_t a = s.album_order(i);
        keys.emplace(fd::album_key(s, a), a);
    }
    for (uint32_t i = was ? was->music_albums() : 0; !not_read.empty() && was && i < was->albums(); i++) {
        uint32_t a = was->album_order(i);
        before.emplace(fd::album_key(*was, a), a);
    }
    std::unordered_set<uint64_t> waits;
    for (const BookSpot& b : books_) {
        if (not_read.empty() || keys.count(b.key))
            continue;
        auto it = before.find(b.key);
        std::vector<uint32_t> tracks;
        for (uint32_t j = 0; it != before.end() && j < was->album(it->second).count; j++)
            tracks.push_back(was->album_track(was->album(it->second).first + j));
        if (it == before.end() || fd::not_read_tracks(*was, tracks, not_read))
            waits.insert(b.key);
    }
    bool named = false;
    std::unordered_set<uint64_t> held;
    std::vector<uint64_t> sig;
    for (BookSpot& b : books_) {
        held.insert(b.key);
        auto it = keys.find(b.key);
        if (it == keys.end()) {
            if (!waits.count(b.key))
                sig.push_back(b.key);
            continue;
        }
        uint64_t n = book_name(s, it->second);
        if (n != b.name) {
            b.name = n;
            named = true;
        }
    }
    std::vector<uint32_t> open;
    for (const auto& [k, a] : keys)
        if (!held.count(k)) {
            open.push_back(a);
            sig.push_back(k);
        }
    std::sort(sig.begin(), sig.end());
    uint64_t seen = sig.empty() ? 0 : fd::hash64(std::string_view((const char*)sig.data(), sig.size() * sizeof sig[0]));
    if (open.empty() || sig.size() == open.size() || seen == rekey_seen_) {
        rekey_seen_ = seen;
        if (named)
            save_books();
        return;
    }
    std::map<std::tuple<uint64_t, int64_t, uint64_t>, std::vector<uint32_t>> files;
    std::unordered_map<uint64_t, std::vector<uint32_t>> names;
    for (uint32_t a : open) {
        names[book_name(s, a)].push_back(a);
        const fd::LibAlbum& al = s.album(a);
        uint32_t last = fd::kNone;
        fd::PathRec pr;
        for (uint32_t j = 0; j < al.count; j++) {
            uint32_t t = s.album_track(al.first + j);
            if (s.track(t).path == last)
                continue;
            if (!s.path(t, pr)) {
                fd::log_info("funeplayer: books re-key skipped this time, a path record could not be read\n");
                if (named)
                    save_books();
                return;
            }
            last = s.track(t).path;
            std::vector<uint32_t>& at = files[{uint64_t(pr.size), pr.mtime, fd::hash64(fd::base_of(pr.path))}];
            if (at.empty() || at.back() != a)
                at.push_back(a);
        }
    }
    rekey_seen_ = seen;
    std::unordered_set<uint32_t> taken;
    bool moved = false;
    for (int pass = 0; pass < 2; pass++)
        for (BookSpot& b : books_) {
            if (keys.count(b.key) || waits.count(b.key))
                continue;
            uint32_t hit = fd::kNone;
            auto f = pass == 0 && b.size ? files.find({b.size, b.mtime, b.base}) : files.end();
            auto n = pass == 1 && b.name ? names.find(b.name) : names.end();
            if (f != files.end() && f->second.size() == 1)
                hit = f->second[0];
            else if (n != names.end() && n->second.size() == 1)
                hit = n->second[0];
            if (hit == fd::kNone || !taken.insert(hit).second)
                continue;
            uint64_t k = fd::album_key(s, hit);
            for (PinRec& p : live_.pins)
                if (p.kind == w::Kind::Album && p.id == b.key)
                    p.id = k;
            if (book_key_ == b.key)
                book_key_ = k;
            b.key = k;
            b.name = book_name(s, hit);
            moved = true;
        }
    if (!moved) {
        if (named)
            save_books();
        return;
    }
    settle_books(books_);
    std::vector<PinRec> kept;
    for (const PinRec& p : live_.pins)
        if (std::none_of(kept.begin(), kept.end(), [&](const PinRec& k) { return k.kind == p.kind && k.id == p.id; }))
            kept.push_back(p);
    live_.pins.swap(kept);
    shared_.reset();
    live_.qp_rev++;
    save_pins();
    save_books();
}

void Shelf::save_history()
{
    w::Writer o;
    o.i32(int32_t(live_.history.size()));
    for (uint64_t id : live_.history)
        o.i64(int64_t(id));
    write_store(persist_, c_.dir + "/" + kHistoryFile, seal_store(o));
}

void Shelf::save_favorites()
{
    w::Writer o;
    o.i64(live_.fav_rev);
    o.i32(int32_t(live_.favorites.size()));
    for (uint64_t id : live_.favorites)
        o.i64(int64_t(id));
    if (uint64_t seq = write_store(persist_, c_.dir + "/" + kFavoritesFile, seal_store(o)))
        list_waits_.push_back({kFavoritesFile, seq});
}

uint64_t Shelf::save_lists()
{
    w::Writer o;
    o.i64(live_.lists_rev);
    o.i64(live_.next_list);
    o.i32(int32_t(live_.lists.size()));
    for (const UserList& u : live_.lists) {
        o.i64(u.id);
        o.str(u.name);
        o.i64(u.rev);
        o.i32(int32_t(u.tracks.size()));
        for (uint64_t t : u.tracks)
            o.i64(int64_t(t));
    }
    uint64_t seq = write_store(persist_, c_.dir + "/" + kListsFile, seal_store(o));
    if (seq)
        list_waits_.push_back({kListsFile, seq});
    return seq;
}

void Shelf::alias(int64_t from, int64_t to)
{
    if (from == to)
        return;
    std::lock_guard<std::mutex> l(mu_);
    shared_.reset();
    for (auto& a : live_.aliases)
        if (a.second == from)
            a.second = to;
    live_.aliases[from] = to;
    live_.aliases.erase(to);
    while (live_.aliases.size() > kAliasCap)
        live_.aliases.erase(live_.aliases.begin());
    save_aliases();
}

void Shelf::save_aliases()
{
    w::Writer o;
    o.i32(int32_t(live_.aliases.size()));
    for (const auto& a : live_.aliases) {
        o.i64(a.first);
        o.i64(a.second);
    }
    write_store(persist_, c_.dir + "/" + kAliasFile, seal_store(o));
}

int64_t Shelf::aliased(const Live& s, int64_t id)
{
    auto it = s.aliases.find(id);
    return it == s.aliases.end() ? id : it->second;
}

uint64_t Shelf::save_names()
{
    w::Writer o;
    o.i32(int32_t(live_.list_names.size()));
    for (const auto& n : live_.list_names) {
        o.str(n.second.source);
        o.str(n.second.name);
    }
    uint64_t seq = write_store(persist_, c_.dir + "/" + kNamesFile, seal_store(o));
    if (seq)
        list_waits_.push_back({kNamesFile, seq});
    return seq;
}

void Shelf::prune_names(const View& v)
{
    std::vector<std::string> unread;
    for (const std::string& d : not_read_)
        unread.push_back(fd::m3u_fold(d));
    std::sort(unread.begin(), unread.end());
    std::vector<std::pair<std::string, ListName>> missing;
    {
        std::lock_guard<std::mutex> l(mu_);
        const fd::PlaylistSet* set = tree_lists(v, live_);
        for (const auto& n : live_.list_names) {
            uint32_t root = root_number(n.first);
            bool up = std::any_of(shown_roots_.begin(), shown_roots_.end(),
                                  [&](const w::Root& r) { return uint32_t(r.id) == root && r.available; });
            bool shown = set && std::any_of(set->lists.begin(), set->lists.end(),
                                            [&](const fd::Playlist& p) { return fd::m3u_fold(p.source) == n.first; });
            if (up && !shown && !fd::not_read_has(unread, n.first))
                missing.push_back(n);
        }
    }
    const fd::TreeFs* fs = c_.fs ? c_.fs : &posix_;
    std::vector<std::pair<std::string, ListName>> gone;
    for (const auto& m : missing)
        if (list_gone(*fs, c_.tree + "/" + m.second.source))
            gone.push_back(m);
    if (gone.empty())
        return;
    std::lock_guard<std::mutex> l(mu_);
    size_t had = live_.list_names.size();
    for (const auto& g : gone) {
        auto it = live_.list_names.find(g.first);
        if (it != live_.list_names.end() && it->second.source == g.second.source && it->second.name == g.second.name)
            live_.list_names.erase(it);
    }
    if (live_.list_names.size() != had) {
        shared_.reset();
        save_names();
    }
}

void Shelf::save_offsets()
{
    w::Writer o;
    o.i32(int32_t(live_.offsets.size()));
    for (const auto& p : live_.offsets) {
        o.i64(int64_t(p.first));
        o.i32(p.second);
    }
    write_store(persist_, c_.dir + "/" + kOffsetsFile, seal_store(o));
}

void Shelf::history_from_log()
{
    std::vector<uint64_t> h;
    {
        std::lock_guard<std::mutex> l(log_mu_);
        const std::deque<fd::PlayEntry>& es = log_.entries();
        std::set<uint64_t> seen;
        for (auto it = es.rbegin(); it != es.rend() && h.size() < kHistoryCap; ++it)
            if (it->track && seen.insert(it->track).second)
                h.push_back(it->track);
    }
    std::lock_guard<std::mutex> l(mu_);
    shared_.reset();
    live_.history = std::move(h);
    save_history();
}

std::string Shelf::root_name(const std::string& uri) const
{
    size_t slash = uri.rfind('/');
    std::string tail = unescape(slash == std::string::npos ? uri : uri.substr(slash + 1));
    size_t colon = tail.rfind(':');
    return colon == std::string::npos ? tail : tail.substr(colon + 1);
}

std::shared_ptr<const View> Shelf::relist(const View& at, std::shared_ptr<const fd::PlaylistSet> lists,
                                          std::shared_ptr<const fd::AlbumArtistList> list)
{
    auto v = std::make_shared<View>(generation() + 1, at.snap_ptr(), same_, at.folders_ptr(), std::move(lists),
                                    at.newest(), c_.tree, std::move(list));
    merge_trees(*v);
    publish(v);
    return v;
}

void Shelf::publish(std::shared_ptr<View> v)
{
    int64_t now = c_.clock();
    int64_t lease = c_.lease_ms * kNsPerMs;
    std::lock_guard<std::mutex> l(mu_);
    if (current_)
        current_->superseded = now;
    gen_ = v->gen();
    views_[gen_] = v;
    current_ = v;
    for (auto it = views_.begin(); it != views_.end();)
        it = it->second->superseded >= 0 && now - it->second->superseded >= lease ? views_.erase(it) : std::next(it);
}

void Shelf::prune_pins(const View& v, const View* was, const std::vector<std::string>& not_read)
{
    std::lock_guard<std::mutex> l(mu_);
    shared_.reset();
    size_t had = live_.pins.size();
    live_.pins.erase(std::remove_if(live_.pins.begin(), live_.pins.end(),
                                    [&](const PinRec& p) {
                                        if (v.has(p.kind, p.id))
                                            return false;
                                        if (p.kind == w::Kind::Artist && !v.list() &&
                                            p.id == fd::artist_key(fd::kVariousArtists))
                                            return false;
                                        if (not_read.empty())
                                            return true;
                                        std::vector<uint32_t> tracks;
                                        return was && was->pin_tracks(p.kind, p.id, tracks) &&
                                               !fd::not_read_tracks(was->snap(), tracks, not_read);
                                    }),
                     live_.pins.end());
    if (live_.pins.size() != had) {
        live_.qp_rev++;
        save_pins();
    }
}

void Shelf::move_albums(const fd::AlbumMoves& moves)
{
    std::lock_guard<std::mutex> l(mu_);
    bool moved = false, books = false;
    for (const auto& m : moves) {
        for (PinRec& p : live_.pins)
            if (p.kind == w::Kind::Album && p.id == m.first) {
                p.id = m.second;
                moved = true;
            }
        for (BookSpot& b : books_)
            if (fd::books_on() && b.key == m.first) {
                b.key = m.second;
                books = true;
            }
        if (fd::books_on() && book_key_ == m.first) {
            book_key_ = m.second;
            books = true;
        }
    }
    if (books) {
        settle_books(books_);
        save_books();
    }
    if (!moved)
        return;
    shared_.reset();
    std::vector<PinRec> kept;
    for (const PinRec& p : live_.pins)
        if (std::none_of(kept.begin(), kept.end(), [&](const PinRec& k) { return k.kind == p.kind && k.id == p.id; }))
            kept.push_back(p);
    live_.pins.swap(kept);
    live_.qp_rev++;
    save_pins();
}

bool Shelf::take()
{
    std::vector<uint32_t> newest;
    std::shared_ptr<const fd::Folders> folders;
    fd::AlbumMoves moves;
    fd::CardView card;
    std::vector<std::string> not_read;
    std::shared_ptr<const fd::AlbumArtistList> artists;
    bool released = release_bridges();
    std::shared_ptr<const fd::Snapshot> s =
        lib_.take(&newest, &folders, &moves, nullptr, &card, nullptr, &not_read, nullptr, &artists);
    if (!by_album_)
        artists.reset();
    std::shared_ptr<const fd::PlaylistSet> lists = lib_.take_playlists();
    if (lists)
        lists_ = lists;
    if (!s) {
        std::shared_ptr<const View> at = current();
        bool listed = artists && artists->of(at->snap_ptr()) && artists != at->list_ptr();
        if (lists && lists->stamp == at->snap().head().paths_stamp && !(at->lists() && same_set(*at->lists(), *lists)))
            prune_names(*relist(*at, lists_, listed ? artists : at->list_ptr()));
        else if (listed)
            relist(*at, at->lists_ptr(), artists);
        else if (released)
            merge_trees(*at);
        return false;
    }
    ghost_.set_snapshot(s);
    if (card.scanned) {
        std::lock_guard<std::mutex> l(mu_);
        not_read_ = not_read;
    }
    std::shared_ptr<const View> was = current();
    refresh_names();
    uint32_t gen = generation() + 1;
    auto v = std::make_shared<View>(gen, s, same_, folders, lists_, std::move(newest), c_.tree, std::move(artists));
    merge_trees(*v);
    publish(v);
    {
        std::lock_guard<std::mutex> l(mu_);
        ready_ = true;
    }
    move_albums(moves);
    {
        std::lock_guard<std::mutex> l(mu_);
        rekey_books(*s, was ? &was->snap() : nullptr, not_read_);
        repin_books(*s);
    }
    if (card.scanned && s->tracks() > 0)
        prune_pins(*v, was.get(), not_read);
    if (card.scanned && v->lists())
        prune_names(*v);
    return true;
}

bool Shelf::poll_scan()
{
    if (lib_held_ && lib_.held()) {
        lib_.hold(false);
        lib_held_ = false;
    }
    w::Scan now;
    uint32_t done = lib_.scan_done();
    bool good = lib_.scan_ok();
    for (uint32_t again = lib_.scan_done(); again != done; again = lib_.scan_done()) {
        done = again;
        good = lib_.scan_ok();
    }
    now.running = lib_.scanning();
    std::shared_ptr<const View> v = current();
    now.found = now.running ? lib_.found() : int32_t(v->snap().tracks());
    now.failed = !now.running && done > 0 && !good;
    now.not_read = int32_t(lib_.scan_not_read());
    now.asked = int64_t(lib_.requested());
    now.done = int64_t(done);
    now.good = good;
    uint32_t ticket = 0;
    if (ghost_.armed(ticket)) {
        if (done >= ticket) {
            ghost_.disarm();
            if (!good && done - seen_ > uint32_t(std::count_if(rebuilt_.begin(), rebuilt_.end(),
                                                                [&](uint32_t n) { return n > seen_ && n <= done; })))
                lib_.rescan();
        } else if (good) {
            seen_ = std::max(seen_, done);
        }
    }
    bool start_done = false, same = false;
    {
        std::lock_guard<std::mutex> l(mu_);
        if (start_scan_ && done > scan_done0_) {
            start_scan_ = false;
            ready_ = true;
            start_done = true;
        }
        same = now == scan_;
        scan_ = now;
    }
    if (start_done && !rules_due_.empty()) {
        if (good && !lib_.last().partial) {
            std::string line = rules_due_ + "\n";
            if (fd::write_atomic(c_.dir + "/" + kRulesFile, line.data(), line.size(), "", fd::board::kDataMode))
                fd::log_info("funeplayer: scan rules %s recorded\n", rules_due_.c_str());
            else
                fd::log_info("funeplayer: scan rules %s not recorded: %s\n", rules_due_.c_str(), strerror(errno));
        }
        rules_due_.clear();
    }
    if (same)
        return false;
    refresh_names();
    return true;
}

bool Shelf::scan_unpolled() const
{
    if (scan_queued())
        return true;
    uint32_t done = lib_.scan_done();
    std::lock_guard<std::mutex> l(mu_);
    return scan_.done != int64_t(done);
}

int Shelf::art_waits() const
{
    std::lock_guard<std::mutex> l(plain_mu_);
    return art_waits_;
}

bool Shelf::ready() const
{
    std::lock_guard<std::mutex> l(mu_);
    return ready_;
}

uint32_t Shelf::generation() const
{
    std::lock_guard<std::mutex> l(mu_);
    return gen_;
}

std::shared_ptr<const View> Shelf::current() const
{
    std::lock_guard<std::mutex> l(mu_);
    return current_;
}

std::shared_ptr<const View> Shelf::view(uint32_t gen) const
{
    std::lock_guard<std::mutex> l(mu_);
    auto it = views_.find(gen);
    if (it == views_.end())
        return nullptr;
    if (it->second->superseded >= 0 && c_.clock() - it->second->superseded >= c_.lease_ms * kNsPerMs)
        return nullptr;
    return it->second;
}

bool Shelf::fixed_view(uint32_t gen, std::shared_ptr<const View>& out) const
{
    out = view(gen);
    return out != nullptr;
}

std::vector<w::Root> Shelf::roots() const
{
    std::lock_guard<std::mutex> l(mu_);
    return shown_roots_;
}

std::vector<w::Item> Shelf::items() const
{
    std::vector<w::Item> out(7);
    std::lock_guard<std::mutex> l(mu_);
    out[0].tag = w::Item::Generation;
    out[0].value = gen_;
    out[0].ready = ready_;
    out[1].tag = w::Item::Roots;
    out[1].roots = shown_roots_;
    out[2].tag = w::Item::ScanState;
    out[2].scan = scan_;
    out[3].tag = w::Item::QuickplayRevision;
    out[3].value = live_.qp_rev;
    out[4].tag = w::Item::FavoritesRevision;
    out[4].value = live_.fav_rev;
    out[5].tag = w::Item::PlaylistsRevision;
    out[5].value = live_.lists_rev;
    out[6].tag = w::Item::ArtistsState;
    out[6].by_album = by_album_;
    return out;
}

w::Reply Shelf::add_root(const std::string& uri)
{
    std::string err;
    switch (roots_->add(uri, err)) {
    case RootAdd::Rejected:
        return w::Reply::failed(w::Fault::Argument, err);
    case RootAdd::Unwritten:
        fd::log_info("funeplayer: %s\n", err.c_str());
        return w::Reply::failed(w::Fault::Refused, err);
    case RootAdd::Added:
        break;
    }
    refresh_names();
    lib_.rescan();
    card_moved();
    return w::Reply::done();
}

w::Reply Shelf::remove_root(const std::string& uri, uint32_t& gone)
{
    gone = UINT32_MAX;
    for (const w::Root& r : roots_->list())
        if (r.uri == uri)
            gone = uint32_t(r.id);
    if (gone == UINT32_MAX || !roots_->remove(uri)) {
        gone = UINT32_MAX;
        return w::Reply::done();
    }
    refresh_names();
    drop_edits("r" + std::to_string(gone) + "/");
    lib_.rescan();
    card_moved();
    return w::Reply::done();
}

uint32_t Shelf::rescan()
{
    return lib_.rescan();
}

w::Reply Shelf::rebuild()
{
    refresh_names(false, true);
    for (const w::Root& r : roots())
        if (!r.available)
            return w::Reply::failed(w::Fault::Refused, "folder not present");
    uint32_t done = 0;
    if (ghost_.arm(done)) {
        seen_ = done;
        rebuilt_.clear();
    }
    uint32_t asked = lib_.requested();
    uint32_t n = lib_.rebuild();
    if (n > asked)
        rebuilt_.push_back(n);
    ghost_.ticket(n);
    return w::Reply::of_id(int64_t(n));
}

void Shelf::rescan_paths(const std::vector<std::string>& paths)
{
    lib_.rescan_paths(paths);
}

void Shelf::ejected()
{
    lib_.hold(true);
    lib_held_ = true;
    refresh_names();
    card_moved();
    unbare();
    if (!bridges_.empty()) {
        bridges_.clear();
        merge_trees(*current());
    }
}

void Shelf::unbare()
{
    for (auto& e : edits_)
        if (e.second.bare && e.second.dirty && !writing_.count(e.first)) {
            e.second.bare = false;
            e.second.dirty = false;
            save_edit(e.second);
        }
}

void Shelf::mounted()
{
    refresh_names(true);
    lib_.rescan(true);
    card_moved();
    for (auto it = owed_.begin(); it != owed_.end();) {
        auto e = edits_.find(*it);
        if (e == edits_.end() || e->second.dirty) {
            it = owed_.erase(it);
            continue;
        }
        if (writer_ && !writing_.count(*it)) {
            CardJob r;
            r.op = CardOp::Read;
            r.source = e->second.d.list.source;
            card_job(std::move(r));
        }
        ++it;
    }
    for (auto& e : edits_)
        card_put(e.second);
}

void Shelf::card_moved()
{
    card_seq_++;
    settle_ = lib_.requested();
}

const fd::PlaylistSet* Shelf::tree_lists(const View& v, const Live& s) const
{
    return s.trees && s.trees_at == v.snap_ptr() ? s.trees.get() : v.lists();
}

const std::string& Shelf::shown_name(const Live& s, const fd::Playlist& p)
{
    auto it = s.list_names.find(fd::m3u_fold(p.source));
    return it == s.list_names.end() ? p.name : it->second.name;
}

bool Shelf::tree_at(const View& v, int64_t id, TreeAt& out) const
{
    std::lock_guard<std::mutex> l(mu_);
    const fd::PlaylistSet* set = tree_lists(v, live_);
    if (!set)
        return false;
    for (int64_t want : {id, aliased(live_, id)})
        for (const fd::Playlist& p : set->lists)
            if (int64_t(tree_list_id(p.source)) == want && !tree_favorites(p.source)) {
                out.source = p.source;
                out.tracks = p.tracks;
                auto r = live_.tree_revs.find(p.source);
                out.rev = set == live_.trees.get() && r != live_.tree_revs.end() ? r->second : 0;
                return true;
            }
    return false;
}

TreeEdit* Shelf::tree_edit(const View& v, const std::string& source, bool& unread)
{
    unread = false;
    if (edit_snap_ != v.snap_ptr())
        merge_trees(v);
    std::string key = fd::m3u_fold(source);
    auto it = edits_.find(key);
    if (it != edits_.end()) {
        unread = it->second.fetch;
        if (unread)
            card_put(it->second);
        return it->second.gone || it->second.fetch ? nullptr : &it->second;
    }
    const fd::TreeFs* fs = c_.fs ? c_.fs : &posix_;
    std::string path = c_.tree + "/" + source;
    std::vector<uint8_t> raw;
    TreeEdit e;
    bool read = false;
    if (c_.card) {
        read = card_read(*fs, *c_.card, path, raw, e.base) == 0;
    } else {
        fd::TreeRes r = fs->read(path, raw, kListCap);
        if (r.cls == fd::TreeErr::Gone)
            r = fs->read(path + ".tmp", raw, kListCap);
        read = r.cls == fd::TreeErr::Ok && raw.size() <= kListCap;
    }
    if (!read) {
        unread = true;
        return nullptr;
    }
    edit_init(e.d, source);
    read_doc(e.d, raw);
    return &(edits_[key] = std::move(e));
}

void Shelf::tree_edited(TreeEdit& e, const View& v)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        e.rev = ++live_.lists_rev;
        save_lists();
    }
    e.dirty = true;
    save_edit(e);
    card_put(e);
    merge_trees(v);
}

std::vector<std::string> Shelf::list_folds() const
{
    std::vector<std::string> out = shown_folds();
    for (const auto& t : edits_)
        if (t.second.gone)
            out.push_back(fd::m3u_fold(file_name(t.second.d.list.source)));
    return out;
}

bool Shelf::root_writes(const std::string& source) const
{
    return remover().access(c_.tree + "/" + source.substr(0, source.find('/'))) == RootAccess::Write;
}

std::string Shelf::card_root() const
{
    std::vector<w::Root> rs;
    {
        std::lock_guard<std::mutex> l(mu_);
        rs = shown_roots_;
    }
    for (const w::Root& r : rs) {
        std::string root = "r" + std::to_string(r.id);
        if (r.available && remover().access(c_.tree + "/" + root) == RootAccess::Write)
            return root;
    }
    return "";
}

void Shelf::migrate_lists()
{
    std::shared_ptr<const View> v = current();
    if (!writer_ || migrating_ || !v || !ready() || !not_read_.empty() || v->gen() == migrate_gen_)
        return;
    migrate_gen_ = v->gen();
    UserList u;
    {
        std::lock_guard<std::mutex> l(mu_);
        auto it = std::find_if(live_.lists.begin(), live_.lists.end(),
                               [this](const UserList& x) { return !migrate_failed_.count(x.id); });
        if (it == live_.lists.end())
            return;
        u = *it;
    }
    std::string root = card_root();
    if (root.empty())
        return;
    std::string dir = root + "/" + fd::dir_of(fd::kFavoritesFile), to = dir + "/" + u.name + ".m3u8";
    std::vector<std::string> used = list_folds();
    auto own = std::find(used.begin(), used.end(), fd::m3u_fold(u.name));
    if (own != used.end())
        used.erase(own);
    std::string tk = fd::m3u_fold(to);
    bool keep = list_name_ok(u.name) && !favorites_name(to, u.name) &&
                std::find(used.begin(), used.end(), fd::m3u_fold(u.name)) == used.end() && !edits_.count(tk) &&
                !writing_.count(tk) && !writer_->held(to);
    fd::ListDoc d;
    edit_init(d, to);
    std::vector<uint32_t> rows;
    for (uint64_t id : u.tracks) {
        uint32_t t = v->track_of(id);
        if (t != fd::kNone)
            rows.push_back(t);
    }
    if (rows.empty() || d.add(v->snap(), rows, false, false) <= 0)
        d.doc.items.push_back({"#EXTM3U" + d.doc.eol, "", false, 0xFFFFFFFFu});
    if (rows.size() != u.tracks.size())
        fd::log_info("funeplayer: list %s: %zu tracks not in the library, not moved to the card\n", u.name.c_str(),
                     u.tracks.size() - rows.size());
    CardJob j;
    j.op = CardOp::Make;
    j.source = dir;
    j.to = keep ? to : "";
    j.stem = kListStem;
    j.from = 1;
    j.used = std::move(used);
    j.tag = uint64_t(u.id);
    j.bytes = fd::m3u_bytes(d.doc);
    migrating_ = u.id;
    migrate_failed_.insert(u.id);
    migrate_rev_ = u.rev;
    card_job(std::move(j));
}

void Shelf::migrated(const CardJob& j)
{
    int64_t id = int64_t(j.tag);
    migrating_ = 0;
    migrate_gen_ = 0;
    if (j.err)
        return;
    if (edits_.count(fd::m3u_fold(j.wrote))) {
        fd::log_info("funeplayer: list %lld written to %s, kept in lists.bin\n", static_cast<long long>(id),
                     j.wrote.c_str());
        return;
    }
    UserList u;
    bool found = false;
    int64_t rev = 0;
    {
        std::lock_guard<std::mutex> l(mu_);
        auto it = std::find_if(live_.lists.begin(), live_.lists.end(), [id](const UserList& x) { return x.id == id; });
        if (it != live_.lists.end()) {
            u = *it;
            found = true;
            live_.lists.erase(it);
        }
        shared_.reset();
        rev = ++live_.lists_rev;
        save_lists();
    }
    renames_.erase(id);
    TreeEdit n;
    edit_init(n.d, j.wrote);
    n.d.doc = fd::m3u_parse(j.bytes, n.d.dir, c_.tree);
    n.d.resolve(edit_snap_.get(), c_.dir + "/" + kLibDir, not_read_);
    n.base = j.now;
    n.rev = rev;
    if (!found) {
        n.gone = true;
        n.dirty = true;
    } else if (u.rev != migrate_rev_) {
        std::shared_ptr<const View> v = current();
        std::vector<uint32_t> rows;
        for (uint64_t t : u.tracks)
            if (v->track_of(t) != fd::kNone)
                rows.push_back(v->track_of(t));
        n.d.doc = fd::M3u{};
        if (rows.empty() || n.d.add(v->snap(), rows, false, false) <= 0)
            n.d.doc.items.push_back({"#EXTM3U" + n.d.doc.eol, "", false, 0xFFFFFFFFu});
        n.d.index();
        n.dirty = true;
    }
    if (found) {
        fd::log_info("funeplayer: list %s to %s\n", u.name.c_str(), j.wrote.c_str());
        alias(id, int64_t(tree_list_id(j.wrote)));
    }
    TreeEdit& m = edits_[fd::m3u_fold(j.wrote)] = std::move(n);
    save_edit(m);
    card_put(m);
}

void Shelf::migrate_names()
{
    std::shared_ptr<const View> v = current();
    if (!writer_ || !v || !ready())
        return;
    std::vector<ListName> names;
    {
        std::lock_guard<std::mutex> l(mu_);
        for (const auto& n : live_.list_names)
            if (!names_tried_.count(n.first))
                names.push_back(n.second);
    }
    for (const ListName& n : names) {
        names_tried_.insert(fd::m3u_fold(n.source));
        TreeAt t;
        int64_t id = int64_t(tree_list_id(n.source));
        std::string root = n.source.substr(0, n.source.find('/'));
        if (!tree_writable(n.source) || !tree_at(*v, id, t) ||
            remover().access(c_.tree + "/" + root) != RootAccess::Write)
            continue;
        fd::log_info("funeplayer: list name %s for %s to its file\n", n.name.c_str(), n.source.c_str());
        move_list(*v, id, n.source, n.name, n.name, t.tracks, true);
    }
}

std::vector<std::string> Shelf::shown_folds() const
{
    std::vector<std::string> out;
    std::lock_guard<std::mutex> l(mu_);
    for (const UserList& u : live_.lists)
        out.push_back(fd::m3u_fold(u.name));
    if (live_.trees)
        for (const fd::Playlist& p : live_.trees->lists)
            out.push_back(fd::m3u_fold(shown_name(live_, p)));
    return out;
}

void Shelf::card_job(CardJob j)
{
    if (j.op != CardOp::Make)
        writing_.insert(fd::m3u_fold(j.source));
    if (!j.to.empty())
        writing_.insert(fd::m3u_fold(j.to));
    writer_->post(std::move(j));
}

void Shelf::card_put(TreeEdit& e)
{
    std::string key = fd::m3u_fold(e.d.list.source);
    if (!writer_ || writing_.count(key))
        return;
    CardJob j;
    if (!e.from.empty()) {
        if (writing_.count(fd::m3u_fold(e.from)))
            return;
        j.op = CardOp::Move;
        j.source = e.from;
        j.to = e.d.list.source;
        j.stem = e.shown.empty() ? file_name(e.from) : e.shown;
        j.tag = e.quiet ? 1 : 0;
        j.base = e.base;
        writer_->reserve(j.to, true);
        writer_->reserve(j.source, true);
        card_job(std::move(j));
        return;
    }
    if (e.made) {
        if (e.gone || !e.dirty)
            return;
        j.op = CardOp::Make;
        j.source = e.d.dir;
        j.to = e.d.list.source;
        bool fav = tree_favorites(e.d.list.source);
        j.stem = fav ? kFavStem : kListStem;
        j.from = fav ? 2 : 1;
        j.bytes = fd::m3u_bytes(e.d.doc);
        j.used = list_folds();
        writer_->reserve(j.to, true);
        card_job(std::move(j));
        return;
    }
    if (!e.dirty || (e.gone && !e.base.known() && !e.bare))
        return;
    j.op = e.gone ? CardOp::Drop : CardOp::Put;
    j.source = e.d.list.source;
    j.base = e.base;
    j.pend = e.pend;
    j.bare = e.bare;
    if (!e.gone) {
        j.bytes = fd::m3u_bytes(e.d.doc);
        j.stem = file_name(j.source);
        j.used = list_folds();
    }
    card_job(std::move(j));
}

void Shelf::drop_edit(const std::string& key)
{
    auto it = edits_.find(key);
    if (it == edits_.end())
        return;
    drop_record(it->second.d.list.source);
    edits_.erase(it);
}

void Shelf::drop_record(const std::string& source)
{
    std::string path = edit_path(source);
    if (persist_)
        persist_->remove(path, c_.dir + "/" + kTreesDir);
    else
        unlink(path.c_str());
}

bool Shelf::card_tick(std::vector<std::string>& not_renamed)
{
    bool trees = false;
    CardJob j;
    while (writer_ && writer_->take(j)) {
        std::string fk = fd::m3u_fold(j.source), tk = fd::m3u_fold(j.to);
        writing_.erase(fk);
        if (!j.to.empty())
            writing_.erase(tk);
        if (j.op == CardOp::Put || j.op == CardOp::Make) {
            if (j.claimed)
                writer_->reserve(j.wrote, false);
            if (j.op == CardOp::Make && !j.tag && !j.to.empty())
                writer_->reserve(j.to, false);
        }
        if (j.op == CardOp::Make) {
            trees = true;
            if (j.tag == kFavTag) {
                fav_migrated(j);
                continue;
            }
            if (j.tag) {
                migrated(j);
                continue;
            }
            auto m = edits_.find(tk);
            if (m == edits_.end() || !m->second.made)
                continue;
            if (j.err) {
                write_failed(j, m->second, tk, false);
                continue;
            }
            std::string wk = fd::m3u_fold(j.wrote);
            if (wk != tk && edits_.count(wk))
                continue;
            TreeEdit& e = m->second;
            bool same = !e.gone && fd::m3u_bytes(e.d.doc) == j.bytes;
            e.made = false;
            e.base = j.now;
            e.dirty = !same || e.gone;
            if (fd::m3u_fold(j.wrote) == tk) {
                save_edit(e);
                card_put(e);
                continue;
            }
            TreeEdit n = e;
            n.d.list.source = j.wrote;
            n.d.list.name = file_name(j.wrote);
            {
                std::lock_guard<std::mutex> l(mu_);
                shared_.reset();
                n.rev = ++live_.lists_rev;
            }
            TreeEdit& w = edits_[wk] = std::move(n);
            save_edit(w);
            drop_edit(tk);
            card_put(edits_[wk]);
            continue;
        }
        if (j.op == CardOp::Move) {
            trees = true;
            auto t = edits_.find(tk);
            bool ours = t != edits_.end() && fd::m3u_fold(t->second.from) == fk;
            if (j.err == ETIMEDOUT && ours)
                continue;
            writer_->reserve(j.to, false);
            writer_->reserve(j.source, false);
            if (ours) {
                t->second.quiet = false;
                t->second.shown.clear();
            }
            if (!j.err && ours && j.source != j.to)
                alias(int64_t(tree_list_id(j.source)), int64_t(tree_list_id(j.to)));
            if (!j.err) {
                if (ours && t->second.fetch && j.bytes.empty() && t->second.gone) {
                    TreeEdit& m = t->second;
                    m.from.clear();
                    m.fetch = false;
                    m.bare = true;
                    m.dirty = true;
                    save_edit(m);
                    card_put(m);
                } else if (ours && t->second.fetch && j.bytes.empty()) {
                    drop_edit(tk);
                } else if (ours) {
                    TreeEdit& m = t->second;
                    m.from.clear();
                    if (m.fetch) {
                        m.fetch = false;
                        read_doc(m.d, j.bytes);
                        m.base = j.now;
                    } else if (m.base.known() && m.base.size == j.now.size && m.base.hash == j.now.hash) {
                        m.base = j.now;
                    }
                    save_edit(m);
                    card_put(m);
                }
                auto f = fk == tk ? edits_.end() : edits_.find(fk);
                if (f != edits_.end() && f->second.gone) {
                    f->second.left = true;
                    save_edit(f->second);
                }
                continue;
            }
            if (!j.tag)
                not_renamed.push_back(j.stem);
            if (ours && t->second.fetch) {
                bool gone = t->second.gone;
                drop_edit(tk);
                if (fk != tk)
                    drop_edit(fk);
                if (gone) {
                    TreeEdit tomb;
                    edit_init(tomb.d, j.source);
                    tomb.gone = true;
                    tomb.bare = true;
                    tomb.dirty = true;
                    TreeEdit& b = edits_[fk] = std::move(tomb);
                    save_edit(b);
                    card_put(b);
                }
                std::lock_guard<std::mutex> l(mu_);
                shared_.reset();
                ++live_.lists_rev;
                if (j.stem != file_name(j.source)) {
                    live_.list_names[fk] = {j.source, j.stem};
                    save_names();
                }
                continue;
            }
            if (!ours) {
                auto f = fk == tk ? edits_.end() : edits_.find(fk);
                if (f != edits_.end() && f->second.gone && !f->second.left && !f->second.base.known())
                    drop_edit(fk);
                continue;
            }
            TreeEdit back = t->second;
            if (fk != tk)
                drop_edit(tk);
            back.from.clear();
            back.d.list.source = j.source;
            back.d.list.name = file_name(j.source);
            {
                std::lock_guard<std::mutex> l(mu_);
                shared_.reset();
                back.rev = ++live_.lists_rev;
                if (j.stem != file_name(j.source)) {
                    live_.list_names[fk] = {j.source, j.stem};
                    save_names();
                }
            }
            TreeEdit& b = edits_[fk] = std::move(back);
            save_edit(b);
            card_put(b);
            continue;
        }
        if (j.op == CardOp::Read) {
            trees = true;
            owed_.erase(fk);
            auto r = edits_.find(fk);
            if (r == edits_.end())
                continue;
            if (r->second.dirty)
                card_put(r->second);
            else
                write_failed(j, r->second, fk, true);
            continue;
        }
        auto it = edits_.find(fk);
        if (it == edits_.end())
            continue;
        TreeEdit& e = it->second;
        if (j.err) {
            trees = true;
            write_failed(j, e, fk, false);
            continue;
        }
        if (j.op == CardOp::Drop) {
            e.dirty = false;
            e.left = !j.kept;
            save_edit(e);
            continue;
        }
        bool same = !e.gone && fd::m3u_bytes(e.d.doc) == j.bytes;
        if (!j.kept) {
            e.base = j.now;
            e.pend = CardBase{};
            e.dirty = !same;
            save_edit(e);
            card_put(e);
            continue;
        }
        std::string wk = fd::m3u_fold(j.wrote);
        auto held = edits_.find(wk);
        bool moving = std::any_of(edits_.begin(), edits_.end(),
                                  [&wk](const auto& x) { return fd::m3u_fold(x.second.from) == wk; });
        if (held != edits_.end() && (!held->second.gone || moving)) {
            if (!e.gone && same) {
                drop_edit(fk);
                bridge(j, j.source);
            } else {
                card_put(e);
            }
            trees = true;
            continue;
        }
        if (held != edits_.end())
            drop_edit(wk);
        TreeEdit n;
        n.d = e.d;
        n.d.list.source = j.wrote;
        n.d.list.name = file_name(j.wrote);
        n.base = j.now;
        {
            std::lock_guard<std::mutex> l(mu_);
            shared_.reset();
            n.rev = ++live_.lists_rev;
        }
        if (e.gone) {
            n.gone = true;
            n.dirty = true;
            e.dirty = false;
            save_edit(e);
        } else {
            n.dirty = !same;
            drop_edit(fk);
            bridge(j, j.source);
        }
        TreeEdit& m = edits_[fd::m3u_fold(j.wrote)] = std::move(n);
        save_edit(m);
        card_put(m);
        trees = true;
    }
    return trees;
}

void Shelf::merge_trees(const View& v)
{
    bool fresh_view = edit_snap_ != v.snap_ptr();
    if (fresh_view) {
        edit_snap_ = v.snap_ptr();
        for (auto& e : edits_)
            if (!e.second.gone)
                resolve_doc(e.second.d);
        for (auto& b : bridges_)
            if (!b.second.gone)
                resolve_doc(b.second.d);
    }
    for (auto it = bridges_.begin(); it != bridges_.end();)
        it = edits_.count(it->first) ? bridges_.erase(it) : std::next(it);
    auto out = std::make_shared<fd::PlaylistSet>();
    const fd::PlaylistSet* scanned = v.lists();
    for (auto it = edits_.begin(); it != edits_.end();) {
        const std::string& k = it->first;
        bool listed = scanned && std::any_of(scanned->lists.begin(), scanned->lists.end(),
                                             [&k](const fd::Playlist& p) { return fd::m3u_fold(p.source) == k; });
        if (!it->second.gone || !it->second.left || listed || writing_.count(k)) {
            ++it;
            continue;
        }
        std::string gone = (it++)->first;
        drop_edit(gone);
    }
    out->stamp = scanned ? scanned->stamp : v.snap().head().paths_stamp;
    if (scanned)
        for (const fd::Playlist& p : scanned->lists) {
            std::string k = fd::m3u_fold(p.source);
            if (edits_.find(k) == edits_.end() && !bridges_.count(k) && !tree_favorites(p.source))
                out->lists.push_back(p);
        }
    std::map<std::string, int64_t> revs;
    for (const auto& e : edits_) {
        revs[e.second.d.list.source] = e.second.rev;
        if (!e.second.gone)
            out->lists.push_back(e.second.d.list);
    }
    for (const auto& b : bridges_) {
        revs[b.second.d.list.source] = b.second.rev;
        if (!b.second.gone || tree_favorites(b.second.d.list.source))
            out->lists.push_back(b.second.d.list);
    }
    std::lock_guard<std::mutex> l(mu_);
    std::vector<std::pair<std::string, fd::Playlist>> keyed;
    keyed.reserve(out->lists.size());
    for (fd::Playlist& p : out->lists)
        keyed.emplace_back(fd::section_key(shown_name(live_, p), false).sort, std::move(p));
    std::sort(keyed.begin(), keyed.end(), [](const auto& x, const auto& y) {
        return x.first != y.first ? x.first < y.first : x.second.source < y.second.source;
    });
    out->lists.clear();
    for (auto& k : keyed)
        out->lists.push_back(std::move(k.second));
    shared_.reset();
    std::set<int64_t> ids;
    for (const fd::Playlist& p : out->lists)
        ids.insert(int64_t(tree_list_id(p.source)));
    for (const UserList& u : live_.lists)
        ids.insert(u.id);
    if (!live_.fav_source.empty())
        live_.fav_rev++;
    size_t had = live_.aliases.size();
    for (auto it = live_.aliases.begin(); it != live_.aliases.end();)
        it = ids.count(it->first) ? live_.aliases.erase(it) : std::next(it);
    if (live_.aliases.size() != had)
        save_aliases();
    live_.trees = std::move(out);
    live_.trees_at = edit_snap_;
    live_.tree_revs = std::move(revs);
}

void Shelf::resolve_doc(fd::ListDoc& d) const
{
    d.resolve(edit_snap_.get(), c_.dir + "/" + kLibDir, not_read_);
}

void Shelf::read_doc(fd::ListDoc& d, const std::vector<uint8_t>& raw) const
{
    d.doc = fd::m3u_parse(raw, d.dir, c_.tree);
    resolve_doc(d);
}

void Shelf::bridge(const CardJob& j, const std::string& source)
{
    if (j.card_err != 0 && j.card_err != ENOENT)
        return;
    TreeBridge b;
    edit_init(b.d, source);
    b.gone = j.card_err == ENOENT;
    if (!b.gone)
        read_doc(b.d, j.card_bytes);
    b.ask = lib_.requested();
    {
        std::lock_guard<std::mutex> l(mu_);
        shared_.reset();
        b.rev = ++live_.lists_rev;
    }
    bridges_[fd::m3u_fold(source)] = std::move(b);
}

void Shelf::write_failed(const CardJob& j, TreeEdit& e, const std::string& key, bool from_read)
{
    if (!from_read && j.card_err == -1) {
        if (j.op == CardOp::Put) {
            e.pend = card_of(j.bytes);
            save_edit(e);
        } else if (e.bare) {
            e.base = j.now;
            e.bare = false;
            e.dirty = j.now.known();
            save_edit(e);
        }
        return;
    }
    bool moved = fd::m3u_bytes(e.d.doc) != j.bytes;
    if (!from_read && j.op != CardOp::Drop && (j.op == CardOp::Make ? !e.gone && moved : e.gone || moved)) {
        if (j.op == CardOp::Put) {
            e.pend = card_of(j.bytes);
            save_edit(e);
        }
        card_put(e);
        return;
    }
    std::string source = e.d.list.source;
    if (j.card_err != 0 && j.card_err != ENOENT && (j.card_err == ENOMEDIUM || root_out(source))) {
        if (j.op == CardOp::Put)
            e.pend = card_of(j.bytes);
        e.dirty = false;
        if (!from_read)
            drop_record(source);
        owed_.insert(key);
        return;
    }
    drop_edit(key);
    fd::log_info(tree_favorites(source) ? "funeplayer: favorites write failed, reread from the card\n"
                                        : "funeplayer: playlist write failed, reread from the card\n");
    if (j.card_err == 0 || j.card_err == ENOENT) {
        bridge(j, source);
        return;
    }
    std::lock_guard<std::mutex> l(mu_);
    shared_.reset();
    ++live_.lists_rev;
}

bool Shelf::root_out(const std::string& source) const
{
    std::string root = source.substr(0, source.find('/'));
    std::lock_guard<std::mutex> l(mu_);
    for (const w::Root& r : shown_roots_)
        if ("r" + std::to_string(r.id) == root)
            return !r.available;
    return true;
}

bool Shelf::release_bridges()
{
    if (bridges_.empty())
        return false;
    uint32_t done = lib_.scan_done();
    fd::ScanStatus st = lib_.scan_status();
    for (uint32_t again = lib_.scan_done(); again != done; again = lib_.scan_done()) {
        done = again;
        st = lib_.scan_status();
    }
    if (st != fd::ScanStatus::Done)
        return false;
    size_t had = bridges_.size();
    for (auto it = bridges_.begin(); it != bridges_.end();)
        it = it->second.ask < done ? bridges_.erase(it) : std::next(it);
    if (bridges_.size() == had)
        return false;
    std::lock_guard<std::mutex> l(mu_);
    shared_.reset();
    ++live_.lists_rev;
    return true;
}

std::string Shelf::edit_path(const std::string& source) const
{
    char name[24];
    snprintf(name, sizeof name, "%016llx", (unsigned long long)fd::hash64(fd::m3u_fold(source)));
    return c_.dir + "/" + kTreesDir + "/" + name;
}

void Shelf::save_edit(const TreeEdit& e)
{
    std::vector<uint8_t> bytes = fd::m3u_bytes(e.d.doc);
    w::Writer o;
    o.str(e.d.list.source);
    o.flag(e.gone);
    o.i64(e.rev);
    o.str(std::string(bytes.begin(), bytes.end()));
    o.flag(e.dirty);
    o.flag(e.left);
    o.i64(e.base.size);
    o.i64(e.base.mtime);
    o.i64(int64_t(e.base.hash));
    o.str(e.from);
    o.i64(e.pend.size);
    o.i64(int64_t(e.pend.hash));
    o.flag(e.bare);
    o.flag(e.fetch);
    o.flag(e.made);
    o.flag(e.quiet);
    o.str(e.shown);
    if (uint64_t seq = write_store(persist_, edit_path(e.d.list.source), seal_store(o)))
        list_waits_.push_back({fd::m3u_fold(e.d.list.source), seq});
}

void Shelf::load_edits()
{
    std::string dir = c_.dir + "/" + kTreesDir;
    DIR* d = opendir(dir.c_str());
    if (!d)
        return;
    std::vector<std::string> names;
    while (dirent* ent = readdir(d))
        if (ent->d_name[0] != '.')
            names.push_back(ent->d_name);
    closedir(d);
    int64_t top = 0;
    for (const std::string& n : names) {
        TreeEdit e;
        if (!read_edit(dir + "/" + n, e))
            continue;
        top = std::max(top, e.rev);
        edits_[fd::m3u_fold(e.d.list.source)] = std::move(e);
    }
    std::lock_guard<std::mutex> l(mu_);
    unbare();
    live_.lists_rev = std::max(live_.lists_rev, top);
    size_t had = live_.list_names.size();
    for (const auto& e : edits_)
        if (e.second.gone)
            live_.list_names.erase(e.first);
    if (live_.list_names.size() != had) {
        shared_.reset();
        save_names();
    }
}

bool Shelf::read_names(const std::string& path, std::map<std::string, ListName>& out)
{
    std::vector<uint8_t> b;
    if (!read_store(path, b))
        return false;
    w::Reader in(b.data(), b.size());
    int32_t n = in.i32();
    for (int32_t i = 0; i < n && in.ok(); i++) {
        std::string source = in.str(), name = in.str();
        if (in.ok())
            out[fd::m3u_fold(source)] = {source, name};
    }
    return true;
}

bool Shelf::read_edit(const std::string& path, TreeEdit& e) const
{
    std::vector<uint8_t> b;
    if (!read_store(path, b))
        return false;
    w::Reader in(b.data(), b.size());
    std::string source = in.str();
    bool gone = in.flag();
    int64_t rev = in.i64();
    std::string text = in.str();
    bool dirty = !gone, left = false, bare = false, fetch = false, made = false, quiet = false;
    CardBase base, pend;
    std::string from, shown;
    if (!in.done()) {
        dirty = in.flag();
        left = in.flag();
        base.size = in.i64();
        base.mtime = in.i64();
        base.hash = uint64_t(in.i64());
        from = in.str();
        pend.size = in.i64();
        pend.hash = uint64_t(in.i64());
        bare = in.flag();
        fetch = in.flag();
        if (!in.done()) {
            made = in.flag();
            quiet = in.flag();
            shown = in.str();
        }
    }
    if (!in.done() || source.empty() || edit_path(source) != path)
        return false;
    edit_init(e.d, source);
    e.gone = gone;
    e.rev = rev;
    e.dirty = dirty;
    e.left = left;
    e.base = base;
    e.pend = pend;
    e.from = from;
    e.bare = bare;
    e.fetch = fetch;
    e.made = made;
    e.quiet = quiet;
    e.shown = shown;
    if (!gone)
        e.d.doc = fd::m3u_parse(std::vector<uint8_t>(text.begin(), text.end()), e.d.dir, c_.tree);
    return true;
}

void Shelf::drop_edits(const std::string& prefix)
{
    bool hit = false;
    for (auto it = edits_.begin(); it != edits_.end();) {
        if (it->second.d.list.source.compare(0, prefix.size(), prefix) != 0) {
            ++it;
            continue;
        }
        drop_record(it->second.d.list.source);
        it = edits_.erase(it);
        hit = true;
    }
    for (auto it = bridges_.begin(); it != bridges_.end();) {
        if (it->second.d.list.source.compare(0, prefix.size(), prefix) != 0) {
            ++it;
            continue;
        }
        it = bridges_.erase(it);
        hit = true;
    }
    std::string fold = fd::m3u_fold(prefix);
    for (auto it = owed_.begin(); it != owed_.end();)
        it = it->compare(0, fold.size(), fold) == 0 ? owed_.erase(it) : std::next(it);
    {
        std::lock_guard<std::mutex> l(mu_);
        size_t had = live_.list_names.size();
        for (auto it = live_.list_names.begin(); it != live_.list_names.end();)
            it = it->first.compare(0, fold.size(), fold) == 0 ? live_.list_names.erase(it) : std::next(it);
        if (live_.list_names.size() != had) {
            shared_.reset();
            save_names();
            hit = true;
        }
    }
    if (hit)
        merge_trees(*current());
}

w::Reply Shelf::pin(w::Kind k, int64_t id, bool on)
{
    if (on && k == w::Kind::Service)
        return w::Reply::failed(w::Fault::Argument, "service cannot be pinned");
    std::shared_ptr<const View> v = current();
    std::lock_guard<std::mutex> l(mu_);
    shared_.reset();
    auto it = std::find_if(live_.pins.begin(), live_.pins.end(),
                           [&](const PinRec& p) { return p.kind == k && p.id == uint64_t(id); });
    if (on != (it != live_.pins.end())) {
        if (on)
            live_.pins.push_back({k, uint64_t(id)});
        else
            live_.pins.erase(it);
        live_.qp_rev++;
        save_pins();
    }
    if (k == w::Kind::Album && fd::books_on()) {
        uint32_t a = v->album_of(uint64_t(id));
        BookSpot* b = find_book(uint64_t(id));
        if (b) {
            uint8_t f = uint8_t(on ? b->flags | kBookPinned : b->flags & ~kBookPinned);
            if (f != b->flags) {
                b->flags = f;
                save_books();
            }
        } else if (on && a != fd::kNone && v->snap().book_album(a)) {
            BookSpot n;
            n.key = uint64_t(id);
            n.name = book_name(v->snap(), a);
            n.flags = kBookPinned;
            put_book(n, books_save_);
        }
    }
    return w::Reply::done();
}

w::Reply Shelf::set_artists(bool by_album)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        bool same = by_album == by_album_;
        if (same && artists_ok_)
            return w::Reply::done();
        by_album_ = by_album;
        artists_ok_ = true;
        save_artists();
        if (same)
            return w::Reply::done();
    }
    lib_.set_artists(by_album);
    std::shared_ptr<const View> at = current();
    if (!by_album && at->list())
        relist(*at, at->lists_ptr(), nullptr);
    return w::Reply::done();
}

const fd::Playlist* Shelf::fav_list(const View& v, const fd::PlaylistSet* set, const std::string& source)
{
    std::string k = fd::m3u_fold(source);
    for (const fd::PlaylistSet* s : {set, v.lists()})
        if (s)
            for (const fd::Playlist& p : s->lists)
                if (fd::m3u_fold(p.source) == k)
                    return &p;
    return nullptr;
}

int Shelf::fav_card(const View& v, TreeEdit*& e)
{
    e = nullptr;
    std::string src;
    {
        std::lock_guard<std::mutex> l(mu_);
        src = live_.fav_source;
    }
    if (src.empty() || !writer_)
        return 0;
    if (!root_writes(src))
        return -2;
    if (edit_snap_ != v.snap_ptr())
        merge_trees(v);
    std::string key = fd::m3u_fold(src);
    auto it = edits_.find(key);
    if (it != edits_.end()) {
        if (it->second.gone || it->second.fetch)
            return -1;
        e = &it->second;
        return 1;
    }
    const fd::TreeFs* fs = c_.fs ? c_.fs : &posix_;
    std::vector<uint8_t> raw;
    TreeEdit n;
    edit_init(n.d, src);
    int err = card_read(*fs, *c_.card, c_.tree + "/" + src, raw, n.base);
    if (err == ENOENT) {
        if (!writer_->claim(src))
            return -1;
        n.made = true;
        resolve_doc(n.d);
    } else if (err) {
        return -1;
    } else {
        read_doc(n.d, raw);
    }
    e = &(edits_[key] = std::move(n));
    {
        std::lock_guard<std::mutex> l(mu_);
        shared_.reset();
        live_.fav_rev++;
    }
    return 1;
}

void Shelf::fav_edited(TreeEdit& e, const View& v)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        shared_.reset();
        live_.fav_rev++;
    }
    tree_edited(e, v);
}

void Shelf::fav_tick()
{
    std::shared_ptr<const View> v = current();
    if (!writer_ || fav_moving_ || !v || !ready() || !not_read_.empty() || v->gen() == fav_gen_)
        return;
    fav_gen_ = v->gen();
    std::string root = card_root(), src = root.empty() ? "" : root + "/" + fd::kFavoritesFile;
    std::vector<uint64_t> favs;
    int64_t rev = 0;
    {
        std::lock_guard<std::mutex> l(mu_);
        favs = live_.favorites;
        rev = live_.fav_rev;
    }
    if (src.empty())
        return;
    if (favs.empty()) {
        std::lock_guard<std::mutex> l(mu_);
        const std::string& was = live_.fav_source;
        std::string held = was.substr(0, was.find('/'));
        if (!was.empty() && std::any_of(shown_roots_.begin(), shown_roots_.end(), [&held](const w::Root& r) {
                return "r" + std::to_string(r.id) == held;
            }))
            return;
        if (live_.fav_source != src) {
            shared_.reset();
            live_.fav_source = src;
            live_.fav_rev++;
            w::Writer o;
            o.str(src);
            write_store(persist_, c_.dir + "/" + kFavCardFile, seal_store(o));
        }
        return;
    }
    if (fav_failed_)
        return;
    fd::ListDoc d;
    edit_init(d, src);
    std::vector<uint32_t> rows;
    for (uint64_t id : favs)
        if (v->track_of(id) != fd::kNone)
            rows.push_back(v->track_of(id));
    if (rows.empty() || d.add(v->snap(), rows, false, false) <= 0)
        d.doc.items.push_back({"#EXTM3U" + d.doc.eol, "", false, 0xFFFFFFFFu});
    CardJob j;
    j.op = CardOp::Make;
    j.source = d.dir;
    j.to = src;
    j.stem = kFavStem;
    j.from = 2;
    j.used = list_folds();
    j.tag = kFavTag;
    j.bytes = fd::m3u_bytes(d.doc);
    fav_moving_ = true;
    fav_failed_ = true;
    fav_moved_rev_ = rev;
    card_job(std::move(j));
}

void Shelf::fav_migrated(const CardJob& j)
{
    fav_moving_ = false;
    fav_gen_ = 0;
    std::string wk = fd::m3u_fold(j.wrote);
    if (j.err || edits_.count(wk))
        return;
    std::vector<uint64_t> favs;
    bool moved = false;
    int64_t rev = 0;
    {
        std::lock_guard<std::mutex> l(mu_);
        shared_.reset();
        favs = live_.favorites;
        moved = live_.fav_rev != fav_moved_rev_;
        live_.favorites.clear();
        live_.fav_rev++;
        save_favorites();
        live_.fav_source = j.to;
        rev = ++live_.lists_rev;
        w::Writer o;
        o.str(j.to);
        write_store(persist_, c_.dir + "/" + kFavCardFile, seal_store(o));
    }
    TreeEdit n;
    edit_init(n.d, j.wrote);
    n.d.doc = fd::m3u_parse(j.bytes, n.d.dir, c_.tree);
    n.base = j.now;
    n.rev = rev;
    if (moved) {
        std::shared_ptr<const View> v = current();
        std::vector<uint32_t> rows;
        for (uint64_t id : favs)
            if (v->track_of(id) != fd::kNone)
                rows.push_back(v->track_of(id));
        n.d.doc = fd::M3u{};
        if (rows.empty() || n.d.add(v->snap(), rows, false, false) <= 0)
            n.d.doc.items.push_back({"#EXTM3U" + n.d.doc.eol, "", false, 0xFFFFFFFFu});
        n.dirty = true;
    }
    n.d.resolve(edit_snap_.get(), c_.dir + "/" + kLibDir, not_read_);
    fd::log_info("funeplayer: favorites to %s\n", j.wrote.c_str());
    TreeEdit& m = edits_[wk] = std::move(n);
    save_edit(m);
    card_put(m);
}

w::Reply Shelf::toggle_favorite(int64_t track)
{
    std::shared_ptr<const View> v = current();
    TreeEdit* e = nullptr;
    int mode = fav_card(*v, e);
    if (mode == -2)
        return w::Reply::failed(w::Fault::Refused, kNoWrite, kNoWriteHint);
    if (mode < 0)
        return w::Reply::failed(w::Fault::State, kFavUnread);
    if (mode > 0) {
        uint32_t t = v->track_of(uint64_t(track));
        const std::vector<uint32_t>& at = e->d.list.tracks;
        bool on = t == fd::kNone || std::find(at.begin(), at.end(), t) == at.end();
        if (on && t == fd::kNone)
            return w::Reply::of_flag(false);
        if (on) {
            e->d.add(v->snap(), {t}, true, true);
        } else {
            for (size_t i = 0; i < e->d.list.tracks.size();)
                if (e->d.list.tracks[i] == t && e->d.remove_row(i, t))
                    i = 0;
                else
                    i++;
        }
        fav_edited(*e, *v);
        return w::Reply::of_flag(on);
    }
    std::lock_guard<std::mutex> l(mu_);
    shared_.reset();
    auto it = std::find(live_.favorites.begin(), live_.favorites.end(), uint64_t(track));
    bool on = it == live_.favorites.end();
    if (on && v->track_of(uint64_t(track)) == fd::kNone)
        return w::Reply::of_flag(false);
    if (on)
        live_.favorites.insert(live_.favorites.begin(), uint64_t(track));
    else
        live_.favorites.erase(it);
    live_.fav_rev++;
    save_favorites();
    return w::Reply::of_flag(on);
}

w::Reply Shelf::favorites_add(const std::vector<uint64_t>& tracks)
{
    std::shared_ptr<const View> v = current();
    TreeEdit* e = nullptr;
    int mode = fav_card(*v, e);
    if (mode == -2)
        return w::Reply::failed(w::Fault::Refused, kNoWrite, kNoWriteHint);
    if (mode < 0)
        return w::Reply::failed(w::Fault::State, kFavUnread);
    if (mode > 0) {
        std::vector<uint32_t> rows;
        for (uint64_t id : tracks)
            if (v->track_of(id) != fd::kNone)
                rows.push_back(v->track_of(id));
        int n = e->d.add(v->snap(), rows, true, true);
        if (n > 0)
            fav_edited(*e, *v);
        return w::Reply::of_id(int64_t(std::max(n, 0)));
    }
    std::lock_guard<std::mutex> l(mu_);
    std::vector<uint64_t> batch;
    for (uint64_t t : tracks)
        if (std::find(live_.favorites.begin(), live_.favorites.end(), t) == live_.favorites.end() &&
            std::find(batch.begin(), batch.end(), t) == batch.end())
            batch.push_back(t);
    if (batch.empty())
        return w::Reply::of_id(0);
    shared_.reset();
    live_.favorites.insert(live_.favorites.begin(), batch.begin(), batch.end());
    live_.fav_rev++;
    save_favorites();
    return w::Reply::of_id(int64_t(batch.size()));
}

w::Reply Shelf::favorites_remove(int32_t index, int64_t revision)
{
    std::shared_ptr<const View> v = current();
    TreeEdit* e = nullptr;
    int mode = fav_card(*v, e);
    if (mode == -2)
        return w::Reply::failed(w::Fault::Refused, kNoWrite, kNoWriteHint);
    if (mode < 0)
        return w::Reply::failed(w::Fault::State, kFavUnread);
    if (mode > 0) {
        {
            std::lock_guard<std::mutex> l(mu_);
            if (live_.fav_rev != revision)
                return w::Reply::stale(revision);
        }
        const std::vector<uint32_t>& at = e->d.list.tracks;
        if (index >= 0 && size_t(index) < at.size() && e->d.remove_row(size_t(index), at[size_t(index)]))
            fav_edited(*e, *v);
        return w::Reply::done();
    }
    std::lock_guard<std::mutex> l(mu_);
    if (live_.fav_rev != revision)
        return w::Reply::stale(revision);
    std::vector<size_t> at;
    for (size_t i = 0; i < live_.favorites.size(); i++)
        if (v->track_of(live_.favorites[i]) != fd::kNone)
            at.push_back(i);
    if (index < 0 || size_t(index) >= at.size())
        return w::Reply::done();
    shared_.reset();
    live_.favorites.erase(live_.favorites.begin() + long(at[size_t(index)]));
    live_.fav_rev++;
    save_favorites();
    return w::Reply::done();
}

w::Reply Shelf::favorites_move(int32_t from, int32_t to, int64_t revision)
{
    std::shared_ptr<const View> v = current();
    TreeEdit* e = nullptr;
    int mode = fav_card(*v, e);
    if (mode == -2)
        return w::Reply::failed(w::Fault::Refused, kNoWrite, kNoWriteHint);
    if (mode < 0)
        return w::Reply::failed(w::Fault::State, kFavUnread);
    if (mode > 0) {
        {
            std::lock_guard<std::mutex> l(mu_);
            if (live_.fav_rev != revision)
                return w::Reply::stale(revision);
        }
        size_t n = e->d.list.tracks.size();
        if (from < 0 || to < 0 || size_t(from) >= n || size_t(to) >= n || from == to)
            return w::Reply::done();
        uint32_t track = e->d.list.tracks[size_t(from)];
        int d = to > from ? 1 : -1;
        long row = from;
        bool moved = false;
        while (row != to) {
            long next = e->d.move_row(size_t(row), track, d);
            if (next < 0)
                break;
            moved = true;
            row = next;
            if ((d > 0 && row > to) || (d < 0 && row < to))
                break;
        }
        if (moved)
            fav_edited(*e, *v);
        return w::Reply::done();
    }
    std::lock_guard<std::mutex> l(mu_);
    if (live_.fav_rev != revision)
        return w::Reply::stale(revision);
    std::vector<size_t> at;
    for (size_t i = 0; i < live_.favorites.size(); i++)
        if (v->track_of(live_.favorites[i]) != fd::kNone)
            at.push_back(i);
    if (from < 0 || to < 0 || size_t(from) >= at.size() || size_t(to) >= at.size() || from == to)
        return w::Reply::done();
    shared_.reset();
    std::vector<uint64_t> shown;
    for (size_t i : at)
        shown.push_back(live_.favorites[i]);
    uint64_t moved = shown[size_t(from)];
    shown.erase(shown.begin() + from);
    shown.insert(shown.begin() + to, moved);
    for (size_t k = 0; k < at.size(); k++)
        live_.favorites[at[k]] = shown[k];
    live_.fav_rev++;
    save_favorites();
    return w::Reply::done();
}

w::Reply Shelf::create_list(const std::vector<uint64_t>& tracks)
{
    if (tracks.empty())
        return w::Reply::of_flag(false);
    std::shared_ptr<const View> v = current();
    std::string root = writer_ ? card_root() : "";
    if (root.empty())
        return w::Reply::failed(w::Fault::Refused, kNoWrite, kNoWriteHint);
    if (edit_snap_ != v->snap_ptr())
        merge_trees(*v);
    std::string dir = root + "/" + fd::dir_of(fd::kFavoritesFile), source;
    std::vector<std::string> used = list_folds();
    for (int n = 1; n < kCardNames && source.empty(); n++) {
        std::string name = kListName + std::to_string(n), at = dir + "/" + name + ".m3u8", k = fd::m3u_fold(at);
        if (std::find(used.begin(), used.end(), fd::m3u_fold(name)) == used.end() && !edits_.count(k) &&
            !writing_.count(k) && !live_.aliases.count(int64_t(tree_list_id(at))) && writer_->claim(at))
            source = at;
    }
    if (source.empty())
        return w::Reply::failed(w::Fault::Busy, "");
    std::vector<uint32_t> rows;
    for (uint64_t id : tracks) {
        uint32_t t = v->track_of(id);
        if (t != fd::kNone)
            rows.push_back(t);
    }
    TreeEdit e;
    edit_init(e.d, source);
    if (e.d.add(v->snap(), rows, false, false) <= 0) {
        writer_->reserve(source, false);
        return w::Reply::of_flag(false);
    }
    e.d.resolve(edit_snap_.get(), c_.dir + "/" + kLibDir, not_read_);
    e.made = true;
    e.dirty = true;
    {
        std::lock_guard<std::mutex> l(mu_);
        shared_.reset();
        e.rev = ++live_.lists_rev;
        save_lists();
    }
    TreeEdit& m = edits_[fd::m3u_fold(source)] = std::move(e);
    save_edit(m);
    card_put(m);
    merge_trees(*v);
    return w::Reply::of_id(int64_t(tree_list_id(source)));
}

w::Reply Shelf::list_add(int64_t id, const std::vector<uint64_t>& tracks)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        for (UserList& u : live_.lists)
            if (u.id == id) {
                if (tracks.empty())
                    return w::Reply::done();
                shared_.reset();
                u.tracks.insert(u.tracks.end(), tracks.begin(), tracks.end());
                u.rev = ++live_.lists_rev;
                save_lists();
                return w::Reply::done();
            }
    }
    std::shared_ptr<const View> v = current();
    TreeAt t;
    if (!tree_at(*v, id, t))
        return w::Reply::done();
    if (!tree_writable(t.source))
        return w::Reply::failed(w::Fault::Refused, "");
    if (!root_writes(t.source))
        return w::Reply::failed(w::Fault::Refused, kNoWrite, kNoWriteHint);
    if (tracks.empty())
        return w::Reply::done();
    bool unread = false;
    TreeEdit* e = tree_edit(*v, t.source, unread);
    if (!e)
        return unread ? w::Reply::failed(w::Fault::State, kListUnread) : w::Reply::done();
    std::vector<uint32_t> rows;
    for (uint64_t k : tracks) {
        uint32_t r = v->track_of(k);
        if (r != fd::kNone)
            rows.push_back(r);
    }
    if (e->d.add(v->snap(), rows, false, false) > 0)
        tree_edited(*e, *v);
    return w::Reply::done();
}

w::Reply Shelf::list_remove(int64_t id, int32_t index, int64_t revision)
{
    std::shared_ptr<const View> v = current();
    int64_t base = int64_t(v->gen()) << kListShift;
    {
        std::lock_guard<std::mutex> l(mu_);
        for (UserList& u : live_.lists)
            if (u.id == id) {
                if ((base | u.rev) != revision)
                    return w::Reply::stale(revision);
                std::vector<size_t> at;
                for (size_t i = 0; i < u.tracks.size(); i++)
                    if (v->track_of(u.tracks[i]) != fd::kNone)
                        at.push_back(i);
                if (index < 0 || size_t(index) >= at.size())
                    return w::Reply::done();
                shared_.reset();
                u.tracks.erase(u.tracks.begin() + long(at[size_t(index)]));
                u.rev = ++live_.lists_rev;
                save_lists();
                return w::Reply::done();
            }
    }
    TreeAt t;
    if (!tree_at(*v, id, t))
        return w::Reply::done();
    if (!tree_writable(t.source))
        return w::Reply::failed(w::Fault::Refused, "");
    if (!root_writes(t.source))
        return w::Reply::failed(w::Fault::Refused, kNoWrite, kNoWriteHint);
    if ((base | t.rev) != revision)
        return w::Reply::stale(revision);
    if (index < 0 || size_t(index) >= t.tracks.size())
        return w::Reply::done();
    bool unread = false;
    TreeEdit* e = tree_edit(*v, t.source, unread);
    if (!e)
        return unread ? w::Reply::failed(w::Fault::State, kListUnread) : w::Reply::done();
    if (e->d.remove_row(size_t(index), t.tracks[size_t(index)]))
        tree_edited(*e, *v);
    return w::Reply::done();
}

w::Reply Shelf::list_move(int64_t id, int32_t from, int32_t to, int64_t revision)
{
    std::shared_ptr<const View> v = current();
    int64_t base = int64_t(v->gen()) << kListShift;
    {
        std::lock_guard<std::mutex> l(mu_);
        for (UserList& u : live_.lists)
            if (u.id == id) {
                if ((base | u.rev) != revision)
                    return w::Reply::stale(revision);
                std::vector<size_t> at;
                for (size_t i = 0; i < u.tracks.size(); i++)
                    if (v->track_of(u.tracks[i]) != fd::kNone)
                        at.push_back(i);
                if (from < 0 || to < 0 || size_t(from) >= at.size() || size_t(to) >= at.size() || from == to)
                    return w::Reply::done();
                shared_.reset();
                std::vector<uint64_t> shown;
                for (size_t i : at)
                    shown.push_back(u.tracks[i]);
                uint64_t moved = shown[size_t(from)];
                shown.erase(shown.begin() + from);
                shown.insert(shown.begin() + to, moved);
                for (size_t k = 0; k < at.size(); k++)
                    u.tracks[at[k]] = shown[k];
                u.rev = ++live_.lists_rev;
                save_lists();
                return w::Reply::done();
            }
    }
    TreeAt t;
    if (!tree_at(*v, id, t))
        return w::Reply::done();
    if (!tree_writable(t.source))
        return w::Reply::failed(w::Fault::Refused, "");
    if (!root_writes(t.source))
        return w::Reply::failed(w::Fault::Refused, kNoWrite, kNoWriteHint);
    if ((base | t.rev) != revision)
        return w::Reply::stale(revision);
    if (from < 0 || to < 0 || size_t(from) >= t.tracks.size() || size_t(to) >= t.tracks.size() || from == to)
        return w::Reply::done();
    bool unread = false;
    TreeEdit* e = tree_edit(*v, t.source, unread);
    if (!e)
        return unread ? w::Reply::failed(w::Fault::State, kListUnread) : w::Reply::done();
    uint32_t track = t.tracks[size_t(from)];
    int d = to > from ? 1 : -1;
    long row = from;
    bool moved = false;
    while (row != to) {
        long next = e->d.move_row(size_t(row), track, d);
        if (next < 0)
            break;
        moved = true;
        row = next;
        if ((d > 0 && row > to) || (d < 0 && row < to))
            break;
    }
    if (moved)
        tree_edited(*e, *v);
    return w::Reply::done();
}

w::Reply Shelf::delete_list(int64_t id, bool* gone)
{
    *gone = false;
    {
        std::lock_guard<std::mutex> l(mu_);
        auto it = std::find_if(live_.lists.begin(), live_.lists.end(), [&](const UserList& u) { return u.id == id; });
        if (it != live_.lists.end()) {
            shared_.reset();
            live_.lists.erase(it);
            live_.lists_rev++;
            save_lists();
            renames_.erase(id);
            *gone = true;
            return w::Reply::done();
        }
    }
    std::shared_ptr<const View> v = current();
    TreeAt t;
    if (!tree_at(*v, id, t))
        return w::Reply::done();
    if (!tree_writable(t.source))
        return w::Reply::failed(w::Fault::Refused, "");
    if (!root_writes(t.source))
        return w::Reply::failed(w::Fault::Refused, kNoWrite, kNoWriteHint);
    std::string key = fd::m3u_fold(t.source);
    bool had = edits_.count(key) != 0;
    TreeEdit& e = edits_[key];
    if (!had) {
        edit_init(e.d, t.source);
        e.bare = true;
    }
    e.gone = true;
    e.d.doc = fd::M3u{};
    e.d.index();
    tree_edited(e, *v);
    renames_.erase(id);
    *gone = true;
    return w::Reply::done();
}

w::Reply Shelf::rename_list(int64_t id, const std::string& name)
{
    std::shared_ptr<const View> v = current();
    std::string from, shown;
    std::vector<uint32_t> tracks;
    {
        std::lock_guard<std::mutex> l(mu_);
        const fd::PlaylistSet* set = tree_lists(*v, live_);
        auto u = live_.lists.end();
        const UserList* me = nullptr;
        const fd::Playlist* tree = nullptr;
        for (int64_t want : {id, aliased(live_, id)}) {
            u = std::find_if(live_.lists.begin(), live_.lists.end(),
                             [want](const UserList& x) { return x.id == want; });
            me = u != live_.lists.end() ? &*u : nullptr;
            if (!me && set)
                for (const fd::Playlist& p : set->lists)
                    if (int64_t(tree_list_id(p.source)) == want && !tree_favorites(p.source)) {
                        tree = &p;
                        break;
                    }
            if (me || tree) {
                id = want;
                break;
            }
        }
        if (!me && !tree)
            return w::Reply::renamed(w::Renamed::Gone);
        if (tree && !tree_writable(tree->source))
            return w::Reply::failed(w::Fault::Refused, "");
        if (name == (me ? me->name : shown_name(live_, *tree)))
            return w::Reply::renamed(w::Renamed::Done);
        if (!list_name_ok(name))
            return w::Reply::renamed(w::Renamed::NameNotAllowed);
        std::string f = fd::m3u_fold(name);
        for (const UserList& o : live_.lists)
            if (&o != me && fd::m3u_fold(o.name) == f)
                return w::Reply::renamed(w::Renamed::NameTaken);
        if (set)
            for (const fd::Playlist& p : set->lists)
                if (&p != tree && !tree_favorites(p.source) && fd::m3u_fold(shown_name(live_, p)) == f)
                    return w::Reply::renamed(w::Renamed::NameTaken);
        std::string source = tree ? tree->source : fd::dir_of(fd::kFavoritesFile) + "/" + me->name + ".m3u8";
        if (favorites_name(source, name))
            return w::Reply::renamed(w::Renamed::NameTaken);
        if (me) {
            shared_.reset();
            live_.lists_rev++;
            u->name = name;
            u->rev = live_.lists_rev;
            renames_[id] = {kListsFile, save_lists(), name, false};
            return w::Reply::renamed(w::Renamed::Done);
        }
        from = source;
        shown = shown_name(live_, *tree);
        tracks = tree->tracks;
    }
    return move_list(*v, id, from, name, shown, tracks, false);
}

w::Reply Shelf::move_list(const View& at_view, int64_t id, const std::string& from, const std::string& name,
                          const std::string& shown, const std::vector<uint32_t>& tracks, bool quiet)
{
    const View* v = &at_view;
    std::string fk = fd::m3u_fold(from);
    if (writer_ && !root_writes(from))
        return w::Reply::failed(w::Fault::Refused, kNoWrite, kNoWriteHint);
    if (!writer_)
        return w::Reply::failed(w::Fault::Refused, "");
    if (writing_.count(fk))
        return w::Reply::failed(w::Fault::Busy, "");
    if (edit_snap_ != v->snap_ptr())
        merge_trees(*v);
    auto at = edits_.find(fk);
    if (at != edits_.end() && at->second.gone)
        return w::Reply::renamed(w::Renamed::Gone);
    if (at != edits_.end() && !at->second.from.empty()) {
        card_put(at->second);
        return w::Reply::failed(w::Fault::Busy, "");
    }
    std::string base = fd::base_of(from);
    std::string to = from.substr(0, from.size() - base.size()) + name + base.substr(base.rfind('.'));
    std::string tk = fd::m3u_fold(to);
    if (tk != fk && (edits_.count(tk) || writing_.count(tk) || writer_->held(to)))
        return w::Reply::renamed(w::Renamed::NameTaken);
    writer_->reserve(to, true);
    writer_->reserve(from, true);
    TreeEdit moved;
    if (at != edits_.end()) {
        moved = at->second;
    } else {
        edit_init(moved.d, from);
        moved.d.list.tracks = tracks;
        moved.fetch = true;
    }
    moved.d.list.source = to;
    moved.d.list.name = name;
    moved.from = from;
    moved.shown = shown;
    moved.quiet = quiet;
    {
        std::lock_guard<std::mutex> l(mu_);
        shared_.reset();
        moved.rev = ++live_.lists_rev;
        live_.list_names.erase(fk);
        save_lists();
        save_names();
    }
    renames_.erase(id);
    CardJob j;
    j.op = CardOp::Move;
    j.source = from;
    j.to = to;
    j.stem = shown;
    j.tag = quiet ? 1 : 0;
    j.base = moved.base;
    int64_t rev = moved.rev;
    save_edit(edits_[tk] = std::move(moved));
    if (fk != tk) {
        TreeEdit tomb;
        edit_init(tomb.d, from);
        tomb.gone = true;
        tomb.rev = rev;
        save_edit(edits_[fk] = std::move(tomb));
    }
    card_job(std::move(j));
    merge_trees(*v);
    return w::Reply::renamed(w::Renamed::Done);
}

void Shelf::set_offset(int64_t track, int32_t ms)
{
    std::lock_guard<std::mutex> l(mu_);
    shared_.reset();
    auto& o = live_.offsets;
    o.erase(std::remove_if(o.begin(), o.end(), [&](const auto& p) { return p.first == uint64_t(track); }), o.end());
    if (ms != 0)
        o.push_back({uint64_t(track), ms});
    if (o.size() > kOffsetsCap)
        o.erase(o.begin());
    save_offsets();
}

void Shelf::log_append(fd::PlayEntry e)
{
    {
        std::lock_guard<std::mutex> l(log_mu_);
        log_.append(std::move(e));
    }
    std::lock_guard<std::mutex> l(mu_);
    shared_.reset();
    live_.qp_rev++;
    save_pins();
}

void Shelf::log_tick(int64_t now_ms)
{
    std::lock_guard<std::mutex> l(log_mu_);
    log_.tick(now_ms);
}

void Shelf::flush_same()
{
    std::vector<uint8_t> b;
    if (same_->take(b))
        write_store(persist_, c_.dir + "/" + kSameFile, std::move(b));
}

std::vector<std::string> Shelf::list_tick()
{
    std::vector<std::string> out;
    if (card_tick(out))
        merge_trees(*current());
    migrate_lists();
    migrate_names();
    fav_tick();
    if (!persist_ || !list_waiting())
        return out;
    uint64_t low = persist_->done_below();
    std::vector<uint64_t> seqs;
    for (const ListWait& lw : list_waits_)
        seqs.push_back(lw.seq);
    for (const auto& r : renames_)
        if (!r.second.failed)
            seqs.push_back(r.second.seq);
    std::vector<uint64_t> bad = persist_->take_failed(seqs);
    for (auto it = list_waits_.begin(); it != list_waits_.end();) {
        bool fail = std::find(bad.begin(), bad.end(), it->seq) != bad.end();
        if (!fail && it->seq >= low) {
            ++it;
            continue;
        }
        if (fail)
            list_failed_.insert(it->key);
        it = list_waits_.erase(it);
    }
    for (auto it = renames_.begin(); it != renames_.end();) {
        RenameWait& r = it->second;
        r.failed = r.failed || std::find(bad.begin(), bad.end(), r.seq) != bad.end();
        bool left = std::any_of(list_waits_.begin(), list_waits_.end(),
                                [&r](const ListWait& lw) { return lw.key == r.key; });
        it = r.failed || left ? std::next(it) : renames_.erase(it);
    }
    bool trees = false;
    std::map<std::string, bool> reread;
    for (auto it = list_failed_.begin(); it != list_failed_.end();) {
        const std::string& key = *it;
        if (std::any_of(list_waits_.begin(), list_waits_.end(), [&key](const ListWait& lw) { return lw.key == key; })) {
            ++it;
            continue;
        }
        if (key == kListsFile) {
            std::string path = c_.dir + "/" + kListsFile;
            int64_t rev = 0, next = 0;
            std::vector<UserList> lists;
            bool read = read_lists(path, rev, next, lists) || absent(path);
            fd::log_info("funeplayer: playlist write failed, reread%s\n", read ? "" : " failed");
            if (read) {
                std::lock_guard<std::mutex> l(mu_);
                shared_.reset();
                live_.lists_rev = std::max(live_.lists_rev, rev) + 1;
                live_.next_list = std::max(live_.next_list, next);
                for (UserList& u : lists)
                    u.rev = live_.lists_rev;
                live_.lists = std::move(lists);
            }
            reread[key] = read;
        } else if (key == kNamesFile) {
            std::string path = c_.dir + "/" + kNamesFile;
            std::map<std::string, ListName> names;
            bool read = read_names(path, names) || absent(path);
            fd::log_info("funeplayer: playlist write failed, reread%s\n", read ? "" : " failed");
            if (read) {
                std::lock_guard<std::mutex> l(mu_);
                shared_.reset();
                live_.lists_rev++;
                live_.list_names = std::move(names);
                trees = true;
            }
            reread[key] = read;
        } else if (key == kFavoritesFile) {
            std::string path = c_.dir + "/" + kFavoritesFile;
            int64_t rev = 0;
            std::vector<uint64_t> favorites;
            bool read = read_favorites(path, rev, favorites) || absent(path);
            fd::log_info("funeplayer: favorites write failed, reread%s\n", read ? "" : " failed");
            if (read) {
                std::lock_guard<std::mutex> l(mu_);
                shared_.reset();
                live_.fav_rev = std::max(live_.fav_rev, rev) + 1;
                live_.favorites = std::move(favorites);
            }
        } else {
            auto e = edits_.find(key);
            if (e != edits_.end()) {
                std::string path = edit_path(e->second.d.list.source);
                TreeEdit kept;
                bool stored = read_edit(path, kept);
                bool read = stored || absent(path);
                fd::log_info("funeplayer: playlist write failed, reread%s\n", read ? "" : " failed");
                if (stored && !kept.gone)
                    resolve_doc(kept.d);
                if (read) {
                    std::lock_guard<std::mutex> l(mu_);
                    shared_.reset();
                    kept.rev = ++live_.lists_rev;
                    if (stored)
                        e->second = std::move(kept);
                    else
                        edits_.erase(e);
                    trees = true;
                }
            }
        }
        it = list_failed_.erase(it);
    }
    if (trees)
        merge_trees(*current());
    if (reread.empty())
        return out;
    std::shared_ptr<const View> v = current();
    std::lock_guard<std::mutex> l(mu_);
    const fd::PlaylistSet* set = tree_lists(*v, live_);
    for (auto it = renames_.begin(); it != renames_.end();) {
        const RenameWait& r = it->second;
        auto f = reread.find(r.key);
        if (!r.failed || f == reread.end()) {
            ++it;
            continue;
        }
        const std::string* shown = nullptr;
        if (f->second && r.key == kListsFile) {
            for (const UserList& u : live_.lists)
                if (u.id == it->first)
                    shown = &u.name;
        } else if (f->second && set) {
            for (const fd::Playlist& p : set->lists)
                if (int64_t(tree_list_id(p.source)) == it->first && !tree_favorites(p.source))
                    shown = &shown_name(live_, p);
        }
        if (shown && *shown != r.name)
            out.push_back(*shown);
        it = renames_.erase(it);
    }
    return out;
}

void Shelf::plays(int64_t log, int64_t after, w::Plays& out) const
{
    std::lock_guard<std::mutex> l(log_mu_);
    out = w::Plays{};
    out.log = int64_t(log_.id());
    const std::deque<fd::PlayEntry>& es = log_.entries();
    size_t n = log_.served_count();
    out.more = n < es.size();
    int64_t from = log == out.log ? after : 0;
    for (size_t i = 0; i < n; i++) {
        const fd::PlayEntry& e = es[i];
        if (int64_t(e.seq) <= from)
            continue;
        w::Play p;
        p.seq = e.seq;
        if (e.timed)
            p.start_s = e.start_local_s;
        if (e.has_zone)
            p.zone_s = e.zone_s;
        p.dur_ms = e.dur_ms;
        p.track_no = e.track_no;
        p.title = e.title;
        p.artist = e.artist;
        p.album = e.album;
        p.album_artist = e.album_artist;
        p.artists = e.artists;
        p.mbids = e.mbids;
        out.plays.push_back(std::move(p));
    }
}

void Shelf::played(uint64_t id)
{
    std::lock_guard<std::mutex> l(mu_);
    auto& h = live_.history;
    if (!h.empty() && h.front() == id)
        return;
    shared_.reset();
    h.erase(std::remove(h.begin(), h.end(), id), h.end());
    h.insert(h.begin(), id);
    if (h.size() > kHistoryCap)
        h.resize(kHistoryCap);
    live_.qp_rev++;
    save_pins();
    save_history();
}

void Shelf::set_queue(QueueRows q)
{
    std::lock_guard<std::mutex> l(mu_);
    shared_.reset();
    live_.queue = std::move(q);
}

bool Shelf::list_rows(const View& v, const Live& s, int64_t id, Listed& out) const
{
    int64_t base = int64_t(v.gen()) << kListShift;
    for (int64_t want : {id, aliased(s, id)}) {
        for (const UserList& u : s.lists)
            if (u.id == want) {
                out.revision = base | u.rev;
                for (uint64_t t : u.tracks) {
                    uint32_t k = v.track_of(t);
                    if (k != fd::kNone)
                        out.rows.push_back(v.song_row(k));
                }
                return true;
            }
        if (const fd::PlaylistSet* set = tree_lists(v, s))
            for (size_t i = 0; i < set->lists.size(); i++)
                if (int64_t(tree_list_id(set->lists[i].source)) == want && !tree_favorites(set->lists[i].source)) {
                    auto r = s.tree_revs.find(set->lists[i].source);
                    out.revision = base | (set == s.trees.get() && r != s.tree_revs.end() ? r->second : 0);
                    for (uint32_t t : set->lists[i].tracks)
                        if (t < v.snap().tracks())
                            out.rows.push_back(v.song_row(t));
                    return true;
                }
    }
    out.revision = base | s.lists_rev;
    return false;
}

void Shelf::live_rows(const View& v, const Live& s, const w::Listing& l, Listed& out) const
{
    out.live = true;
    out.rows.clear();
    switch (l.tag) {
    case w::Listing::Queue:
        out.revision = s.queue.rev;
        for (uint64_t id : s.queue.ids) {
            uint32_t t = v.track_of(id);
            if (t != fd::kNone) {
                out.rows.push_back(v.song_row(t));
            } else {
                w::Row r;
                r.id = int64_t(id);
                out.rows.push_back(r);
            }
        }
        return;
    case w::Listing::Pins:
        out.revision = s.qp_rev;
        for (const PinRec& p : s.pins) {
            uint32_t at = fd::kNone;
            if (p.kind == w::Kind::Album && (at = v.album_of(p.id)) != fd::kNone)
                out.rows.push_back(v.album_row(at));
            else if (p.kind == w::Kind::Artist && (at = v.artist_of(p.id)) != fd::kNone)
                out.rows.push_back(v.artist_row(at));
            else if (p.kind == w::Kind::Song && (at = v.track_of(p.id)) != fd::kNone)
                out.rows.push_back(v.song_row(at));
        }
        return;
    case w::Listing::History: {
        out.revision = s.qp_rev;
        const fd::Snapshot& snap = v.snap();
        std::vector<uint32_t> books;
        for (uint64_t id : s.history) {
            if (out.rows.size() >= kHistoryRows)
                break;
            uint32_t t = v.track_of(id);
            if (t == fd::kNone)
                continue;
            uint32_t a = snap.track(t).album;
            bool book = fd::books_on() && a < snap.albums() && snap.book_album(a);
            if (book && std::find(books.begin(), books.end(), a) != books.end())
                continue;
            if (book)
                books.push_back(a);
            out.rows.push_back(book ? v.album_row(a) : v.song_row(t));
        }
        return;
    }
    case w::Listing::Favorites:
        out.revision = s.fav_rev;
        if (!s.fav_source.empty()) {
            if (const fd::Playlist* p = fav_list(v, tree_lists(v, s), s.fav_source))
                for (uint32_t t : p->tracks)
                    if (t < v.snap().tracks())
                        out.rows.push_back(v.song_row(t));
            return;
        }
        for (uint64_t id : s.favorites) {
            uint32_t t = v.track_of(id);
            if (t != fd::kNone)
                out.rows.push_back(v.song_row(t));
        }
        return;
    case w::Listing::Playlists: {
        out.revision = s.lists_rev;
        struct Keyed {
            std::string sort;
            const std::string* source;
            w::Row row;
        };
        std::vector<Keyed> keyed;
        auto add = [&](int64_t id, const std::string& name, int32_t count, bool writable, const std::string* source) {
            w::Row r;
            r.id = id;
            r.kind = w::Kind::Playlist;
            r.title = name;
            r.count = count;
            r.writable = writable;
            keyed.push_back({fd::section_key(name, false).sort, source, std::move(r)});
        };
        for (const UserList& u : s.lists) {
            int32_t n = 0;
            for (uint64_t t : u.tracks)
                n += v.track_of(t) != fd::kNone;
            add(u.id, u.name, n, true, nullptr);
        }
        if (const fd::PlaylistSet* set = tree_lists(v, s))
            for (const fd::Playlist& p : set->lists)
                if (!tree_favorites(p.source))
                    add(int64_t(tree_list_id(p.source)), shown_name(s, p), int32_t(p.tracks.size()),
                        tree_writable(p.source), &p.source);
        std::sort(keyed.begin(), keyed.end(), [](const Keyed& a, const Keyed& b) {
            if (int c = a.sort.compare(b.sort))
                return c < 0;
            if (a.source && b.source)
                return *a.source < *b.source;
            if (a.source || b.source)
                return a.source != nullptr;
            return a.row.id < b.row.id;
        });
        for (Keyed& k : keyed)
            out.rows.push_back(std::move(k.row));
        return;
    }
    case w::Listing::PlaylistTracks:
        list_rows(v, s, l.id, out);
        return;
    case w::Listing::Artists:
    case w::Listing::Albums:
    case w::Listing::Songs:
    case w::Listing::Genres:
    case w::Listing::ArtistAlbums:
    case w::Listing::ArtistTracks:
    case w::Listing::AlbumTracks:
    case w::Listing::GenreAlbums:
    case w::Listing::GenreTracks:
    case w::Listing::Folder:
    case w::Listing::FolderTracks:
    case w::Listing::Search:
    case w::Listing::NewAlbums:
    case w::Listing::Books:
        return;
    }
}

bool Shelf::list(const View& v, const Live& s, const w::Listing& l, Listed& out) const
{
    if (l.live()) {
        live_rows(v, s, l, out);
        return true;
    }
    out.live = false;
    out.revision = 0;
    return v.fixed(l, out.ents);
}

w::Row Shelf::row_at(const View& v, const Live& s, const Listed& l, size_t i) const
{
    return l.live ? l.rows[i] : v.row(l.ents[i], s.names);
}

uint8_t Shelf::section_at(const View& v, const Listed& l, size_t i) const
{
    if (!l.live)
        return v.section(l.ents[i]);
    return letter_of(l.rows[i].title, l.rows[i].kind == w::Kind::Artist);
}

ListingTracks Shelf::listing_tracks(uint32_t gen, const w::Listing& l, std::vector<uint32_t>& out,
                                    std::shared_ptr<const View>& at)
{
    out.clear();
    if (!l.live()) {
        if (!fixed_view(gen, at))
            return ListingTracks::Expired;
        if (l.tag == w::Listing::Genres || l.tag == w::Listing::NewAlbums)
            return ListingTracks::Refused;
        w::Listing f = l;
        if (f.tag == w::Listing::Folder)
            f.tag = w::Listing::FolderTracks;
        if (f.tag == w::Listing::ArtistAlbums)
            f.tag = w::Listing::ArtistTracks;
        if (f.tag == w::Listing::Search && !f.has_kind) {
            f.has_kind = true;
            f.kind = w::Kind::Song;
        }
        at->tracks(f, out);
        return ListingTracks::Ok;
    }
    if (l.tag == w::Listing::Playlists)
        return ListingTracks::Refused;
    at = current();
    std::shared_ptr<const Live> s;
    {
        std::lock_guard<std::mutex> lk(mu_);
        s = shared();
    }
    Listed rows;
    live_rows(*at, *s, l, rows);
    for (const w::Row& r : rows.rows) {
        uint32_t t = r.kind == w::Kind::Song ? at->track_of(uint64_t(r.id)) : fd::kNone;
        if (t != fd::kNone)
            out.push_back(t);
    }
    return ListingTracks::Ok;
}

ThroughList Shelf::through_list(const w::Listing& l, std::vector<uint32_t>& out, std::shared_ptr<const View>& at)
{
    out.clear();
    at = current();
    std::shared_ptr<const Live> s;
    {
        std::lock_guard<std::mutex> lk(mu_);
        s = shared();
    }
    if (l.tag == w::Listing::Favorites && !s->fav_source.empty()) {
        if (const fd::Playlist* p = fav_list(*at, tree_lists(*at, *s), s->fav_source))
            for (uint32_t t : p->tracks)
                if (t < at->snap().tracks())
                    out.push_back(t);
        return ThroughList::Ready;
    }
    if (l.tag == w::Listing::Favorites) {
        for (uint64_t id : s->favorites) {
            uint32_t t = at->track_of(id);
            if (t != fd::kNone)
                out.push_back(t);
        }
        return ThroughList::Ready;
    }
    for (int64_t want : {l.id, aliased(*s, l.id)}) {
        for (const UserList& u : s->lists)
            if (u.id == want) {
                for (uint64_t id : u.tracks) {
                    uint32_t t = at->track_of(id);
                    if (t != fd::kNone)
                        out.push_back(t);
                }
                return ThroughList::Ready;
            }
        if (const fd::PlaylistSet* set = tree_lists(*at, *s))
            for (const fd::Playlist& p : set->lists)
                if (int64_t(tree_list_id(p.source)) == want && !tree_favorites(p.source)) {
                    for (uint32_t t : p.tracks)
                        if (t < at->snap().tracks())
                            out.push_back(t);
                    return ThroughList::Ready;
                }
    }
    return at->lists() ? ThroughList::Gone : ThroughList::Wait;
}

namespace {

std::string stamp_text(int64_t ms, char open, char close)
{
    char b[40];
    snprintf(b, sizeof b, "%c%02lld:%02lld.%03lld%c", open, (long long)(ms / 60000), (long long)(ms / 1000 % 60),
             (long long)(ms % 1000), close);
    return b;
}

std::string utf8_text(std::string s)
{
    if (s.compare(0, 3, "\xEF\xBB\xBF") == 0)
        s.erase(0, 3);
    return fd::utf8_valid(s.data(), s.size()) ? std::move(s) : fd::latin1_to_utf8(s.data(), s.size());
}

}

std::string lrc_text(const std::vector<fd::LrcLine>& lines)
{
    std::string out;
    for (const fd::LrcLine& l : lines) {
        out += stamp_text(l.ms, '[', ']');
        size_t at = 0;
        for (const fd::LrcWord& w : l.words) {
            size_t b = std::max(at, std::min<size_t>(w.byte, l.text.size()));
            out.append(l.text, at, b - at);
            out += stamp_text(l.ms + w.ms, '<', '>');
            at = b;
        }
        out.append(l.text, at, std::string::npos);
        if (l.end_ms >= 0)
            out += stamp_text(l.ms + l.end_ms, '<', '>');
        out += '\n';
    }
    return out;
}

std::string Shelf::store_key(const View& v, uint32_t t, const std::string& rel) const
{
    const fd::LibTrack& tr = v.snap().track(t);
    uint16_t sub = fd::track_sub(tr);
    return sub ? fd::track_key(rel, sub) : rel;
}

int Shelf::lyric_put(int64_t track, const std::string& text)
{
    std::lock_guard<std::mutex> l(lyric_mu_);
    std::shared_ptr<const View> v = current();
    uint32_t t = v->track_of(uint64_t(track));
    std::string rel;
    if (t == fd::kNone || !v->path_of(t, rel))
        return int(fd::LrcCode::BadValue);
    std::string key = store_key(*v, t, rel);
    bool same = read_capped(fd::lrc_store_path(c_.dir, key)) == text;
    fd::LrcCode code = fd::lrc_store_put(c_.dir, key, text, fd::kLrcStoreCap, int64_t(time(nullptr)));
    if (code != fd::LrcCode::Ok || same)
        return int(code);
    bool hand = false;
    lyrics(*v, uint64_t(track), nullptr, &hand);
    if (!hand)
        set_offset(track, 0);
    return int(code);
}

int Shelf::lyric_pick(int64_t track, const std::string& text)
{
    std::lock_guard<std::mutex> l(lyric_mu_);
    std::shared_ptr<const View> v = current();
    uint32_t t = v->track_of(uint64_t(track));
    std::string rel;
    if (t == fd::kNone || !v->path_of(t, rel))
        return int(fd::LrcCode::BadValue);
    if (fd::lrc_parse(reinterpret_cast<const uint8_t*>(text.data()), text.size()).empty())
        return int(fd::LrcCode::BadValue);
    bool own = false;
    lyrics(*v, uint64_t(track), &own);
    if (own)
        return kLyricOwn;
    std::string base = c_.dir + "/" + kHandDir;
    std::string key = store_key(*v, t, rel);
    bool same = read_capped(fd::lrc_store_path(base, key)) == text;
    int64_t now = int64_t(time(nullptr));
    fd::LrcCode code = fd::lrc_store_put(base, key, text, fd::kLrcStoreCap, now);
    if (code == fd::LrcCode::Syllable) {
        code = fd::lrc_store_del(base, key);
        if (code == fd::LrcCode::Ok)
            code = fd::lrc_store_put(base, key, text, fd::kLrcStoreCap, now);
    }
    if (code == fd::LrcCode::Ok && !same)
        set_offset(track, 0);
    return int(code);
}

bool Shelf::lyric_picked(int64_t track) const
{
    bool hand = false;
    lyrics(*current(), uint64_t(track), nullptr, &hand);
    return hand;
}

int Shelf::lyric_del(int64_t track)
{
    std::lock_guard<std::mutex> l(lyric_mu_);
    std::shared_ptr<const View> v = current();
    uint32_t t = v->track_of(uint64_t(track));
    std::string rel;
    if (t == fd::kNone || !v->path_of(t, rel))
        return int(fd::LrcCode::BadValue);
    return int(fd::lrc_store_del(c_.dir, store_key(*v, t, rel)));
}

std::string Shelf::read_capped(const std::string& path) const
{
    int f = open_path(path);
    if (f < 0)
        return std::string();
    std::string out;
    struct stat sb;
    if (fstat(f, &sb) == 0 && sb.st_size > 0 && uint64_t(sb.st_size) <= fd::kLrcCap) {
        out.resize(size_t(sb.st_size));
        size_t got = 0;
        while (got < out.size()) {
            ssize_t n = ::read(f, &out[got], out.size() - got);
            if (n <= 0)
                break;
            got += size_t(n);
        }
        out.resize(got);
    }
    ::close(f);
    return out;
}

std::string Shelf::lyrics(const View& v, uint64_t id, bool* own, bool* hand) const
{
    if (own)
        *own = false;
    if (hand)
        *hand = false;
    uint32_t t = v.track_of(id);
    std::string rel;
    if (t == fd::kNone || !v.path_of(t, rel))
        return std::string();
    std::string found;
    auto take = [&found](std::string text) {
        std::vector<std::string> plain;
        std::vector<fd::LrcLine> lines = fd::lrc_parse(reinterpret_cast<const uint8_t*>(text.data()), text.size(), &plain);
        if (!lines.empty()) {
            found = utf8_text(std::move(text));
            return true;
        }
        if (found.empty() && !plain.empty())
            found = utf8_text(std::move(text));
        return false;
    };
    const fd::LibTrack& tr = v.snap().track(t);
    std::string key = store_key(v, t, rel);
    std::string beside = read_capped(v.tree() + "/" + fd::lrc_path(rel));
    std::string stored = read_capped(fd::lrc_store_path(c_.dir, key));
    auto copy = [&]() {
        if (!found.empty()) {
            if (own)
                *own = true;
        } else if (take(read_capped(fd::lrc_store_path(c_.dir + "/" + kHandDir, key)))) {
            if (hand)
                *hand = true;
            return found;
        }
        take(std::move(stored));
        return found;
    };
    if (fd::track_sub(tr)) {
        std::vector<std::string> plain;
        std::vector<fd::LrcLine> lines = fd::lrc_parse(reinterpret_cast<const uint8_t*>(beside.data()), beside.size(), &plain);
        if (std::any_of(lines.begin(), lines.end(), [&tr](const fd::LrcLine& l) {
                return l.ms >= tr.begin_ms && (tr.end_ms == 0 || l.ms < tr.end_ms);
            })) {
            if (own)
                *own = true;
            return lrc_text(fd::lyrics_span(lines, tr.begin_ms, tr.end_ms));
        }
        if (!plain.empty())
            found = utf8_text(std::move(beside));
        return copy();
    }
    if (take(std::move(beside))) {
        if (own)
            *own = true;
        return found;
    }
    int f = open_path(v.tree() + "/" + rel);
    std::vector<std::string> values;
    struct stat sb;
    if (f >= 0 && fstat(f, &sb) == 0)
        values = fd::read_lyrics(f, uint64_t(sb.st_size), fd::format_of(rel.c_str()));
    if (f >= 0)
        ::close(f);
    for (std::string& value : values)
        if (take(std::move(value))) {
            if (own)
                *own = true;
            return found;
        }
    return copy();
}

std::shared_ptr<const Shelf::Live> Shelf::shared() const
{
    if (!shared_)
        shared_ = std::make_shared<const Live>(live_);
    return shared_;
}

int Shelf::open_path(const std::string& path) const
{
#ifdef SF_DATALESS
    if (dataless_at(path)) {
        errno = kDataless;
        return -1;
    }
#endif
    if (c_.open && path.compare(0, c_.tree.size(), c_.tree) == 0 && c_.tree != "/")
        return c_.open(path);
    return ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
}

bool Shelf::answer(uint32_t gen, const w::Query& q, w::Answer& out)
{
    out = w::Answer{};
    bool listed = q.tag == w::Query::Rows || q.tag == w::Query::Sections || q.tag == w::Query::Jump ||
                  q.tag == w::Query::IndexOf;
    bool fixed = q.tag == w::Query::Info || q.tag == w::Query::Ids || q.tag == w::Query::ArtOf ||
                 q.tag == w::Query::DeleteOffer || q.tag == w::Query::Artist || q.tag == w::Query::ChapterOffer ||
                 (listed && !q.listing.live());
    std::shared_ptr<const View> v;
    if (fixed) {
        if (!fixed_view(gen, v))
            return false;
    } else {
        v = current();
    }
    std::shared_ptr<const Live> shown;
    {
        std::lock_guard<std::mutex> l(mu_);
        if (q.tag == w::Query::Pinned) {
            out.tag = w::Answer::Flag;
            out.flag = std::any_of(live_.pins.begin(), live_.pins.end(),
                                   [&](const PinRec& p) { return p.kind == q.kind && p.id == uint64_t(q.id); });
            return true;
        }
        if (q.tag == w::Query::Favorite && !live_.fav_source.empty()) {
            out.tag = w::Answer::Flag;
            uint32_t t = v->track_of(uint64_t(q.id));
            const fd::Playlist* p = fav_list(*v, tree_lists(*v, live_), live_.fav_source);
            out.flag = t != fd::kNone && p && std::find(p->tracks.begin(), p->tracks.end(), t) != p->tracks.end();
            return true;
        }
        if (q.tag == w::Query::Favorite) {
            out.tag = w::Answer::Flag;
            out.flag = std::find(live_.favorites.begin(), live_.favorites.end(), uint64_t(q.id)) !=
                       live_.favorites.end();
            return true;
        }
        if (q.tag == w::Query::Offset) {
            out.tag = w::Answer::Number;
            for (const auto& p : live_.offsets)
                if (p.first == uint64_t(q.id))
                    out.number = p.second;
            return true;
        }
        shown = shared();
    }
    const Live& s = *shown;
    switch (q.tag) {
    case w::Query::Rows:
    case w::Query::Jump: {
        Listed l;
        list(*v, s, q.listing, l);
        int32_t total = int32_t(l.size());
        int32_t from = std::clamp(q.offset, 0, total);
        if (q.tag == w::Query::Jump) {
            std::vector<uint8_t> sec(l.size());
            for (size_t i = 0; i < l.size(); i++)
                sec[i] = section_at(*v, l, i);
            from = section_first(sec, q.letter);
        }
        int32_t to = int32_t(std::min<int64_t>(int64_t(from) + std::max(0, q.count), total));
        w::Page p;
        p.generation = v->gen();
        p.offset = from;
        p.total = total;
        p.revision = l.revision;
        for (int32_t i = from; i < to; i++)
            p.rows.push_back(row_at(*v, s, l, size_t(i)));
        out.tag = w::Answer::Paged;
        out.page = std::move(p);
        return true;
    }
    case w::Query::Sections: {
        Listed l;
        list(*v, s, q.listing, l);
        out.tag = w::Answer::Bytes;
        for (size_t i = 0; i < l.size(); i++)
            out.bytes.push_back(section_at(*v, l, i));
        return true;
    }
    case w::Query::IndexOf: {
        Listed l;
        list(*v, s, q.listing, l);
        out.tag = w::Answer::Index;
        for (size_t i = 0; i < l.size(); i++) {
            w::Kind k = l.live ? l.rows[i].kind : l.ents[i].kind;
            if (k != q.kind)
                continue;
            int64_t id = l.live ? l.rows[i].id : int64_t(v->ent_id(l.ents[i]));
            if (id == q.id) {
                out.index = int32_t(i);
                break;
            }
        }
        return true;
    }
    case w::Query::Info: {
        out.tag = w::Answer::Info;
        w::TrackInfo info;
        if (v->track_info(uint64_t(q.id), s.names, info))
            out.info = std::move(info);
        return true;
    }
    case w::Query::Ids: {
        out.tag = w::Answer::Ids;
        w::TrackIds ids;
        if (v->track_ids(uint64_t(q.id), ids))
            out.ids = std::move(ids);
        return true;
    }
    case w::Query::Artist: {
        out.tag = w::Answer::Artist;
        uint32_t r = v->artist_of(uint64_t(q.id));
        if (r != fd::kNone)
            out.row = v->artist_row(r);
        return true;
    }
    case w::Query::ArtOf: {
        out.tag = w::Answer::Art;
        uint32_t t = v->track_of(uint64_t(q.id));
        if (t != fd::kNone)
            out.art = v->art_of_track(t);
        return true;
    }
    case w::Query::LyricText: {
        out.tag = w::Answer::Text;
        std::string text = lyrics(*v, uint64_t(q.id), &out.own);
        if (!text.empty())
            out.text = std::move(text);
        return true;
    }
    case w::Query::DeleteOffer: {
        out.tag = w::Answer::Offer;
        w::DeleteOffer o;
        if (v->delete_offer(uint64_t(q.id), o))
            out.offer = o;
        return true;
    }
    case w::Query::ChapterOffer: {
        out.tag = w::Answer::Offer;
        w::DeleteOffer o;
        if (v->chapter_offer(uint64_t(q.id), o))
            out.offer = o;
        return true;
    }
    case w::Query::Pinned:
    case w::Query::Favorite:
    case w::Query::Offset:
        return true;
    case w::Query::Deleting:
        return false;
    }
    return true;
}

bool Shelf::art(uint32_t gen, const w::ArtRef& ref, int max_side, ArtFd& out)
{
    out = ArtFd{};
    std::shared_ptr<const View> v;
    if (!fixed_view(gen, v))
        return false;
    uint32_t t = v->track_of(uint64_t(ref.track));
    fd::PathRec rec;
    if (t == fd::kNone || !v->snap().path(t, rec))
        return true;
    const fd::LibTrack& tr = v->snap().track(t);
    std::string path = v->tree() + "/" + rec.path;
    auto serve = [&](ArtFd pic, const std::string& key, const std::string& from) {
        std::string why;
        out = fit(pic, key, max_side, why);
        if (!why.empty())
            fd::log_info("funeplayer: art %lld at %d px from %s: %s\n", static_cast<long long>(ref.track), max_side,
                         from.c_str(), why.c_str());
        return true;
    };
    if (!ref.embedded) {
        w::Opt<w::ArtRef> own = tr.album < v->snap().albums() ? v->art_of_album(tr.album) : w::Opt<w::ArtRef>{};
        if (!own.on || own.v.embedded || own.v.name != ref.name || !cover_name(ref.name))
            return true;
        std::string cover = cover_path(fd::dir_of(path), ref.name);
        int f = open_path(cover);
        struct stat sb;
        if (f < 0)
            return true;
        if (fstat(f, &sb) != 0) {
            ::close(f);
            return true;
        }
        return serve(ArtFd{f, 0, int64_t(sb.st_size)}, art_key(cover, 0, int64_t(sb.st_size), sb), cover);
    }
    bool own = tr.art_kind && uint64_t(ref.offset) == tr.art_off && uint64_t(ref.length) == tr.art_len;
    bool album = false;
    if (!own && tr.album < v->snap().albums()) {
        const fd::LibAlbum& al = v->snap().album(tr.album);
        album = al.art_track == t && al.art_kind && uint64_t(ref.offset) == al.art_off &&
                uint64_t(ref.length) == al.art_len;
    }
    if (!own && !album)
        return true;
    w::Opt<w::ArtRef> alt = own ? v->art_of_album(tr.album) : w::Opt<w::ArtRef>{};
    bool check = alt.on && alt.v.embedded && uint64_t(alt.v.track) != tr.id &&
                 uint64_t(alt.v.length) == tr.art_len && v->snap().album(tr.album).art_kind == tr.art_kind;
    if (check && v->shares_album(t, &rec))
        return art(gen, alt.v, max_side, out);
    uint8_t kind = own ? tr.art_kind : v->snap().album(tr.album).art_kind;
    int f = open_path(path);
    if (f < 0)
        return true;
    struct stat sb;
    std::string key;
    if (fstat(f, &sb) == 0)
        key = art_key(path, ref.offset, ref.length, sb);
    auto learn = [&]() {
        std::string at;
        if (!v->path_of(v->snap().album(tr.album).art_track, at))
            return false;
        int g = open_path(v->tree() + "/" + at);
        if (g < 0)
            return false;
        bool same = same_picture(f, ref.offset, g, alt.v.offset, alt.v.length);
        ::close(g);
        if (same)
            same_->mark_same(same_pair(v->snap(), t, SameSide{tr.id, rec.mtime, rec.size}));
        return same;
    };
    ArtFd pic{f, ref.offset, ref.length};
    if (kind == uint8_t(fd::ArtKind::Ogg)) {
        pic = ArtFd{};
        if (!key.empty() && pics_.open(key, pic) < 0) {
            if (check && learn()) {
                ::close(f);
                return art(gen, alt.v, max_side, out);
            }
            std::vector<uint8_t> b;
            if (fd::ogg_picture(f, uint64_t(sb.st_size), b) && !b.empty() && b.size() <= kPictureCap)
                pics_.serve(key, b, pic);
        }
        ::close(f);
        if (pic.fd < 0)
            return true;
    } else if (check) {
        ArtFd kept;
        if (!key.empty() && pics_.open(box_key(key, max_side), kept) >= 0) {
            ::close(f);
            out = kept;
            return true;
        }
        if (learn()) {
            ::close(f);
            return art(gen, alt.v, max_side, out);
        }
    }
    return serve(pic, key, path);
}

bool Shelf::photo_artists(uint32_t gen, bool by_track, int64_t track, const std::string& text, w::PhotoArtists& out)
{
    out = w::PhotoArtists{};
    std::vector<std::string> names, mbids;
    if (by_track) {
        std::shared_ptr<const View> v;
        if (!fixed_view(gen, v))
            return false;
        const fd::Snapshot& s = v->snap();
        uint32_t t = v->track_of(uint64_t(track));
        if (t != fd::kNone) {
            for (uint32_t k = s.track(t).artist_first; k < s.track_artists_end(t); k++)
                names.push_back(s.str(s.artist(s.track_artist(k)).name));
            mbids = mbids_of(s.str(s.track(t).mbid), names.size());
        }
    } else {
        names = fd::split_artists({text}, std::string());
    }
    std::vector<w::Root> rs = roots();
    std::vector<CardStore> stores;
    for (size_t i = 0; i < names.size(); i++) {
        w::PhotoArtist a;
        a.name = names[i];
        a.mbid = i < mbids.size() ? mbids[i] : std::string();
        uint64_t key = card_key(a.name);
        a.key = int64_t(key);
        CardFound f = card_.find(rs, key, stores);
        if (f.on) {
            const CardEntry& e = f.entry;
            a.card = w::PhotoCard{int64_t(e.root), int32_t(e.tier), e.size, e.mtime, int64_t(e.crc), e.fx, e.fy, e.name,
                                  e.source, e.credit};
        }
        a.skipped = f.skipped;
        out.artists.push_back(std::move(a));
    }
    for (const CardStore& c : stores)
        out.stores.push_back(w::PhotoStore{int64_t(c.root), c.word});
    return true;
}

void Shelf::photo_credits(w::PhotoCredits& out)
{
    out = w::PhotoCredits{};
    std::vector<CardStore> stores;
    for (const CardCredit& c : card_.credits(roots(), stores))
        out.rows.push_back(w::PhotoCredit{c.name, c.source, c.credit});
    for (const CardStore& c : stores)
        out.stores.push_back(w::PhotoStore{int64_t(c.root), c.word});
}

Shelf::Mark::~Mark()
{
    if (k.empty())
        return;
    {
        std::lock_guard<std::mutex> l(shelf->plain_mu_);
        shelf->scaling_.erase(k);
    }
    shelf->plain_cv_.notify_all();
}

bool Shelf::photo_kept(const std::string& id, uint32_t crc, int w, int h, ArtFd& out)
{
    return photos_.open(photo_key(id, crc, w, h), out) >= 0;
}

PhotoRes Shelf::stale_photo(const CardId& c, const std::string& id)
{
    {
        std::lock_guard<std::mutex> l(plain_mu_);
        if (std::find(stale_.begin(), stale_.end(), id) != stale_.end())
            return PhotoRes::Io;
        stale_.push_front(id);
        if (stale_.size() > kPlainKeep)
            stale_.pop_back();
    }
    card_.forget(c.root, c.key);
    return PhotoRes::Stale;
}

PhotoRes Shelf::refuse_photo(const CardId& c, const std::string& id, uint32_t crc, PhotoRes res, bool& marked)
{
    if (c.tier == CardTier::Source) {
        card_.set_failed(c.root, c.key, crc);
        marked = true;
    } else if (res == PhotoRes::Undecodable) {
        set_undecodable(id);
    }
    return res;
}

void Shelf::set_undecodable(const std::string& id)
{
    std::lock_guard<std::mutex> l(plain_mu_);
    undecodable_.push_front(id);
    if (undecodable_.size() > kPlainKeep)
        undecodable_.pop_back();
}

PhotoRes Shelf::photo(const std::string& id, uint32_t crc, int w, int h, ArtFd& out, bool& marked)
{
    out = ArtFd{};
    marked = false;
    CardId c;
    bool fetched = id.compare(0, sizeof kFetchId - 1, kFetchId) == 0;
    if (w <= 0 || h <= 0 || (!fetched && !card_id(id, c)))
        return PhotoRes::None;
    std::string k = photo_key(id, crc, w, h);
    {
        std::unique_lock<std::mutex> l(plain_mu_);
        if (std::find(undecodable_.begin(), undecodable_.end(), id) != undecodable_.end())
            return PhotoRes::Undecodable;
        ++art_waits_;
        plain_cv_.wait(l, [&]() { return !scaling_.count(k); });
        --art_waits_;
        scaling_.insert(k);
    }
    Mark mark{this, k};
    if (photos_.open(k, out) >= 0)
        return PhotoRes::Ok;
    if (fetched) {
        std::vector<uint8_t> b;
        PhotoRes res = c_.photo_fetched ? c_.photo_fetched(id, w, h, b) : PhotoRes::Error;
        if (res == PhotoRes::Ok)
            return photos_.serve(k, b, out) >= 0 ? PhotoRes::Ok : PhotoRes::Io;
        if (res == PhotoRes::Undecodable)
            set_undecodable(id);
        return res;
    }
    if (c.size > kSrcMaxBytes)
        return refuse_photo(c, id, crc, PhotoRes::Refused, marked);
    int f = -1;
    fd::TreeRes r = card_.open(roots(), c.root, card_file(c.tier, c.key), f);
    if (r.cls == fd::TreeErr::Gone)
        return stale_photo(c, id);
    if (r.cls != fd::TreeErr::Ok)
        return PhotoRes::Io;
    struct stat sb;
    if (fstat(f, &sb) != 0) {
        ::close(f);
        return PhotoRes::Io;
    }
    if (int64_t(sb.st_size) != c.size || (c.mtime != 0 && int64_t(sb.st_mtime) != c.mtime)) {
        ::close(f);
        return stale_photo(c, id);
    }
    int pw = 0, ph = 0;
    bool whole = picture_size(f, 0, int64_t(sb.st_size), pw, ph) && pw == w && ph == h;
    std::vector<uint8_t> b;
    PhotoRes res =
        c_.photo_card ? c_.photo_card(f, int64_t(sb.st_size), crc, c.fx, c.fy, w, h, whole, b) : PhotoRes::Error;
    ::close(f);
    if (res == PhotoRes::Ok)
        return photos_.serve(k, b, out) >= 0 ? PhotoRes::Ok : PhotoRes::Io;
    if (res == PhotoRes::Undecodable || res == PhotoRes::Refused)
        return refuse_photo(c, id, crc, res, marked);
    return res;
}

ArtFd Shelf::fit(ArtFd pic, const std::string& key, int max_side, std::string& why)
{
    why.clear();
    bool whole = pic.length >= 0 && pic.length <= int64_t(kPictureCap);
    auto none = [&pic]() {
        ::close(pic.fd);
        return ArtFd{};
    };
    int w = 0, h = 0;
    if (max_side <= 0 || !c_.scale) {
        if (whole)
            return pic;
        why = over_cap();
        return none();
    }
    if (whole && picture_size(pic.fd, pic.offset, pic.length, w, h) && std::min(w, h) <= max_side)
        return pic;
    std::string k = key.empty() ? std::string() : box_key(key, max_side);
    if (!k.empty()) {
        std::unique_lock<std::mutex> l(plain_mu_);
        ++art_waits_;
        plain_cv_.wait(l, [&]() { return !scaling_.count(k); });
        --art_waits_;
        auto it = std::find_if(plain_.begin(), plain_.end(),
                               [&](const std::pair<std::string, bool>& p) { return p.first == k; });
        if (it != plain_.end())
            return it->second && whole ? pic : none();
        scaling_.insert(k);
    }
    Mark mark{this, k};
    ArtFd s;
    if (!k.empty() && pics_.open(k, s) >= 0) {
        ::close(pic.fd);
        return s;
    }
    std::vector<uint8_t> b;
    Scaled r = c_.scale(pic.fd, pic.offset, pic.length, max_side, b);
    if (r == Scaled::Copy && b.empty())
        r = Scaled::Undecodable;
    bool served = r == Scaled::Copy && pics_.serve(k, b, s) >= 0;
    if (!k.empty() && (r == Scaled::Fits || r == Scaled::Undecodable)) {
        std::lock_guard<std::mutex> l(plain_mu_);
        plain_.emplace_front(k, r == Scaled::Fits);
        if (plain_.size() > kPlainKeep)
            plain_.pop_back();
    }
    if (served) {
        ::close(pic.fd);
        return s;
    }
    if (r == Scaled::Fits && whole)
        return pic;
    why = r == Scaled::Fits          ? over_cap()
          : r == Scaled::Undecodable ? "does not decode"
          : r == Scaled::Failed      ? "scale failed"
                                     : "copy not served";
    return none();
}

std::string ArtFiles::name_of(const std::string& key) const
{
    char b[kArtNameLen + 1];
    snprintf(b, sizeof b, "%016llx", (unsigned long long)fd::hash64(key));
    return b;
}

void ArtFiles::start()
{
    if (dir_.empty() || !fd::mkdirs(dir_))
        return;
    struct Found {
        std::string name;
        size_t size;
        int64_t used;
    };
    std::vector<Found> found;
    if (DIR* d = opendir(dir_.c_str())) {
        while (dirent* e = readdir(d)) {
            std::string n = e->d_name;
            if (n == "." || n == "..")
                continue;
            std::string p = dir_ + "/" + n;
            struct stat sb;
            bool ok = n.size() == kArtNameLen && n.find_first_not_of("0123456789abcdef") == std::string::npos &&
                      stat(p.c_str(), &sb) == 0 && S_ISREG(sb.st_mode);
            if (ok)
                found.push_back(
                    {n, size_t(sb.st_size), int64_t(sb.st_mtim.tv_sec) * 1000000000 + int64_t(sb.st_mtim.tv_nsec)});
            else
                unlink(p.c_str());
        }
        closedir(d);
    }
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.used > b.used; });
    std::lock_guard<std::mutex> l(mu_);
    for (const Found& f : found) {
        lru_.push_back({f.name, f.size});
        bytes_ += f.size;
    }
    prune();
}

int ArtFiles::open(const std::string& key, ArtFd& out)
{
    out = ArtFd{};
    if (dir_.empty() || key.size() > kArtKeyCap)
        return -1;
    std::string name = name_of(key);
    {
        std::lock_guard<std::mutex> l(mu_);
        auto it = std::find_if(lru_.begin(), lru_.end(), [&](const Entry& e) { return e.name == name; });
        if (it == lru_.end())
            return -1;
        lru_.splice(lru_.begin(), lru_, it);
    }
    int f = ::open((dir_ + "/" + name).c_str(), O_RDONLY | O_CLOEXEC);
    if (f < 0) {
        std::lock_guard<std::mutex> l(mu_);
        auto it = std::find_if(lru_.begin(), lru_.end(), [&](const Entry& e) { return e.name == name; });
        if (it != lru_.end()) {
            bytes_ -= it->size;
            lru_.erase(it);
        }
        return -1;
    }
    uint8_t h[4];
    struct stat sb;
    std::string k(key.size(), '\0');
    uint32_t n = 0;
    bool ok = read_at(f, 0, h, 4) && fstat(f, &sb) == 0;
    if (ok)
        n = uint32_t(h[0]) | uint32_t(h[1]) << 8 | uint32_t(h[2]) << 16 | uint32_t(h[3]) << 24;
    ok = ok && n == key.size() && int64_t(4) + int64_t(n) < int64_t(sb.st_size) &&
         read_at(f, 4, reinterpret_cast<uint8_t*>(&k[0]), n) && k == key;
    if (!ok) {
        ::close(f);
        return -1;
    }
    futimens(f, nullptr);
    out.fd = f;
    out.offset = int64_t(4) + int64_t(n);
    out.length = int64_t(sb.st_size) - out.offset;
    return f;
}

int ArtFiles::keep(const std::string& key, const std::vector<uint8_t>& pic, ArtFd& out)
{
    out = ArtFd{};
    if (dir_.empty() || key.empty() || key.size() > kArtKeyCap || pic.empty() || pic.size() > kPictureCap)
        return -1;
    std::string name = name_of(key);
    std::string file = dir_ + "/" + name;
    std::string tmp;
    {
        std::lock_guard<std::mutex> l(mu_);
        tmp = file + ".tmp" + std::to_string(tmp_++);
    }
    uint32_t n = uint32_t(key.size());
    uint8_t h[4] = {uint8_t(n), uint8_t(n >> 8), uint8_t(n >> 16), uint8_t(n >> 24)};
    std::vector<fd::Segment> segs{{h, 4}, {key.data(), key.size()}, {pic.data(), pic.size()}};
    bool ok = fd::write_atomic(file, segs, tmp);
    if (!ok) {
        unlink(tmp.c_str());
        ok = fd::mkdirs(dir_) && fd::write_atomic(file, segs, tmp);
    }
    if (!ok) {
        unlink(tmp.c_str());
        return -1;
    }
    int f = ::open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (f < 0)
        return -1;
    size_t size = 4 + key.size() + pic.size();
    {
        std::lock_guard<std::mutex> l(mu_);
        auto it = std::find_if(lru_.begin(), lru_.end(), [&](const Entry& e) { return e.name == name; });
        if (it != lru_.end()) {
            bytes_ -= it->size;
            lru_.erase(it);
        }
        lru_.push_front({name, size});
        bytes_ += size;
        prune();
    }
    out.fd = f;
    out.offset = int64_t(4 + key.size());
    out.length = int64_t(pic.size());
    return f;
}

int ArtFiles::loose(const std::vector<uint8_t>& pic, ArtFd& out)
{
    out = ArtFd{};
    if (dir_.empty() || pic.empty())
        return -1;
    for (const std::string& d : {dir_, fd::dir_of(dir_)}) {
        std::string t = d + "/loose.XXXXXX";
        std::vector<char> name(t.begin(), t.end());
        name.push_back(0);
        int w = mkostemp(name.data(), O_CLOEXEC);
        if (w < 0)
            continue;
        int f = write_all(w, pic) ? ::open(name.data(), O_RDONLY | O_CLOEXEC) : -1;
        unlink(name.data());
        ::close(w);
        if (f < 0)
            continue;
        out.fd = f;
        out.offset = 0;
        out.length = int64_t(pic.size());
        return f;
    }
    return -1;
}

int ArtFiles::serve(const std::string& key, const std::vector<uint8_t>& pic, ArtFd& out)
{
    return keep(key, pic, out) >= 0 ? out.fd : loose(pic, out);
}

void ArtFiles::prune()
{
    while (bytes_ > cap_ && lru_.size() > 1) {
        unlink((dir_ + "/" + lru_.back().name).c_str());
        bytes_ -= lru_.back().size;
        lru_.pop_back();
    }
}

}
