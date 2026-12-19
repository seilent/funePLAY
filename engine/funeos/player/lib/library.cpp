#include "library.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <unordered_map>

#include "../board/board.h"
#include "../core/ifaces.h"
#include "../core/log.h"
#include "../ui/tokens.h"
#include "section.h"
#include "tags.h"
#include "util.h"

namespace fd {

namespace {

constexpr size_t kNewest = (size_t)(tok::history_rows >> 16);
constexpr size_t kTouchedMax = 4096;

std::shared_ptr<const SearchIndex> search_index(const std::shared_ptr<const Snapshot>& s)
{
    auto t0 = std::chrono::steady_clock::now();
    std::shared_ptr<const SearchIndex> x = SearchIndex::build(s);
    log_info("funeos: search index %u tracks in %lld ms, %zu kB\n", s->tracks(),
             (long long)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count(),
             x->bytes() / 1024);
    return x;
}

void put_u32(std::vector<uint8_t>& b, uint32_t v) { b.insert(b.end(), (const uint8_t*)&v, (const uint8_t*)&v + 4); }

std::vector<uint8_t> eq_files_bytes(const std::vector<std::string>& files)
{
    std::vector<uint8_t> b(kEqFilesMagic, kEqFilesMagic + 8);
    put_u32(b, kEqFilesVersion);
    put_u32(b, (uint32_t)files.size());
    for (const std::string& f : files) {
        put_u32(b, (uint32_t)f.size());
        b.insert(b.end(), f.begin(), f.end());
    }
    put_u32(b, crc32(b.data(), b.size()));
    return b;
}

bool load_eq_files(const std::string& dir, std::vector<std::string>& out)
{
    std::vector<uint8_t> b;
    if (!read_file(dir + "/" + kEqFilesFile, b, 1u << 20) || b.size() < 20 || memcmp(b.data(), kEqFilesMagic, 8) != 0)
        return false;
    uint32_t crc, ver, n;
    memcpy(&crc, b.data() + b.size() - 4, 4);
    memcpy(&ver, b.data() + 8, 4);
    memcpy(&n, b.data() + 12, 4);
    size_t at = 16, end = b.size() - 4;
    if (crc32(b.data(), end) != crc || ver != kEqFilesVersion || n > (end - at) / 4)
        return false;
    std::vector<std::string> files(n);
    for (std::string& f : files) {
        uint32_t k;
        if (end - at < 4)
            return false;
        memcpy(&k, b.data() + at, 4);
        at += 4;
        if (end - at < k)
            return false;
        f.assign((const char*)b.data() + at, k);
        at += k;
    }
    if (at != end)
        return false;
    out = std::move(files);
    return true;
}

void signal_fd(plat::WakeFd fd) { plat::wake_signal(fd); }

}

Library::~Library() { stop(); }

bool Library::start(const ScanOptions& o, Persist* persist, bool scan_now, bool cards)
{
    o_ = o;
    o_.cancel = &cancel_;
    persist_ = persist;
    cards_ = cards;
    scan_ok_ = !cards;
    if (cards) {
        store_.attach(o.data_dir, persist, o.pkg);
        store_.keep_spot();
        store_.tidy();
    }
    efd_ = plat::wake_open();
    if (!plat::wake_ok(efd_))
        return false;
    want_ = confirm_ = scan_now;
    asked_ = scan_now ? 1 : 0;
    th_ = std::thread([this] { run(); });
    plat::name_thread(th_.native_handle(), "fd-library");
    return true;
}

void Library::stop()
{
    {
        std::lock_guard<std::mutex> l(mu_);
        quit_ = true;
        cancel_ = true;
    }
    cv_.notify_all();
    if (th_.joinable())
        th_.join();
    if (plat::wake_ok(efd_)) {
        plat::wake_close(efd_);
        efd_ = plat::kNoWake;
    }
}

bool Library::mark_id(const std::string& path, std::string& id)
{
    struct stat st;
    if (stat(path.c_str(), &st) != 0)
        return false;
    id = std::to_string(st.st_ino) + " " + std::to_string(st.st_size) + " " + std::to_string(st.st_mtim.tv_sec) + "." +
         std::to_string(st.st_mtim.tv_nsec);
    std::vector<uint8_t> b;
    if (read_file(path, b, 64))
        id.append(" ").append(b.begin(), b.end());
    return true;
}

bool Library::lent_mark(const std::string& mark, std::string& id)
{
    std::string held = mark + ".done";
    if (access(mark.c_str(), F_OK) != 0 && ::rename(held.c_str(), mark.c_str()) == 0)
        fsync_dir(dir_of(mark));
    return mark_id(mark, id);
}

void Library::drop_mark(const std::string& mark, const std::string& seen)
{
    std::string held = mark + ".done", now;
    if (::rename(mark.c_str(), held.c_str()) != 0)
        return;
    if (!mark_id(held, now) || now != seen) {
        if (::link(held.c_str(), mark.c_str()) != 0 && errno != EEXIST)
            fprintf(stderr, "funeos: library %s not put back: %s\n", mark.c_str(), strerror(errno));
        else
            fsync_dir(dir_of(mark));
    }
    ::unlink(held.c_str());
    fsync_dir(dir_of(mark));
}

void Library::want(bool confirm)
{
    confirm_ = want_ ? confirm_ && confirm : confirm;
    want_ = true;
}

uint32_t Library::ask()
{
    uint32_t n = ++asked_;
    if (!scan_ok_ && !req_.present)
        close_asks(ScanStatus::CardOut, false);
    return n;
}

void Library::close_asks(ScanStatus s, bool ok)
{
    if (answered_ >= asked_)
        return;
    answered_ = asked_;
    answer_ = s;
    answer_ok_ = ok;
}

uint32_t Library::rescan(bool confirm)
{
    uint32_t n;
    {
        std::lock_guard<std::mutex> l(mu_);
        want(confirm);
        full_ = true;
        touched_.clear();
        n = ask();
    }
    cv_.notify_all();
    return n;
}

uint32_t Library::rescan_sourceless()
{
    uint32_t n;
    {
        std::lock_guard<std::mutex> l(mu_);
        touched_by_.clear();
        sourceless_ = true;
        want(false);
        full_ = true;
        touched_.clear();
        n = ask();
    }
    cv_.notify_all();
    return n;
}

uint32_t Library::rebuild()
{
    uint32_t n;
    {
        std::lock_guard<std::mutex> l(mu_);
        if (rebuilding_ > answered_)
            return rebuilding_;
        reparse_ = true;
        full_ = true;
        touched_.clear();
        want(false);
        n = ask();
    }
    cv_.notify_all();
    return n;
}

uint32_t Library::requested() const
{
    std::lock_guard<std::mutex> l(mu_);
    return asked_;
}

uint32_t Library::scan_done() const
{
    std::lock_guard<std::mutex> l(mu_);
    return answered_;
}

ScanStatus Library::scan_status() const
{
    std::lock_guard<std::mutex> l(mu_);
    return answer_;
}

bool Library::scan_ok() const
{
    std::lock_guard<std::mutex> l(mu_);
    return answer_ok_;
}

uint32_t Library::scan_not_read() const
{
    std::lock_guard<std::mutex> l(mu_);
    return not_read_n_;
}

uint32_t Library::scan_fails() const
{
    std::lock_guard<std::mutex> l(mu_);
    return fails_;
}

uint32_t Library::scan_raw_faults() const
{
    std::lock_guard<std::mutex> l(mu_);
    return raw_faults_;
}

std::string Library::scan_card() const
{
    std::lock_guard<std::mutex> l(mu_);
    return raw_card_;
}

void Library::rescan_paths(const std::vector<std::string>& paths, const std::vector<LogBy>& by)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        if (by.empty()) {
            touched_by_.clear();
            sourceless_ = true;
        }
        bool keep = !sourceless_;
        for (size_t i = 0; i < paths.size() && (!full_ || (keep && i < by.size())); i++) {
            const std::string& p = paths[i];
            if (p.size() <= o_.root.size() || p.compare(0, o_.root.size(), o_.root) != 0 || p[o_.root.size()] != '/')
                continue;
            std::string rel = p.substr(o_.root.size() + 1);
            if (rel.empty() || rel[0] == '.' || rel.find("/.") != std::string::npos)
                continue;
            if (keep && i < by.size())
                touched_by_[rel] = by[i];
            if (!full_)
                touched_.push_back(rel);
        }
        if (touched_by_.size() > kTouchedMax)
            touched_by_.clear();
        if (!full_) {
            if (touched_.size() > kTouchedMax) {
                full_ = true;
                touched_.clear();
            } else if (touched_.empty() && !want_) {
                return;
            }
        }
        want(false);
        ask();
    }
    cv_.notify_all();
}

void Library::hold(bool on)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        held_ = on;
        cancel_ = on;
        holding_ = on;
        if (on) {
            touched_by_.clear();
            sourceless_ = true;
            gen_++;
            done_ = ArtistKeys{};
            done_ready_ = false;
            if (!scanning_.load() && !touching_)
                ack_ = gen_.load();
        }
    }
    cv_.notify_all();
}

void Library::card(const CardReq& r)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        card_gen_++;
        req_ = r;
        card_want_ = true;
        mseq_.answer = CardAnswer::Pending;
        mseq_.card = CardPin{};
        if (mount_want_)
            mseq_.done = mseq_.want;
        mount_want_ = false;
        scan_ok_ = false;
        close_asks(ScanStatus::CardOut, false);
        answer_ = ScanStatus::CardOut;
        confirm_ = true;
        touched_.clear();
        touched_by_.clear();
        sourceless_ = false;
        full_ = false;
        reparse_ = false;
        cancel_ = true;
        ready_.reset();
        search_.reset();
        artists_.reset();
        moves_.clear();
        id_moves_.clear();
        not_read_.clear();
        last_not_read_.clear();
        last_held_.clear();
        not_read_n_ = 0;
        raw_faults_ = 0;
        raw_card_.clear();
        lists_.reset();
        eq_.reset();
        done_ = ArtistKeys{};
        done_ready_ = false;
    }
    cv_.notify_all();
}

void Library::mounted(const std::string& names)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        names_ = names;
        mount_want_ = true;
        mseq_.want++;
    }
    cv_.notify_all();
}

void Library::formatted(const CardId& c)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        formatted_.push_back(c);
    }
    cv_.notify_all();
}

uint32_t Library::card_gen() const
{
    std::lock_guard<std::mutex> l(mu_);
    return card_gen_;
}

MountSeq Library::mount_seq() const
{
    std::lock_guard<std::mutex> l(mu_);
    MountSeq m = mseq_;
    m.unread = ready_ != nullptr;
    return m;
}

bool Library::take_done(ArtistKeys& out)
{
    std::lock_guard<std::mutex> l(mu_);
    if (!done_ready_)
        return false;
    out = std::move(done_);
    done_ = ArtistKeys{};
    done_ready_ = false;
    based_ = out.keep;
    return true;
}

std::shared_ptr<const Snapshot> Library::take(std::vector<uint32_t>* newest, std::shared_ptr<const Folders>* folders,
                                              AlbumMoves* moves, std::shared_ptr<const SearchIndex>* search,
                                              CardView* card, IdMoves* ids, std::vector<std::string>* not_read,
                                              std::shared_ptr<const KeyTable>* keys,
                                              std::shared_ptr<const AlbumArtistList>* artists)
{
    if (plat::wake_ok(efd_))
        plat::wake_drain(plat::wake_fd(efd_));
    std::lock_guard<std::mutex> l(mu_);
    std::shared_ptr<const Snapshot> s;
    s.swap(ready_);
    if (card) {
        *card = ready_card_;
        card->latest = card_gen_;
    }
    if (newest)
        newest->swap(newest_);
    if (folders)
        folders->swap(folders_);
    if (keys)
        keys->swap(keys_);
    keys_.reset();
    if (moves)
        moves->swap(moves_);
    if (ids)
        ids->swap(id_moves_);
    if (not_read)
        not_read->swap(not_read_);
    if (search)
        search->swap(search_);
    if (artists)
        artists->swap(artists_);
    moves_.clear();
    id_moves_.clear();
    not_read_.clear();
    search_.reset();
    artists_.reset();
    return s;
}

void Library::set_artists(bool on)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        if (on == artists_on_)
            return;
        artists_on_ = on;
        artists_want_ = on;
        artists_.reset();
    }
    cv_.notify_all();
}

std::shared_ptr<const PlaylistSet> Library::take_playlists()
{
    std::lock_guard<std::mutex> l(mu_);
    std::shared_ptr<const PlaylistSet> p;
    p.swap(lists_);
    return lists_gen_ == card_gen_ ? p : nullptr;
}

std::shared_ptr<const std::vector<std::string>> Library::take_eq_files()
{
    std::lock_guard<std::mutex> l(mu_);
    std::shared_ptr<const std::vector<std::string>> p;
    p.swap(eq_);
    return eq_gen_ == card_gen_ ? p : nullptr;
}

void Library::publish_eq(std::vector<std::string> files, uint32_t gen)
{
    std::vector<uint8_t> b = eq_files_bytes(files);
    std::string path = o_.data_dir + "/" + kEqFilesFile;
    if (persist_)
        persist_->write(path, std::move(b), "", board::kDataMode);
    else
        write_atomic(path, b.data(), b.size(), "", board::kDataMode);
    std::lock_guard<std::mutex> l(mu_);
    if (gen != card_gen_)
        return;
    eq_ = std::make_shared<const std::vector<std::string>>(std::move(files));
    eq_gen_ = gen;
}

void Library::publish_lists(PlaylistSet set, uint32_t gen)
{
    std::vector<uint8_t> b = playlists_bytes(set);
    std::string path = o_.data_dir + "/" + kPlaylistsFile;
    if (persist_)
        persist_->write(path, std::move(b), "", board::kDataMode);
    else
        write_atomic(path, b.data(), b.size(), "", board::kDataMode);
    std::lock_guard<std::mutex> l(mu_);
    if (gen != card_gen_)
        return;
    lists_ = std::make_shared<const PlaylistSet>(std::move(set));
    lists_gen_ = gen;
}

ScanStats Library::last() const
{
    std::lock_guard<std::mutex> l(mu_);
    return last_;
}

bool Library::publish(const std::shared_ptr<const Snapshot>& s, uint32_t gen, bool adopted, bool indexed)
{
    std::vector<uint32_t> nw;
    std::shared_ptr<const Folders> fs;
    std::shared_ptr<const KeyTable> ks = key_table(s);
    PlaylistSet set;
    bool lists = false;
    std::vector<std::string> eq;
    if (!dir_.empty())
        load_eq_files(dir_, eq);
    if (s->tracks() && !dir_.empty()) {
        nw = newest_albums(*s, dir_, kNewest);
        fs = Folders::build(*s, dir_ + "/" + kPathsFile);
        lists = load_playlists(dir_, s->head().paths_stamp, set);
    }
    std::shared_ptr<const AlbumArtistList> al = s->tracks() ? artists_for(s) : nullptr;
    {
        std::lock_guard<std::mutex> l(mu_);
        if (gen != card_gen_)
            return false;
        ready_ = s;
        ready_card_ = CardView{gen, gen, dir_, false, adopted, indexed};
        not_read_.clear();
        newest_.swap(nw);
        folders_ = std::move(fs);
        keys_ = std::move(ks);
        search_.reset();
        artists_ = artists_on_ ? std::move(al) : nullptr;
        if (artists_)
            artists_want_ = false;
        if (lists || cards_) {
            lists_ = std::make_shared<const PlaylistSet>(std::move(set));
            lists_gen_ = gen;
        }
        eq_ = std::make_shared<const std::vector<std::string>>(std::move(eq));
        eq_gen_ = gen;
    }
    signal_fd(efd_);
    boot_done();
    if (s->tracks())
        publish_index(s);
    return true;
}

void Library::boot_done()
{
    if (!boot_)
        return;
    boot_ = false;
    lower_priority(19, true);
}

std::shared_ptr<const Snapshot> Library::switch_to(const CardReq& r, uint32_t gen)
{
    id_ = r.id;
    dir_ = r.present ? store_.find(r.id) : "";
    o_.data_dir = dir_.empty() ? store_.root() : dir_;
    std::string err;
    bool named = !dir_.empty() && !id_.fs.empty();
    if (named)
        finish_pair(dir_);
    bool known = named && Snapshot::probe(dir_, &err);
    {
        std::lock_guard<std::mutex> l(mu_);
        if (gen == card_gen_)
            mseq_.answer = known ? CardAnswer::Yes : CardAnswer::No;
    }
    signal_fd(efd_);
    std::shared_ptr<const Snapshot> s;
    if (known)
        s = Snapshot::load(dir_, &err);
    if (s)
        log_info("funeos: library %u tracks from %s\n", s->tracks(), dir_.c_str());
    else if (!dir_.empty())
        log_info("funeos: library none in %s, %s\n", dir_.c_str(), id_.fs.empty() ? "no card id" : err.c_str());
    if (!publish(s ? s : Snapshot::empty(), gen, false, s != nullptr))
        return nullptr;
    return s;
}

void Library::mount_card(const std::string& names, uint32_t gen, std::shared_ptr<const Snapshot>& cur)
{
    if (dir_.empty())
        return;
    store_.finish_tmp();
    CardId have;
    if (store_.read(dir_, have) && !have.names.empty() && have.names != names)
        fprintf(stderr, "funeos: sd names %s replaced by %s, the index is scanned again\n", have.names.c_str(),
                names.c_str());
    if (id_.fs.empty())
        store_.wipe(dir_);
    bool adopted = !id_.fs.empty() && store_.adopt(dir_, id_, o_.root);
    CardId c = id_;
    c.names = names;
    auto pinned = [this, gen](const CardPin& p) {
        std::lock_guard<std::mutex> l(mu_);
        if (gen == card_gen_)
            mseq_.card = p;
    };
    if (card_pin) {
        CardPin pin = card_pin(o_.root, id_, pinned);
        c.card = pin.state == CardIdState::IoError ? have.card : pin.id;
    }
    store_.claim(dir_, c);
    store_.prune(dir_);
    if (adopted) {
        std::string err;
        std::shared_ptr<const Snapshot> s = Snapshot::load(dir_, &err);
        if (publish(s ? s : Snapshot::empty(), gen, true, s != nullptr))
            cur = s;
    }
    std::lock_guard<std::mutex> l(mu_);
    if (gen == card_gen_)
        scan_ok_ = true;
}

void Library::run()
{
    plat::enter_thread("fd-library", plat::Role::Library);
    tid_ = self_tid();
    boot_ = true;
    std::string err;
    std::shared_ptr<const Snapshot> cur;
    bool marked = false;
    if (cards_)
        store_.finish_tmp();
    if (!cards_) {
        dir_ = o_.data_dir;
        cur = Snapshot::load(o_.data_dir, &err);
        if (cur) {
            log_info("funeos: library %u tracks from %s\n", cur->tracks(), o_.data_dir.c_str());
            publish(cur, 0, false, true);
        } else {
            fprintf(stderr, "funeos: library.bin %s, scanning from scratch\n", err.c_str());
        }
    }
    for (;;) {
        enum class Job { Card, Formatted, Artists, Mount, Scan } job;
        ScanOptions so;
        LogHint sources;
        CardReq req;
        std::string names;
        std::vector<CardId> fmt;
        uint32_t gen, want = 0, asked = 0;
        bool lent = false, sourceless = false;
        std::string mark0;
        {
            std::unique_lock<std::mutex> l(mu_);
            cv_.wait(l, [this] {
                return quit_ || card_want_ || !formatted_.empty() || artists_want_ || (mount_want_ && !held_) ||
                       (want_ && !held_ && scan_ok_);
            });
            if (quit_)
                return;
            gen = card_gen_;
            if (card_want_) {
                job = Job::Card;
                req = req_;
                card_want_ = false;
            } else if (!formatted_.empty()) {
                job = Job::Formatted;
                fmt.swap(formatted_);
            } else if (artists_want_) {
                job = Job::Artists;
                artists_want_ = false;
            } else if (mount_want_) {
                job = Job::Mount;
                names = names_;
                mount_want_ = false;
                want = mseq_.want;
                touching_ = true;
            } else {
                job = Job::Scan;
                asked = asked_;
                want_ = false;
                cancel_ = false;
                scanning_ = true;
                so = o_;
                so.reparse = reparse_;
                reparse_ = false;
                rebuilding_ = so.reparse ? asked : 0;
                so.partial = !full_ && !touched_.empty();
                lent = !so.partial && !so.writer_mark.empty() && lent_mark(so.writer_mark, mark0);
                so.confirm = confirm_ && !so.partial && !lent && !so.reparse;
                so.raw_fails = raw_fails_;
                if (so.partial) {
                    so.touched.swap(touched_);
                    std::sort(so.touched.begin(), so.touched.end());
                    so.touched.erase(std::unique(so.touched.begin(), so.touched.end()), so.touched.end());
                }
                touched_.clear();
                sources.swap(touched_by_);
                sourceless = sourceless_;
                sourceless_ = false;
                full_ = false;
            }
        }
        if (job == Job::Card) {
            cur.reset();
            cur = switch_to(req, gen);
            continue;
        }
        if (job == Job::Formatted) {
            for (const CardId& c : fmt)
                store_.drop(c);
            continue;
        }
        if (job == Job::Artists) {
            if (cur && cur->tracks())
                publish_artists(cur);
            continue;
        }
        if (job == Job::Mount) {
            mount_card(names, gen, cur);
            {
                std::lock_guard<std::mutex> l(mu_);
                touching_ = false;
                mseq_.gen = gen;
                mseq_.done = std::max(mseq_.done, want);
                mseq_.outcome = cur ? MountOutcome::Index : MountOutcome::None;
                mseq_.scan_open = !cur && scan_ok_ && gen == card_gen_;
                if (held_)
                    ack_ = gen_.load();
            }
            cv_.notify_all();
            continue;
        }
        boot_done();
        if (cards_) {
            store_.prune(dir_);
            so.drop_seq = store_.drop_seq();
        }
        found_ = 0;
        so.on_file = [this, &cur](const std::atomic<bool>& cancel) {
            if (cancel.load())
                return;
            std::unique_lock<std::mutex> l(mu_);
            if (!artists_want_ || !cur || !cur->tracks())
                return;
            l.unlock();
            publish_artists(cur);
        };
        ScanStats st;
        std::shared_ptr<const Snapshot> next = scan_library(so, cur, persist_, &found_, st);
        if (st.raw_failed)
            raw_fails_ = st.raw_fails;
        AlbumMoves moves;
        moves.swap(st.moves);
        IdMoves ids;
        ids.swap(st.ids);
        LogDiff diff;
        diff.moves.swap(st.moved);
        diff.side.swap(st.side);
        diff.walked.swap(st.walked);
        std::string of = so.partial ? " of " + std::to_string(so.touched.size()) + " paths" : "";
        std::string raw = st.raw_why.empty() ? ""
                          : st.raw_failed
                              ? ", raw pass failed, " + std::to_string(st.raw_fails) + " since start: " + st.raw_why
                              : ", no raw pass: " + st.raw_why;
        log_info("funeos: scan%s %s: %u tracks, %u parsed, %u reused, %u removed, %u not read, %u unplayable in %lld "
                 "ms, raw %lld ms, %u changed dirs, peak anon %ld kB, %u books, %u to split, %u mp3 walks in %lld "
                 "ms%s%s%s%s%s%s%s%s\n",
                of.c_str(),
                st.status != ScanStatus::Done ? (st.status == ScanStatus::CardOut ? "card out" : "failed")
                : st.confirmed                ? "unchanged (confirmed)"
                : st.unchanged                ? "unchanged"
                                              : "done",
                st.tracks, st.parsed, st.reused, st.removed, not_read_count(st.not_read, st.not_read_held),
                st.unplayable,
                (long long)st.ms, (long long)st.raw_ms, st.changed_dirs, st.peak_anon_kb,
                next ? next->albums() - next->music_albums() : 0, st.reparse, st.walks, (long long)st.walk_ms,
                st.sum_written ? ", tree.sum written" : "", st.sum_why.empty() ? "" : ", tree.sum not written: ",
                st.sum_why.c_str(), raw.c_str(), st.unplayable ? ", unplayable first " : "",
                st.unplayable_first.c_str(), st.error.empty() ? "" : ", ", st.error.c_str());
        bool fresh = next && next != cur;
        std::vector<uint32_t> nw;
        std::shared_ptr<const Folders> fs;
        std::shared_ptr<const KeyTable> ks;
        std::shared_ptr<const AlbumArtistList> al;
        if (fresh) {
            nw = newest_albums(*next, o_.data_dir, kNewest);
            fs = Folders::build(*next, o_.data_dir + "/" + kPathsFile);
            ks = key_table(next);
            al = artists_for(next);
        }
        ArtistKeys keys;
        std::vector<uint64_t> base;
        bool done = next && st.status == ScanStatus::Done;
        if (lent && done && st.error.empty() && st.not_read.empty())
            drop_mark(so.writer_mark, mark0);
        long long keys_ms = 0;
        if (done) {
            publish_lists(build_playlists(*next, o_.data_dir, o_.root, st.playlists, o_.fs, st.not_read), gen);
            publish_eq(st.eq_files, gen);
            auto t0 = std::chrono::steady_clock::now();
            keys = artist_keys(*next);
            if (based_dir_ != dir_ && cur)
                base = keep_keys(*cur);
            auto t1 = std::chrono::steady_clock::now();
            keys_ms = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
        }
        bool now_card, quitting;
        size_t kept = keys.keep.size(), left = 0, old = keys.old.size();
        {
            std::lock_guard<std::mutex> l(mu_);
            now_card = gen == card_gen_;
            quitting = quit_;
            sourceless = sourceless || sourceless_;
            diff.card = now_card ? mseq_.card.id : 0;
            fresh = fresh && now_card;
            last_ = st;
            if (now_card && (st.status == ScanStatus::Done || st.raw_defect)) {
                raw_faults_ = st.raw_faults;
                raw_card_ = dir_;
            }
            if (done && now_card) {
                if (based_dir_ != dir_) {
                    based_ = std::move(base);
                    based_dir_ = dir_;
                }
                std::vector<uint32_t> held = st.not_read_held;
                held.resize(st.not_read.size());
                for (size_t i = 0; i < held.size(); i++) {
                    auto it = std::lower_bound(last_not_read_.begin(), last_not_read_.end(), st.not_read[i]);
                    if (!held[i] && it != last_not_read_.end() && *it == st.not_read[i])
                        held[i] = last_held_[it - last_not_read_.begin()];
                }
                not_read_n_ = not_read_count(st.not_read, held);
                last_not_read_ = st.not_read;
                last_held_ = std::move(held);
            }
            if (done && now_card && st.not_read.empty()) {
                std::set_difference(based_.begin(), based_.end(), keys.keep.begin(), keys.keep.end(),
                                    std::back_inserter(keys.left));
                left = keys.left.size();
                if (!held_) {
                    done_ = std::move(keys);
                    done_ready_ = true;
                }
            }
            if (fresh) {
                ready_ = next;
                ready_card_ = CardView{gen, gen, dir_, true, false, true};
                newest_.swap(nw);
                folders_ = std::move(fs);
                keys_ = std::move(ks);
                search_.reset();
                artists_ = artists_on_ ? std::move(al) : nullptr;
                if (artists_)
                    artists_want_ = false;
                moves_.insert(moves_.end(), moves.begin(), moves.end());
                id_moves_.insert(id_moves_.end(), ids.begin(), ids.end());
                not_read_ = st.not_read;
            }
            bool again = st.error == "cancelled" && now_card;
            if (mseq_.scan_open && gen == mseq_.gen && !again) {
                mseq_.scan_open = false;
                mseq_.scan_end = st.status;
            }
            if (!again && asked > answered_) {
                answered_ = asked;
                answer_ = st.status;
                answer_ok_ = st.status == ScanStatus::Done && st.error.empty();
            }
            fails_ += !again && now_card &&
                      (st.status == ScanStatus::Failed || (st.status == ScanStatus::Done && !st.error.empty()));
            rebuilding_ = 0;
            if (again) {
                sourceless_ = sourceless;
                this->want(so.confirm);
                reparse_ = reparse_ || so.reparse;
                if (so.partial && !full_)
                    touched_.insert(touched_.end(), so.touched.begin(), so.touched.end());
                else if (!so.partial)
                    full_ = true;
            }
            scanning_ = false;
            if (held_)
                ack_ = gen_.load();
        }
        cv_.notify_all();
        if (on_scanned && !marked && !quitting) {
            marked = true;
            on_scanned();
        }
        if (done)
            log_info("funeos: scan artist keys %zu kept, %zu left, %zu old in %lld ms\n", kept, left, old, keys_ms);
        if (done && now_card && !quitting && st.error != "cancelled" && diff.card && log_seam.reconcile) {
            struct statvfs v;
            diff.now = next;
            diff.before = cur;
            diff.status = st.status;
            diff.read_only = statvfs(o_.root.c_str(), &v) == 0 && (v.f_flag & ST_RDONLY);
            diff.partial = so.partial;
            diff.side_lrc = st.side_lrc;
            diff.lrc_all = st.lrc_all;
            diff.lrc_dirs = st.lrc_dirs;
            diff.tracks = next->tracks();
            diff.playlists = st.playlists;
            if (!sources.empty() && !sourceless)
                diff.hint = std::make_shared<const LogHint>(std::move(sources));
            log_seam.reconcile(diff);
        }
        if (fresh)
            cur = next;
        if (fresh || (done && now_card))
            signal_fd(efd_);
        if (fresh)
            publish_index(next);
    }
}

std::shared_ptr<const AlbumArtistList> Library::artists_for(const std::shared_ptr<const Snapshot>& s)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        if (!artists_on_)
            return nullptr;
    }
    auto t0 = std::chrono::steady_clock::now();
    std::shared_ptr<const AlbumArtistList> a = album_artist_list(s);
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    log_info("funeos: album artists %zu rows of %u in %lld ms\n", a->rows.size(), s->artists(), (long long)ms);
    return a;
}

void Library::publish_artists(const std::shared_ptr<const Snapshot>& s)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        artists_want_ = false;
    }
    std::shared_ptr<const AlbumArtistList> a = artists_for(s);
    if (!a)
        return;
    {
        std::lock_guard<std::mutex> l(mu_);
        if (!artists_on_)
            return;
        artists_ = std::move(a);
    }
    signal_fd(efd_);
}

void Library::publish_index(const std::shared_ptr<const Snapshot>& s)
{
    std::shared_ptr<const SearchIndex> x = search_index(s);
    {
        std::lock_guard<std::mutex> l(mu_);
        search_ = std::move(x);
    }
    signal_fd(efd_);
}

uint64_t album_key(const Snapshot& s, uint32_t album)
{
    const LibAlbum& a = s.album(album);
    if (!a.scope)
        return hash64_join(s.str(a.title), '\n', s.str(a.artist));
    return hash64(std::string(s.str(a.title)) + '\n' + s.str(a.artist) + '\n' + s.str(a.scope));
}

namespace {

uint32_t old_album_artist(const Snapshot& s, const LibTrack& tr)
{
    return !(tr.flags & kAlbumFixed) ? tr.artist : tr.album < s.albums() ? s.album(tr.album).artist : kNone;
}

}

std::vector<uint64_t> keep_keys(const Snapshot& s)
{
    std::vector<uint64_t> k;
    k.reserve(s.artists());
    for (uint32_t i = 0; i < s.artists(); i++)
        k.push_back(artist_key(s.str(s.artist(i).name)));
    std::sort(k.begin(), k.end());
    k.erase(std::unique(k.begin(), k.end()), k.end());
    return k;
}

std::vector<std::string> old_track_artists(const Snapshot& s, uint32_t track)
{
    const LibTrack& tr = s.track(track);
    uint32_t a = old_album_artist(s, tr);
    return split_artists({s.str(tr.artist)}, a != kNone ? s.str(a) : "");
}

ArtistKeys artist_keys(const Snapshot& s)
{
    ArtistKeys k;
    k.keep = keep_keys(s);
    std::vector<std::array<uint32_t, 3>> pairs;
    pairs.reserve(s.tracks());
    for (uint32_t i = 0; i < s.tracks(); i++) {
        const LibTrack& tr = s.track(i);
        pairs.push_back({tr.artist, old_album_artist(s, tr), i});
    }
    std::sort(pairs.begin(), pairs.end());
    pairs.erase(std::unique(pairs.begin(), pairs.end(),
                            [](const auto& a, const auto& b) { return a[0] == b[0] && a[1] == b[1]; }),
                pairs.end());
    for (const auto& p : pairs)
        for (const std::string& n : old_track_artists(s, p[2]))
            k.old.push_back(artist_key(n));
    std::sort(k.old.begin(), k.old.end());
    k.old.erase(std::unique(k.old.begin(), k.old.end()), k.old.end());
    return k;
}

std::vector<uint32_t> newest_albums(const Snapshot& s, const std::string& dir, size_t n)
{
    std::vector<std::pair<uint32_t, uint32_t>> at(s.tracks());
    for (uint32_t i = 0; i < s.tracks(); i++)
        at[i] = {s.track(i).path, i};
    std::sort(at.begin(), at.end());
    std::vector<int64_t> newest(s.albums(), INT64_MIN);
    PathsReader r;
    PathRec rec;
    uint32_t off;
    if (r.open(dir + "/" + kPathsFile, s.head().paths_stamp))
        while (r.next(rec, off)) {
            auto it = std::lower_bound(at.begin(), at.end(), std::make_pair(off, 0u));
            if (it == at.end() || it->first != off || s.track(it->second).id != rec.id)
                continue;
            for (; it != at.end() && it->first == off; ++it) {
                const LibTrack& t = s.track(it->second);
                if (t.album < s.albums())
                    newest[t.album] = std::max(newest[t.album], rec.mtime);
            }
        }
    std::vector<uint32_t> order;
    for (uint32_t a = 0; a < s.albums(); a++)
        if (s.album(a).count)
            order.push_back(a);
    std::stable_sort(order.begin(), order.end(), [&](uint32_t x, uint32_t y) {
        return newest[x] != newest[y] ? newest[x] > newest[y] : x > y;
    });
    if (order.size() > n)
        order.resize(n);
    return order;
}

std::vector<Genre> genres(const Snapshot& s)
{
    std::vector<uint32_t> names;
    names.reserve(s.tracks());
    bool all = s.music_tracks() == s.tracks();
    for (uint32_t i = 0; i < s.tracks(); i++)
        if (s.track(i).genre && (all || !s.track(i).kind))
            names.push_back(s.track(i).genre);
    std::sort(names.begin(), names.end());
    std::vector<Genre> out;
    std::vector<uint32_t> held;
    std::unordered_map<uint64_t, size_t> at;
    for (size_t i = 0, j = 0; i < names.size(); i = j) {
        while (j < names.size() && names[j] == names[i])
            j++;
        uint32_t n = (uint32_t)(j - i);
        auto it = at.emplace(artist_key(s.str(names[i])), out.size());
        if (it.second) {
            out.push_back({names[i], n, 0});
            held.push_back(n);
            continue;
        }
        Genre& g = out[it.first->second];
        uint32_t& h = held[it.first->second];
        g.count += n;
        if (n > h || (n == h && strcmp(s.str(names[i]), s.str(g.name)) < 0)) {
            g.name = names[i];
            h = n;
        }
    }
    std::vector<std::string> keys;
    for (Genre& g : out) {
        SectionKey k = section_key(s.str(g.name), false);
        g.section = (uint8_t)k.letter;
        keys.push_back(std::move(k.sort));
    }
    std::vector<uint32_t> order(out.size());
    for (uint32_t i = 0; i < order.size(); i++)
        order[i] = i;
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
        int c = keys[a].compare(keys[b]);
        if (c == 0)
            c = strcmp(s.str(out[a].name), s.str(out[b].name));
        return c != 0 ? c < 0 : a < b;
    });
    std::vector<Genre> sorted;
    sorted.reserve(out.size());
    for (uint32_t i : order)
        sorted.push_back(out[i]);
    return sorted;
}

std::shared_ptr<const GenreList> genre_list(const std::shared_ptr<const Snapshot>& s)
{
    auto l = std::make_shared<GenreList>();
    l->snap = s;
    if (!s)
        return l;
    l->rows = genres(*s);
    l->albums.resize(l->rows.size());
    std::unordered_map<uint64_t, size_t> at;
    for (size_t i = 0; i < l->rows.size(); i++)
        at[artist_key(s->str(l->rows[i].name))] = i;
    for (uint32_t i = 0; i < s->tracks(); i++) {
        uint32_t g = s->track(i).genre;
        if (g && !l->of.count(g)) {
            auto it = at.find(artist_key(s->str(g)));
            if (it != at.end())
                l->of[g] = it->second;
        }
    }
    for (uint32_t i = 0; i < s->music_albums(); i++) {
        uint32_t a = s->album_order(i);
        const LibAlbum& al = s->album(a);
        for (uint32_t k = 0; k < al.count; k++) {
            auto it = l->of.find(s->track(s->album_track(al.first + k)).genre);
            if (it == l->of.end())
                continue;
            std::vector<uint32_t>& v = l->albums[it->second];
            if (v.empty() || v.back() != a)
                v.push_back(a);
        }
    }
    return l;
}

uint32_t KeyTable::track(const Snapshot& s, uint64_t id) const
{
    auto it = std::lower_bound(ids.begin(), ids.end(), id, [&](uint32_t t, uint64_t v) { return s.track(t).id < v; });
    return it != ids.end() && s.track(*it).id == id ? *it : kNone;
}

std::shared_ptr<const KeyTable> key_table(const std::shared_ptr<const Snapshot>& s)
{
    auto k = std::make_shared<KeyTable>();
    k->snap = s;
    if (!s)
        return k;
    k->albums.resize(s->albums());
    for (uint32_t a = 0; a < s->albums(); a++)
        k->albums[a] = album_key(*s, a);
    k->ids.resize(s->tracks());
    for (uint32_t i = 0; i < s->tracks(); i++)
        k->ids[i] = i;
    std::stable_sort(k->ids.begin(), k->ids.end(),
                     [&](uint32_t a, uint32_t b) { return s->track(a).id < s->track(b).id; });
    return k;
}

std::shared_ptr<const GenreList> GenreCache::get(const std::shared_ptr<const Snapshot>& s)
{
    if (!s)
        return nullptr;
    if (!list_ || list_->snap.lock() != s)
        list_ = genre_list(s);
    return list_;
}

std::vector<uint32_t> genre_tracks(const Snapshot& s, uint32_t name)
{
    std::vector<uint32_t> out;
    if (name == 0)
        return out;
    uint64_t want = artist_key(s.str(name));
    std::unordered_map<uint32_t, bool> same;
    for (uint32_t i = 0; i < s.music_tracks(); i++) {
        uint32_t t = s.song_order(i), g = s.track(t).genre;
        if (!g)
            continue;
        auto it = same.find(g);
        if (it == same.end())
            it = same.emplace(g, artist_key(s.str(g)) == want).first;
        if (it->second)
            out.push_back(t);
    }
    return out;
}

std::vector<uint32_t> artist_albums(const Snapshot& s, uint32_t artist)
{
    std::vector<uint32_t> out;
    if (artist >= s.artists())
        return out;
    const LibArtist& a = s.artist(artist);
    for (uint32_t k = 0, n = s.artist_music(artist); k < n; k++) {
        uint32_t al = s.track(s.artist_track(a.first + k)).album;
        if (al < s.albums() && std::find(out.begin(), out.end(), al) == out.end())
            out.push_back(al);
    }
    return out;
}

std::shared_ptr<const AlbumArtistList> album_artist_list(const std::shared_ptr<const Snapshot>& s)
{
    auto l = std::make_shared<AlbumArtistList>();
    l->snap = s;
    if (!s)
        return l;
    const Snapshot& sn = *s;
    uint32_t nr = sn.artists(), na = sn.albums();
    std::unordered_map<uint64_t, uint32_t> rows;
    rows.reserve(nr);
    for (uint32_t i = 0; i < nr; i++)
        rows.emplace(artist_key(sn.str(sn.artist(i).name)), i);
    uint64_t various = artist_key(kVariousArtists);
    std::vector<uint32_t> order(sn.music_albums());
    for (uint32_t i = 0; i < order.size(); i++)
        order[i] = sn.album_order(i);
    std::sort(order.begin(), order.end(), [&](uint32_t x, uint32_t y) {
        uint16_t xy = sn.album(x).year, yy = sn.album(y).year;
        return xy != yy ? xy < yy : x < y;
    });
    std::unordered_map<uint32_t, uint32_t> head_of;
    std::vector<std::pair<uint32_t, uint32_t>> pairs;
    pairs.reserve(order.size());
    for (uint32_t a : order) {
        const LibAlbum& al = sn.album(a);
        if (!al.count)
            continue;
        auto it = head_of.find(al.artist);
        if (it == head_of.end()) {
            uint64_t k = artist_key(sn.str(al.artist));
            auto r = rows.find(k);
            it = head_of.emplace(al.artist, r != rows.end() ? r->second : k == various ? kVariousRow : kNone).first;
        }
        if (it->second != kNone) {
            pairs.push_back({it->second, a});
            continue;
        }
        size_t from = pairs.size();
        for (uint32_t k = 0; k < al.count; k++) {
            uint32_t t = sn.album_track(al.first + k);
            for (uint32_t j = sn.track(t).artist_first; j < sn.track_artists_end(t); j++) {
                uint32_t row = sn.track_artist(j);
                if (std::none_of(pairs.begin() + (long)from, pairs.end(),
                                 [&](const auto& p) { return p.first == row; }))
                    pairs.push_back({row, a});
            }
        }
    }
    std::vector<uint8_t> held(nr, 0);
    bool vheld = false;
    for (const auto& p : pairs) {
        if (p.first == kVariousRow)
            vheld = true;
        else
            held[p.first] = 1;
    }
    size_t music = 0;
    for (uint32_t i = 0; i < nr; i++) {
        uint32_t r = sn.artist_order(i);
        if (held[r])
            l->rows.push_back(r);
        if (i + 1 == sn.music_artists())
            music = l->rows.size();
    }
    if (vheld) {
        SectionKey vk = section_key(kVariousArtists, true);
        l->various_section = (uint8_t)vk.letter;
        auto at = std::upper_bound(l->rows.begin(), l->rows.begin() + (long)music, vk.sort,
                                   [&](const std::string& v, uint32_t r) {
                                       return v < section_key(sn.str(sn.artist(r).name), true).sort;
                                   });
        l->rows.insert(at, kVariousRow);
    }
    l->pos.assign(nr, kNone);
    for (uint32_t i = 0; i < l->rows.size(); i++)
        if (l->rows[i] == kVariousRow)
            l->various = i;
        else
            l->pos[l->rows[i]] = i;
    l->first.assign(l->rows.size() + 1, 0);
    l->head_first.assign((size_t)na + 1, 0);
    for (const auto& p : pairs) {
        l->first[l->at(p.first) + 1]++;
        l->head_first[p.second + 1]++;
    }
    for (size_t i = 1; i < l->first.size(); i++)
        l->first[i] += l->first[i - 1];
    for (size_t i = 1; i < l->head_first.size(); i++)
        l->head_first[i] += l->head_first[i - 1];
    l->albums.resize(pairs.size());
    l->heads.resize(pairs.size());
    std::vector<uint32_t> at(l->first.begin(), l->first.end() - 1);
    std::vector<uint32_t> head_at(l->head_first.begin(), l->head_first.end() - 1);
    for (const auto& p : pairs) {
        l->albums[at[l->at(p.first)]++] = p.second;
        l->heads[head_at[p.second]++] = p.first;
    }
    return l;
}

const char* artist_name(const Snapshot& s, uint32_t artist)
{
    return artist == kVariousRow ? kVariousArtists : artist < s.artists() ? s.str(s.artist(artist).name) : "";
}

std::vector<uint32_t> artist_albums(const Snapshot& s, const AlbumArtistList* l, uint32_t artist)
{
    uint32_t at = l ? l->at(artist) : kNone;
    if (at == kNone)
        return artist_albums(s, artist);
    return std::vector<uint32_t>(l->albums.begin() + l->first[at], l->albums.begin() + l->first[at + 1]);
}

std::vector<uint32_t> artist_songs(const Snapshot& s, const AlbumArtistList* l, uint32_t artist)
{
    std::vector<uint32_t> out;
    uint32_t at = l ? l->at(artist) : kNone;
    if (at != kNone) {
        for (uint32_t i = l->first[at]; i < l->first[at + 1]; i++) {
            const LibAlbum& a = s.album(l->albums[i]);
            for (uint32_t k = 0; k < a.count; k++)
                out.push_back(s.album_track(a.first + k));
        }
        return out;
    }
    if (artist >= s.artists())
        return out;
    const LibArtist& a = s.artist(artist);
    for (uint32_t k = 0, n = s.artist_music(artist); k < n; k++)
        out.push_back(s.artist_track(a.first + k));
    return out;
}

std::vector<uint32_t> album_heads(const AlbumArtistList& l, uint32_t album)
{
    if ((uint64_t)album + 1 >= l.head_first.size())
        return {};
    return std::vector<uint32_t>(l.heads.begin() + l.head_first[album], l.heads.begin() + l.head_first[album + 1]);
}

bool artist_row(const Snapshot& s, const AlbumArtistList* l, uint32_t artist)
{
    return artist < s.artists() || (l && l->has(artist));
}

std::vector<std::string> track_info(const Snapshot& s, uint32_t track, std::string& path, int* genre_row,
                                    std::vector<std::string>* keys)
{
    static const char* const kCodec[] = {"", "flac", "alac", "mp3", "aac", "wav", "ape", "dsf", "dff", "vorbis",
                                         "opus", "wavpack", "aiff", "caf"};
    std::vector<std::string> out;
    auto put = [&](const char* key, std::string line) {
        if (keys)
            keys->push_back(key);
        out.push_back(std::move(line));
    };
    path.clear();
    if (keys)
        keys->clear();
    if (genre_row)
        *genre_row = -1;
    if (track >= s.tracks())
        return out;
    const LibTrack& t = s.track(track);
    if (t.album < s.albums() && *s.str(s.album(t.album).title))
        put("album", s.str(s.album(t.album).title));
    if (t.genre && *s.str(t.genre)) {
        if (genre_row)
            *genre_row = (int)out.size();
        put("genre", s.str(t.genre));
    }
    if (t.year)
        put("year", std::to_string(t.year));
    if (t.codec && t.codec < sizeof kCodec / sizeof *kCodec)
        put("format", kCodec[t.codec]);
    if (t.rate)
        put("rate", std::to_string(t.rate) + " hz");
    Codec c = (Codec)t.codec;
    if ((c == Codec::Dsf || c == Codec::Dff || (c == Codec::WavPack && t.depth == 1)) && t.rate >= 44100)
        put("dsd", "dsd" + std::to_string(t.rate / 44100));
    else if (((c == Codec::Flac || c == Codec::Alac || c == Codec::Wav || c == Codec::Ape || c == Codec::Aiff ||
               c == Codec::Caf) && t.depth) || (c == Codec::WavPack && t.depth > 1))
        put("bits", std::to_string(t.depth) + " bit");
    if (t.channels)
        put("channels", t.channels == 2   ? "stereo"
                        : t.channels == 1 ? "mono"
                                          : std::to_string(t.channels) + " channels");
    PathRec rec;
    if (!s.path(track, rec))
        return out;
    uint64_t file_ms = (uint64_t)t.begin_ms + t.dur_ms;
    if (track_sub(t))
        for (uint32_t i = 0; i < s.tracks() && file_ms; i++) {
            const LibTrack& o = s.track(i);
            if (o.path == t.path)
                file_ms = o.dur_ms ? std::max<uint64_t>(file_ms, (uint64_t)o.begin_ms + o.dur_ms) : 0;
        }
    if (file_ms && rec.size > 0)
        put("bitrate", std::to_string(((uint64_t)rec.size * 8 + file_ms / 2) / file_ms) + " kbps");
    if (t.dur_ms) {
        char d[32];
        snprintf(d, sizeof d, "%u:%02u", t.dur_ms / 60000, t.dur_ms / 1000 % 60);
        put("duration", d);
    }
    if (rec.size >= 0)
        put("size", size_mb_word((uint64_t)rec.size));
    path = rec.path;
    return out;
}

}
