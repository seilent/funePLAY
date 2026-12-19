#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "../core/plat.h"
#include "folders.h"
#include "artkeys.h"
#include "cards.h"
#include "index.h"
#include "logseam.h"
#include "persist.h"
#include "playlists.h"
#include "scan.h"
#include "search.h"
#include "sizeword.h"

namespace fd {

uint64_t album_key(const Snapshot& s, uint32_t album);
std::vector<uint32_t> newest_albums(const Snapshot& s, const std::string& dir, size_t n);
std::vector<std::string> old_track_artists(const Snapshot& s, uint32_t track);
std::vector<uint64_t> keep_keys(const Snapshot& s);
ArtistKeys artist_keys(const Snapshot& s);

struct Genre {
    uint32_t name, count;
    uint8_t section;
};

std::vector<Genre> genres(const Snapshot& s);
std::vector<uint32_t> genre_tracks(const Snapshot& s, uint32_t name);
std::vector<uint32_t> artist_albums(const Snapshot& s, uint32_t artist);

struct GenreList {
    std::weak_ptr<const Snapshot> snap;
    std::vector<Genre> rows;
    std::vector<std::vector<uint32_t>> albums;
    std::unordered_map<uint32_t, size_t> of;
};

std::shared_ptr<const GenreList> genre_list(const std::shared_ptr<const Snapshot>& s);

constexpr uint32_t kVariousRow = kNone - 1;

struct AlbumArtistList {
    std::weak_ptr<const Snapshot> snap;
    std::vector<uint32_t> rows, first, albums, pos, head_first, heads;
    uint32_t various = kNone;
    uint8_t various_section = 0;

    bool of(const std::shared_ptr<const Snapshot>& s) const { return s && snap.lock() == s; }
    uint32_t at(uint32_t row) const { return row == kVariousRow ? various : row < pos.size() ? pos[row] : kNone; }
    bool has(uint32_t row) const { return at(row) != kNone; }
};

std::shared_ptr<const AlbumArtistList> album_artist_list(const std::shared_ptr<const Snapshot>& s);
const char* artist_name(const Snapshot& s, uint32_t artist);
std::vector<uint32_t> artist_albums(const Snapshot& s, const AlbumArtistList* l, uint32_t artist);
std::vector<uint32_t> artist_songs(const Snapshot& s, const AlbumArtistList* l, uint32_t artist);
std::vector<uint32_t> album_heads(const AlbumArtistList& l, uint32_t album);
bool artist_row(const Snapshot& s, const AlbumArtistList* l, uint32_t artist);

struct KeyTable {
    std::weak_ptr<const Snapshot> snap;
    std::vector<uint64_t> albums;
    std::vector<uint32_t> ids;

    bool of(const std::shared_ptr<const Snapshot>& s) const { return s && snap.lock() == s; }
    uint32_t track(const Snapshot& s, uint64_t id) const;
};

std::shared_ptr<const KeyTable> key_table(const std::shared_ptr<const Snapshot>& s);

class GenreCache {
public:
    std::shared_ptr<const GenreList> get(const std::shared_ptr<const Snapshot>& s);
    std::shared_ptr<const GenreList> peek(const std::shared_ptr<const Snapshot>& s) const
    {
        return s && list_ && list_->snap.lock() == s ? list_ : nullptr;
    }

private:
    std::shared_ptr<const GenreList> list_;
};
std::vector<std::string> track_info(const Snapshot& s, uint32_t track, std::string& path, int* genre_row = nullptr,
                                    std::vector<std::string>* keys = nullptr);

struct CardReq {
    bool present = false;
    CardId id;
};

struct CardView {
    uint32_t gen = 0, latest = 0;
    std::string dir;
    bool scanned = false, adopted = false, indexed = false;
};

enum class MountOutcome : uint8_t { None, Index };
enum class CardAnswer : uint8_t { Pending, Yes, No };

struct MountSeq {
    uint32_t gen = 0, want = 0, done = 0;
    MountOutcome outcome = MountOutcome::None;
    CardAnswer answer = CardAnswer::Pending;
    bool scan_open = false, unread = false;
    ScanStatus scan_end = ScanStatus::Done;
    CardPin card;
};

class Library {
public:
    ~Library();
    bool start(const ScanOptions& o, Persist* persist, bool scan_now, bool cards = false);
    void stop();
    uint32_t rescan(bool confirm = false);
    uint32_t rescan_sourceless();
    uint32_t rebuild();
    void rescan_paths(const std::vector<std::string>& paths, const std::vector<LogBy>& by = {});
    uint32_t requested() const;
    uint32_t scan_done() const;
    ScanStatus scan_status() const;
    bool scan_ok() const;
    uint32_t scan_not_read() const;
    uint32_t scan_fails() const;
    uint32_t scan_raw_faults() const;
    std::string scan_card() const;
    void hold(bool on);
    void card(const CardReq& r);
    void mounted(const std::string& names);
    void formatted(const CardId& c);
    uint32_t card_gen() const;
    MountSeq mount_seq() const;
    CardStore& store() { return store_; }
    const std::string& card_data_dir() const { return dir_; }
    bool held() const { return holding_.load() && ack_.load() == gen_.load(); }
    pid_t tid() const { return tid_.load(); }
    int event_fd() const { return plat::wake_fd(efd_); }
    std::shared_ptr<const Snapshot> take(std::vector<uint32_t>* newest = nullptr,
                                         std::shared_ptr<const Folders>* folders = nullptr,
                                         AlbumMoves* moves = nullptr,
                                         std::shared_ptr<const SearchIndex>* search = nullptr,
                                         CardView* card = nullptr, IdMoves* ids = nullptr,
                                         std::vector<std::string>* not_read = nullptr,
                                         std::shared_ptr<const KeyTable>* keys = nullptr,
                                         std::shared_ptr<const AlbumArtistList>* artists = nullptr);
    void set_artists(bool on);
    std::shared_ptr<const PlaylistSet> take_playlists();
    std::shared_ptr<const std::vector<std::string>> take_eq_files();
    bool take_done(ArtistKeys& out);
    bool scanning() const { return scanning_.load(); }
    int found() const { return found_.load(); }
    ScanStats last() const;
    std::function<CardPin(const std::string&, const CardId&, std::function<void(const CardPin&)>)> card_pin;
    LogSeam log_seam;
    std::function<void()> on_scanned;

private:
    void run();
    std::shared_ptr<const Snapshot> switch_to(const CardReq& r, uint32_t gen);
    void mount_card(const std::string& names, uint32_t gen, std::shared_ptr<const Snapshot>& cur);
    bool publish(const std::shared_ptr<const Snapshot>& s, uint32_t gen, bool adopted, bool indexed);
    void publish_lists(PlaylistSet set, uint32_t gen);
    void publish_eq(std::vector<std::string> files, uint32_t gen);
    void publish_index(const std::shared_ptr<const Snapshot>& s);
    std::shared_ptr<const AlbumArtistList> artists_for(const std::shared_ptr<const Snapshot>& s);
    void publish_artists(const std::shared_ptr<const Snapshot>& s);
    void boot_done();

    ScanOptions o_;
    Persist* persist_ = nullptr;
    std::thread th_;
    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::shared_ptr<const Snapshot> ready_;
    std::vector<uint32_t> newest_;
    std::shared_ptr<const Folders> folders_;
    std::shared_ptr<const KeyTable> keys_;
    std::shared_ptr<const SearchIndex> search_;
    std::shared_ptr<const AlbumArtistList> artists_;
    AlbumMoves moves_;
    IdMoves id_moves_;
    std::vector<std::string> not_read_, last_not_read_;
    std::vector<uint32_t> last_held_;
    std::shared_ptr<const PlaylistSet> lists_;
    std::shared_ptr<const std::vector<std::string>> eq_;
    ScanStats last_;
    ArtistKeys done_;
    std::vector<uint64_t> based_;
    std::string based_dir_;
    bool done_ready_ = false;
    void want(bool confirm);
    uint32_t ask();
    void close_asks(ScanStatus s, bool ok);
    static bool mark_id(const std::string& path, std::string& id);
    static bool lent_mark(const std::string& mark, std::string& id);
    static void drop_mark(const std::string& mark, const std::string& seen);

    bool quit_ = false, want_ = false, held_ = false, full_ = false, confirm_ = false, reparse_ = false;
    bool artists_on_ = true, artists_want_ = false;
    uint32_t raw_fails_ = 0;
    uint32_t rebuilding_ = 0;
    std::vector<std::string> touched_;
    LogHint touched_by_;
    bool sourceless_ = false;
    bool cards_ = false, card_want_ = false, mount_want_ = false, touching_ = false, scan_ok_ = true;
    CardReq req_;
    std::string names_;
    std::vector<CardId> formatted_;
    uint32_t card_gen_ = 0, lists_gen_ = 0, eq_gen_ = 0, asked_ = 0, answered_ = 0, not_read_n_ = 0, fails_ = 0;
    uint32_t raw_faults_ = 0;
    std::string raw_card_;
    ScanStatus answer_ = ScanStatus::Done;
    bool answer_ok_ = true;
    CardView ready_card_;
    MountSeq mseq_;
    CardStore store_;
    std::string dir_;
    CardId id_;
    std::atomic<bool> cancel_{false};
    std::atomic<bool> scanning_{false};
    std::atomic<int> found_{0};
    std::atomic<bool> holding_{false};
    std::atomic<uint32_t> gen_{0}, ack_{0};
    std::atomic<pid_t> tid_{0};
    bool boot_ = true;
    plat::WakeFd efd_ = plat::kNoWake;
};

}
