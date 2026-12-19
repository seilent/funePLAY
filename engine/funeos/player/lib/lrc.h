#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "fetchtab.h"

namespace fd {

constexpr size_t kLrcCap = 64u << 10;
constexpr size_t kLrcParseCap = 96u << 10;
constexpr size_t kLrcLineMax = 4096;
constexpr size_t kLrcSylMax = 256;
constexpr size_t kLrcSylCost = 16;
constexpr size_t kLrcLineCost = 128;
constexpr size_t kLrcRoleCost = 96;
constexpr size_t kLrcRecMax = 12000;
constexpr size_t kLrcTlvBytes = 3;
constexpr size_t kLrcSylBytes = 10;
constexpr int64_t kLrcWakeSlackMs = 25;

enum class LrcHave : uint8_t { None, Synced, Plain };
enum class LrcSource : uint8_t { None, Beside, Tag, Store };
enum class LrcRoleKind : uint8_t { Translit, Translation, Background };

struct LrcWord {
    uint32_t byte : 31;
    uint32_t joins : 1;
    int32_t ms = 0;
    int32_t end = 0;
};

struct LrcRole {
    LrcRoleKind kind = LrcRoleKind::Translit;
    std::string text;
    std::vector<LrcWord> words;
};

struct LrcLine {
    int64_t ms = 0;
    std::string text;
    std::vector<LrcWord> words;
    int32_t end_ms = -1;
    std::vector<LrcRole> roles;
};

struct LrcKeep {
    std::string_view text;
    size_t words = 0;
    uint8_t roles = 0;
    size_t bytes = 0;
};

struct Lyrics {
    uint32_t track = 0xFFFFFFFFu;
    std::string path;
    std::vector<LrcLine> src, lines;
    std::vector<std::string> plain;
    uint32_t crc = 0, crc_full = 0;
    int32_t offset_ms = 0;
    LrcSource source = LrcSource::None;
    uint8_t level = 0;
    std::string isrc;
    FetchSrc from = FetchSrc::None;
    bool want = false;
    bool pending = false;
    bool span = false;
    bool unread = false;
    bool timed = false;
};

struct LyricsFound {
    std::vector<LrcLine> lines;
    std::vector<std::string> plain;
    LrcSource source = LrcSource::None;
    bool span = false;
    std::string isrc;
    FetchSrc from = FetchSrc::None;
    bool want = false;
};

std::string lrc_path(const std::string& audio);
std::vector<LrcLine> lrc_parse(const uint8_t* p, size_t n, std::vector<std::string>* plain = nullptr,
                               bool* cut = nullptr);
uint8_t lrc_level(const std::vector<LrcLine>& lines);
int lrc_at(const std::vector<LrcLine>& lines, int64_t ms);
int64_t lrc_due(const std::vector<LrcLine>& lines, int64_t pos, int64_t seen_at, int64_t now);
LrcHave lrc_have(const std::vector<LrcLine>& lines, const std::vector<std::string>& plain);
std::string_view lrc_cut(std::string_view text);
size_t lrc_kept(const std::vector<LrcWord>& words, size_t cut);
void lrc_pack(const std::vector<LrcWord>& words, size_t cut, std::string& out);
LrcKeep lrc_keep(const LrcLine& l, size_t bound);
std::vector<LrcLine> lyrics_shift(const std::vector<LrcLine>& lines, int64_t ms);
std::vector<LrcLine> lyrics_span(const std::vector<LrcLine>& lines, int64_t begin, int64_t end);
uint32_t lyrics_crc(const std::vector<LrcLine>& lines, const std::vector<std::string>& plain);
uint32_t lyrics_crc_full(const std::vector<LrcLine>& lines, const std::vector<std::string>& plain);

}
