#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace fd {

class Persist;

constexpr const char* kCardsDir = "cards";
constexpr const char* kCardDir = ".funeos";
constexpr const char* kCardIdFile = "card.id";
constexpr const char* kSpotFile = "spot.json";
constexpr const char* kBooksFile = "books.bin";
constexpr const char* kLegacySpot = "legacy.spot";
constexpr const char* kArtSumFile = "art.sum";
constexpr size_t kCardSample = 16, kCardSampleHits = 12;
constexpr uint64_t kCardFloor = 4u << 20, kCardMargin = 2u << 20, kLauncherMargin = 576u << 10;
constexpr uint64_t kUpdReserve = 64u << 20;
constexpr const char* kCardfwLock = "/tmp/funeos/funeos-cardfw.lock";
constexpr const char* kCardfwLockOld = "/tmp/funeos-cardfw.lock";

extern const char* const kCardFiles[13];

enum class CardIdState : uint8_t { Pinned, Volume, Bad, IoError };

struct CardPin {
    uint64_t id = 0, parent = 0;
    CardIdState state = CardIdState::Volume;
};

struct CardId {
    std::string fs, label, cid, names;
    uint32_t serial = 0;
    bool has_serial = false;
    uint64_t sectors = 0, used = 0, card = 0;
};

std::string card_key(const CardId& c);
bool card_same(const CardId& a, const CardId& b);
std::string card_text(const CardId& c);
bool card_parse(const std::string& text, CardId& c);
int card_sample(const std::string& dir, const std::string& card_root);
void cardfw_hold(bool on);
uint64_t card_need(const std::string& dir, uint64_t floor, uint64_t margin);
uint64_t cards_need(const std::string& data_dir);
uint64_t slot_reserve(const std::string& data_dir, bool pkg);
uint64_t card_floor(const std::string& data_dir, const std::string& dir, uint64_t floor, uint64_t margin, bool pkg);
bool cardfw_lock_live(int dirfd, const std::string& name, const std::string& proc = "/proc");
bool web_cardfw_held(const std::string& proc = "/proc");
std::string cardfw_run_dir();
int cardfw_run_open();
std::string cardfw_aside_name(const std::string& lock, const char* kind);
int cardfw_lock_gate(int run, const std::string& lock);
bool cardfw_lock_rm(int dirfd, const std::string& name, bool own);
bool cardfw_lock_gone(int dirfd, const std::string& name);
bool cardfw_lock_root(int dirfd, const std::string& name);
bool cardfw_put_back(int run, const std::string& aside, int dirfd, const std::string& name);
bool cardfw_lock_clear(int dirfd, const std::string& name, int run);
void cardfw_lock_sweep(int run);
bool card_lock_gated(int dirfd, const std::string& name, int run);
bool card_lock();
void card_unlock();
bool cardfw_counts();

class CardStore {
public:
    void attach(const std::string& data_dir, Persist* p, bool pkg);
    void keep_spot();
    const std::string& root() const { return root_; }
    std::string find(const CardId& c) const;
    bool read(const std::string& dir, CardId& c) const;
    bool claim(const std::string& dir, CardId& c);
    void finish_tmp();
    bool adopt(const std::string& dir, const CardId& c, const std::string& card_root);
    void prune(const std::string& keep);
    bool unit_low() const { return low_; }
    uint64_t floor_for(const std::string& keep) const { return card_floor(data_, keep, floor, margin, pkg_); }
    void drop(const CardId& c);
    void wipe(const std::string& dir);
    void tidy();
    uint64_t drop_seq() const { return drop_seq_; }
    std::function<uint64_t()> drop_cache;
    uint64_t floor = kCardFloor, margin = kCardMargin;
    std::string dev_bin;

private:
    std::vector<std::string> entries() const;
    bool move_in(const std::string& from, const std::string& to, bool spot);
    std::string orphan_name() const;
    void remove(const std::string& dir);

    std::string data_, root_, spot_;
    Persist* persist_ = nullptr;
    uint64_t drop_seq_ = 0;
    bool pkg_ = false;
    std::vector<std::string> gone_;
    std::atomic<bool> low_{false};
};

}
