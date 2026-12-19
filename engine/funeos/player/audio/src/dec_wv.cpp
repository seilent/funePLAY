#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>
#include "../../core/memledger.h"
#include "decoder.h"
#include "eq.h"
#include "wavpack.h"

namespace fa {

namespace {

constexpr uint32_t kWvMaxBlock = 131072;
constexpr uint64_t kWvSlack = 64 * 1024;
constexpr uint64_t kWvMetaMax = 1024 * 1024;
constexpr uint64_t kWvOpenMax = 4 * 1024 * 1024;
constexpr uint32_t kWvScratch = 32 * 1024;
constexpr uint32_t kWvCallsPerRead = 16;
constexpr uint32_t kWvHeap = 16 * 1024;
constexpr uint32_t kWvDsdTables = 66 * 1024;
constexpr uint32_t kWvHead = 32;
constexpr uint32_t kWvMaxTerms = 16;
constexpr uint32_t kWvHighMode = 3;

std::atomic<uint32_t> g_wv_need_kb{0}, g_wv_resident_kb{0};

long wv_room(long own)
{
    long anon = 0, swap = 0, live = fd::mem::anon_swap_kb("/proc/self", &anon, &swap) ? anon + swap : 0;
    const fd::board::MemPlay& play = fd::board::kMemPlay;
    return fd::board::kMem.gate_total_kb -
           std::max(live - long(g_wv_resident_kb.load()) - own, play.plateau_kb + play.excursion_kb) -
           long(g_wv_need_kb.load());
}

uint32_t le16(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8; }
uint32_t le32(const uint8_t* p) { return le16(p) | le16(p + 2) << 16; }

bool wv_header(const uint8_t* b)
{
    return !memcmp(b, "wvpk", 4) && !(b[4] & 1) && b[6] < 16 && !b[7] && (b[6] || b[5] || b[4] >= 24) && b[9] == 4 &&
           b[8] >= (MIN_STREAM_VERS & 0xff) && b[8] <= (MAX_STREAM_VERS & 0xff) && b[22] < 3 && !b[23];
}

struct WvIo {
    Source* src = nullptr;
    int64_t at = 0, len = 0, pos = 0, end = -1;
    uint64_t opened = 0;
    uint8_t win[kWvHead] = {};
    uint32_t wn = 0;
    bool body = false, opening = false, latched = false, failed = false, cut = false, first = false;
    const char* why = nullptr;
    uint32_t f_samples = 0, f_flags = 0, f_terms = kWvMaxTerms, f_mode = kWvHighMode;
    uint64_t f_cap = 0, f_size = 0, blk = 0, need_fixed = 0, resident_fixed = 0;
    int64_t f_index = 0, b_index = 0;
    uint32_t b_samples = 0, b_flags = 0, b_terms = kWvMaxTerms, b_mode = kWvHighMode, heads = 0, want = 0;
    uint32_t need_kb = 0, resident_kb = 0;
    bool audio = false, f_body = false, counted = false, grow = false;
    char note[80] = {};

    bool refuse(const char* reason)
    {
        latched = true;
        why = reason;
        return false;
    }
    void resident(uint64_t bytes)
    {
        g_wv_resident_kb -= resident_kb;
        resident_kb = uint32_t(bytes / 1024);
        g_wv_resident_kb += resident_kb;
    }
    bool claim(uint64_t size)
    {
        uint32_t need = uint32_t((need_fixed + size + 1023) / 1024);
        if (grow && need > need_kb) {
            uint32_t more = need - need_kb;
            g_wv_need_kb += more;
            long room = wv_room(0) + long(need);
            if (long(need) > room) {
                g_wv_need_kb -= more;
                snprintf(note, sizeof note, "wavpack needs %u kB, over the room of %ld kB", need, room);
                return refuse(note);
            }
            need_kb = need;
        }
        blk = size;
        if (counted)
            resident(resident_fixed + size);
        return true;
    }
    bool pass(const uint8_t* h, int64_t last)
    {
        uint64_t size = uint64_t(le32(h + 4)) + 8;
        uint32_t samples = le32(h + 20), flags = le32(h + 24);
        audio = false;
        if (counted)
            resident(resident_fixed);
        if (!samples) {
            if (!first && size > kWvMetaMax)
                return refuse("wavpack metadata block over 1024 kB");
            if (first && size > f_cap) {
                end = last;
                why = "wavpack block cap";
                return false;
            }
            return claim(size);
        }
        uint64_t cap = uint64_t(samples) * ((flags & MONO_FLAG) ? 1 : 2) * 4 + kWvSlack;
        if (samples > kWvMaxBlock || (first && samples > f_samples))
            return refuse("wavpack block over the hold");
        if (first && ((flags ^ f_flags) & (DSD_FLAG | MONO_FLAG)))
            return refuse("wavpack block format changed");
        if ((flags & (INITIAL_BLOCK | FINAL_BLOCK)) != (INITIAL_BLOCK | FINAL_BLOCK))
            return refuse("wavpack over 2 channels");
        if (flags & FLOAT_DATA)
            return refuse("wavpack is float pcm");
        if (size > cap || (first && size > f_cap))
            return refuse("wavpack block cap");
        if (!claim(size))
            return false;
        int64_t index = int64_t(le32(h + 16)) | int64_t(h[10]) << 32;
        if (!first) {
            first = true;
            f_samples = samples;
            f_flags = flags;
            f_cap = cap;
            f_size = size;
            f_index = index;
            f_body = true;
        }
        b_index = index - f_index;
        b_samples = samples;
        b_flags = flags;
        b_terms = kWvMaxTerms;
        b_mode = kWvHighMode;
        audio = true;
        want = uint32_t(size - kWvHead);
        heads++;
        return true;
    }
    bool scan(const uint8_t* d, uint32_t n, bool whole)
    {
        uint32_t terms = 0, mode = 0, i = 0;
        bool dsd = false;
        while (whole && i + 2 <= n) {
            uint32_t id = d[i], len = uint32_t(d[i + 1]) << 1, hd = 2;
            if (id & ID_LARGE) {
                if (i + 4 > n)
                    break;
                len += uint32_t(d[i + 2]) << 9 | uint32_t(d[i + 3]) << 17;
                hd = 4;
            }
            if (len > n - i - hd || ((id & ID_ODD_SIZE) && !len))
                break;
            uint32_t size = len - ((id & ID_ODD_SIZE) ? 1 : 0);
            if ((id & ID_UNIQUE) == ID_DECORR_TERMS) {
                terms = size;
            } else if ((id & ID_UNIQUE) == ID_DSD_BLOCK) {
                dsd = true;
                if (size >= 2)
                    mode = d[i + hd + 1];
            }
            i += hd + len;
        }
        if (dsd && !(b_flags & DSD_FLAG))
            return refuse("wavpack dsd block in a pcm block");
        if (!whole || i != n) {
            terms = kWvMaxTerms;
            mode = kWvHighMode;
        }
        b_terms = terms;
        b_mode = mode;
        if (f_body) {
            f_terms = terms;
            f_mode = mode;
            f_body = false;
        }
        return true;
    }
    void keep(const uint8_t* d, uint32_t n)
    {
        uint32_t k = std::min(wn, kWvHead - n);
        memmove(win, win + wn - k, k);
        memcpy(win + k, d, n);
        wn = k + n;
    }
    bool moved(int64_t to)
    {
        wn = 0;
        body = false;
        if (latched || to < 0 || to > len || !src->seek(at + to))
            return false;
        pos = to;
        return true;
    }
};

int32_t wv_read(void* id, void* data, int32_t bcount)
{
    WvIo* io = static_cast<WvIo*>(id);
    bool body = io->body;
    io->body = false;
    if (io->latched || bcount <= 0)
        return 0;
    int64_t n = bcount;
    if (io->end >= 0)
        n = std::max<int64_t>(0, std::min(n, io->end - io->pos));
    if (io->opening && io->opened + uint64_t(n) > kWvOpenMax) {
        io->refuse("wavpack open read over 4096 kB");
        return 0;
    }
    uint8_t* d = static_cast<uint8_t*>(data);
    int64_t got = n ? io->src->read(d, n) : 0;
    if (got < 0) {
        io->failed = true;
        got = 0;
    }
    io->pos += got;
    if (io->opening)
        io->opened += uint64_t(got);
    if (body || got < bcount || bcount > int32_t(kWvHead)) {
        io->cut = io->cut || (body && got < bcount);
        io->wn = 0;
        if (!body && got < bcount && bcount <= int32_t(kWvHead) && io->counted)
            io->resident(io->resident_fixed);
        if (body && io->audio && !io->scan(d, uint32_t(got), got == bcount && uint32_t(bcount) == io->want))
            return int32_t(got) - 1;
        return int32_t(got);
    }
    uint32_t c = uint32_t(bcount);
    if (io->wn + c >= kWvHead) {
        uint8_t w[kWvHead];
        memcpy(w, io->win + io->wn - (kWvHead - c), kWvHead - c);
        memcpy(w + kWvHead - c, d, c);
        if (wv_header(w)) {
            io->wn = 0;
            if (!io->pass(w, io->pos - 1)) {
                memset(d, 0, c);
                io->pos--;
                io->src->seek(io->at + io->pos);
                return bcount - 1;
            }
            io->body = true;
            return bcount;
        }
    }
    io->keep(d, c);
    return bcount;
}

int32_t wv_write(void*, void*, int32_t) { return 0; }

int64_t wv_pos(void* id) { return static_cast<WvIo*>(id)->pos; }

int wv_abs(void* id, int64_t pos) { return static_cast<WvIo*>(id)->moved(pos) ? 0 : -1; }

int wv_rel(void* id, int64_t delta, int mode)
{
    WvIo* io = static_cast<WvIo*>(id);
    int64_t from = mode == SEEK_SET ? 0 : mode == SEEK_CUR ? io->pos : io->len;
    return io->moved(from + delta) ? 0 : -1;
}

int wv_back(void* id, int c)
{
    WvIo* io = static_cast<WvIo*>(id);
    if (io->latched || io->pos <= 0 || !io->src->seek(io->at + io->pos - 1))
        return EOF;
    io->pos--;
    if (io->wn)
        io->wn--;
    return c;
}

int64_t wv_len(void* id) { return static_cast<WvIo*>(id)->len; }

int wv_seekable(void*) { return 1; }

WavpackStreamReader64 g_wv_reader = {wv_read, wv_write, wv_pos, wv_abs, wv_rel, wv_back, wv_len, wv_seekable, nullptr,
                                     nullptr};

class WvDecoder : public Decoder {
public:
    WvDecoder(bool dop, int64_t at) : dop_(dop), at_(at), bytes_(this) {}
    ~WvDecoder() override
    {
        core_.reset();
        if (wpc_)
            WavpackCloseFile(wpc_);
        g_wv_need_kb -= io_.need_kb;
        g_wv_resident_kb -= io_.resident_kb;
    }
    bool open(Source* src, std::string& err) override
    {
        uint8_t h[kWvHead] = {};
        int64_t size = src->size();
        if (size < at_ + int64_t(kWvHead) || src->pread(h, sizeof h, at_) != int64_t(sizeof h) ||
            memcmp(h, "wvpk", 4)) {
            err = "wavpack header";
            return false;
        }
        uint32_t ver = le16(h + 8);
        if (ver < MIN_STREAM_VERS) {
            err = "wavpack before 4.0";
            return false;
        }
        if (ver > MAX_STREAM_VERS) {
            char t[40];
            snprintf(t, sizeof t, "wavpack stream version 0x%x", ver);
            err = t;
            return false;
        }
        io_.src = src;
        io_.at = at_;
        io_.len = size - at_;
        if (!io_.moved(0)) {
            err = "wavpack seek failed";
            return false;
        }
        char msg[80] = {};
        io_.opening = true;
        wpc_ = WavpackOpenFileInputEx64(&g_wv_reader, &io_, nullptr, msg, OPEN_DSD_NATIVE, 0);
        io_.opening = false;
        if (io_.latched) {
            err = io_.why;
            return false;
        }
        if (!wpc_ || !io_.first) {
            err = std::string("wavpack open failed") + (msg[0] ? ": " : "") + msg;
            return false;
        }
        if (io_.failed) {
            err = "wavpack read failed";
            return false;
        }
        if (WavpackGetNumErrors(wpc_)) {
            err = "wavpack block crc";
            return false;
        }
        if (WavpackGetMode(wpc_) & MODE_FLOAT) {
            err = "wavpack is float pcm";
            return false;
        }
        int ch = WavpackGetNumChannels(wpc_);
        if (ch < 1 || ch > 2) {
            err = "wavpack over 2 channels";
            return false;
        }
        bps_ = WavpackGetBytesPerSample(wpc_);
        if (bps_ < 1 || bps_ > 4) {
            err = "wavpack bytes per sample " + std::to_string(bps_);
            return false;
        }
        ch_ = uint32_t(ch);
        int64_t total = WavpackGetNumSamples64(wpc_);
        total_ = total > 0 ? uint64_t(total) : 0;
        block_ = io_.f_samples;
        end_ = block_;
        dsd_ = io_.f_flags & DSD_FLAG;
        uint64_t rate = uint64_t(WavpackGetSampleRate(wpc_)) * 8;
        if (dsd_) {
            if (rate > UINT32_MAX || !dsd_rate_ratio(uint32_t(rate))) {
                err = "wavpack dsd rate " + std::to_string(rate);
                return false;
            }
            if (!total_) {
                err = "wavpack dsd length unknown";
                return false;
            }
            dsd_rate_ = uint32_t(rate);
            fb_ = ch_;
        } else {
            fmt_.rate = WavpackGetSampleRate(wpc_);
            fmt_.channels = uint8_t(ch);
            fmt_.bytes = bps_ <= 2 ? 2 : 4;
            fmt_.bits = uint8_t(std::clamp(WavpackGetBitsPerSample(wpc_), 1, bps_ * 8));
            length_ = total_;
            fb_ = frame_bytes(fmt_);
        }
        uint64_t hold = uint64_t(block_) * fb_;
        io_.need_fixed = hold + kWvScratch + kWvHeap + (dsd_ ? kWvDsdTables : 0);
        io_.resident_fixed = hold + kWvScratch;
        long need = long((io_.f_cap + io_.need_fixed + 1023) / 1024);
        io_.need_kb = uint32_t(need);
        g_wv_need_kb += io_.need_kb;
        long room = wv_room(long(io_.f_size / 1024)) + need;
        if (need > room) {
            g_wv_need_kb -= io_.need_kb;
            io_.need_kb = 0;
            err = "wavpack needs " + std::to_string(need) + " kB, over the room of " + std::to_string(room) + " kB";
            return false;
        }
        hold_.resize(size_t(hold));
        scratch_.resize(kWvScratch / 4);
        step_ = uint32_t(scratch_.size() / ch_);
        io_.blk = io_.f_size;
        io_.counted = true;
        io_.resident(io_.resident_fixed + io_.blk);
        terms_ = io_.f_terms;
        mode_ = io_.f_mode;
        if (dsd_) {
            core_ = make_dsd_stream(dop_, ch_, dsd_rate_, total_);
            if (!core_->open(&bytes_, err))
                return false;
            fmt_ = core_->format();
            length_ = core_->length();
        }
        return true;
    }
    const std::string& error() const override { return err_.empty() && core_ ? core_->error() : err_; }
    int64_t read(void* dst, uint32_t frames) override
    {
        if (failed_)
            return -1;
        if (core_)
            return core_->read(dst, frames);
        uint32_t done = 0;
        calls_ = 0;
        while (done < frames) {
            if (!ok_) {
                int64_t r = fill(false);
                if (r <= 0)
                    return done ? int64_t(done) : r;
                continue;
            }
            uint32_t n = std::min(frames - done, ok_);
            memcpy(static_cast<uint8_t*>(dst) + size_t(done) * fb_, hold_.data() + size_t(head_) * fb_,
                   size_t(n) * fb_);
            head_ += n;
            ok_ -= n;
            done += n;
        }
        return int64_t(done);
    }
    bool seek(uint64_t frame) override { return core_ ? !failed_ && core_->seek(frame) : to(frame); }
    void fade_out() override
    {
        if (!io_.counted)
            return;
        uint32_t need = uint32_t((io_.need_fixed + io_.blk + 1023) / 1024);
        if (need < io_.need_kb) {
            g_wv_need_kb -= io_.need_kb - need;
            io_.need_kb = need;
        }
        io_.grow = true;
    }
    void fade_back() override
    {
        if (!io_.grow)
            return;
        uint32_t need = uint32_t((io_.f_cap + io_.need_fixed + 1023) / 1024);
        g_wv_need_kb += need - io_.need_kb;
        io_.need_kb = need;
        io_.grow = false;
    }
    bool route(bool pipe) override
    {
        pipe_ = pipe;
        return fits();
    }
    double eq_load() const override { return eq_load_; }

private:
    class Bytes : public Source {
    public:
        explicit Bytes(WvDecoder* d) : d_(d) {}
        int64_t read(void* dst, int64_t n) override { return d_->take(dst, n); }
        bool seek(int64_t pos) override { return d_->place(pos); }
        int64_t tell() const override { return d_->tell_; }
        int64_t size() const override { return int64_t(d_->total_ * d_->ch_); }
        int64_t pread(void*, int64_t, int64_t) override { return -1; }

    private:
        WvDecoder* d_;
    };

    bool fail(const char* why)
    {
        err_ = why;
        failed_ = true;
        return false;
    }
    int64_t drop(const char* why)
    {
        ok_ = cnt_ = head_ = 0;
        fail(why);
        return -1;
    }
    bool fits()
    {
        const fd::board::WvCost& w = fd::board::kWvCost;
        if (failed_ || !w.line)
            return !failed_;
        double load;
        if (dsd_) {
            if (mode_ != 0 && mode_ != 1 && mode_ != kWvHighMode) {
                err_ = "wavpack dsd mode " + std::to_string(mode_);
                failed_ = true;
                return false;
            }
            double at = double(dsd_rate_) / 2822400 * ch_, dec = w.dsd[mode_ == kWvHighMode ? 2 : mode_] * at;
            load = (fmt_.pad & kDopFlag) ? w.dop * at + dec : eq_fixed(pipe_, fmt_.rate, dsd_class(fmt_)) + dec;
            eq_load_ = (fmt_.pad & kDopFlag) ? 0 : std::max(eq_load_, dec);
        } else {
            load = eq_fixed(pipe_, fmt_.rate, 0) + (w.base + w.term * terms_) * fmt_.rate / 1000 * ch_;
            tmax_ = std::max(tmax_, terms_);
            eq_load_ = std::max(0.0, (w.base + w.term * tmax_) * fmt_.rate / 1000 * ch_);
        }
        if (load <= w.line)
            return true;
        err_ = dsd_ ? "wavpack dsd mode " + std::to_string(mode_) + " at " + std::to_string(dsd_rate_)
                    : "wavpack " + std::to_string(terms_) + " terms at " + std::to_string(fmt_.rate);
        err_ += " Hz is outside the decode budget";
        failed_ = true;
        return false;
    }
    bool to(uint64_t frame)
    {
        if (failed_ || frame >= total_)
            return false;
        uint32_t heads = io_.heads;
        io_.cut = false;
        if (!WavpackSeekSample64(wpc_, int64_t(frame - frame % block_)) || io_.latched)
            return fail(io_.latched ? io_.why : "wavpack seek");
        int64_t at = WavpackGetSampleIndex64(wpc_);
        if (at < 0 || uint64_t(at) > frame)
            return fail("wavpack seek");
        errors_ = WavpackGetNumErrors(wpc_);
        ok_ = cnt_ = head_ = 0;
        skip_ = uint32_t(frame - uint64_t(at));
        eof_ = false;
        err_.clear();
        if (io_.heads != heads) {
            end_ = io_.b_index + io_.b_samples;
            terms_ = io_.b_terms;
            mode_ = io_.b_mode;
            fits();
        }
        return true;
    }
    int64_t take(void* dst, int64_t n)
    {
        if (failed_)
            return -1;
        uint64_t want = uint64_t(std::max<int64_t>(n, 0)) / ch_, done = 0;
        while (done < want && !eof_) {
            if (!ok_) {
                int64_t r = fill(true);
                if (r < 0 && !done)
                    return -1;
                if (r <= 0)
                    break;
                continue;
            }
            uint32_t k = uint32_t(std::min<uint64_t>(want - done, ok_));
            memcpy(static_cast<uint8_t*>(dst) + done * fb_, hold_.data() + size_t(head_) * fb_, size_t(k) * fb_);
            head_ += k;
            ok_ -= k;
            done += k;
        }
        tell_ += int64_t(done * ch_);
        return int64_t(done * ch_);
    }
    bool place(int64_t pos)
    {
        if (failed_ || pos < 0 || pos % ch_)
            return false;
        if (pos == tell_)
            return true;
        if (uint64_t(pos) / ch_ >= total_) {
            ok_ = cnt_ = head_ = 0;
            eof_ = true;
        } else if (!to(uint64_t(pos) / ch_)) {
            return false;
        }
        tell_ = pos;
        return true;
    }
    int64_t fill(bool whole)
    {
        while (!failed_) {
            int64_t idx = WavpackGetSampleIndex64(wpc_);
            if (idx < 0)
                return drop("wavpack block skipped");
            if (total_ && uint64_t(idx) >= total_)
                return cnt_ ? drop("wavpack block skipped") : 0;
            if (!whole && calls_ >= kWvCallsPerRead)
                return kReadAgain;
            calls_++;
            bool start = idx >= end_;
            uint32_t heads = io_.heads;
            uint32_t ask = start ? 1 : uint32_t(std::min<int64_t>(step_, end_ - idx));
            io_.cut = false;
            uint32_t got = WavpackUnpackSamples(wpc_, scratch_.data(), ask);
            if (io_.latched)
                return drop(io_.why);
            if (io_.failed) {
                fail("wavpack read failed");
                return -1;
            }
            if (uint32_t(WavpackGetNumErrors(wpc_)) != errors_)
                return drop("wavpack block crc");
            if (io_.heads != heads) {
                if (!start)
                    return drop("wavpack block skipped");
                end_ = io_.b_index + io_.b_samples;
                terms_ = io_.b_terms;
                mode_ = io_.b_mode;
                if (!fits()) {
                    ok_ = cnt_ = head_ = 0;
                    return -1;
                }
            }
            if (!got) {
                if (start && (io_.heads == heads || io_.cut)) {
                    if (io_.why)
                        err_ = io_.why;
                    return 0;
                }
                return drop("wavpack block skipped");
            }
            uint32_t from = std::min(skip_, got);
            if ((start && io_.heads == heads) || got > ask || cnt_ + (got - from) > block_)
                return drop("wavpack block skipped");
            skip_ -= from;
            store(from, got);
            if (WavpackGetSampleIndex64(wpc_) >= end_) {
                ok_ = cnt_;
                head_ = cnt_ = 0;
                if (ok_)
                    return 1;
            }
        }
        return -1;
    }
    void store(uint32_t from, uint32_t n)
    {
        size_t count = size_t(n - from) * ch_;
        const int32_t* s = scratch_.data() + size_t(from) * ch_;
        if (dsd_) {
            uint8_t* o = hold_.data() + size_t(cnt_) * ch_;
            for (size_t i = 0; i < count; i++)
                o[i] = uint8_t(s[i]);
        } else if (fmt_.bytes == 2) {
            int16_t* o = reinterpret_cast<int16_t*>(hold_.data()) + size_t(cnt_) * ch_;
            int sh = bps_ == 1 ? 8 : 0;
            for (size_t i = 0; i < count; i++)
                o[i] = int16_t(uint32_t(s[i]) << sh);
        } else {
            int32_t* o = reinterpret_cast<int32_t*>(hold_.data()) + size_t(cnt_) * ch_;
            int sh = bps_ == 3 ? 8 : 0;
            for (size_t i = 0; i < count; i++)
                o[i] = int32_t(uint32_t(s[i]) << sh);
        }
        cnt_ += n - from;
    }

    bool dop_;
    int64_t at_;
    WvIo io_;
    Bytes bytes_;
    WavpackContext* wpc_ = nullptr;
    std::unique_ptr<Decoder> core_;
    std::vector<uint8_t> hold_;
    std::vector<int32_t> scratch_;
    int64_t end_ = 0, tell_ = 0;
    uint64_t total_ = 0;
    uint32_t block_ = 0, step_ = 0, ch_ = 1, fb_ = 1, ok_ = 0, cnt_ = 0, head_ = 0, skip_ = 0, calls_ = 0, errors_ = 0;
    uint32_t terms_ = 0, tmax_ = 0, mode_ = 0, dsd_rate_ = 0;
    double eq_load_ = 0;
    int bps_ = 0;
    bool failed_ = false, eof_ = false, pipe_ = false;
};

}

std::unique_ptr<Decoder> make_wavpack(bool dop, int64_t at)
{
    return std::unique_ptr<Decoder>(new WvDecoder(dop, at));
}

}
