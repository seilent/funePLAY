#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <utility>
#include <vector>

#include "arena.h"
#include "artfs.h"
#include "artkeys.h"
#include "render.h"
#include "section.h"
#include "treepass.h"

namespace fd {

constexpr size_t kArtMetaBytes = 256, kIndexCap = 4u << 20, kIndexEntries = 65536;
constexpr uint8_t kOriginLibrary = 1, kOriginPhone = 2;
constexpr uint32_t kSrcMaxBytes = 4u << 20;
constexpr int64_t kTouchFrom = 1735689600;

enum class PushCode : uint8_t {
    Ok,
    Crc,
    TooBig,
    BadValue,
    NoSpace,
    Busy,
    WriteError,
    Refused,
    NotFound,
    Failed,
    ReadOnly,
};

struct ImgHead {
    std::string name, mbid, source, credit;
    uint32_t total = 0, crc = 0;
    int w = 0, h = 0;
    bool wrong = false, full = false;
    uint8_t origin = 0;
    uint16_t fx = kNoFocus, fy = kNoFocus;
};

struct ArtistEntry {
    uint64_t key = 0;
    std::string name, mbid, source, credit;
    uint32_t crc = 0, size = 0;
    int64_t mtime = 0, made = 0;
    bool wrong = false;
    uint8_t origin = 0;
    uint16_t fx = kNoFocus, fy = kNoFocus;
    uint32_t art_crc = 0, art_size = 0;
    bool aside = false;
    bool full = false, drawn = true, held = false;
    uint32_t held_crc = 0;
};

std::string cap_meta(const std::string& s);
bool jpeg_frame(const uint8_t* p, size_t n, int& w, int& h);
bool svc_source(std::string_view source);
bool unit_source(std::string_view source);

inline bool art_tree_rule(const std::string& name, bool, int depth, bool& enter, bool& untimed)
{
    if (name.empty() || name[0] == '.')
        return false;
    if (depth == 0) {
        enter = name.size() == 2;
        return enter;
    }
    enter = false;
    untimed = (name.size() > 4 && name.compare(name.size() - 4, 4, ".jpg") == 0) ||
              (name.size() > 8 && name.compare(name.size() - 8, 8, ".jpg.old") == 0);
    return true;
}

constexpr size_t kSvcBlocks = 1024, kPhoneBlocks = 1024, kUnitBlocks = 1024;

struct ArtOptions {
    std::function<void(const std::atomic<bool>&)> on_dir;
    std::function<int(const std::string&)> fail_dir;
    std::function<void()> on_job;
    std::function<void()> on_turn;
    std::function<void()> on_walk;
    std::function<void()> on_decode;
    std::function<void()> on_stat;
    std::function<void()> on_render;
    std::function<void()> on_cover;
    std::function<void()> on_ground;
    std::function<bool()> fail_ground;
    std::function<void()> on_fold;
    std::function<void()> on_lay;
    std::function<void()> on_write;
    std::function<void()> on_size;
    std::function<uint64_t(const std::string&)> file_size;
    std::function<int(int, struct stat&)> file_stat;
    std::function<int(const std::string&, struct statvfs&)> fs_stat;
    std::function<int(const std::string&, struct statvfs&)> card_fs_stat;
    std::function<void(int)> set_nice;
    std::function<bool(const std::string&)> card_mount;
};

struct ArtChanges {
    uint32_t files = 0;
    uint64_t bytes = 0;
    void wrote(uint64_t n)
    {
        files++;
        bytes += n;
    }
    bool any() const { return files || bytes; }
};

enum class Rebuild { Complete, Cut, Incomplete, Failed };
enum class ArtWalk { Full, Partial, Confirmed };

constexpr size_t kArtSumBuckets = 64;

const char* art_rules();

std::vector<uint8_t> index_bytes(const std::vector<ArtistEntry>& entries, bool src = false);
bool parse_index(const std::vector<uint8_t>& b, std::vector<ArtistEntry>& out, bool src = false);
std::string info_bytes(const ArtistEntry& e, bool src = false);
bool parse_info(const std::vector<uint8_t>& b, ArtistEntry& e, bool src = false);

using PushGate = std::function<PushCode()>;

struct ArtBan {
    uint64_t key = 0;
    uint32_t crc = 0, size = 0;
    uint8_t tier = 0;
};

class ArtistStore {
public:
    ~ArtistStore() { close(); }
    void open(const std::string& art, int w, int h, uint32_t chunk, uint32_t max_bytes,
              uint32_t src_max = kSrcMaxBytes, ArtFs& fs = posix_art_fs());
    Rebuild reset(const std::atomic<bool>* stop = nullptr, const ArtOptions* o = nullptr);
    void close();
    void clear();
    const std::string& error() const { return error_; }
    PushCode begin(const ImgHead& h, uint32_t& offset, uint32_t& prefix_crc, const PushGate* gate = nullptr);
    PushCode data(uint32_t offset, const uint8_t* p, size_t n);
    PushCode end(uint32_t crc, int64_t made = 0);
    bool remove(const std::string& name, PushCode* code = nullptr);
    PushCode ban(const std::string& name, uint32_t crc, std::vector<ArtBan>* added = nullptr,
                 std::vector<ArtBan>* dropped = nullptr);
    std::vector<ArtBan> bans();
    bool tag(const std::string& name, uint8_t bits);
    uint8_t origin(uint64_t key) const;
    std::vector<ArtistEntry> listed() const;
    ArtistEntry drawn(uint64_t key, std::string* path = nullptr) const;
    const ArtistEntry* source(uint64_t key) const;
    bool shows_source(uint64_t key) const;
    bool demoted(const ArtistEntry& src) const;
    uint64_t take_stored();
    bool pushing_full() const;
    bool sweep_step();
    std::string render_path(const ArtistEntry& drawn) const;
    bool write_render(const ArtistEntry& drawn, const std::vector<uint8_t>& b);
    void drop_renders(uint64_t key, const uint32_t* crc = nullptr);
    std::string source_path(uint64_t key) const;
    const std::vector<ArtistEntry>& sources() const { return sources_; }
    uint64_t src_bytes() const;
    uint32_t prune(std::vector<uint64_t> keep, const std::vector<uint64_t>& old, const std::vector<uint64_t>& left,
                   uint64_t& bytes, std::vector<uint64_t>* gone = nullptr);
    bool origins_dirty() const { return origins_dirty_; }
    bool origins_due() const { return origins_dirty_ && !origins_failed_; }
    bool flush_origins();
    bool load_index();
    bool flush_index(bool sum = true);
    bool index_dirty() const { return index_dirty_ || src_dirty_; }
    bool index_due() const { return ((index_dirty_ || src_dirty_) && !index_failed_) || sum_due_; }
    void set_sum(const std::string& path);
    ArtWalk plan(const TreePass& a, std::string& why);
    bool passed() const { return have_a_; }
    void confirm();
    bool pass_sum(const TreePass& b);
    void flush_sum();
    void refresh_mtimes();
    bool mtimes_stale() const { return mtimes_stale_; }
    std::string index_path() const;
    std::string source_index_path() const;
    bool start_walk(const std::atomic<bool>* stop);
    bool walk_begin(const std::atomic<bool>* stop);
    bool walk_step(const std::atomic<bool>* stop, const ArtOptions* o);
    Rebuild walk_end(const std::atomic<bool>* stop);
    void walk_stop();
    bool walking() const { return walking_; }
    size_t walk_at() const { return walk_at_; }
    size_t walk_dirs() const { return walk_all_; }
    bool walk_kept() const { return walk_kept_; }
    bool walk_moved() const { return walk_moved_; }
    bool settled() const { return settled_; }
    bool walk_failed() const { return walk_failed_; }
    bool index_failed() const { return index_failed_; }
    int fail_err() const { return fail_err_; }
    bool drop(uint64_t key);
    void drop_full(uint64_t key);
    void touch(uint64_t key, int64_t now_s);
    bool pushing() const { return cur_ != 0; }
    const std::vector<ArtistEntry>& entries() const { return entries_; }
    std::vector<std::pair<uint64_t, uint32_t>> keys() const;
    std::string image_path(uint64_t key) const;
    std::string part_path(uint64_t key, bool full = false) const;
    uint64_t bytes() const;
    uint64_t svc_bytes() const;
    bool block(uint64_t key, PushCode& code);
    int svc_block(uint64_t key);
    bool svc_read() const { return blocks_loaded_; }
    int unit_block(uint64_t key);
    const std::vector<uint64_t>& blocks();
    uint32_t drop_svc(const std::string& source, std::vector<uint64_t>* gone = nullptr);
    void fail_mkdirs(std::function<int(const std::string&)> f) { fail_mkdirs_ = std::move(f); }
    void take_changes(ArtChanges& into);

private:
    struct Part {
        uint64_t key = 0, seq = 0;
        ImgHead head;
        uint32_t len = 0, crc = 0, scan = 0;
        bool sof = false;
    };
    struct Ban {
        uint64_t key = 0;
        uint32_t crc = 0, size = 0;
    };

    void fail(int e, const std::string& path);
    bool read_any(const std::string& path, std::vector<uint8_t>& out, size_t cap);
    bool exists_any(const std::string& path);
    bool stat_any(const std::string& path, ArtStat& st);
    bool touch_any(const std::string& path, int64_t seconds);
    void remove_file(const std::string& path, bool now = true);
    void remove_dir(const std::string& path);
    void sync_gone();
    bool write_fresh(const std::string& path, const std::vector<uint8_t>& b);
    int64_t file_mtime(const std::string& path);
    std::string shown_path(std::string path) const;
    Part* part(uint64_t key, bool full);
    void drop_part(uint64_t key, bool full, bool now = true);
    bool make_dirs(const std::string& path);
    void load_blocks(bool unit = false);
    bool save_blocks(bool unit = false);
    void drop_held();
    bool add_block(uint64_t key, bool unit);
    void unblock(uint64_t key);
    void load_bans();
    bool banned(uint64_t key, uint32_t crc, uint32_t size);
    bool cut(Part& p, uint32_t len);
    bool write_info(const ArtistEntry& e, bool* landed = nullptr);
    bool write_made(const std::string& path, const std::string& b, const timespec& at, bool* landed = nullptr);
    bool write_src_info(ArtistEntry& e, bool keep, bool* landed = nullptr);
    PushCode end_source(Part& p, int64_t made);
    PushCode sof_scan(Part& p);
    void set_aside(uint64_t key);
    void drop_source(uint64_t key);
    bool flush_sources();
    bool heal_origins();
    void add_origin(uint64_t key, uint8_t bits);
    void drop_origin(uint64_t key);
    void load_origins(bool all = false);
    bool write_index();
    void mark(bool src, uint64_t key);
    void mark_name(bool src, const std::string& name);
    bool marked(bool src, const std::string& name) const;
    void rehash(bool src);
    bool write_sum();

    struct SumDir {
        std::string name;
        bool mark = false;
        uint64_t digest = 0, entries = 0;
    };

    std::string art_;
    ArtFs* fs_ = &posix_art_fs();
    int w_ = 0, h_ = 0;
    uint32_t chunk_ = 1, max_ = 0;
    uint64_t seq_ = 0, cur_ = 0, stored_ = 0;
    uint32_t src_max_ = kSrcMaxBytes;
    bool cur_full_ = false;
    int fd_ = -1;
    Arena hdr_;
    std::vector<Part> parts_;
    std::function<int(const std::string&)> fail_mkdirs_;
    std::vector<ArtistEntry> entries_, sources_, found_src_;
    bool src_dirty_ = false, src_trusted_ = true;
    std::vector<std::pair<uint64_t, uint8_t>> origins_;
    bool origins_dirty_ = false, origins_failed_ = false, made_failed_ = false;
    bool index_dirty_ = false, index_failed_ = false, walking_ = false, walk_cut_ = false, trusted_ = false;
    bool walk_kept_ = false, walk_moved_ = false, settled_ = false, walk_failed_ = false;
    int fail_err_ = 0;
    std::vector<std::string> walk_names_, walk_full_, fresh_;
    size_t walk_at_ = 0, walk_all_ = 0;
    uint64_t tier_names_[2] = {}, file_[2][256] = {};
    bool tier_gone_[2] = {}, partial_ = false, have_a_ = false, mtimes_stale_ = false;
    TreePass pass_a_;
    std::string sum_path_, sum_rules_, sum_env_;
    std::vector<SumDir> sum_[2];
    std::vector<std::string> marks_[2];
    bool sum_ok_ = false, sum_due_ = false;
    std::vector<ArtistEntry> found_;
    std::vector<uint64_t> touched_;
    std::vector<uint64_t> blocks_, unit_blocks_, unit_held_;
    bool blocks_loaded_ = false, unit_loaded_ = false, unit_said_ = false, svc_said_ = false, unit_fail_said_ = false;
    std::vector<Ban> bans_;
    bool bans_loaded_ = false, bans_bad_ = false;
    std::string error_;
    bool ours_ = false;
    ArtChanges changes_;
    std::string gone_;
};

}
