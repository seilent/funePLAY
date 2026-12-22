#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "../funeos/player/audio/src/queue.h"
#include "../funeos/player/lib/library.h"
#include "../funeos/player/lib/lrc.h"
#include "../funeos/player/lib/playlog.h"
#include "cardart.h"
#include "ghost_fs.h"
#include "listwriter.h"
#include "remover.h"
#include "wire.h"

namespace fp {

constexpr int64_t kScanPollMs = 250;
constexpr size_t kHistoryRows = 100;
constexpr size_t kHistoryCap = 2000;
constexpr size_t kOffsetsCap = 4096;
constexpr int kLyricOwn = -1;
constexpr uint32_t kListShift = 32;
std::string lrc_text(const std::vector<fd::LrcLine>& lines);

enum class RootAdd { Added, Rejected, Unwritten };

class RootTable {
public:
    virtual ~RootTable() = default;
    virtual std::vector<w::Root> list(bool fresh = false) const = 0;
    virtual RootAdd add(const std::string& uri, std::string& err) = 0;
    virtual bool remove(const std::string& uri) = 0;
};

class FileRoots : public RootTable {
public:
    FileRoots(std::string path, std::string tree);
    std::vector<w::Root> list(bool fresh = false) const override;
    RootAdd add(const std::string& uri, std::string& err) override;
    bool remove(const std::string& uri) override;

private:
    void save() const;

    std::string path_, tree_;
    mutable std::mutex mu_;
    uint32_t next_ = 0;
    std::vector<std::pair<uint32_t, std::string>> roots_;
};

class RootFs : public fd::TreeFs, public Remover {
public:
    RootFs(std::string tree, const RootTable& roots, std::function<int(const std::string&)> writable = {});
    fd::TreeRes root(const std::string& path) const override;
    fd::TreeRes list(const std::string& dir, std::vector<fd::TreeEnt>& out) const override;
    fd::TreeRes open(const std::string& path, int& fd) const override;
    fd::TreeRes read(const std::string& path, std::vector<uint8_t>& out, size_t cap) const override;
    RootAccess access(const std::string& root) const override;
    int unlink(const std::string& path, int64_t size) const override;
    void release() const override {}

private:
    bool held(const std::string& path) const;

    std::string tree_;
    const RootTable& roots_;
    std::function<int(const std::string&)> writable_;
};

struct Pick {
    std::string path;
    fa::Span span;
    uint64_t id = 0;
};

struct Ent {
    w::Kind kind;
    uint32_t at;
};

struct SameSide {
    uint64_t id = 0;
    int64_t mtime = 0, size = 0;
    bool operator==(const SameSide& o) const { return id == o.id && mtime == o.mtime && size == o.size; }
};

struct SamePair {
    SameSide track, album;
    bool operator==(const SamePair& o) const { return track == o.track && album == o.album; }
};

class SameArt {
public:
    bool has(uint64_t track) const;
    bool same_as(const SamePair& p) const;
    void mark_same(const SamePair& p);
    void load(w::Reader& in);
    bool take(std::vector<uint8_t>& out);

private:
    bool held(const SamePair& p) const;

    mutable std::mutex mu_;
    std::unordered_map<uint64_t, SamePair> same_;
    bool dirty_ = false;
};

class View {
public:
    View(uint32_t gen, std::shared_ptr<const fd::Snapshot> snap, std::shared_ptr<const SameArt> same,
         std::shared_ptr<const fd::Folders> folders, std::shared_ptr<const fd::PlaylistSet> lists,
         std::vector<uint32_t> newest, std::string tree, std::shared_ptr<const fd::AlbumArtistList> artists);

    uint32_t gen() const { return gen_; }
    const fd::Snapshot& snap() const { return *snap_; }
    std::shared_ptr<const fd::Snapshot> snap_ptr() const { return snap_; }
    std::shared_ptr<const fd::Folders> folders_ptr() const { return folders_; }
    const std::vector<uint32_t>& newest() const { return newest_; }
    const std::string& tree() const { return tree_; }
    int64_t superseded = -1;

    uint32_t track_of(uint64_t id) const;
    uint32_t album_of(uint64_t id) const;
    uint32_t artist_of(uint64_t id) const;
    uint32_t dir_of_id(uint64_t id) const;
    uint64_t track_id(uint32_t t) const { return snap_->track(t).id; }
    uint64_t album_id(uint32_t a) const;
    uint64_t artist_id(uint32_t r) const;
    uint64_t folder_id(uint32_t d) const;

    bool fixed(const w::Listing& l, std::vector<Ent>& out) const;
    w::Row row(const Ent& e, const std::map<uint32_t, std::string>& names) const;
    uint8_t section(const Ent& e) const;
    uint64_t ent_id(const Ent& e) const;
    w::Row song_row(uint32_t t) const;
    w::Row album_row(uint32_t a) const;
    w::Row artist_row(uint32_t r) const;
    bool tracks(const w::Listing& l, std::vector<uint32_t>& out) const;
    bool picks(const std::vector<uint32_t>& tracks, std::vector<Pick>& out) const;
    bool track_info(uint64_t id, const std::map<uint32_t, std::string>& names, w::TrackInfo& out) const;
    bool track_ids(uint64_t id, w::TrackIds& out) const;
    w::Opt<w::ArtRef> art_of_track(uint32_t t) const;
    w::Opt<w::ArtRef> art_of_album(uint32_t a) const;
    bool shares_album(uint32_t t, const fd::PathRec* rec = nullptr) const;
    bool path_of(uint32_t t, std::string& out) const;
    uint32_t track_at(const std::string& rel, uint32_t begin_ms) const;
    const fd::PlaylistSet* lists() const { return lists_.get(); }
    std::shared_ptr<const fd::PlaylistSet> lists_ptr() const { return lists_; }
    const fd::AlbumArtistList* list() const { return list_.get(); }
    std::shared_ptr<const fd::AlbumArtistList> list_ptr() const { return list_; }
    const fd::Folders* folders() const { return folders_.get(); }
    bool has(w::Kind k, uint64_t id) const;
    bool pin_tracks(w::Kind k, uint64_t id, std::vector<uint32_t>& out) const;
    bool album_deletable(uint32_t a) const;
    bool delete_offer(uint64_t id, w::DeleteOffer& out) const;
    bool chapter_offer(uint64_t id, w::DeleteOffer& out) const;

private:
    const fd::SearchIndex& search() const;
    bool listed(uint32_t r) const { return list_ && list_->has(r); }

    uint32_t gen_;
    std::shared_ptr<const fd::Snapshot> snap_;
    std::shared_ptr<const SameArt> same_;
    std::shared_ptr<const fd::Folders> folders_;
    std::shared_ptr<const fd::PlaylistSet> lists_;
    std::shared_ptr<const fd::AlbumArtistList> list_;
    std::shared_ptr<const fd::GenreList> genres_;
    std::vector<uint32_t> newest_;
    std::string tree_;
    std::unordered_map<uint64_t, uint32_t> tracks_, albums_, artists_, dirs_, genre_rows_;
    std::vector<uint64_t> dir_ids_;
    std::vector<std::vector<uint32_t>> artist_albums_;
    mutable std::once_flag search_once_, paths_once_;
    mutable std::unordered_map<std::string, uint32_t> by_path_;
    mutable std::shared_ptr<const fd::SearchIndex> search_;
    mutable std::mutex sides_mu_;
    mutable std::unordered_map<uint32_t, SameSide> sides_;
};

struct PinRec {
    w::Kind kind;
    uint64_t id;
};

constexpr uint8_t kBookFinished = 1;
constexpr uint8_t kBookPinned = 2;
constexpr size_t kBooksCap = 4096;

struct BookSpot {
    uint64_t key = 0, name = 0, path = 0, size = 0;
    int64_t mtime = 0;
    uint64_t base = 0;
    uint32_t file_ms = 0, book_ms = 0;
    uint16_t speed = 100;
    uint8_t flags = 0;
    int64_t paused = 0;
    uint32_t seq = 0;
};

uint64_t book_name(const fd::Snapshot& s, uint32_t album);

struct UserList {
    int64_t id = 0;
    std::string name;
    std::vector<uint64_t> tracks;
    int64_t rev = 0;
};

struct TreeEdit {
    fd::ListDoc d;
    bool gone = false;
    int64_t rev = 0;
    CardBase base, pend;
    bool dirty = false;
    bool left = false;
    bool bare = false;
    bool fetch = false;
    bool made = false;
    bool quiet = false;
    std::string from, shown;
};

struct TreeBridge {
    fd::ListDoc d;
    bool gone = false;
    uint32_t ask = 0;
    int64_t rev = 0;
};

uint64_t tree_list_id(const std::string& source);

struct QueueRows {
    std::vector<uint64_t> ids;
    int64_t rev = 0;
};

enum class Scaled { Copy, Fits, Undecodable, Failed };
enum class ThroughList { Ready, Wait, Gone };
enum class ListingTracks { Ok, Expired, Refused };
enum class PhotoRes : int32_t { Ok, Undecodable, Refused, Io, Torn, Cut, Error, Stale, None };
constexpr int64_t kSrcMaxBytes = 4 << 20;

struct ArtFd {
    int fd = -1;
    int64_t offset = 0;
    int64_t length = 0;
};

struct ShelfConfig {
    std::string dir;
    std::string cache;
    std::string tree;
    const fd::TreeFs* fs = nullptr;
    const Remover* remover = nullptr;
    const CardFs* card = nullptr;
    int64_t lease_ms = 60000;
    std::function<int64_t()> clock;
    std::function<int(const std::string&)> open;
    std::function<Scaled(int, int64_t, int64_t, int, std::vector<uint8_t>&)> scale;
    std::function<void(uint32_t)> drop_root;
    std::function<PhotoRes(int, int64_t, uint32_t, uint16_t, uint16_t, int, int, bool, std::vector<uint8_t>&)>
        photo_card;
    std::function<PhotoRes(const std::string&, int, int, std::vector<uint8_t>&)> photo_fetched;
    RootTable* roots = nullptr;
};

bool picture_size(int fd, int64_t offset, int64_t length, int& w, int& h);

class ArtFiles {
public:
    ArtFiles(std::string dir, size_t cap) : dir_(std::move(dir)), cap_(cap) {}
    void start();
    int open(const std::string& key, ArtFd& out);
    int keep(const std::string& key, const std::vector<uint8_t>& pic, ArtFd& out);
    int loose(const std::vector<uint8_t>& pic, ArtFd& out);
    int serve(const std::string& key, const std::vector<uint8_t>& pic, ArtFd& out);

private:
    struct Entry {
        std::string name;
        size_t size = 0;
    };
    std::string name_of(const std::string& key) const;
    void prune();

    std::string dir_;
    size_t cap_;
    std::mutex mu_;
    std::list<Entry> lru_;
    size_t bytes_ = 0;
    uint64_t tmp_ = 0;
};

class Shelf {
public:
    explicit Shelf(ShelfConfig c);
    ~Shelf();
    Shelf(const Shelf&) = delete;
    Shelf& operator=(const Shelf&) = delete;

    bool start(fd::Persist* persist);
    void stop();
    int event_fd() const { return lib_.event_fd(); }
    bool take();
    bool poll_scan();
    bool scanning() const { return lib_.scanning(); }
    bool scan_queued() const { return lib_.requested() > lib_.scan_done(); }
    bool scan_unpolled() const;
    bool holding() const { return lib_held_; }
    bool ready() const;
    int art_waits() const;
    fd::ScanStats last_scan() const { return lib_.last(); }
    uint32_t scans_done() const { return lib_.scan_done(); }
    uint32_t scans_asked() const { return lib_.requested(); }
    uint32_t card_seq() const { return card_seq_.load(); }
    bool card_settled() const { return lib_.scan_done() >= settle_.load(); }

    uint32_t generation() const;
    std::shared_ptr<const View> current() const;
    std::shared_ptr<const View> view(uint32_t gen) const;
    std::vector<w::Item> items() const;
    std::vector<w::Root> roots() const;
    const std::string& tree() const { return c_.tree; }
    const Remover& remover() const { return c_.remover ? *c_.remover : posix_; }

    w::Reply add_root(const std::string& uri);
    w::Reply remove_root(const std::string& uri, uint32_t& gone);
    uint32_t rescan();
    w::Reply rebuild();
    void rescan_paths(const std::vector<std::string>& paths);
    void ejected();
    void mounted();
    w::Reply pin(w::Kind k, int64_t id, bool on);
    w::Reply set_artists(bool by_album);
    std::optional<BookSpot> book(uint64_t key) const;
    void set_book(BookSpot b, uint32_t save);
    uint32_t books_save() const;
    uint8_t kept_repeat() const;
    void set_kept_repeat(uint8_t r, uint32_t save);
    uint64_t book_queue() const;
    void set_book_queue(uint64_t key, uint32_t save);
    bool books_unread() const;
    bool book_open(const fd::Snapshot& s, uint32_t album) const;
    w::Reply toggle_favorite(int64_t track);
    w::Reply favorites_add(const std::vector<uint64_t>& tracks);
    w::Reply favorites_remove(int32_t index, int64_t revision);
    w::Reply favorites_move(int32_t from, int32_t to, int64_t revision);
    w::Reply create_list(const std::vector<uint64_t>& tracks);
    w::Reply list_add(int64_t id, const std::vector<uint64_t>& tracks);
    w::Reply list_remove(int64_t id, int32_t index, int64_t revision);
    w::Reply list_move(int64_t id, int32_t from, int32_t to, int64_t revision);
    w::Reply delete_list(int64_t id, bool* gone);
    w::Reply rename_list(int64_t id, const std::string& name);
    void set_offset(int64_t track, int32_t ms);
    int lyric_put(int64_t track, const std::string& text);
    int lyric_del(int64_t track);
    int lyric_pick(int64_t track, const std::string& text);
    bool lyric_picked(int64_t track) const;
    void played(uint64_t id);
    void set_queue(QueueRows q);
    void log_append(fd::PlayEntry e);
    void log_tick(int64_t now_ms);
    void flush_same();
    std::vector<std::string> list_tick();
    bool list_waiting() const { return !list_waits_.empty() || !list_failed_.empty() || !writing_.empty(); }
    void plays(int64_t log, int64_t after, w::Plays& out) const;

    ListingTracks listing_tracks(uint32_t gen, const w::Listing& l, std::vector<uint32_t>& out,
                                 std::shared_ptr<const View>& at);
    ThroughList through_list(const w::Listing& l, std::vector<uint32_t>& out, std::shared_ptr<const View>& at);
    bool answer(uint32_t gen, const w::Query& q, w::Answer& out);
    bool art(uint32_t gen, const w::ArtRef& ref, int max_side, ArtFd& out);
    bool photo_artists(uint32_t gen, bool by_track, int64_t track, const std::string& text, w::PhotoArtists& out);
    void photo_credits(w::PhotoCredits& out);
    bool photo_kept(const std::string& id, uint32_t crc, int w, int h, ArtFd& out);
    PhotoRes photo(const std::string& id, uint32_t crc, int w, int h, ArtFd& out, bool& marked);

private:
    struct ListName {
        std::string source, name;
    };

    struct ListWait {
        std::string key;
        uint64_t seq;
    };

    struct RenameWait {
        std::string key;
        uint64_t seq;
        std::string name;
        bool failed;
    };

    struct Live {
        std::vector<PinRec> pins;
        std::vector<uint64_t> favorites;
        std::vector<UserList> lists;
        std::vector<std::pair<uint64_t, int32_t>> offsets;
        std::vector<uint64_t> history;
        QueueRows queue;
        int64_t qp_rev = 0, fav_rev = 0, lists_rev = 0, next_list = 1;
        std::map<uint32_t, std::string> names;
        std::shared_ptr<const fd::PlaylistSet> trees;
        std::shared_ptr<const fd::Snapshot> trees_at;
        std::map<std::string, int64_t> tree_revs;
        std::map<std::string, ListName> list_names;
        std::map<int64_t, int64_t> aliases;
        std::string fav_source;
    };

    struct TreeAt {
        std::string source;
        std::vector<uint32_t> tracks;
        int64_t rev = 0;
    };

    struct Mark {
        Shelf* shelf;
        const std::string& k;
        ~Mark();
    };

    struct Listed {
        std::vector<Ent> ents;
        std::vector<w::Row> rows;
        bool live = false;
        int64_t revision = 0;
        size_t size() const { return live ? rows.size() : ents.size(); }
    };

    bool fixed_view(uint32_t gen, std::shared_ptr<const View>& out) const;
    bool list(const View& v, const Live& s, const w::Listing& l, Listed& out) const;
    w::Row row_at(const View& v, const Live& s, const Listed& l, size_t i) const;
    uint8_t section_at(const View& v, const Listed& l, size_t i) const;
    void live_rows(const View& v, const Live& s, const w::Listing& l, Listed& out) const;
    bool list_rows(const View& v, const Live& s, int64_t id, Listed& out) const;
    const fd::PlaylistSet* tree_lists(const View& v, const Live& s) const;
    static const std::string& shown_name(const Live& s, const fd::Playlist& p);
    bool tree_at(const View& v, int64_t id, TreeAt& out) const;
    TreeEdit* tree_edit(const View& v, const std::string& source, bool& unread);
    void tree_edited(TreeEdit& e, const View& v);
    void merge_trees(const View& v);
    void resolve_doc(fd::ListDoc& d) const;
    void read_doc(fd::ListDoc& d, const std::vector<uint8_t>& raw) const;
    void bridge(const CardJob& j, const std::string& source);
    bool release_bridges();
    void write_failed(const CardJob& j, TreeEdit& e, const std::string& key, bool from_read);
    bool root_out(const std::string& source) const;
    void drop_record(const std::string& source);
    void load_edits();
    bool read_edit(const std::string& path, TreeEdit& e) const;
    static bool read_names(const std::string& path, std::map<std::string, ListName>& out);
    void save_edit(const TreeEdit& e);
    void drop_edit(const std::string& key);
    void unbare();
    std::vector<std::string> list_folds() const;
    std::string card_root() const;
    bool root_writes(const std::string& source) const;
    void migrate_lists();
    void migrated(const CardJob& j);
    void migrate_names();
    int fav_card(const View& v, TreeEdit*& e);
    void fav_edited(TreeEdit& e, const View& v);
    void fav_tick();
    void fav_migrated(const CardJob& j);
    static const fd::Playlist* fav_list(const View& v, const fd::PlaylistSet* set, const std::string& source);
    w::Reply move_list(const View& at_view, int64_t id, const std::string& from, const std::string& name,
                       const std::string& shown, const std::vector<uint32_t>& tracks, bool quiet);
    void card_put(TreeEdit& e);
    void card_job(CardJob j);
    std::vector<std::string> shown_folds() const;
    bool card_tick(std::vector<std::string>& not_renamed);
    void drop_edits(const std::string& prefix);
    std::string edit_path(const std::string& source) const;
    void publish(std::shared_ptr<View> v);
    std::shared_ptr<const View> relist(const View& at, std::shared_ptr<const fd::PlaylistSet> lists,
                                       std::shared_ptr<const fd::AlbumArtistList> list);
    void prune_pins(const View& v, const View* was, const std::vector<std::string>& not_read);
    void move_albums(const fd::AlbumMoves& moves);
    void load_books();
    void save_books();
    void put_book(BookSpot b, uint32_t save);
    BookSpot* find_book(uint64_t key);
    void rekey_books(const fd::Snapshot& s, const fd::Snapshot* was, const std::vector<std::string>& not_read);
    void repin_books(const fd::Snapshot& s);
    void history_from_log();
    void reread_flac(const std::shared_ptr<const fd::Snapshot>& s, const std::string& data_dir, const std::string& err,
                     const std::vector<w::Root>& listed);
    void load();
    void save_pins();
    void save_artists();
    void save_history();
    void save_favorites();
    uint64_t save_lists();
    uint64_t save_names();
    void alias(int64_t from, int64_t to);
    void save_aliases();
    static int64_t aliased(const Live& s, int64_t id);
    void prune_names(const View& v);
    void save_offsets();
    void refresh_names(bool mount = false, bool fresh = false);
    std::string root_name(const std::string& uri) const;
    std::string lyrics(const View& v, uint64_t id, bool* own = nullptr, bool* hand = nullptr) const;
    int open_path(const std::string& path) const;
    std::string read_capped(const std::string& path) const;
    std::string store_key(const View& v, uint32_t t, const std::string& rel) const;
    std::shared_ptr<const Live> shared() const;
    PhotoRes stale_photo(const CardId& c, const std::string& id);
    ArtFd fit(ArtFd pic, const std::string& key, int max_side, std::string& why);
    PhotoRes refuse_photo(const CardId& c, const std::string& id, uint32_t crc, PhotoRes res, bool& marked);
    void set_undecodable(const std::string& id);
    void card_moved();

    ShelfConfig c_;
    std::unique_ptr<FileRoots> own_roots_;
    RootTable* roots_;
    RootFs posix_;
    GhostFs ghost_;
    CardArt card_;
    fd::Library lib_;
    fd::PlayLog log_;
    mutable std::mutex log_mu_;
    fd::Persist* persist_ = nullptr;
    bool started_ = false;
    bool lib_held_ = false;
    std::atomic<uint32_t> card_seq_{0}, settle_{0};
    std::mutex lyric_mu_;
    mutable std::mutex mu_;
    std::map<uint32_t, std::shared_ptr<View>> views_;
    std::shared_ptr<View> current_;
    uint32_t gen_ = 0;
    bool ready_ = false;
    bool start_scan_ = false;
    uint32_t scan_done0_ = 0;
    std::string rules_due_;
    uint32_t seen_ = 0;
    std::vector<uint32_t> rebuilt_;
    Live live_;
    mutable std::shared_ptr<const Live> shared_;
    ArtFiles pics_;
    ArtFiles photos_;
    std::shared_ptr<SameArt> same_ = std::make_shared<SameArt>();
    mutable std::mutex plain_mu_;
    std::condition_variable plain_cv_;
    std::deque<std::pair<std::string, bool>> plain_;
    std::deque<std::string> undecodable_;
    std::deque<std::string> stale_;
    std::set<std::string> scaling_;
    int art_waits_ = 0;
    w::Scan scan_;
    std::vector<w::Root> shown_roots_;
    std::shared_ptr<const fd::PlaylistSet> lists_;
    std::map<std::string, TreeEdit> edits_;
    std::map<std::string, TreeBridge> bridges_;
    std::set<std::string> owed_;
    std::unique_ptr<ListWriter> writer_;
    std::set<std::string> writing_;
    int64_t migrating_ = 0, migrate_rev_ = 0;
    uint32_t migrate_gen_ = 0;
    std::set<int64_t> migrate_failed_;
    std::set<std::string> names_tried_;
    uint32_t fav_gen_ = 0;
    bool fav_moving_ = false, fav_failed_ = false;
    int64_t fav_moved_rev_ = 0;
    std::vector<ListWait> list_waits_;
    std::set<std::string> list_failed_;
    std::map<int64_t, RenameWait> renames_;
    std::shared_ptr<const fd::Snapshot> edit_snap_;
    std::vector<std::string> not_read_;
    std::vector<BookSpot> books_;
    uint32_t books_save_ = 0;
    uint8_t books_repeat_ = 0;
    uint64_t book_key_ = 0;
    uint64_t rekey_seen_ = 0;
    bool books_ro_ = false;
    bool books_unread_ = false;
    bool by_album_ = true;
    bool artists_ok_ = false;
};

int section_first(const std::vector<uint8_t>& sections, int letter);
bool read_store(const std::string& path, std::vector<uint8_t>& body);
std::vector<uint8_t> seal_store(w::Writer& o);
uint64_t write_store(fd::Persist* persist, const std::string& path, std::vector<uint8_t> b);

}
