#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace fd {

constexpr int kFetchFillPct = 75;
constexpr int kFetchFreePct = 5;
constexpr uint32_t kFetchFreeMiB = 1024;
constexpr size_t kFetchMarkCap = 32768, kFetchReqCap = 32768;
constexpr size_t kFetchTail = 256, kFetchRuns = 8, kFetchRunCap = 16;
constexpr int64_t kFetchFlushNs = 60000000000LL;
constexpr int64_t kFetchEpochS = 1767225600;
constexpr int kFetchSkipDays = 7, kFetchRejectDays = 90, kFetchPlayDays = 7;
constexpr int kFetchStepDays[] = {7, 30, 90};
constexpr uint8_t kFetchStepLast = 2;

enum class FetchKind : uint8_t { Lyrics, Artist, Cover };
enum class FetchSrc : uint8_t {
    Lrclib,
    Netease,
    Lrcred,
    Musicbrainz,
    Wikimedia,
    Theaudiodb,
    Discogs,
    Deezer,
    Hand,
    None = 0xFF
};

constexpr uint8_t kMarkEvicted = 1, kMarkMiss = 2;
constexpr uint8_t kKeptRo = 1, kKeptSearched = 2;
constexpr uint8_t kReqEmpty = 1, kReqPhone = 2, kReqRejected = 4;
constexpr uint8_t kFetchGone = 0x80;

struct FetchRec {
    uint64_t key = 0, req = 0;
    uint8_t kind = 0, src = 0, flags = 0, step = 0;
    uint16_t day = 0;
};

const char* fetch_src_name(FetchSrc s);
FetchSrc fetch_src_of(std::string_view name);
int fetch_day(int64_t wall_s);
bool fetch_mark_live(const FetchRec& m, int today, bool library, bool play);
bool fetch_req_live(const FetchRec& r, int today);

class FetchTable {
public:
    enum class Form : uint8_t { Mark, Row };

    FetchTable(Form form, bool by_req, size_t cap) : form_(form), by_req_(by_req), cap_(cap) {}
    ~FetchTable() { close(); }
    FetchTable(const FetchTable&) = delete;
    FetchTable& operator=(const FetchTable&) = delete;

    bool open(const std::string& path);
    void close();
    bool get(uint8_t kind, uint64_t key, uint64_t req, FetchRec& out);
    void range(uint8_t kind, uint64_t key, std::vector<FetchRec>& out);
    bool put(const FetchRec& r, int today);
    void drop(uint8_t kind, uint64_t key, uint64_t req);
    void squeeze(int today);
    bool squeeze_due(int today) const
    {
        return full() && today >= 0 && !ro_ && !path_.empty() && (squeezed_ != today || freed_);
    }
    bool flush(int today);
    bool dirty() const { return !tail_.empty(); }
    bool full() const { return cap_ && count_ >= cap_; }
    bool read_only() const { return ro_; }
    size_t count() const { return count_; }

private:
    struct Layer {
        uint64_t at = 0;
        uint32_t n = 0;
    };

    size_t rec_bytes() const { return form_ == Form::Mark ? 16 : 24; }
    void encode(const FetchRec& r, uint8_t* b) const;
    FetchRec decode(const uint8_t* b) const;
    int cmp(const FetchRec& a, uint8_t kind, uint64_t key, uint64_t req) const;
    bool read_at(const Layer& l, uint32_t i, FetchRec& out) const;
    uint32_t lower(const Layer& l, uint8_t kind, uint64_t key, uint64_t req) const;
    bool find(uint8_t kind, uint64_t key, uint64_t req, FetchRec& out) const;
    bool expired(const FetchRec& r, int today) const;
    bool walk(const std::function<void(const FetchRec&)>& fn) const;
    bool merge(int today);
    bool append();
    bool write_fail();

    Form form_;
    bool by_req_;
    size_t cap_;
    std::string path_;
    int fd_ = -1;
    uint64_t end_ = 0;
    std::vector<Layer> layers_;
    std::vector<FetchRec> tail_;
    size_t count_ = 0;
    int squeezed_ = -1;
    size_t freed_ = 0;
    bool ro_ = false;
};

struct FetchTabs {
    FetchTable marks{FetchTable::Form::Mark, false, kFetchMarkCap};
    FetchTable kept{FetchTable::Form::Row, false, 0};
    FetchTable reqs{FetchTable::Form::Row, true, kFetchReqCap};
    bool on = false;

    bool open(const std::string& card_dir);
    void close();
    bool flush(int today);
    bool dirty() const { return marks.dirty() || kept.dirty() || reqs.dirty(); }
    bool read_only() const { return marks.read_only() || kept.read_only() || reqs.read_only(); }
    bool squeeze_due(int today) const { return marks.squeeze_due(today) || reqs.squeeze_due(today); }
    void squeeze(int today)
    {
        marks.squeeze(today);
        reqs.squeeze(today);
    }
};

}
