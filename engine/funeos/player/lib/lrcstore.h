#pragma once
#include <cstdint>
#include <dirent.h>
#include <string>
#include <vector>

#include "fetchtab.h"

namespace fd {

constexpr uint64_t kLrcStoreCap = 16u << 20, kCoverStoreCap = 64u << 20, kCoverMaxBytes = 4u << 20;
constexpr size_t kStoreWalkStep = 128;
constexpr uint32_t kStoreNoTrack = 0xFFFFFFFFu;

enum class LrcCode : uint8_t {
    Ok,
    BadValue,
    NoSpace,
    ReadOnly,
    WriteError,
    Busy,
    Synced,
    TooBig,
    Syllable,
    Crc,
    Own,
    Stale
};

std::string lrc_store_dir(const std::string& dir);
std::string lrc_store_path(const std::string& dir, const std::string& rel);
uint64_t lrc_store_key(const std::string& rel);
uint64_t lrc_store_cap(uint32_t card_mib);
LrcCode lrc_store_write(const std::string& dir, const std::string& rel, const std::string& text, uint64_t* was,
                        uint64_t* now, bool* landed = nullptr);
LrcCode lrc_store_put(const std::string& dir, const std::string& rel, const std::string& text, uint64_t cap,
                      int64_t now_s);
LrcCode lrc_store_del(const std::string& dir, const std::string& rel, uint64_t* was = nullptr);
void lrc_store_evict(const std::string& dir, uint64_t cap, const std::string& keep, int64_t now_s);
std::string cover_store_dir(const std::string& dir);
std::string cover_store_path(const std::string& dir, uint64_t key);
uint64_t cover_store_cap(uint32_t card_mib);
std::string lrc_prov_line(FetchSrc src, bool ro);
bool lrc_prov(const uint8_t* p, size_t n, FetchSrc& src, bool& ro);
bool lrc_prov_strip(std::string& text);

class StoreIndex {
public:
    ~StoreIndex() { stop(); }
    void start(const std::string& top, const char* suffix, bool meta = false);
    void stop();
    void reset();
    bool step(size_t n);
    bool walking() const { return top_ != nullptr; }
    bool ready() const { return ready_; }
    uint64_t bytes() const { return bytes_; }
    size_t files() const { return keys_.size(); }
    bool has(uint64_t key) const;
    uint64_t size_of(uint64_t key) const;
    bool meta_of(uint64_t key, uint32_t& size, uint32_t& mtime) const;
    void add(uint64_t key, uint64_t was, uint64_t now, uint32_t track, uint32_t mtime = 0);
    void remove(uint64_t key, uint64_t bytes);
    void unname();
    void name(uint64_t key, uint32_t track);
    bool orphan(size_t& from, uint64_t& key) const;
    uint64_t key(size_t i) const { return keys_[i]; }
    uint32_t track(size_t i) const { return ready_ ? tracks_[i] : kStoreNoTrack; }
    uint32_t size(size_t i) const { return meta_.empty() ? 0 : (uint32_t)(meta_[i] >> 32); }
    uint32_t mtime(size_t i) const { return meta_.empty() ? 0 : (uint32_t)meta_[i]; }
    std::string path(uint64_t key) const;

private:
    size_t at(uint64_t key) const;

    std::string root_, sub_, suffix_;
    DIR* top_ = nullptr;
    DIR* dir_ = nullptr;
    std::vector<uint64_t> keys_, late_, meta_, late_meta_;
    std::vector<uint32_t> tracks_, sizes_, late_sizes_;
    uint64_t bytes_ = 0;
    bool ready_ = false, meta_on_ = false;
};

}
