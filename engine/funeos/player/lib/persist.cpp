#include "persist.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <iterator>
#include <pthread.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../core/plat.h"
#include "m3u.h"
#include "scan.h"
#include "tags.h"
#include "util.h"

namespace fd {

namespace {

constexpr int kNameTries = 999;
constexpr size_t kMadeKept = 64;

std::string numbered(const std::string& base, int n) { return n > 1 ? base + " " + std::to_string(n) : base; }

bool same_file(const std::string& path, const std::vector<uint8_t>& data)
{
    std::vector<uint8_t> have;
    return read_file(path, have, data.size()) && have == data;
}

bool create_file(const std::string& path, const std::vector<uint8_t>& data, int& err)
{
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    if (fd < 0) {
        err = errno;
        return false;
    }
    size_t at = 0;
    err = 0;
    while (!err && at < data.size()) {
        ssize_t n = ::write(fd, data.data() + at, data.size() - at);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            err = n < 0 ? errno : EIO;
        else
            at += (size_t)n;
    }
    if (!err && fsync(fd) != 0)
        err = errno;
    if (::close(fd) != 0 && !err)
        err = errno;
    if (err)
        ::unlink(path.c_str());
    return !err;
}

void remove_tree(const std::string& path)
{
    struct stat st;
    if (lstat(path.c_str(), &st) != 0)
        return;
    if (!S_ISDIR(st.st_mode)) {
        ::unlink(path.c_str());
        return;
    }
    std::vector<std::string> names;
    if (DIR* d = opendir(path.c_str())) {
        while (dirent* e = readdir(d))
            if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0)
                names.push_back(e->d_name);
        closedir(d);
    }
    for (const std::string& n : names)
        remove_tree(path + "/" + n);
    ::rmdir(path.c_str());
}

std::string write_tree(const std::string& dir, const std::string& base, const PersistFiles& files, int& err,
                       const std::function<bool()>& stop)
{
    remove_tmp_backups(dir);
    std::string tmp = dir + "/" + base + ".tmp";
    errno = 0;
    if (!mkdirs(tmp)) {
        err = errno ? errno : EIO;
        return "";
    }
    std::vector<std::string> dirs{tmp};
    err = 0;
    for (const auto& f : files) {
        if (stop()) {
            err = EBUSY;
            return "";
        }
        std::string p = tmp + "/" + f.first;
        errno = 0;
        if (!mkdirs(dir_of(p))) {
            err = errno ? errno : EIO;
            break;
        }
        if (!create_file(p, f.second, err))
            break;
        if (std::find(dirs.begin(), dirs.end(), dir_of(p)) == dirs.end())
            dirs.push_back(dir_of(p));
    }
    for (const std::string& d : dirs)
        if (!err && !fsync_dir(d))
            err = errno ? errno : EIO;
    std::string name = err ? "" : commit_dir(tmp, base, err);
    if (name.empty())
        remove_tree(tmp);
    return name;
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

bool list_folder(int fd, std::vector<std::string>& names)
{
    names.clear();
    int at = ::openat(fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR* d = at < 0 ? nullptr : fdopendir(at);
    if (!d) {
        if (at >= 0)
            ::close(at);
        return false;
    }
    while (dirent* e = readdir(d))
        if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0)
            names.push_back(e->d_name);
    closedir(d);
    std::sort(names.begin(), names.end());
    return true;
}

bool removable(int fd, const std::string& n)
{
    struct stat st;
    return persist_leftover(n) && fstatat(fd, n.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISREG(st.st_mode);
}

int folder_failed(const std::string& dir, const std::string& op, int err)
{
    fprintf(stderr, "funeos: delete: folder %s: %s: %s\n", dir.c_str(), op.c_str(), strerror(err));
    return err;
}

dev_t fs_dev(const std::string& path)
{
    struct stat st;
    std::string p = path;
    do {
        p = dir_of(p);
        if (stat(p.c_str(), &st) == 0)
            return st.st_dev;
    } while (p != "/" && p != ".");
    return 0;
}

bool same_inode(const struct stat& a, const struct stat& b) { return a.st_dev == b.st_dev && a.st_ino == b.st_ino; }

}

bool persist_leftover(const std::string& n)
{
    if (n.empty() || n[0] == '.' || format_of(n.c_str()) != Format::None)
        return false;
    const char* ext = n.size() > 4 ? n.c_str() + n.size() - 4 : "";
    return art_rank(n.c_str()) > 0 || strcasecmp(ext, ".lrc") == 0 || strcasecmp(ext, ".cue") == 0;
}

int rename_excl(int dir, const char* from, const char* to)
{
    struct stat st;
    if (fstatat(dir, to, &st, AT_SYMLINK_NOFOLLOW) == 0) {
        errno = EEXIST;
        return -1;
    }
    return ::renameat(dir, from, dir, to);
}

int rename_list(int dir, const char* from, const char* to, bool noreplace)
{
    if (!noreplace)
        return ::renameat(dir, from, dir, to);
    if (renameat_noreplace(dir, from, dir, to) == 0)
        return 0;
    return errno == EINVAL || errno == ENOSYS || errno == EOPNOTSUPP ? rename_excl(dir, from, to) : -1;
}

bool list_taken(int dir, const std::string& from, const std::string& to)
{
    std::vector<struct stat> own;
    struct stat st;
    bool has = fstatat(dir, from.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0;
    if (has)
        own.push_back(st);
    for (const std::string& n : {from + ".tmp", from + ".new"})
        if ((has || n == from + ".tmp") && fstatat(dir, n.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0)
            own.push_back(st);
    auto mine = [&](const struct stat& s) {
        return std::any_of(own.begin(), own.end(), [&](const struct stat& o) { return same_inode(o, s); });
    };
    std::string want = m3u_fold(to), tmp = m3u_fold(to + ".tmp");
    std::vector<std::string> names;
    if (!list_folder(dir, names))
        return true;
    for (const std::string& n : names) {
        std::string f = m3u_fold(n);
        if ((f == want || f == tmp) && (fstatat(dir, n.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0 || !mine(st)))
            return true;
    }
    for (const std::string& n : {to, to + ".tmp"}) {
        if (fstatat(dir, n.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0 ? !mine(st) : errno != ENOENT)
            return true;
    }
    return false;
}

Persist::~Persist() { stop(); }

void Persist::start()
{
    if (th_.joinable())
        return;
    quit_ = false;
    th_ = std::thread([this] { run(); });
    plat::name_thread(th_.native_handle(), "fd-persist");
}

void Persist::stop()
{
    {
        std::lock_guard<std::mutex> l(mu_);
        quit_ = true;
        for (auto it = q_.begin(); it != q_.end();) {
            if (!it->fn && !it->made && !it->unlink && it->form == WriteForm::Fresh) {
                fail(*it);
                it = q_.erase(it);
            } else {
                ++it;
            }
        }
    }
    cv_.notify_all();
    if (th_.joinable())
        th_.join();
}

bool Persist::cpu_clock(clockid_t& id) { return th_.joinable() && plat::cpu_clock(th_.native_handle(), &id) == 0; }

bool Persist::under(const std::string& path) const
{
    return !held_.empty() && path.compare(0, held_.size(), held_) == 0;
}

void Persist::hold(const std::string& prefix, HoldKind kind)
{
    std::lock_guard<std::mutex> l(mu_);
    held_ = prefix;
    holding_ = !prefix.empty();
    if (prefix.empty())
        return;
    gen_++;
    gone_ = kind == HoldKind::Gone;
    for (const Job& j : q_)
        if (under(j.path))
            fail(j);
    q_.erase(std::remove_if(q_.begin(), q_.end(), [this](const Job& j) { return under(j.path); }), q_.end());
    if (!under(busy_))
        ack_ = gen_.load();
}

bool Persist::card_job(const Job& j) const
{
    const std::string& r = card_root_;
    for (const std::string& p : {j.path, j.dir.empty() ? std::string() : j.dir + "/" + j.base}) {
        if (!r.empty() && p.size() > r.size() && p.compare(0, r.size(), r) == 0 && p[r.size()] == '/' &&
            p.find("/.", r.size()) == std::string::npos)
            return true;
    }
    return false;
}

uint64_t Persist::push(Job j)
{
    uint64_t seq;
    if (card_job(j))
        card_writes_++;
    {
        std::lock_guard<std::mutex> l(mu_);
        seq = j.seq = next_++;
        if (under(j.path)) {
            fail(j);
            return seq;
        }
        for (Job& q : q_)
            if (!j.fn && !q.fn && !j.made && !q.made && q.path == j.path) {
                j.replaced = std::move(q.replaced);
                j.replaced.push_back(q.seq);
                q = std::move(j);
                return seq;
            }
        q_.push_back(std::move(j));
    }
    cv_.notify_all();
    return seq;
}

void Persist::fail(const Job& j)
{
    if (j.failed)
        j.failed();
    if (j.made) {
        made_.push_back({j.seq, "", EBUSY});
        if (made_.size() > kMadeKept)
            made_.erase(made_.begin(), made_.end() - kMadeKept);
        return;
    }
    failed_.push_back(j.seq);
    failed_.insert(failed_.end(), j.replaced.begin(), j.replaced.end());
    if (failed_.size() > 64)
        failed_.erase(failed_.begin(), failed_.end() - 64);
}

size_t Persist::queued()
{
    std::lock_guard<std::mutex> l(mu_);
    return q_.size() + (busy_seq_ ? 1 : 0);
}

uint64_t Persist::below() const
{
    uint64_t low = busy_seq_ ? busy_seq_ : next_;
    for (const Job& j : q_)
        low = std::min(low, j.seq);
    return low;
}

uint64_t Persist::done_below()
{
    std::lock_guard<std::mutex> l(mu_);
    return below();
}

void Persist::wait_done(uint64_t seq)
{
    std::unique_lock<std::mutex> l(mu_);
    cv_.wait(l, [this, seq] { return quit_ || below() > seq; });
}

std::vector<uint64_t> Persist::take_failed(const std::vector<uint64_t>& seqs)
{
    std::lock_guard<std::mutex> l(mu_);
    std::vector<uint64_t> out;
    auto mine = [&](uint64_t s) { return std::find(seqs.begin(), seqs.end(), s) != seqs.end(); };
    std::copy_if(failed_.begin(), failed_.end(), std::back_inserter(out), mine);
    failed_.erase(std::remove_if(failed_.begin(), failed_.end(), mine), failed_.end());
    return out;
}

std::vector<PersistMade> Persist::take_made(const std::vector<uint64_t>& seqs)
{
    std::lock_guard<std::mutex> l(mu_);
    std::vector<PersistMade> out;
    auto mine = [&](const PersistMade& m) { return std::find(seqs.begin(), seqs.end(), m.seq) != seqs.end(); };
    std::copy_if(made_.begin(), made_.end(), std::back_inserter(out), mine);
    made_.erase(std::remove_if(made_.begin(), made_.end(), mine), made_.end());
    return out;
}

void Persist::set_card_gate(std::function<bool()> begin, std::function<void()> end)
{
    std::lock_guard<std::mutex> l(mu_);
    card_begin_ = std::move(begin);
    card_end_ = std::move(end);
}

void Persist::gate(int jobs)
{
    std::unique_lock<std::mutex> l(mu_);
    gate_ = jobs > 0 ? std::min(jobs, (int)q_.size()) : jobs;
    cv_.notify_all();
    if (jobs > 0)
        cv_.wait(l, [this] { return (gate_ == 0 || q_.empty()) && !busy_seq_; });
}

uint64_t Persist::write(const std::string& path, std::vector<uint8_t> data, const std::string& tmp, mode_t mode,
                        WriteForm form)
{
    Job j;
    j.path = path;
    j.tmp = tmp;
    j.mode = mode;
    j.form = form;
    j.data = std::move(data);
    j.segs = {{j.data.data(), j.data.size()}};
    return push(std::move(j));
}

uint64_t Persist::write(const std::string& path, std::shared_ptr<const void> owner, std::vector<Segment> segs,
                        mode_t mode, WriteForm form)
{
    Job j;
    j.path = path;
    j.mode = mode;
    j.form = form;
    j.owner = std::move(owner);
    j.segs = std::move(segs);
    return push(std::move(j));
}

uint64_t Persist::write_new(const std::string& dir, const std::string& base, const std::string& ext,
                           std::vector<uint8_t> data)
{
    Job j;
    j.path = dir + "/" + base + ext;
    j.dir = dir;
    j.base = base;
    j.ext = ext;
    j.made = true;
    j.data = std::move(data);
    return push(std::move(j));
}

uint64_t Persist::write_dir(const std::string& dir, const std::string& base, PersistFiles files)
{
    Job j;
    j.path = dir + "/" + base;
    j.dir = dir;
    j.base = base;
    j.made = j.tree = true;
    j.files = std::move(files);
    return push(std::move(j));
}

uint64_t Persist::remove(const std::string& path, const std::string& keep)
{
    Job j;
    j.path = path;
    j.keep = keep;
    j.unlink = true;
    return push(std::move(j));
}

uint64_t Persist::remove_batch(const std::string& root, std::vector<std::string> paths, std::vector<std::string> dirs,
                               std::function<bool()> card)
{
    auto rec = std::make_shared<PersistBatch>();
    size_t n = paths.size(), nd = dirs.size();
    auto failed = [this, rec, n, nd] {
        std::lock_guard<std::mutex> g(batch_mu_);
        if (rec->done)
            return;
        rec->errs.assign(n, EBUSY);
        rec->dirs.assign(nd, kBatchKept);
        rec->done = true;
    };
    auto fn = [this, rec, root, paths = std::move(paths), dirs = std::move(dirs), card = std::move(card)] {
        PersistBatch b;
        run_batch(root, paths, dirs, card, b);
        std::lock_guard<std::mutex> g(batch_mu_);
        *rec = std::move(b);
        rec->done = true;
    };
    uint64_t seq = call(root + "/", std::move(fn), std::move(failed));
    std::lock_guard<std::mutex> g(batch_mu_);
    batches_.emplace_back(seq, std::move(rec));
    return seq;
}

bool Persist::take_batch(uint64_t seq, PersistBatch& out)
{
    std::lock_guard<std::mutex> g(batch_mu_);
    for (auto it = batches_.begin(); it != batches_.end(); ++it)
        if (it->first == seq && it->second->done) {
            out = std::move(*it->second);
            batches_.erase(it);
            return true;
        }
    return false;
}

bool Persist::stop_at(const std::string& path, const std::function<bool()>& card)
{
    {
        std::lock_guard<std::mutex> g(mu_);
        if (under(path))
            return true;
    }
    return card && !card();
}

void Persist::run_batch(const std::string& root, const std::vector<std::string>& paths,
                        const std::vector<std::string>& dirs, const std::function<bool()>& card, PersistBatch& b)
{
    std::function<bool(const std::string&)> stop = [this, &card](const std::string& p) { return stop_at(p, card); };
    b.errs.assign(paths.size(), EBUSY);
    b.dirs.assign(dirs.size(), kBatchKept);
    for (size_t i = 0; i < paths.size(); i++) {
        const std::string& p = paths[i];
        if (batch_hook_)
            batch_hook_("unlink", p);
        if (stop(p))
            return;
        int fd = open_under(root, dir_of(p));
        if (fd < 0) {
            b.errs[i] = errno;
            continue;
        }
        if (::unlinkat(fd, p.c_str() + p.rfind('/') + 1, 0) == 0) {
            fsync(fd);
            b.errs[i] = 0;
        } else {
            b.errs[i] = errno == ENOENT ? 0 : errno;
        }
        ::close(fd);
    }
    for (size_t d = 0; d < dirs.size(); d++)
        b.dirs[d] = drop_folder(root, dirs[d], stop);
}

uint64_t Persist::move_list(const std::string& root, const std::string& from, const std::string& to,
                            std::function<bool()> card)
{
    auto rec = std::make_shared<PersistBatch>();
    auto failed = [this, rec] {
        std::lock_guard<std::mutex> g(batch_mu_);
        if (rec->done)
            return;
        rec->errs.assign(1, EBUSY);
        rec->at = MoveAt::Old;
        rec->done = true;
    };
    auto fn = [this, rec, root, from, to, card = std::move(card)] {
        PersistBatch b;
        b.errs.assign(1, run_move(root, from, to, card, b.at));
        std::lock_guard<std::mutex> g(batch_mu_);
        *rec = std::move(b);
        rec->done = true;
    };
    uint64_t seq = call(root + "/" + from, std::move(fn), std::move(failed));
    std::lock_guard<std::mutex> g(batch_mu_);
    batches_.emplace_back(seq, std::move(rec));
    return seq;
}

int Persist::run_move(const std::string& root, const std::string& from, const std::string& to,
                      const std::function<bool()>& card, MoveAt& at)
{
    at = MoveAt::Old;
    std::string path = root + "/" + from, dir = dir_of(path);
    if (stop_at(path, card))
        return EBUSY;
    int fd = open_under(root, dir);
    if (fd < 0)
        return errno;
    std::string old = base_of(from), name = base_of(to), tmp = name + ".tmp";
    struct stat st;
    bool has = fstatat(fd, old.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0;
    std::string src = has ? old : old + ".tmp";
    int err = 0;
    if (!has && fstatat(fd, src.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0)
        err = ENOENT;
    else if (list_taken(fd, old, name))
        err = EEXIST;
    else if (stop_at(path, card))
        err = EBUSY;
    if (err) {
        ::close(fd);
        return err;
    }
    ::unlinkat(fd, (old + ".new").c_str(), 0);
    if (has)
        ::unlinkat(fd, (old + ".tmp").c_str(), 0);
    fsync(fd);
    if (stop_at(path, card)) {
        ::close(fd);
        return EBUSY;
    }
    if (rename_at(fd, src.c_str(), tmp.c_str(), false) != 0) {
        err = errno;
        ::close(fd);
        return err;
    }
    fsync_file(fd, tmp);
    fsync(fd);
    at = MoveAt::Tmp;
    if (wrote_)
        wrote_(dir + "/" + tmp);
    if (rename_at(fd, tmp.c_str(), name.c_str(), true) == 0) {
        fsync_file(fd, name);
        fsync(fd);
        at = MoveAt::New;
        if (wrote_)
            wrote_(dir + "/" + name);
    } else {
        err = errno;
        if (rename_at(fd, tmp.c_str(), src.c_str(), true) == 0) {
            fsync_file(fd, src);
            fsync(fd);
            at = MoveAt::Old;
            if (wrote_)
                wrote_(dir + "/" + src);
        }
    }
    ::close(fd);
    return err;
}

int Persist::drop_folder(const std::string& root, const std::string& dir,
                         const std::function<bool(const std::string&)>& stop)
{
    if (batch_hook_)
        batch_hook_("list", dir);
    int up = open_under(root, dir_of(dir));
    if (up < 0)
        return kBatchKept;
    std::string base = dir.substr(dir.rfind('/') + 1);
    int fd = ::openat(up, base.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    auto drop = [&]() {
        std::vector<std::string> names, now;
        if (fd < 0 || !list_folder(fd, names) ||
            !std::all_of(names.begin(), names.end(), [&](const std::string& n) { return removable(fd, n); }))
            return kBatchKept;
        if (batch_hook_)
            batch_hook_("listed", dir);
        for (size_t i = 0; i < names.size(); i++) {
            std::string p = dir + "/" + names[i];
            if (batch_hook_)
                batch_hook_("unlink", p);
            if (stop(p))
                return kBatchKept;
            if (!list_folder(fd, now) || !std::equal(now.begin(), now.end(), names.begin() + i, names.end())) {
                fprintf(stderr, "funeos: delete: folder %s: changed\n", dir.c_str());
                return kBatchKept;
            }
            if (::unlinkat(fd, names[i].c_str(), 0) != 0) {
                int e = errno;
                return folder_failed(dir, "unlink " + names[i], e);
            }
        }
        if (batch_hook_)
            batch_hook_("rmdir", dir);
        if (stop(dir))
            return kBatchKept;
        if (::unlinkat(up, base.c_str(), AT_REMOVEDIR) != 0) {
            int e = errno;
            return folder_failed(dir, "rmdir", e);
        }
        fsync(up);
        return 0;
    };
    int r = drop();
    if (fd >= 0)
        ::close(fd);
    ::close(up);
    return r;
}

uint64_t Persist::call(std::function<void()> fn)
{
    Job j;
    j.fn = std::move(fn);
    return push(std::move(j));
}

uint64_t Persist::call(const std::string& path, std::function<void()> fn, std::function<void()> failed, bool gated)
{
    Job j;
    j.path = path;
    j.fn = std::move(fn);
    j.failed = std::move(failed);
    j.ungated = !gated;
    return push(std::move(j));
}

void Persist::run()
{
    plat::enter_thread("fd-persist", plat::Role::Persist);
    tid_ = self_tid();
    lower_priority(5, false);
    std::unique_lock<std::mutex> l(mu_);
    for (;;) {
        cv_.wait(l, [this] { return quit_ || (!q_.empty() && gate_ != 0); });
        if (q_.empty() && quit_)
            break;
        if (gate_ > 0)
            gate_--;
        Job j = std::move(q_.front());
        q_.pop_front();
        busy_ = j.path;
        busy_seq_ = j.seq;
        l.unlock();
        struct stat st;
        bool ok = true;
        PersistMade made{j.seq, "", 0};
        if (j.fn && !j.path.empty()) {
            bool gated = card_begin_ && !j.ungated;
            if (gated && !card_begin_()) {
                ok = gated = false;
                fprintf(stderr, "funeos: persist %s waited for the computer's card writes\n",
                        bt_masked(j.path).c_str());
            } else {
                j.fn();
            }
            if (gated && card_end_)
                card_end_();
        } else if (j.fn) {
            j.fn();
        } else if (j.made) {
            auto stop = [this, &j] {
                std::lock_guard<std::mutex> g(mu_);
                return under(j.path);
            };
            bool gated = card_begin_ && !fail_made_.load();
            if (int e = fail_made_.load()) {
                made.err = e;
            } else if (gated && !card_begin_()) {
                made.err = EBUSY;
                gated = false;
                fprintf(stderr, "funeos: persist %s waited for the computer's card writes\n",
                        bt_masked(j.path).c_str());
            } else {
                made.name = j.tree ? write_tree(j.dir, j.base, j.files, made.err, stop)
                                   : write_new_file(j.dir, j.base, j.ext, j.data, made.err);
            }
            if (gated && card_end_)
                card_end_();
            if (made.name.empty() && !made.err)
                made.err = EIO;
            if (made.err)
                fprintf(stderr, "funeos: persist %s failed: %s\n", bt_masked(j.path).c_str(), strerror(made.err));
        } else if (j.unlink) {
            ok = stat(j.keep.c_str(), &st) == 0;
            if (ok && ::unlink(j.path.c_str()) == 0)
                fsync_dir(dir_of(j.path));
            else if (ok)
                ok = errno == ENOENT;
        } else {
            errno = 0;
            ok = mkdirs(dir_of(j.path), dir_mode(j.mode)) && write_atomic(j.path, j.segs, j.tmp, j.mode, j.form);
            int err = errno;
            if (ok && wrote_)
                wrote_(j.path);
            if (ok && !rofs_.empty()) {
                rofs_.erase(std::remove(rofs_.begin(), rofs_.end(), fs_dev(j.path)), rofs_.end());
            } else if (!ok && err != EROFS) {
                fprintf(stderr, "funeos: persist %s failed\n", bt_masked(j.path).c_str());
            } else if (!ok) {
                dev_t dv = fs_dev(j.path);
                if (std::find(rofs_.begin(), rofs_.end(), dv) == rofs_.end()) {
                    fprintf(stderr, "funeos: persist %s failed, read only\n", bt_masked(j.path).c_str());
                    rofs_.push_back(dv);
                }
            }
        }
        l.lock();
        if (j.made) {
            if (gone_ && under(j.path)) {
                made.name.clear();
                made.err = EBUSY;
            }
            made_.push_back(made);
            if (made_.size() > kMadeKept)
                made_.erase(made_.begin(), made_.end() - kMadeKept);
        } else if (!ok || (gone_ && under(j.path))) {
            fail(j);
        }
        if (card_job(j))
            card_writes_++;
        busy_.clear();
        busy_seq_ = 0;
        if (!held_.empty())
            ack_ = gen_.load();
        cv_.notify_all();
    }
}

bool remove_tmp(const std::string& dir, const std::string& keep)
{
    DIR* d = opendir(dir.c_str());
    if (!d)
        return false;
    bool any = false;
    while (dirent* e = readdir(d)) {
        size_t n = strlen(e->d_name);
        if (n > 4 && strcmp(e->d_name + n - 4, ".tmp") == 0 && e->d_name != keep &&
            unlink((dir + "/" + e->d_name).c_str()) == 0)
            any = true;
    }
    closedir(d);
    return any;
}

std::string write_new_file(const std::string& dir, const std::string& base, const std::string& ext,
                           const std::vector<uint8_t>& data, int& err)
{
    errno = 0;
    if (!mkdirs(dir)) {
        err = errno ? errno : EIO;
        return "";
    }
    for (int n = 1; n <= kNameTries; n++) {
        std::string name = numbered(base, n) + ext, path = dir + "/" + name;
        struct stat st;
        if (lstat(path.c_str(), &st) == 0) {
            if (S_ISREG(st.st_mode) && (size_t)st.st_size == data.size() && same_file(path, data)) {
                err = 0;
                return name;
            }
            continue;
        }
        if (create_file(path, data, err)) {
            fsync_dir(dir);
            return name;
        }
        if (err != EEXIST)
            return "";
    }
    err = EEXIST;
    return "";
}

std::string commit_dir(const std::string& tmp, const std::string& base, int& err,
                       const std::function<void(const std::string&)>& before)
{
    std::string dir = dir_of(tmp);
    for (int n = 1; n <= kNameTries; n++) {
        std::string name = numbered(base, n), path = dir + "/" + name;
        if (::mkdir(path.c_str(), 0755) != 0) {
            if (errno == EEXIST)
                continue;
            err = errno;
            return "";
        }
        if (before)
            before(path);
        if (::rename(tmp.c_str(), path.c_str()) == 0) {
            fsync_dir(dir);
            err = 0;
            return name;
        }
        err = errno;
        if (err != ENOTEMPTY && err != EEXIST) {
            ::rmdir(path.c_str());
            return "";
        }
    }
    err = EEXIST;
    return "";
}

size_t backup_prefix_len(const std::string& name)
{
    return name.compare(0, 7, "funeOS ") == 0 ? 7 : name.compare(0, 5, "fune ") == 0 ? 5 : 0;
}

void remove_tmp_backups(const std::string& dir)
{
    std::vector<std::string> names;
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d)) {
            std::string n = e->d_name;
            size_t p = backup_prefix_len(n);
            if (p && n.size() > p + 4 && n.compare(n.size() - 4, 4, ".tmp") == 0)
                names.push_back(n);
        }
        closedir(d);
    }
    for (const std::string& n : names) {
        struct stat st;
        if (lstat((dir + "/" + n).c_str(), &st) == 0 && S_ISDIR(st.st_mode))
            remove_tree(dir + "/" + n);
    }
    if (!names.empty())
        fsync_dir(dir);
}

}
