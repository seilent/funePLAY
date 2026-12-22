#include "listwriter.h"

#include <algorithm>
#include <cerrno>
#include <pthread.h>

#include "../funeos/player/core/log.h"
#include "../funeos/player/lib/m3u.h"
#include "../funeos/player/lib/util.h"

namespace fp {

namespace {

int card_at(const fd::TreeFs& fs, const CardFs& card, const std::string& path, std::vector<uint8_t>& raw,
            CardBase& out, std::string& at)
{
    out = CardBase{};
    raw.clear();
    at = path;
    CardStat st;
    int e = card.stat(at, st);
    if (e == ENOENT) {
        at = path + ".tmp";
        e = card.stat(at, st);
    }
    if (e)
        return e;
    fd::TreeRes r = fs.read(at, raw, kCardCap);
    if (r.cls == fd::TreeErr::Gone)
        return ENOENT;
    if (r.cls != fd::TreeErr::Ok)
        return r.err ? r.err : EIO;
    if (raw.size() > kCardCap)
        return EFBIG;
    out = card_of(raw);
    out.mtime = st.mtime_ms;
    return 0;
}

std::string dir_part(const std::string& source)
{
    return source.find('/') == std::string::npos ? "" : fd::dir_of(source);
}

const char* op_name(CardOp op)
{
    switch (op) {
    case CardOp::Put:
        return "write";
    case CardOp::Make:
        return "create";
    case CardOp::Drop:
        return "delete";
    case CardOp::Move:
        return "rename";
    case CardOp::Read:
        return "read";
    }
    return "";
}

}

int card_read(const fd::TreeFs& fs, const CardFs& card, const std::string& path, std::vector<uint8_t>& raw,
              CardBase& out)
{
    std::string at;
    return card_at(fs, card, path, raw, out, at);
}

CardBase card_of(const std::vector<uint8_t>& bytes)
{
    CardBase b;
    b.size = int64_t(bytes.size());
    b.mtime = -1;
    b.hash = fd::hash64(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    return b;
}

std::string card_free(const std::string& dir, const std::string& stem, int n)
{
    std::string name = n > 0 ? stem + " " + std::to_string(n) : stem;
    return (dir.empty() ? "" : dir + "/") + name + ".m3u8";
}

ListWriter::ListWriter(const fd::TreeFs& fs, const CardFs& card, const Remover& remover, std::string tree)
    : fs_(fs), card_(card), remover_(remover), tree_(std::move(tree))
{
}

ListWriter::~ListWriter()
{
    stop();
}

void ListWriter::post(CardJob j)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        if (quit_)
            return;
        queued_.push_back(std::move(j));
        if (!th_.joinable()) {
            th_ = std::thread([this] { run(); });
            pthread_setname_np(th_.native_handle(), "fp-lists");
        }
    }
    cv_.notify_all();
}

void ListWriter::reserve(const std::string& source, bool on)
{
    std::string k = fd::m3u_fold(source);
    std::lock_guard<std::mutex> l(mu_);
    auto it = std::find(reserved_.begin(), reserved_.end(), k);
    if (on && it == reserved_.end())
        reserved_.push_back(k);
    else if (!on && it != reserved_.end())
        reserved_.erase(it);
}

bool ListWriter::held(const std::string& source) const
{
    std::string k = fd::m3u_fold(source);
    std::lock_guard<std::mutex> l(mu_);
    return std::find(reserved_.begin(), reserved_.end(), k) != reserved_.end();
}

bool ListWriter::claim(const std::string& source)
{
    std::string k = fd::m3u_fold(source);
    std::lock_guard<std::mutex> l(mu_);
    if (std::find(reserved_.begin(), reserved_.end(), k) != reserved_.end())
        return false;
    reserved_.push_back(k);
    return true;
}

bool ListWriter::take(CardJob& out)
{
    std::lock_guard<std::mutex> l(mu_);
    if (done_.empty())
        return false;
    out = std::move(done_.front());
    done_.pop_front();
    return true;
}

void ListWriter::stop()
{
    {
        std::lock_guard<std::mutex> l(mu_);
        quit_ = true;
    }
    cv_.notify_all();
    if (th_.joinable())
        th_.join();
}

void ListWriter::run()
{
    std::unique_lock<std::mutex> l(mu_);
    for (;;) {
        cv_.wait(l, [this] { return quit_ || !queued_.empty(); });
        if (quit_)
            return;
        CardJob j = std::move(queued_.front());
        queued_.pop_front();
        l.unlock();
        switch (j.op) {
        case CardOp::Put:
            put(j);
            break;
        case CardOp::Make:
            make(j);
            break;
        case CardOp::Drop:
            drop(j);
            break;
        case CardOp::Move:
            move(j);
            break;
        case CardOp::Read:
            read(j, j.source);
            break;
        }
        bool wrote = j.op == CardOp::Put || j.op == CardOp::Drop || (j.op == CardOp::Make && !j.tag);
        bool reread = j.op == CardOp::Read || (wrote && j.err && j.err != ECANCELED && !quit_);
        if (reread && j.op != CardOp::Read)
            read(j, j.op == CardOp::Make ? j.to : j.source);
        fd::log_info("funeplayer: playlist %s %s%s%s%s, %d%s%s\n", op_name(j.op), j.source.c_str(),
                     j.wrote.empty() || j.wrote == j.source ? "" : " to ", j.wrote == j.source ? "" : j.wrote.c_str(),
                     j.kept ? ", the card file kept" : "", j.err, reread ? ", read " : "",
                     reread ? std::to_string(j.card_err).c_str() : "");
        l.lock();
        done_.push_back(std::move(j));
    }
}

void ListWriter::read(CardJob& j, const std::string& source) const
{
    std::string at;
    CardBase base;
    j.card_err = card_at(fs_, card_, path(source), j.card_bytes, base, at);
    if (j.card_err)
        j.card_bytes.clear();
}

void ListWriter::settle(CardJob& j) const
{
    std::vector<uint8_t> raw;
    CardBase cur, mine = card_of(j.bytes);
    bool read = card_read(fs_, card_, path(j.wrote), raw, cur) == 0;
    j.now = read && cur.size == mine.size && cur.hash == mine.hash ? cur : mine;
}

void ListWriter::put(CardJob& j) const
{
    std::vector<uint8_t> raw;
    CardBase cur, mine = card_of(j.bytes);
    std::string at;
    int e = card_at(fs_, card_, path(j.source), raw, cur, at);
    if (e && e != ENOENT && e != EFBIG) {
        j.err = e;
        return;
    }
    auto holds = [&cur](const CardBase& b) { return b.known() && cur.size == b.size && cur.hash == b.hash; };
    if (!e && holds(mine) && at == path(j.source)) {
        j.wrote = j.source;
        j.now = cur;
        return;
    }
    bool based = j.base.known() && (cur == j.base || (j.base.mtime == -1 && holds(j.base)));
    if (!e && (based || holds(mine) || holds(j.pend))) {
        j.err = card_.write(path(j.source), j.bytes, false);
        if (!j.err) {
            j.wrote = j.source;
            settle(j);
        }
        return;
    }
    j.to = e == ENOENT ? j.source : "";
    fresh(j, dir_part(j.source));
    j.kept = j.wrote != j.source;
    if (j.kept && !e && !j.err) {
        j.card_bytes = std::move(raw);
        j.card_err = 0;
    }
}

void ListWriter::make(CardJob& j) const
{
    if (!j.to.empty()) {
        std::vector<uint8_t> raw;
        CardBase cur, mine = card_of(j.bytes);
        std::string at;
        if (card_at(fs_, card_, path(j.to), raw, cur, at) == 0 && at == path(j.to) && cur.size == mine.size &&
            cur.hash == mine.hash) {
            j.wrote = j.to;
            j.now = cur;
            return;
        }
    }
    fresh(j, j.source);
}

bool ListWriter::fresh(CardJob& j, const std::string& dir) const
{
    bool first = !j.to.empty();
    int n = j.from;
    for (;;) {
        std::string at;
        if (first) {
            at = j.to;
            first = false;
        } else {
            if (n >= kCardNames) {
                j.err = EEXIST;
                return false;
            }
            std::string name = j.stem + " " + std::to_string(n++);
            if (std::find(j.used.begin(), j.used.end(), fd::m3u_fold(name)) != j.used.end())
                continue;
            at = card_free(dir, name, 0);
        }
        if (quit_) {
            j.err = ECANCELED;
            return false;
        }
        std::string k = fd::m3u_fold(at);
        bool pushed = false;
        {
            std::lock_guard<std::mutex> l(mu_);
            bool held = std::find(reserved_.begin(), reserved_.end(), k) != reserved_.end();
            if (held && at != j.to)
                continue;
            if (!held) {
                reserved_.push_back(k);
                pushed = true;
            }
        }
        int e = card_.write(path(at), j.bytes, true);
        if (e && pushed) {
            std::lock_guard<std::mutex> l(mu_);
            auto it = std::find(reserved_.begin(), reserved_.end(), k);
            if (it != reserved_.end())
                reserved_.erase(it);
        }
        if (e == EEXIST)
            continue;
        j.err = e;
        if (e)
            return false;
        j.wrote = at;
        j.claimed = pushed;
        settle(j);
        return true;
    }
}

void ListWriter::drop(CardJob& j) const
{
    std::vector<uint8_t> raw;
    CardBase cur;
    std::string at;
    int e = card_at(fs_, card_, path(j.source), raw, cur, at);
    if (e == ENOENT)
        return;
    if (e && e != EFBIG) {
        j.err = e;
        return;
    }
    bool based = j.base.known() && (cur == j.base || (j.base.mtime == -1 && cur.size == j.base.size &&
                                                      cur.hash == j.base.hash));
    if (!e && j.bare && !j.base.known()) {
        j.now = cur;
        j.err = remover_.unlink(at, cur.size);
        return;
    }
    if (e || !based) {
        j.kept = true;
        return;
    }
    j.err = remover_.unlink(at, cur.size);
}

void ListWriter::move(CardJob& j) const
{
    std::vector<uint8_t> raw;
    j.err = card_.rename(path(j.source), path(j.to));
    if (j.err == ENOENT) {
        CardBase at;
        if (card_read(fs_, card_, path(j.to), raw, at) == 0 &&
            (!j.base.known() || (at.size == j.base.size && at.hash == j.base.hash)))
            j.err = 0;
    }
    if (j.err)
        return;
    j.wrote = j.to;
    if (card_read(fs_, card_, path(j.wrote), raw, j.now) == 0)
        j.bytes = std::move(raw);
}

}
