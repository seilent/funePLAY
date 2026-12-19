#include "util.h"

#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <set>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

namespace fd {

namespace {

struct CrcTable {
    uint32_t t[4][256];
};

constexpr CrcTable make_crc()
{
    CrcTable r{};
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        r.t[0][i] = c;
    }
    for (int k = 1; k < 4; k++)
        for (uint32_t i = 0; i < 256; i++)
            r.t[k][i] = r.t[0][r.t[k - 1][i] & 0xFF] ^ (r.t[k - 1][i] >> 8);
    return r;
}

constexpr CrcTable kCrc = make_crc();

constexpr uint32_t crc_core(const uint8_t* p, size_t n, uint32_t crc)
{
    crc = ~crc;
    for (; n >= 4; n -= 4, p += 4) {
        crc ^= uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
        crc = kCrc.t[3][crc & 0xFF] ^ kCrc.t[2][(crc >> 8) & 0xFF] ^ kCrc.t[1][(crc >> 16) & 0xFF] ^
              kCrc.t[0][crc >> 24];
    }
    for (; n; n--, p++)
        crc = kCrc.t[0][(crc ^ *p) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

constexpr uint8_t kCrcCheck[] = "123456789";
static_assert(crc_core(kCrcCheck, 9, 0) == 0xCBF43926u, "crc32 check value");

uint64_t fnv(uint64_t h, std::string_view s)
{
    for (unsigned char c : s) {
        h ^= c;
        h *= 0x100000001b3ull;
    }
    return h;
}

uint64_t mix(uint64_t h)
{
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdull;
    h ^= h >> 33;
    h *= 0xc4ceb9fe1a85ec53ull;
    h ^= h >> 33;
    return h;
}

}

uint64_t hash64(std::string_view s, uint64_t salt)
{
    return mix(fnv(0xcbf29ce484222325ull ^ (salt * 0x9E3779B97F4A7C15ull), s));
}

uint64_t hash64_join(std::string_view a, char sep, std::string_view b)
{
    return mix(fnv(fnv(fnv(0xcbf29ce484222325ull, a), std::string_view(&sep, 1)), b));
}

uint32_t crc32(const void* data, size_t n, uint32_t crc) { return crc_core((const uint8_t*)data, n, crc); }

uint32_t utf8_next(const char*& s, const char* end)
{
    const unsigned char* p = (const unsigned char*)s;
    uint32_t c = *p++;
    int n = 0;
    if (c >= 0xF8 || (c >= 0x80 && c < 0xC0)) {
        s = (const char*)p;
        return 0xFFFD;
    }
    if (c >= 0xF0) {
        c &= 0x07;
        n = 3;
    } else if (c >= 0xE0) {
        c &= 0x0F;
        n = 2;
    } else if (c >= 0xC0) {
        c &= 0x1F;
        n = 1;
    }
    for (; n > 0; n--) {
        if ((const char*)p >= end || (*p & 0xC0) != 0x80) {
            c = 0xFFFD;
            break;
        }
        c = (c << 6) | (*p++ & 0x3F);
    }
    s = (const char*)p;
    return c;
}

void utf8_put(std::string& out, uint32_t c)
{
    if (c < 0x80) {
        out += (char)c;
    } else if (c < 0x800) {
        out += (char)(0xC0 | c >> 6);
        out += (char)(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        out += (char)(0xE0 | c >> 12);
        out += (char)(0x80 | (c >> 6 & 0x3F));
        out += (char)(0x80 | (c & 0x3F));
    } else {
        out += (char)(0xF0 | c >> 18);
        out += (char)(0x80 | (c >> 12 & 0x3F));
        out += (char)(0x80 | (c >> 6 & 0x3F));
        out += (char)(0x80 | (c & 0x3F));
    }
}

std::string latin1_to_utf8(const char* s, size_t n)
{
    std::string out;
    out.reserve(n);
    for (size_t i = 0; i < n && s[i]; i++)
        utf8_put(out, (unsigned char)s[i]);
    return out;
}

std::string utf16_to_utf8(const uint8_t* s, size_t n, bool be)
{
    std::string out;
    out.reserve(n / 2);
    for (size_t i = 0; i + 1 < n; i += 2) {
        uint32_t u = be ? (s[i] << 8 | s[i + 1]) : (s[i + 1] << 8 | s[i]);
        if (u == 0)
            break;
        if (u >= 0xD800 && u < 0xDC00 && i + 3 < n) {
            uint32_t l = be ? (s[i + 2] << 8 | s[i + 3]) : (s[i + 3] << 8 | s[i + 2]);
            if (l >= 0xDC00 && l < 0xE000) {
                u = 0x10000 + ((u - 0xD800) << 10) + (l - 0xDC00);
                i += 2;
            } else {
                u = 0xFFFD;
            }
        } else if (u >= 0xD800 && u < 0xE000) {
            u = 0xFFFD;
        }
        utf8_put(out, u);
    }
    return out;
}

bool utf8_valid(const char* s, size_t n)
{
    const char* end = s + n;
    while (s < end) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x80) {
            s++;
            continue;
        }
        const char* before = s;
        if (utf8_next(s, end) == 0xFFFD && !(end - before >= 3 && memcmp(before, "\xEF\xBF\xBD", 3) == 0))
            return false;
    }
    return true;
}

bool text_hidden(uint32_t c)
{
    return c < 0x20 || c == 0x7f || (c >= 0x80 && c < 0xa0) || c == 0x200b || (c >= 0x202a && c <= 0x202e) ||
           (c >= 0x2060 && c <= 0x2069) || c == 0xfeff;
}

int hex_nibble(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

std::string pct_decode(std::string_view s)
{
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        int h, l;
        if (s[i] == '%' && i + 2 < s.size() && (h = hex_nibble(s[i + 1])) >= 0 && (l = hex_nibble(s[i + 2])) >= 0) {
            out += (char)(h * 16 + l);
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

std::string trim(std::string_view s)
{
    size_t a = 0, b = s.size();
    while (a < b && (unsigned char)s[a] <= ' ')
        a++;
    while (b > a && (unsigned char)s[b - 1] <= ' ')
        b--;
    return std::string(s.substr(a, b - a));
}

bool uuid_ok(std::string_view s)
{
    if (s.size() != 36)
        return false;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        bool dash = i == 8 || i == 13 || i == 18 || i == 23;
        if (dash ? c != '-' : !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return false;
    }
    return true;
}

std::string dir_of(const std::string& p)
{
    size_t k = p.rfind('/');
    if (k == std::string::npos)
        return ".";
    return k == 0 ? "/" : p.substr(0, k);
}

std::string base_of(const std::string& p)
{
    size_t k = p.rfind('/');
    return k == std::string::npos ? p : p.substr(k + 1);
}

bool fsync_dir(const std::string& dir)
{
    int fd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return false;
    bool ok = fsync(fd) == 0 || errno == EINVAL;
    ::close(fd);
    return ok;
}

bool fsync_file(int dir, const std::string& name)
{
    int fd = ::openat(dir, name.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        int e = errno;
        fprintf(stderr, "funeos: fsync %s: %s\n", name.c_str(), strerror(e));
        errno = e;
        return false;
    }
    bool ok = fsync(fd) == 0;
    int e = errno;
    if (!ok)
        fprintf(stderr, "funeos: fsync %s: %s\n", name.c_str(), strerror(e));
    ::close(fd);
    errno = e;
    return ok;
}

namespace {

bool write_segs(int fd, const std::vector<Segment>& segs)
{
    std::vector<iovec> v;
    v.reserve(segs.size());
    for (const Segment& g : segs)
        if (g.n)
            v.push_back({(void*)g.p, g.n});
    size_t at = 0;
    while (at < v.size()) {
        size_t k = v.size() - at < (size_t)IOV_MAX ? v.size() - at : (size_t)IOV_MAX;
        ssize_t w = writev(fd, v.data() + at, (int)k);
        if (w < 0 && errno == EINTR)
            continue;
        if (w <= 0)
            return false;
        size_t left = (size_t)w;
        while (at < v.size() && left >= v[at].iov_len) {
            left -= v[at].iov_len;
            at++;
        }
        if (left) {
            v[at].iov_base = (char*)v[at].iov_base + left;
            v[at].iov_len -= left;
        }
    }
    return true;
}

}

int open_staged(const std::string& tmp, mode_t mode)
{
    struct stat ls;
    bool own_link = false;
    if (lstat(tmp.c_str(), &ls) == 0) {
        own_link = S_ISLNK(ls.st_mode) && ls.st_uid == geteuid();
        if (!own_link && (ls.st_uid != geteuid() || (S_ISREG(ls.st_mode) && ls.st_nlink > 1)))
            unlink(tmp.c_str());
    }
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | (own_link ? 0 : O_NOFOLLOW) | O_CLOEXEC, mode);
    if (fd < 0)
        return -1;
    struct stat fs;
    if (fstat(fd, &fs) != 0 || (!own_link && (fs.st_uid != geteuid() || (S_ISREG(fs.st_mode) && fs.st_nlink != 1))) ||
        (S_ISREG(fs.st_mode) && ftruncate(fd, 0) != 0)) {
        ::close(fd);
        return -1;
    }
    if (mode != 0644 && fchmod(fd, mode) != 0) {
        int e = errno;
        ::close(fd);
        if (unlink(tmp.c_str()) == 0)
            fsync_dir(dir_of(tmp));
        errno = e;
        return -1;
    }
    return fd;
}

bool write_staged(const std::string& tmp, const std::vector<Segment>& segs, mode_t mode, WriteForm form)
{
    int fd = open_staged(tmp, mode);
    if (fd < 0)
        return false;
    bool ok = write_segs(fd, segs) && (form == WriteForm::Fresh || fsync(fd) == 0);
    ok = ::close(fd) == 0 && ok;
    if (!ok) {
        int e = errno;
        if (unlink(tmp.c_str()) == 0)
            fsync_dir(dir_of(tmp));
        errno = e;
    }
    return ok;
}

bool write_atomic(const std::string& path, const std::vector<Segment>& segs, const std::string& tmp_path, mode_t mode,
                  WriteForm form, bool* landed)
{
    if (landed)
        *landed = false;
    bool fresh = form == WriteForm::Fresh;
    std::string tmp = tmp_path.empty() ? path + ".tmp" : tmp_path;
    if (!write_staged(tmp, segs, mode, form))
        return false;
    bool had = fresh && unlink(path.c_str()) == 0;
    if ((fresh && !had && errno != ENOENT) || rename(tmp.c_str(), path.c_str()) != 0) {
        int e = errno;
        if (had)
            fsync_dir(dir_of(path));
        if (unlink(tmp.c_str()) == 0)
            fsync_dir(dir_of(tmp));
        errno = e;
        return false;
    }
    if (landed)
        *landed = true;
    bool synced = form != WriteForm::Synced || fsync_file(AT_FDCWD, path);
    int e = errno;
    bool dir_ok = (fresh && !had) || fsync_dir(dir_of(path));
    if (!synced)
        errno = e;
    return synced && dir_ok;
}

bool write_atomic(const std::string& path, const void* data, size_t n, const std::string& tmp_path, mode_t mode,
                  WriteForm form, bool* landed)
{
    return write_atomic(path, std::vector<Segment>{{data, n}}, tmp_path, mode, form, landed);
}

size_t rename_in(const std::string& dir, const std::vector<std::pair<std::string, std::string>>& names, bool& synced)
{
    size_t n = 0;
    while (n < names.size() &&
           rename((dir + "/" + names[n].first).c_str(), (dir + "/" + names[n].second).c_str()) == 0)
        n++;
    int e = errno;
    synced = !n || fsync_dir(dir);
    if (n < names.size())
        errno = e;
    return n;
}

bool fs_free(const std::string& dir, uint64_t& bytes)
{
    struct statvfs v;
    if (statvfs(dir.c_str(), &v) != 0)
        return false;
    bytes = (uint64_t)v.f_bavail * v.f_frsize;
    return true;
}

bool urandom_read(void* out, size_t n)
{
    int fd = ::open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
    size_t got = 0;
    while (got < n) {
        ssize_t r = read(fd, (char*)out + got, n - got);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0) {
            if (r == 0)
                errno = EIO;
            break;
        }
        got += (size_t)r;
    }
    int e = errno;
    ::close(fd);
    errno = e;
    return got == n;
}

bool fail_record(const std::string& path, const char* area, const std::string& what)
{
    static std::mutex mu;
    static std::set<std::string> full, warned;
    std::lock_guard<std::mutex> l(mu);
    if (full.count(path))
        return false;
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    int e = fd < 0 ? errno : EIO;
    struct stat st;
    std::string w = what.substr(0, 200);
    for (char& c : w)
        if (c == '\n' || c == '\r')
            c = ' ';
    if (fd >= 0 && fstat(fd, &st) == 0 && st.st_size >= 65536) {
        full.insert(path);
        area = "record";
        w = "full";
    }
    timespec t{};
    clock_gettime(CLOCK_BOOTTIME, &t);
    std::string line = std::to_string((long long)t.tv_sec * 1000 + t.tv_nsec / 1000000) + " " +
                       std::to_string((long)getpid()) + " " + area + " " + w + "\n";
    ssize_t n = -1;
    if (fd >= 0) {
        n = write(fd, line.data(), line.size());
        if (n < 0)
            e = errno;
        ::close(fd);
    }
    if (n == (ssize_t)line.size())
        return !full.count(path);
    if (warned.insert(path).second)
        fprintf(stderr, "funeos: record %s not written: %s\n", path.c_str(), strerror(e));
    return false;
}

bool read_file(const std::string& path, std::vector<uint8_t>& out, size_t cap, int flags)
{
    out.clear();
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | flags);
    if (fd < 0)
        return false;
    struct stat st;
    if (fstat(fd, &st) || st.st_size < 0) {
        ::close(fd);
        return false;
    }
    if (S_ISREG(st.st_mode) && st.st_blocks == 0) {
        uint8_t buf[4096];
        ssize_t r;
        while ((r = read(fd, buf, sizeof buf)) != 0) {
            if (r < 0 && errno == EINTR)
                continue;
            if (r < 0 || (size_t)r > cap - out.size()) {
                ::close(fd);
                out.clear();
                return false;
            }
            out.insert(out.end(), buf, buf + r);
        }
        ::close(fd);
        return true;
    }
    if ((size_t)st.st_size > cap) {
        ::close(fd);
        return false;
    }
    out.resize((size_t)st.st_size);
    size_t got = 0;
    while (got < out.size()) {
        ssize_t r = pread(fd, out.data() + got, out.size() - got, (off_t)got);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            break;
        got += (size_t)r;
    }
    ::close(fd);
    if (got != out.size()) {
        out.clear();
        return false;
    }
    return true;
}

std::string read_small(const std::string& path)
{
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return "";
    std::string s;
    char buf[4096];
    while (s.size() < (1u << 16)) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        s.append(buf, (size_t)n);
    }
    ::close(fd);
    return s;
}

int renameat_noreplace(int from_dir, const char* from, int to_dir, const char* to)
{
    return plat::rename_noreplace(from_dir, from, to_dir, to) == 0 ? 0 : -1;
}

std::string lock_pid(int dirfd, const std::string& path)
{
    int d = ::openat(dirfd, path.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (d < 0)
        return "";
    struct stat st;
    std::string out;
    if (fstat(d, &st) == 0 && st.st_uid == 0) {
        int f = ::openat(d, "pid", O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
        if (f >= 0) {
            char buf[24];
            ssize_t n = fstat(f, &st) == 0 && S_ISREG(st.st_mode) ? read(f, buf, sizeof buf) : -1;
            if (n > 0)
                out = trim(std::string(buf, (size_t)n));
            ::close(f);
        }
    }
    ::close(d);
    return out;
}

std::string read_mark(const std::string& path)
{
    struct stat st;
    std::vector<uint8_t> b;
    if (lstat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
        !read_file(path, b, 1024, O_NOFOLLOW | O_NONBLOCK))
        return "";
    std::string s(b.begin(), b.end());
    return trim(s.substr(0, s.find('\n')));
}

int read_or_tmp(const std::string& path, std::vector<uint8_t>& out, size_t cap)
{
    out.clear();
    struct stat st;
    int found = 1;
    for (const std::string& p : {path, path + ".tmp"}) {
        if (stat(p.c_str(), &st) == 0) {
            if (st.st_size < 0 || (size_t)st.st_size > cap)
                return -EFBIG;
            errno = 0;
            return read_file(p, out, cap) ? found : -(errno ? errno : EIO);
        }
        if (errno != ENOENT && errno != ENOTDIR)
            return -errno;
        found++;
    }
    return 0;
}

unsigned leftovers(const std::string& path)
{
    unsigned left = 0;
    if (access((path + ".tmp").c_str(), F_OK) == 0)
        left |= 1;
    if (access((path + ".new").c_str(), F_OK) == 0)
        left |= 2;
    return left;
}

bool mkdirs(const std::string& path, mode_t mode)
{
    if (path.empty())
        return false;
    struct stat st;
    if (stat(path.c_str(), &st) == 0)
        return S_ISDIR(st.st_mode);
    std::string parent = dir_of(path);
    if (parent != path && !mkdirs(parent, mode))
        return false;
    return mkdir(path.c_str(), mode) == 0 || errno == EEXIST;
}

pid_t self_tid() { return plat::self_tid(); }

void lower_priority(int nice_value, bool io_idle)
{
    pid_t tid = self_tid();
    plat::set_nice(tid, nice_value);
    if (io_idle)
        plat::set_io_idle(tid);
}

#ifdef FD_PROCFS
namespace {

bool status_kbs(const std::string& proc, long& anon, long& swap)
{
    anon = swap = -1;
    FILE* f = fopen((proc + "/status").c_str(), "r");
    if (!f)
        return false;
    char line[256];
    while ((anon < 0 || swap < 0) && fgets(line, sizeof line, f))
        if (sscanf(line, "RssAnon: %ld", &anon) != 1)
            sscanf(line, "VmSwap: %ld", &swap);
    fclose(f);
    return true;
}

long statm_kb(const std::string& proc)
{
    FILE* f = fopen((proc + "/statm").c_str(), "r");
    if (!f)
        return -1;
    long size, resident, shared;
    int n = fscanf(f, "%ld %ld %ld", &size, &resident, &shared);
    fclose(f);
    if (n != 3 || resident < shared)
        return -1;
    return (resident - shared) * (sysconf(_SC_PAGESIZE) / 1024);
}

}

long anon_kb(const std::string& proc)
{
    long kb, swap;
    if (!status_kbs(proc, kb, swap))
        return -1;
    if (kb >= 0)
        return kb;
    FILE* f = fopen((proc + "/smaps").c_str(), "r");
    if (f) {
        char line[256];
        long sum = 0, v;
        while (fgets(line, sizeof line, f))
            if (sscanf(line, "Anonymous: %ld", &v) == 1)
                sum += v;
        fclose(f);
        return sum;
    }
    return statm_kb(proc);
}

long anon_swap_kb(const std::string& proc)
{
    long anon, swap;
    if (!status_kbs(proc, anon, swap))
        return -1;
    if (anon < 0)
        anon = statm_kb(proc);
    return anon < 0 ? -1 : anon + (swap > 0 ? swap : 0);
}
#else
long anon_kb(const std::string&) { return plat::self_anon_kb(); }
#endif

}
