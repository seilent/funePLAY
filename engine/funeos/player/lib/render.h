#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "arena.h"

namespace fd {

constexpr size_t kHdrArena = 64u << 10;
constexpr int kSrcMaxSide = 8192;
constexpr int kSvcPictureMaxSide = 1280;
constexpr uint16_t kNoFocus = 0xFFFF;

const char* render_rules();

struct JpegInfo {
    uint32_t crc = 0;
    uint64_t size = 0;
    int w = 0, h = 0;
    size_t peak = 0;
    bool eoi = false;
    std::string why;
};

bool jpeg_check(int fd, int w, int h, Arena& hdr, JpegInfo& out);
bool jpeg_check(const uint8_t* p, size_t n, Arena& hdr, JpegInfo& out);

enum class Render { Ok, Cut, Refused, Failed, Capped, Io };

struct RenderPoll {
    bool (*cut)(void* ctx) = nullptr;
    void* ctx = nullptr;
};

struct RenderStats {
    int64_t decode_ns = 0, scale_ns = 0, encode_ns = 0, total_ns = 0;
    size_t peak = 0;
    int scale_num = 0, rows = 0, cols = 0, src_w = 0, src_h = 0;
};

Render render_backdrop(int fd, int w, int h, uint16_t focus_x, uint16_t focus_y, Arena& arena, const RenderPoll& poll,
                       std::vector<uint8_t>& out, RenderStats* stats = nullptr, std::string* why = nullptr);
Render render_backdrop_mem(const uint8_t* p, size_t n, int w, int h, int progressive_max, Arena& arena,
                           const RenderPoll& poll, std::vector<uint8_t>& out, RenderStats* stats = nullptr,
                           std::string* why = nullptr);

struct Scaler;

class RowScale {
public:
    bool init(Arena& a, int w, int h, int ow, int oh, void (*put)(void* ctx, int y, const unsigned char* rgb),
              void* ctx);
    void push(int y, const unsigned char* rgb);
    void finish();

private:
    Scaler* s_ = nullptr;
};

}
