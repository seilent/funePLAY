#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "index.h"
#include "treefs.h"
#include "treepass.h"

namespace fd {

class Persist;

constexpr size_t kEqFilesMax = 512;

struct ScanOptions {
    std::string root;
    std::string data_dir;
    std::string run_dir;
    bool require_mount = false;
    uint64_t id_mask = ~0ull;
    const std::atomic<bool>* cancel = nullptr;
    std::function<void(const std::atomic<bool>& cancel)> on_file;
    bool partial = false;
    bool confirm = false;
    bool reparse = false;
    std::vector<std::string> touched;
    TreePassFn tree_pass;
    std::function<uint64_t()> card_gen;
    std::function<uint64_t()> card_mtp;
    std::function<bool()> card_busy;
    bool raw_partial = true;
    size_t raw_touched_max = 4096;
    uint32_t raw_fails = 0;
    std::string writer_mark;
    std::string mount_root;
    const TreeFs* fs = nullptr;
    size_t eq_param_max = kEqFilesMax, eq_graphic_max = kEqFilesMax;
    bool pkg = false;
    uint64_t drop_seq = 0;
};

enum class ScanStatus { Done, CardOut, Failed };

bool is_mount(const std::string& root);
bool disc_dir(const std::string& rel, uint16_t& disc);
int art_rank(const char* n);
int eq_file_kind(const char* name);

using AlbumMoves = std::vector<std::pair<uint64_t, uint64_t>>;
using IdMoves = std::vector<std::pair<uint64_t, uint64_t>>;

struct SideFile {
    std::string path;
    int64_t size = 0, mtime = 0;
};

struct ScanStats {
    ScanStatus status = ScanStatus::Failed;
    uint32_t tracks = 0, parsed = 0, reused = 0, removed = 0, dirs = 0, unplayable = 0;
    bool unchanged = false, partial = false, confirmed = false, sum_written = false, raw_defect = false;
    bool side_lrc = false, lrc_all = false;
    std::vector<std::string> lrc_dirs;
    uint32_t raw_faults = 0;
    uint32_t changed_dirs = 0, reparse = 0, walks = 0;
    int64_t walk_ms = 0;
    int64_t raw_ms = 0, raw_sync_ms = 0;
    std::string raw_why, sum_why;
    bool raw_failed = false;
    uint32_t raw_fails = 0;
    int64_t ms = 0;
    long peak_anon_kb = 0;
    std::string error, not_read_first, unplayable_first;
    std::vector<std::string> not_read, playlists, eq_files;
    std::vector<uint32_t> not_read_held;
    AlbumMoves moves;
    IdMoves ids, moved;
    std::vector<SideFile> side;
    std::vector<std::string> walked;
};

constexpr const char* kTreeFile = "tree.sum";
constexpr const char* kReparseFile = "scan.reparse";
constexpr const char* kEqFilesFile = "eqfiles.bin";

const char* scan_rules();

bool not_read_has(const std::vector<std::string>& set, const std::string& rel);
bool not_read_tracks(const Snapshot& s, const std::vector<uint32_t>& tracks, const std::vector<std::string>& set);
bool not_read_scope(const std::vector<std::string>& set, const std::string& dir);
uint32_t not_read_count(const std::vector<std::string>& set, const std::vector<uint32_t>& held);

std::shared_ptr<const Snapshot> scan_library(const ScanOptions& o, const std::shared_ptr<const Snapshot>& old,
                                             Persist* persist, std::atomic<int>* found, ScanStats& st);

}
