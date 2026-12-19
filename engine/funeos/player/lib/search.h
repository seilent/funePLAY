#pragma once
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <string_view>
#include <vector>

#include "../core/plat.h"
#include "index.h"

namespace fd {

constexpr size_t kSearchKeywords = 8;
constexpr size_t kSearchMaxBytes = 64;

struct SearchTerm {
    std::string latin, kana;
};

std::string search_fold(std::string_view s);
std::string romaji_kana(std::string_view word);
std::vector<SearchTerm> search_terms(std::string_view query);
bool search_match(std::string_view text, std::string_view word);

struct SearchHits {
    std::vector<uint32_t> artists, albums, songs;
};

inline size_t search_bytes(const SearchHits& h)
{
    return (h.artists.capacity() + h.albums.capacity() + h.songs.capacity()) * sizeof(uint32_t);
}

template <class Cache> void trim_search(Cache& cache, size_t cap, size_t incoming)
{
    size_t held = incoming;
    for (const auto& c : cache)
        held += search_bytes(*c.second);
    while (!cache.empty() && held > cap) {
        held -= search_bytes(*cache.front().second);
        cache.erase(cache.begin());
    }
}

class SearchIndex {
public:
    static std::shared_ptr<const SearchIndex> build(const std::shared_ptr<const Snapshot>& s);
    std::shared_ptr<const SearchHits> find(const Snapshot& s, std::string_view query) const;
    bool of(const std::shared_ptr<const Snapshot>& s) const { return s && !of_.owner_before(s) && !s.owner_before(of_); }
    size_t bytes() const { return text_.capacity() + off_.capacity() * sizeof(uint32_t) + by_artist_.capacity() * sizeof(uint32_t); }
    const std::vector<char>& text() const { return text_; }

private:
    SearchIndex() = default;
    std::string_view at(uint32_t i) const { return {text_.data() + off_[i], off_[i + 1] - off_[i]}; }
    std::shared_ptr<const SearchHits> run(const Snapshot& s, const std::vector<SearchTerm>& terms) const;

    std::weak_ptr<const Snapshot> of_;
    uint32_t artists_ = 0, albums_ = 0, tracks_ = 0;
    std::vector<char> text_;
    std::vector<uint32_t> off_, by_artist_;
};

struct SearchJob {
    std::shared_ptr<const SearchIndex> index;
    std::shared_ptr<const Snapshot> snap;
    std::string query;
    std::shared_ptr<const SearchHits> hits;
};

class SearchWorker {
public:
    ~SearchWorker();
    bool start();
    void stop();
    int event_fd() const { return plat::wake_fd(efd_); }
    void submit(std::shared_ptr<const SearchIndex> index, std::shared_ptr<const Snapshot> snap, const std::string& query);
    bool take(SearchJob& out);
    bool idle() const;
    void hold(bool on);

private:
    void run();

    std::thread th_;
    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::deque<SearchJob> want_, done_;
    std::shared_ptr<const SearchIndex> busy_index_;
    std::string busy_query_;
    bool quit_ = false, held_ = false, busy_ = false;
    plat::WakeFd efd_ = plat::kNoWake;
};

}
