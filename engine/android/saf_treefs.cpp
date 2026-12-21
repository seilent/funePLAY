#include "saf_treefs.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <iterator>
#include <sys/stat.h>
#include <unistd.h>

#include "../funeos/player/lib/m3u.h"

namespace fp {

namespace {

using fd::TreeEnt;
using fd::TreeErr;
using fd::TreeRes;

std::string key(uint32_t root, const std::string& rel)
{
    return rel.empty() ? std::to_string(root) : std::to_string(root) + "/" + rel;
}

TreeRes held(SafErr s)
{
    switch (s) {
    case SafErr::Revoked:
        return {TreeErr::Keep, EACCES};
    case SafErr::Unmounted:
        return {TreeErr::Keep, ENOMEDIUM};
    case SafErr::Gone:
        return {TreeErr::Keep, ENOENT};
    default:
        return {TreeErr::Keep, EIO};
    }
}

bool digits(const std::string& s)
{
    if (s.empty() || s.size() > 9 || (s.size() > 1 && s[0] == '0'))
        return false;
    return std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

int errno_of(SafErr e)
{
    switch (e) {
    case SafErr::Ok:
        return 0;
    case SafErr::Gone:
        return ENOENT;
    case SafErr::Revoked:
        return EACCES;
    case SafErr::Unmounted:
        return ENOMEDIUM;
    case SafErr::Timeout:
        return ETIMEDOUT;
    case SafErr::Taken:
        return EEXIST;
    default:
        return EIO;
    }
}

int errno_of(const TreeRes& r)
{
    if (r.cls == TreeErr::Ok)
        return 0;
    if (r.cls == TreeErr::Gone)
        return ENOENT;
    return r.err ? r.err : EIO;
}

std::string parent_of(const std::string& rel)
{
    size_t cut = rel.rfind('/');
    return cut == std::string::npos ? std::string() : rel.substr(0, cut);
}

std::string name_of(const std::string& rel)
{
    size_t cut = rel.rfind('/');
    return cut == std::string::npos ? rel : rel.substr(cut + 1);
}

}

SafTreeFs::SafTreeFs(std::string vroot, const SafLister& lister, std::function<int64_t()> now_ms)
    : vroot_(std::move(vroot)), lister_(lister), now_(std::move(now_ms))
{
    if (!now_)
        now_ = [] {
            return (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
                       std::chrono::steady_clock::now().time_since_epoch())
                .count();
        };
}

SafTreeFs::Where SafTreeFs::where(const std::string& whole) const
{
    Where w;
    std::string path = whole;
    while (path.size() > 1 && path.back() == '/')
        path.pop_back();
    size_t n = vroot_.size();
    if (path == vroot_) {
        w.vroot = w.ok = true;
        return w;
    }
    if (path.size() < n + 3 || path.compare(0, n, vroot_) != 0 || path[n] != '/' || path[n + 1] != 'r')
        return w;
    size_t end = path.find('/', n + 2);
    std::string num = path.substr(n + 2, end == std::string::npos ? std::string::npos : end - n - 2);
    if (!digits(num))
        return w;
    w.ok = true;
    w.root = (uint32_t)std::stoul(num);
    w.rel = end == std::string::npos ? std::string() : path.substr(end + 1);
    return w;
}

void SafTreeFs::drop(const std::string& k) const
{
    dirs_.erase(k);
    dirs_.erase(dirs_.lower_bound(k + "/"), dirs_.lower_bound(k + "0"));
}

void SafTreeFs::drop_root(uint32_t root) const
{
    std::lock_guard<std::mutex> g(mu_);
    drop(std::to_string(root));
}

int64_t SafTreeFs::mtime(uint32_t root, const std::string& rel, const std::string& id) const
{
    if (rel.empty()) {
        SafDoc d;
        int64_t t0 = now_();
        SafErr e = lister_.doc(root, id, d);
        return e == SafErr::Ok && now_() - t0 <= kSafLateMs ? d.modified_ms : 0;
    }
    size_t cut = rel.rfind('/');
    std::string parent = cut == std::string::npos ? std::string() : rel.substr(0, cut);
    std::string name = cut == std::string::npos ? rel : rel.substr(cut + 1);
    std::lock_guard<std::mutex> g(mu_);
    auto it = dirs_.find(key(root, parent));
    if (it == dirs_.end())
        return 0;
    auto kid = it->second.kids.find(name);
    return kid == it->second.kids.end() ? 0 : kid->second.modified;
}

TreeRes SafTreeFs::fault(uint32_t root, SafErr e) const
{
    std::string tree;
    SafErr s = lister_.state(root, true, tree);
    if (s == SafErr::Gone)
        drop_root(root);
    if (s != SafErr::Ok)
        return held(s);
    switch (e) {
    case SafErr::Ok:
        return {TreeErr::Ok, 0};
    case SafErr::Gone:
        return {TreeErr::Gone, ENOENT};
    case SafErr::Unmounted:
        return {TreeErr::Keep, ENOMEDIUM};
    case SafErr::Timeout:
        return {TreeErr::Fail, ETIMEDOUT};
    default:
        return {TreeErr::Fail, EIO};
    }
}

TreeRes SafTreeFs::start(const Where& w, std::string& tree) const
{
    SafErr s = lister_.state(w.root, false, tree);
    if (s != SafErr::Ok)
        s = lister_.state(w.root, true, tree);
    if (s == SafErr::Gone)
        drop_root(w.root);
    return s == SafErr::Ok ? TreeRes{TreeErr::Ok, 0} : held(s);
}

TreeRes SafTreeFs::fetch(uint32_t root, const std::string& rel, const std::string& id, std::vector<SafDoc>& out) const
{
    out.clear();
    std::vector<SafDoc> docs;
    int64_t t0 = now_();
    SafErr e = lister_.children(root, id, docs);
    bool late = now_() - t0 > kSafLateMs;
    if (e != SafErr::Ok || late)
        return fault(root, late ? SafErr::Timeout : e);
    std::string k = key(root, rel);
    int64_t modified = 0;
    if (docs.empty()) {
        TreeRes r = fault(root, SafErr::Ok);
        if (r.cls != TreeErr::Ok)
            return r;
        int64_t was = 0;
        {
            std::lock_guard<std::mutex> g(mu_);
            auto it = dirs_.find(k);
            if (it != dirs_.end())
                was = it->second.modified;
        }
        if (was > 0) {
            SafDoc d;
            t0 = now_();
            e = lister_.doc(root, id, d);
            late = now_() - t0 > kSafLateMs;
            if (!late && e == SafErr::Gone)
                return fault(root, e);
            if (late || e != SafErr::Ok || d.modified_ms == was)
                return {TreeErr::Keep, EIO};
        }
        modified = was;
    } else {
        modified = mtime(root, rel, id);
    }
    std::sort(docs.begin(), docs.end(),
              [](const SafDoc& a, const SafDoc& b) { return a.name != b.name ? a.name < b.name : a.id < b.id; });
    for (SafDoc& d : docs) {
        if (d.name.empty() || d.name == "." || d.name == ".." || d.name.find('/') != std::string::npos ||
            (!out.empty() && out.back().name == d.name))
            continue;
        out.push_back(std::move(d));
    }
    std::map<std::string, Child> kids;
    for (const SafDoc& d : out)
        kids[d.name] = {d.id, d.mime == kSafDirMime, d.modified_ms};
    std::lock_guard<std::mutex> g(mu_);
    Dir& dir = dirs_[k];
    for (const auto& c : dir.kids) {
        auto it = kids.find(c.first);
        if (c.second.dir && (it == kids.end() || !it->second.dir || it->second.id != c.second.id))
            drop(k + "/" + c.first);
    }
    dir.id = id;
    dir.modified = modified;
    dir.kids = std::move(kids);
    dir.stale = false;
    return {TreeErr::Ok, 0};
}

TreeRes SafTreeFs::resolve(uint32_t root, const std::string& tree, const std::string& rel, Child& out) const
{
    if (rel.empty()) {
        out = {tree, true};
        return {TreeErr::Ok, 0};
    }
    size_t cut = rel.rfind('/');
    std::string parent = cut == std::string::npos ? std::string() : rel.substr(0, cut);
    std::string name = cut == std::string::npos ? rel : rel.substr(cut + 1);
    {
        std::lock_guard<std::mutex> g(mu_);
        auto it = dirs_.find(key(root, parent));
        if (it != dirs_.end() && !it->second.stale) {
            auto kid = it->second.kids.find(name);
            if (kid == it->second.kids.end())
                return {TreeErr::Gone, ENOENT};
            out = kid->second;
            return {TreeErr::Ok, 0};
        }
    }
    Child p;
    TreeRes r = resolve(root, tree, parent, p);
    if (r.cls != TreeErr::Ok)
        return r;
    if (!p.dir)
        return {TreeErr::Gone, ENOTDIR};
    std::vector<SafDoc> docs;
    r = fetch(root, parent, p.id, docs);
    if (r.cls != TreeErr::Ok)
        return r;
    auto it = std::lower_bound(docs.begin(), docs.end(), name,
                               [](const SafDoc& d, const std::string& n) { return d.name < n; });
    if (it == docs.end() || it->name != name)
        return {TreeErr::Gone, ENOENT};
    out = {it->id, it->mime == kSafDirMime, it->modified_ms};
    return {TreeErr::Ok, 0};
}

TreeRes SafTreeFs::root(const std::string& path) const
{
    Where w = where(path);
    if (w.vroot)
        return {TreeErr::Ok, 0};
    if (!w.ok)
        return {TreeErr::Keep, ENOENT};
    std::string tree;
    SafErr s = lister_.state(w.root, true, tree);
    if (s == SafErr::Gone)
        drop_root(w.root);
    if (s != SafErr::Ok)
        return held(s);
    SafDoc d;
    int64_t t0 = now_();
    SafErr e = lister_.doc(w.root, tree, d);
    bool late = now_() - t0 > kSafLateMs;
    if (!late && (e == SafErr::Ok || e == SafErr::Gone))
        return {TreeErr::Ok, 0};
    if (late || e == SafErr::Timeout)
        return {TreeErr::Keep, ETIMEDOUT};
    return e == SafErr::Io ? TreeRes{TreeErr::Keep, EIO} : held(e);
}

TreeRes SafTreeFs::list(const std::string& dir, std::vector<TreeEnt>& out) const
{
    out.clear();
    Where w = where(dir);
    if (w.vroot) {
        std::vector<uint32_t> rs;
        lister_.roots(rs);
        std::sort(rs.begin(), rs.end());
        rs.erase(std::unique(rs.begin(), rs.end()), rs.end());
        for (uint32_t n : rs)
            out.push_back({"r" + std::to_string(n), fd::kEntDir, 0, 0, {TreeErr::Ok, 0}});
        std::lock_guard<std::mutex> g(mu_);
        for (auto it = dirs_.begin(); it != dirs_.end();) {
            uint32_t n = (uint32_t)std::stoul(it->first.substr(0, it->first.find('/')));
            it = std::binary_search(rs.begin(), rs.end(), n) ? std::next(it) : dirs_.erase(it);
        }
        return {TreeErr::Ok, 0};
    }
    if (!w.ok)
        return {TreeErr::Keep, ENOENT};
    std::string tree;
    TreeRes r = start(w, tree);
    if (r.cls != TreeErr::Ok)
        return r;
    Child c;
    r = resolve(w.root, tree, w.rel, c);
    if (r.cls != TreeErr::Ok)
        return r;
    if (!c.dir)
        return {TreeErr::Gone, ENOTDIR};
    std::vector<SafDoc> docs;
    r = fetch(w.root, w.rel, c.id, docs);
    if (r.cls != TreeErr::Ok)
        return r;
    for (const SafDoc& d : docs) {
        TreeEnt t;
        t.name = d.name;
        t.kind = d.mime == kSafDirMime ? fd::kEntDir : d.size >= 0 ? fd::kEntFile : fd::kEntOther;
        t.mtime = d.modified_ms > 0 ? d.modified_ms / 1000 : 0;
        t.size = t.kind == fd::kEntFile ? d.size : 0;
        out.push_back(std::move(t));
    }
    return {TreeErr::Ok, 0};
}

TreeRes SafTreeFs::open_doc(const Where& w, int& fd) const
{
    fd = -1;
    if (!w.ok)
        return {TreeErr::Keep, ENOENT};
    if (w.vroot || w.rel.empty())
        return {TreeErr::Keep, EISDIR};
    std::string tree;
    TreeRes r = start(w, tree);
    if (r.cls != TreeErr::Ok)
        return r;
    Child c;
    r = resolve(w.root, tree, w.rel, c);
    if (r.cls != TreeErr::Ok)
        return r;
    if (c.dir)
        return {TreeErr::Keep, EISDIR};
    int64_t t0 = now_();
    SafErr e = lister_.open(w.root, c.id, fd);
    bool late = now_() - t0 > kSafLateMs;
    if (e == SafErr::Ok && !late && fd >= 0)
        return {TreeErr::Ok, 0};
    if (fd >= 0)
        ::close(fd);
    fd = -1;
    return fault(w.root, late ? SafErr::Timeout : e == SafErr::Ok ? SafErr::Io : e);
}

TreeRes SafTreeFs::open(const std::string& path, int& fd) const { return open_doc(where(path), fd); }

TreeRes SafTreeFs::read(const std::string& path, std::vector<uint8_t>& out, size_t cap) const
{
    out.clear();
    Where w = where(path);
    int fd = -1;
    TreeRes r = open_doc(w, fd);
    if (r.cls != TreeErr::Ok)
        return r;
    struct stat sb;
    if (fstat(fd, &sb) != 0) {
        ::close(fd);
        return fault(w.root, SafErr::Io);
    }
    if (!S_ISREG(sb.st_mode) || sb.st_size < 0 || (uint64_t)sb.st_size > cap) {
        ::close(fd);
        out.assign(cap + 1, 0);
        return {TreeErr::Ok, 0};
    }
    out.resize((size_t)sb.st_size);
    size_t got = 0;
    while (got < out.size()) {
        ssize_t k = pread(fd, out.data() + got, out.size() - got, (off_t)got);
        if (k < 0 && errno == EINTR)
            continue;
        if (k < 0) {
            ::close(fd);
            out.clear();
            return fault(w.root, SafErr::Io);
        }
        if (k == 0)
            break;
        got += (size_t)k;
    }
    ::close(fd);
    if (got != out.size())
        out.assign(cap + 1, 0);
    return {TreeErr::Ok, 0};
}

TreeRes SafTreeFs::fresh(uint32_t root, const std::string& id, SafDoc& out) const
{
    int64_t t0 = now_();
    SafErr e = lister_.doc(root, id, out);
    bool late = now_() - t0 > kSafLateMs;
    return e == SafErr::Ok && !late ? TreeRes{TreeErr::Ok, 0} : fault(root, late ? SafErr::Timeout : e);
}

void SafTreeFs::forget(uint32_t root, const std::string& rel) const
{
    size_t cut = rel.rfind('/');
    std::string parent = cut == std::string::npos ? std::string() : rel.substr(0, cut);
    std::lock_guard<std::mutex> g(mu_);
    auto it = dirs_.find(key(root, parent));
    if (it != dirs_.end())
        it->second.kids.erase(cut == std::string::npos ? rel : rel.substr(cut + 1));
}

RootAccess SafTreeFs::access(const std::string& root) const
{
    Where w = where(root);
    if (!w.ok || w.vroot || !w.rel.empty())
        return RootAccess::NoGrant;
    return lister_.access(w.root);
}

int SafTreeFs::unlink(const std::string& path, int64_t size) const
{
    Where w = where(path);
    if (!w.ok)
        return EINVAL;
    if (w.vroot || w.rel.empty())
        return EPERM;
    std::string tree;
    TreeRes r = start(w, tree);
    if (r.cls != TreeErr::Ok)
        return r.err;
    Child c;
    r = resolve(w.root, tree, w.rel, c);
    if (r.cls == TreeErr::Gone)
        return ESTALE;
    if (r.cls != TreeErr::Ok)
        return r.err;
    SafDoc d;
    r = fresh(w.root, c.id, d);
    if (r.cls == TreeErr::Gone) {
        forget(w.root, w.rel);
        return 0;
    }
    if (r.cls != TreeErr::Ok)
        return r.err;
    if (d.mime == kSafDirMime)
        return EISDIR;
    size_t cut = w.rel.rfind('/');
    if (d.name != (cut == std::string::npos ? w.rel : w.rel.substr(cut + 1)))
        return ESTALE;
    if (d.size < 0 || size < 0)
        return ESTALE;
    if (d.size != size)
        return ESTALE;
    SafErr e = lister_.remove(w.root, c.id);
    if (e != SafErr::Ok) {
        SafDoc again;
        if (fresh(w.root, c.id, again).cls != TreeErr::Gone)
            return e == SafErr::Timeout ? ETIMEDOUT : held(e).err;
    }
    forget(w.root, w.rel);
    return 0;
}

void SafTreeFs::release() const
{
    lister_.release();
}

void SafTreeFs::unseen(uint32_t root, const std::string& rel) const
{
    std::lock_guard<std::mutex> g(mu_);
    auto it = dirs_.find(key(root, parent_of(rel)));
    if (it != dirs_.end())
        it->second.stale = true;
}

int SafTreeFs::found(const Where& w, std::string& tree, Child& out) const
{
    if (!w.ok || w.vroot || w.rel.empty())
        return EINVAL;
    TreeRes r = start(w, tree);
    if (r.cls != TreeErr::Ok)
        return r.err ? r.err : EIO;
    unseen(w.root, w.rel);
    return errno_of(resolve(w.root, tree, w.rel, out));
}

int SafTreeFs::stat(const std::string& path, CardStat& out) const
{
    out = CardStat{};
    Where w = where(path);
    std::string tree;
    Child c;
    if (int e = found(w, tree, c))
        return e;
    if (c.dir)
        return EISDIR;
    SafDoc d;
    if (int e = errno_of(fresh(w.root, c.id, d)))
        return e;
    out.size = d.size;
    out.mtime_ms = d.modified_ms;
    return 0;
}

int SafTreeFs::folder(uint32_t root, const std::string& tree, const std::string& rel, Child& out) const
{
    if (rel.empty()) {
        out = {tree, true};
        return 0;
    }
    unseen(root, rel);
    TreeRes r = resolve(root, tree, rel, out);
    if (r.cls == TreeErr::Ok)
        return out.dir ? 0 : ENOTDIR;
    if (r.cls != TreeErr::Gone || r.err == ENOTDIR)
        return errno_of(r);
    Child p;
    if (int e = folder(root, tree, parent_of(rel), p))
        return e;
    std::string id;
    SafErr s = lister_.create(root, p.id, name_of(rel), true, id);
    unseen(root, rel);
    if (s != SafErr::Ok)
        return s == SafErr::Taken ? EINVAL : errno_of(s);
    out = {id, true};
    return 0;
}

int SafTreeFs::put(uint32_t root, const Child& dir, const std::string& name, const std::vector<uint8_t>& bytes,
                   std::string& id) const
{
    SafErr s = lister_.create(root, dir.id, name, false, id);
    if (s != SafErr::Ok)
        return s == SafErr::Taken ? EINVAL : errno_of(s);
    int fd = -1;
    s = lister_.open_write(root, id, fd);
    int e = s == SafErr::Ok && fd >= 0 ? 0 : errno_of(s == SafErr::Ok ? SafErr::Io : s);
    size_t at = 0;
    while (!e && at < bytes.size()) {
        ssize_t k = ::write(fd, bytes.data() + at, bytes.size() - at);
        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0)
            e = k < 0 ? errno : EIO;
        else
            at += size_t(k);
    }
    if (!e && fsync(fd) != 0 && errno != EINVAL && errno != EROFS)
        e = errno;
    if (fd >= 0 && ::close(fd) != 0 && !e)
        e = errno;
    if (e)
        lister_.remove(root, id);
    return e;
}

int SafTreeFs::write(const std::string& path, const std::vector<uint8_t>& bytes, bool fresh_only) const
{
    Where w = where(path);
    if (!w.ok || w.vroot || w.rel.empty())
        return EINVAL;
    if (lister_.access(w.root) != RootAccess::Write)
        return EACCES;
    std::string tree;
    TreeRes r = start(w, tree);
    if (r.cls != TreeErr::Ok)
        return r.err ? r.err : EIO;
    Child dir;
    if (int e = folder(w.root, tree, parent_of(w.rel), dir))
        return e;
    unseen(w.root, w.rel);
    Child main, tmp;
    TreeRes rm = resolve(w.root, tree, w.rel, main);
    TreeRes rt = resolve(w.root, tree, w.rel + ".tmp", tmp);
    for (const TreeRes& x : {rm, rt})
        if (x.cls != TreeErr::Ok && x.cls != TreeErr::Gone)
            return errno_of(x);
    bool has = rm.cls == TreeErr::Ok, stale = rt.cls == TreeErr::Ok;
    if ((has && main.dir) || (stale && tmp.dir))
        return EISDIR;
    if (fresh_only && (has || stale))
        return EEXIST;
    std::string name = name_of(w.rel), moved;
    if (stale && !has) {
        SafErr s = lister_.rename(w.root, tmp.id, name, moved);
        unseen(w.root, w.rel);
        if (s != SafErr::Ok)
            return s == SafErr::Taken ? EIO : errno_of(s);
        main = {moved, false, 0};
        has = true;
        stale = false;
    }
    if (stale) {
        SafErr s = lister_.remove(w.root, tmp.id);
        unseen(w.root, w.rel);
        if (s != SafErr::Ok)
            return errno_of(s);
    }
    std::string id;
    int e = put(w.root, dir, name + ".tmp", bytes, id);
    unseen(w.root, w.rel);
    if (e)
        return e;
    SafDoc made;
    e = errno_of(fresh(w.root, id, made));
    if (e || !(made.flags & kSafRenames)) {
        lister_.remove(w.root, id);
        unseen(w.root, w.rel);
        return e ? e : EOPNOTSUPP;
    }
    if (has) {
        SafErr s = lister_.remove(w.root, main.id);
        unseen(w.root, w.rel);
        if (s != SafErr::Ok) {
            SafDoc again;
            TreeRes left = fresh(w.root, main.id, again);
            if (left.cls == TreeErr::Ok && s != SafErr::Timeout) {
                lister_.remove(w.root, id);
                unseen(w.root, w.rel);
            }
            if (left.cls != TreeErr::Gone)
                return errno_of(s);
        }
    }
    SafErr s = lister_.rename(w.root, id, name, moved);
    unseen(w.root, w.rel);
    if (s == SafErr::Taken && fresh_only) {
        lister_.remove(w.root, id);
        unseen(w.root, w.rel);
        return EEXIST;
    }
    return s == SafErr::Taken ? EIO : errno_of(s);
}

int SafTreeFs::rename(const std::string& from, const std::string& to) const
{
    Where a = where(from), b = where(to);
    if (!a.ok || !b.ok || a.vroot || b.vroot || a.rel.empty() || b.rel.empty() || a.root != b.root ||
        parent_of(a.rel) != parent_of(b.rel))
        return EINVAL;
    if (lister_.access(a.root) != RootAccess::Write)
        return EACCES;
    std::string tree;
    Child c;
    bool lone = false;
    int e = found(a, tree, c);
    if (e == ENOENT) {
        Where t = a;
        t.rel += ".tmp";
        e = found(t, tree, c);
        lone = true;
    }
    if (e)
        return e;
    if (c.dir)
        return EISDIR;
    std::string old = name_of(a.rel), src = lone ? old + ".tmp" : old, name = name_of(b.rel);
    std::string want = fd::m3u_fold(name), wtmp = fd::m3u_fold(name + ".tmp");
    auto clash = [&](const std::string& mine, std::string* stale) {
        std::vector<std::pair<std::string, std::string>> kids;
        {
            std::lock_guard<std::mutex> g(mu_);
            auto it = dirs_.find(key(a.root, parent_of(a.rel)));
            if (it == dirs_.end())
                return EIO;
            for (const auto& k : it->second.kids)
                kids.push_back({k.first, k.second.id});
        }
        for (const auto& k : kids) {
            if (k.first == mine)
                continue;
            if (stale && k.first == old + ".tmp") {
                *stale = k.second;
                continue;
            }
            std::string f = fd::m3u_fold(k.first);
            if (f == want || f == wtmp)
                return EEXIST;
        }
        return 0;
    };
    std::string stale;
    if (int t = clash(src, lone ? nullptr : &stale))
        return t;
    if (!stale.empty()) {
        SafErr s = lister_.remove(a.root, stale);
        unseen(a.root, a.rel);
        if (s != SafErr::Ok)
            return errno_of(s);
    }
    std::string id, done;
    SafErr s = lister_.rename(a.root, c.id, name + ".tmp", id);
    unseen(a.root, a.rel);
    if (s != SafErr::Ok)
        return s == SafErr::Taken ? EEXIST : errno_of(s);
    s = lister_.rename(a.root, id, name, done);
    unseen(a.root, a.rel);
    if (s == SafErr::Ok)
        return 0;
    bool taken = s == SafErr::Taken;
    if (!taken) {
        Child y;
        Where tw = b;
        tw.rel += ".tmp";
        int f = found(tw, tree, y);
        if (f == ENOENT)
            return found(b, tree, y) == 0 ? 0 : ETIMEDOUT;
        if (f)
            return ETIMEDOUT;
        taken = clash(name + ".tmp", nullptr) != 0;
    }
    if (!taken)
        return 0;
    lister_.rename(a.root, id, src, done);
    unseen(a.root, a.rel);
    return EEXIST;
}

}
