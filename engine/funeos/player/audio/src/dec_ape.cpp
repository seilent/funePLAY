#include <algorithm>
#include <atomic>
#include <climits>
#include <cstring>
#include <vector>
#include "../../lib/flacseek.h"
#include "decoder.h"

extern "C" {
#include "demac.h"
}

namespace fa {

namespace {

constexpr uint32_t kApeIn = 32 * 1024;
constexpr uint32_t kApeBlocks = 1024;
constexpr uint32_t kApeMaxFrames = 1u << 20;
constexpr uint32_t kApeChunksPerRead = 16;
constexpr uint32_t kApeMaxFrameBlocks = 73728 * 4;
constexpr uint32_t kApeSlack = 16;

std::atomic<bool> g_ape_busy{false};

uint32_t le16(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8; }
uint32_t le32(const uint8_t* p) { return le16(p) | le16(p + 2) << 16; }

uint32_t id3_size(const uint8_t* h)
{
    if (memcmp(h, "ID3", 3) != 0)
        return 0;
    uint32_t n = uint32_t(h[6] & 0x7f) << 21 | uint32_t(h[7] & 0x7f) << 14 | uint32_t(h[8] & 0x7f) << 7 | (h[9] & 0x7f);
    return n + 10 + ((h[5] & 0x10) ? 10 : 0);
}

class ApeDecoder : public Decoder {
public:
    explicit ApeDecoder(bool any_level) : any_level_(any_level) {}
    ~ApeDecoder() override
    {
        if (owner_)
            g_ape_busy = false;
    }
    bool open(Source* src, std::string& err) override
    {
        if (g_ape_busy.exchange(true)) {
            err = "ape decoder busy";
            return false;
        }
        owner_ = true;
        src_ = src;
        size_ = uint64_t(std::max<int64_t>(0, src->size()));
        uint8_t h[10] = {};
        uint32_t junk = 0;
        for (int k = 0; k < fd::kFlacId3Tags && src->pread(h, sizeof h, junk) == int64_t(sizeof h); k++) {
            uint32_t n = id3_size(h);
            if (!n || uint64_t(junk) + n >= size_ || uint64_t(junk) + n > uint64_t(INT_MAX))
                break;
            junk += n;
        }
        uint8_t buf[512] = {};
        if (src->pread(buf, sizeof buf, junk) < 76 || memcmp(buf, "MAC ", 4) != 0) {
            err = "ape header";
            return false;
        }
        if (int16_t(le16(buf + 4)) >= 3980 && (le32(buf + 8) < 52 || le32(buf + 8) > sizeof buf - 24 || le32(buf + 12) < 24)) {
            err = "ape descriptor";
            return false;
        }
        if (ape_parseheaderbuf(buf, &ctx_) < 0) {
            err = "ape header";
            return false;
        }
        if (ctx_.fileversion < 3980 || ctx_.fileversion > APE_MAX_VERSION) {
            err = "ape version " + std::to_string(ctx_.fileversion) + (ctx_.fileversion < 3980 ? " has no frame crc" : "");
            return false;
        }
        if ((ctx_.bps != 16 && ctx_.bps != 24) || ctx_.channels < 1 || ctx_.channels > 2 || !ctx_.samplerate ||
            ctx_.samplerate > 384000 || !ctx_.totalframes || !ctx_.blocksperframe ||
            ctx_.blocksperframe > 73728 * 64 || !ctx_.finalframeblocks || ctx_.finalframeblocks > ctx_.blocksperframe) {
            err = "ape format";
            return false;
        }
        uint32_t level = ctx_.compressiontype;
        if (level % 1000 || level < 1000 || level > 5000) {
            err = "ape level " + std::to_string(level);
            return false;
        }
        uint64_t load = uint64_t(ctx_.samplerate) * ctx_.channels;
        if (!any_level_ && (level >= 5000 || (level >= 4000 && load > 96000))) {
            err = "ape level " + std::to_string(level) + " at " + std::to_string(ctx_.samplerate) +
                  " Hz is outside the decode budget";
            return false;
        }
        if (!any_level_ && ctx_.blocksperframe > kApeMaxFrameBlocks) {
            err = "ape frame of " + std::to_string(ctx_.blocksperframe) + " blocks is over the hold";
            return false;
        }
        ctx_.junklength = junk;
        ctx_.seektablefilepos += int(junk);
        ctx_.firstframe += junk;
        uint64_t avail = size_ > uint64_t(ctx_.seektablefilepos) ? (size_ - uint64_t(ctx_.seektablefilepos)) / 4 : 0;
        uint32_t points = ctx_.seektablelength / 4;
        if (ctx_.totalframes > kApeMaxFrames || points > kApeMaxFrames || points > avail || points < ctx_.totalframes) {
            err = "ape seek table";
            return false;
        }
        points = ctx_.totalframes;
        seek_.resize(points);
        std::vector<uint8_t> raw(size_t(points) * 4);
        if (src->pread(raw.data(), int64_t(raw.size()), ctx_.seektablefilepos) != int64_t(raw.size())) {
            err = "ape seek table";
            return false;
        }
        for (uint32_t i = 0; i < points; i++) {
            seek_[i] = le32(&raw[size_t(i) * 4]) + junk;
            if (seek_[i] < ctx_.firstframe || (i && seek_[i] < seek_[i - 1])) {
                err = "ape seek table";
                return false;
            }
        }
        ctx_.seektable = seek_.data();
        ctx_.numseekpoints = points;
        ctx_.maxseekpoints = points;
        audio_end_ = size_;
        if (ctx_.fileversion >= 3980 && ctx_.audiodatalength && !ctx_.audiodatalength_high)
            audio_end_ = uint64_t(ctx_.firstframe) + ctx_.audiodatalength;
        fmt_.rate = ctx_.samplerate;
        fmt_.channels = uint8_t(ctx_.channels);
        fmt_.bits = uint8_t(ctx_.bps);
        fmt_.bytes = ctx_.bps == 16 ? 2 : 4;
        length_ = uint64_t(ctx_.totalframes - 1) * ctx_.blocksperframe + ctx_.finalframeblocks;
        in_.resize(kApeIn * 2);
        d0_.resize(kApeBlocks);
        d1_.resize(kApeBlocks);
        hold_.resize(size_t(ctx_.blocksperframe) * ctx_.channels * fmt_.bytes);
        crcbuf_.resize(size_t(kApeBlocks) * 2 * 3);
        if (!start(0, 0)) {
            err = "ape first frame";
            return false;
        }
        return true;
    }
    int64_t read(void* dst, uint32_t frames) override
    {
        uint32_t done = 0;
        chunks_ = 0;
        while (done < frames) {
            if (!ok_) {
                if (!decode())
                    return done ? int64_t(done) : failed_ ? -1 : again_ ? kReadAgain : 0;
                continue;
            }
            uint32_t n = std::min(frames - done, ok_);
            size_t fb = size_t(fmt_.channels) * fmt_.bytes;
            memcpy(static_cast<uint8_t*>(dst) + done * fb, hold_.data() + head_ * fb, n * fb);
            head_ += n;
            ok_ -= n;
            done += n;
        }
        return int64_t(done);
    }
    bool seek(uint64_t frame) override
    {
        if (frame >= length_)
            return false;
        uint32_t f = uint32_t(frame / ctx_.blocksperframe);
        if (f >= ctx_.numseekpoints)
            return false;
        return start(f, uint32_t(frame - uint64_t(f) * ctx_.blocksperframe));
    }

private:
    bool fail(const char* why)
    {
        err_ = why;
        failed_ = true;
        return false;
    }
    uint64_t frame_end(uint32_t f) const { return f + 1 < seek_.size() ? seek_[f + 1] : audio_end_; }
    bool start(uint32_t f, uint32_t skip)
    {
        uint32_t at = seek_[f];
        uint32_t rel = (at - ctx_.firstframe) & 3;
        first_ = 3 - int(rel);
        at -= rel;
        if (!src_->seek(at))
            return false;
        base_ = at;
        fill_ = 0;
        refill();
        frame_ = f;
        left_ = 0;
        head_ = cnt_ = ok_ = 0;
        skip_ = skip;
        failed_ = false;
        err_.clear();
        return true;
    }
    void refill()
    {
        while (fill_ < kApeIn) {
            int64_t n = src_->read(in_.data() + fill_, int64_t(kApeIn - fill_));
            if (n <= 0)
                break;
            fill_ += uint32_t(n);
        }
        memset(in_.data() + fill_, 0, in_.size() - fill_);
    }
    void consume(int n)
    {
        if (n <= 0)
            return;
        uint32_t c = std::min(uint32_t(n), fill_);
        memmove(in_.data(), in_.data() + c, fill_ - c);
        fill_ -= c;
        base_ += uint32_t(n);
        refill();
    }
    bool in_range(uint32_t n) const
    {
        int32_t lo = -(1 << (ctx_.bps - 1)), hi = (1 << (ctx_.bps - 1)) - 1;
        for (uint32_t i = 0; i < n; i++)
            if (d0_[i] < lo || d0_[i] > hi || (ctx_.channels == 2 && (d1_[i] < lo || d1_[i] > hi)))
                return false;
        return true;
    }
    void add_crc(uint32_t n)
    {
        uint8_t* p = crcbuf_.data();
        uint32_t bytes = ctx_.bps / 8;
        for (uint32_t i = 0; i < n; i++)
            for (uint32_t c = 0; c < ctx_.channels; c++) {
                uint32_t v = uint32_t(c ? d1_[i] : d0_[i]);
                for (uint32_t b = 0; b < bytes; b++)
                    *p++ = uint8_t(v >> (8 * b));
            }
        crc_ = ape_updatecrc(crcbuf_.data(), int(p - crcbuf_.data()), crc_);
    }
    bool decode()
    {
        again_ = false;
        while (!failed_) {
            if (!left_) {
                if (frame_ >= ctx_.totalframes)
                    return false;
                if (frame_end(frame_) > size_)
                    return drop("ape truncated");
                left_ = frame_ == ctx_.totalframes - 1 ? ctx_.finalframeblocks : ctx_.blocksperframe;
                ctx_.currentframeblocks = int(left_);
                int used = 0;
                init_frame_decoder(&ctx_, in_.data(), &first_, &used);
                consume(used);
                cur_end_ = frame_end(frame_);
                frame_++;
                crc_ = ape_initcrc();
                head_ = cnt_ = 0;
            }
            if (chunks_ >= kApeChunksPerRead) {
                again_ = true;
                return false;
            }
            chunks_++;
            uint32_t n = std::min(left_, kApeBlocks);
            int used = 0;
            decode_chunk(&ctx_, in_.data(), &first_, &used, d0_.data(), d1_.data(), int(n));
            consume(used);
            left_ -= n;
            if (!in_range(n) || base_ > cur_end_ + kApeSlack || base_ > size_)
                return drop("ape corrupt frame");
            add_crc(n);
            uint32_t from = std::min(skip_, n);
            skip_ -= from;
            store(from, n);
            if (!left_) {
                if (ape_finishcrc(crc_) != ctx_.CRC)
                    return drop("ape frame crc");
                ok_ = cnt_;
                if (ok_)
                    return true;
            }
        }
        return false;
    }
    void store(uint32_t from, uint32_t n)
    {
        uint32_t ch = ctx_.channels;
        if (fmt_.bytes == 2) {
            int16_t* o = reinterpret_cast<int16_t*>(hold_.data()) + size_t(cnt_) * ch;
            for (uint32_t i = from; i < n; i++) {
                *o++ = int16_t(d0_[i]);
                if (ch == 2)
                    *o++ = int16_t(d1_[i]);
            }
        } else {
            int32_t* o = reinterpret_cast<int32_t*>(hold_.data()) + size_t(cnt_) * ch;
            for (uint32_t i = from; i < n; i++) {
                *o++ = int32_t(uint32_t(d0_[i]) << 8);
                if (ch == 2)
                    *o++ = int32_t(uint32_t(d1_[i]) << 8);
            }
        }
        cnt_ += n - from;
    }
    bool drop(const char* why)
    {
        cnt_ = ok_ = 0;
        head_ = 0;
        return fail(why);
    }

    Source* src_ = nullptr;
    ape_ctx_t ctx_{};
    std::vector<uint32_t> seek_;
    std::vector<uint8_t> in_, crcbuf_, hold_;
    std::vector<int32_t> d0_, d1_;
    uint64_t size_ = 0, audio_end_ = 0, base_ = 0, cur_end_ = 0;
    uint32_t fill_ = 0, frame_ = 0, left_ = 0, head_ = 0, cnt_ = 0, ok_ = 0, skip_ = 0, chunks_ = 0, crc_ = 0;
    int first_ = 3;
    bool any_level_ = false, owner_ = false, failed_ = false, again_ = false;
};

}

std::unique_ptr<Decoder> make_ape(bool any_level)
{
    return std::unique_ptr<Decoder>(new ApeDecoder(any_level));
}

}
