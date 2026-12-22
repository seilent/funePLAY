#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../funeos/player/lib/treefs.h"
#include "remover.h"

namespace fp {

struct CardStat {
    int64_t size = -1, mtime_ms = 0;
};

class CardFs {
public:
    virtual ~CardFs() = default;
    virtual int stat(const std::string& path, CardStat& out) const = 0;
    virtual int write(const std::string& path, const std::vector<uint8_t>& bytes, bool fresh) const = 0;
    virtual int rename(const std::string& from, const std::string& to) const = 0;
};

struct CardBase {
    int64_t size = -1, mtime = 0;
    uint64_t hash = 0;
    bool known() const { return size >= 0; }
    bool operator==(const CardBase& o) const { return size == o.size && mtime == o.mtime && hash == o.hash; }
};

enum class CardOp : uint8_t { Put, Make, Drop, Move, Read };

struct CardJob {
    CardOp op = CardOp::Put;
    std::string source, to, stem;
    std::vector<uint8_t> bytes;
    CardBase base, pend;
    std::vector<std::string> used;
    int from = 2;
    uint64_t tag = 0;
    int err = 0;
    bool kept = false, bare = false, claimed = false;
    std::string wrote;
    CardBase now;
    std::vector<uint8_t> card_bytes;
    int card_err = -1;
};

constexpr size_t kCardCap = 1u << 20;
constexpr int kCardNames = 10000;

int card_read(const fd::TreeFs& fs, const CardFs& card, const std::string& path, std::vector<uint8_t>& raw,
              CardBase& out);
std::string card_free(const std::string& dir, const std::string& stem, int n);
CardBase card_of(const std::vector<uint8_t>& bytes);

class ListWriter {
public:
    ListWriter(const fd::TreeFs& fs, const CardFs& card, const Remover& remover, std::string tree);
    ~ListWriter();
    ListWriter(const ListWriter&) = delete;
    ListWriter& operator=(const ListWriter&) = delete;

    void post(CardJob j);
    void reserve(const std::string& source, bool on);
    bool held(const std::string& source) const;
    bool claim(const std::string& source);
    bool take(CardJob& out);
    void stop();

private:
    void run();
    void put(CardJob& j) const;
    void make(CardJob& j) const;
    void drop(CardJob& j) const;
    void move(CardJob& j) const;
    void read(CardJob& j, const std::string& source) const;
    bool fresh(CardJob& j, const std::string& dir) const;
    void settle(CardJob& j) const;
    std::string path(const std::string& source) const { return tree_ + "/" + source; }

    const fd::TreeFs& fs_;
    const CardFs& card_;
    const Remover& remover_;
    std::string tree_;
    std::thread th_;
    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::deque<CardJob> queued_, done_;
    mutable std::vector<std::string> reserved_;
    std::atomic<bool> quit_{false};
};

}
