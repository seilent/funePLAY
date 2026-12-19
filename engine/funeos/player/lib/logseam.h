#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "index.h"
#include "scan.h"

namespace fd {

enum class LogKind : uint8_t {
    File,
    Playlist,
    Lyric,
    Offset,
    Artist,
    Preset,
    EqFile,
    Setting,
    Pin,
    Book,
    History,
    Source,
    ArtBlock,
    PlRow
};

enum class LogBy : uint8_t { Unknown, Phone, Unit, Service, Dev, Web };
enum class LogState : uint8_t { Ok, Pending, Full, NotReady };
enum class LogPut : uint8_t { Stored, Older, Held, Bad, Full, NotReady };

constexpr uint8_t kLogGone = 1, kLogSeed = 2, kLogFound = 4, kLogMoved = 8;

struct LogItem {
    uint8_t flags = 0;
    uint64_t size = 0, moved = 0;
    int64_t mtime = 0;
    uint32_t crc = 0;
    std::array<uint8_t, 32> sha256{};
    std::string name, value;
};

struct LogProv {
    LogBy by_kind = LogBy::Unknown;
    uint64_t by = 0;
    int64_t at = 0;
    std::string source, credit;
};

using LogHint = std::map<std::string, LogBy>;

struct LogDiff {
    std::shared_ptr<const Snapshot> now, before;
    IdMoves moves;
    ScanStatus status = ScanStatus::Failed;
    bool read_only = false, partial = false, side_lrc = false, lrc_all = false;
    uint32_t tracks = 0;
    uint64_t card = 0;
    std::vector<SideFile> side;
    std::vector<std::string> walked, playlists, lrc_dirs;
    std::shared_ptr<const LogHint> hint;
};

struct LogSeam {
    std::function<LogPut(uint64_t, LogKind, uint64_t, const LogItem&, const LogProv&)> change;
    std::function<void(uint64_t, LogKind, uint64_t, bool)> here;
    std::function<LogPut(uint64_t, const std::vector<uint8_t>&)> apply;
    std::function<void(const LogDiff&)> reconcile;
};

}
