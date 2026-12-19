#pragma once
#include <cstddef>
#include <cstdint>

namespace fd::board {

enum class VolumeLaw { Attenuation, Index };
enum class Gadget { AndroidUsb, Configfs };
enum class UpdateKind { Ap80Iso, V1Ota, A105Ab, NwRec, None };
enum class KeyMap { Nav, Icons };
enum class JackKind { None, Switch, Extcon };
enum class Display { Fbdev, Drm, Wayland };
enum class LedKind { Pattern, Pwm2 };
enum class BackendKind { Cpu, Gl };
enum class SetupForm { None, Split, Format };
enum class LogCopy { None, Cardfw, Datafw };

constexpr bool no_image_install(UpdateKind k) { return k == UpdateKind::None || k == UpdateKind::NwRec; }

struct EqCost {
    double band, pcm, dsd[4], out[5], pipe[5], ldac, budget;
    double phone = 0;
};

struct WvCost {
    double base, term, dsd[3], dop, line;
};

struct MemPlay {
    long plateau_kb, excursion_kb;
};

struct LedPwm {
    int red = 0, blue = 0;
    bool breathe = false;
};

struct LedLight {
    int base, lamp;
};

struct LedPick {
    const char* key;
    const char* word;
    int id;
};

struct CodecTable {
    const char* file;
    const char* port;
    size_t bytes;
};

struct IdleNodes {
    const char* dpidle;
    const char* cpulimit;
};

enum class GateMode { Total, Net };

struct MemBudget {
    GateMode gate;
    long gate_total_kb, gate_net_kb;
    bool ledger;
    size_t tiles, glyphs, glyphs_scaled, search, search_bytes;
    uint32_t read_ahead, read_chunk;
    size_t prefetch, art_source, bt_art_source;
    long ram_kb;
};

constexpr MemBudget ram_budget(MemBudget base, long cma_kb, long outside_kb)
{
    constexpr uint64_t kMiB = 1 << 20;
    uint64_t u = uint64_t(base.ram_kb - cma_kb) * 1024;
    auto share = [u](uint64_t d) { return size_t(u / d / kMiB * kMiB); };
    MemBudget m = base;
    m.tiles = share(8);
    m.prefetch = share(8);
    m.glyphs = share(256);
    m.glyphs_scaled = m.glyphs / 4;
    m.search_bytes = share(512);
    uint64_t sum = uint64_t(m.tiles) + m.glyphs + m.glyphs_scaled + m.search_bytes + m.art_source + m.bt_art_source +
                   uint64_t(m.read_ahead) * 2 + uint64_t(outside_kb + base.gate_net_kb) * 1024;
    m.gate_total_kb = long((sum + kMiB - 1) / kMiB * 1024);
    return m;
}

struct Kernel {
    Gadget gadget;
    const char* gadget_path;
    const char* gadget_lun;
    const char* gadget_inquiry;
    const char* card_present;
    const char* backlight;
    unsigned long fb_sleep;
    unsigned long fb_wait;
    const char* flip_marker;
    const char* panel_irq;
};

}
