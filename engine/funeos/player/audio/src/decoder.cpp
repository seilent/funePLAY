#include "decoder.h"
#include <algorithm>
#include <climits>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <vector>
#include "../../core/crashpath.h"
#include "../../lib/flacseek.h"

namespace fa {

namespace {

class FileSource : public Source {
public:
    explicit FileSource(const std::string& path) : fd_(::open(path.c_str(), O_RDONLY | O_CLOEXEC))
    {
        if (fd_ >= 0)
            size_ = ::lseek(fd_, 0, SEEK_END);
    }
    ~FileSource() override
    {
        if (fd_ >= 0)
            ::close(fd_);
    }
    bool ok() const { return fd_ >= 0 && size_ >= 0; }
    int64_t read(void* dst, int64_t n) override
    {
        int64_t got = pread(dst, n, pos_);
        if (got > 0)
            pos_ += got;
        return got;
    }
    bool seek(int64_t pos) override
    {
        pos_ = pos;
        return pos >= 0 && pos <= size_;
    }
    int64_t tell() const override { return pos_; }
    int64_t size() const override { return size_; }
    int64_t pread(void* dst, int64_t n, int64_t off) override { return ::pread(fd_, dst, size_t(n), off); }

private:
    int fd_;
    int64_t size_ = -1, pos_ = 0;
};

}

static bool is_mp3_sync(const uint8_t* b)
{
    return b[0] == 0xff && (b[1] & 0xe0) == 0xe0 && (b[1] & 0x06) == 0x02;
}

static bool is_adts_sync(const uint8_t* b)
{
    return b[0] == 0xff && (b[1] & 0xf6) == 0xf0;
}

static bool is_dsd(const uint8_t* h)
{
    return !memcmp(h, "DSD ", 4) || (!memcmp(h, "FRM8", 4) && !memcmp(h + 12, "DSD ", 4));
}

static uint32_t le32(const uint8_t* p)
{
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

static int64_t past_id3(Source* src, uint8_t (&after)[10], bool search)
{
    int64_t at = 0, last = -1;
    for (int k = 0; k < fd::kFlacId3Tags && !memcmp(after, "ID3", 3) && after[3] >= 2 && after[3] <= 4; k++) {
        last = at;
        at += int64_t(after[6] & 0x7f) << 21 | int64_t(after[7] & 0x7f) << 14 | int64_t(after[8] & 0x7f) << 7 |
              (after[9] & 0x7f);
        at += 10 + ((after[5] & 0x10) ? 10 : 0);
        if (src->pread(after, sizeof after, at) != int64_t(sizeof after))
            break;
    }
    if (!search || last < 0 || !memcmp(after, "fLaC", 4) || !memcmp(after, "wvpk", 4) ||
        !memcmp(after, "MAC ", 4) || is_mp3_sync(after))
        return at;
    auto get = [src](uint64_t off, void* dst, size_t n) {
        return src->pread(dst, int64_t(n), int64_t(off)) == int64_t(n);
    };
    int64_t to = int64_t(fd::flac_start(get, uint64_t(std::max<int64_t>(0, src->size())), uint64_t(last) + 10,
                                        uint64_t(at)));
    uint8_t f[10];
    if (to != at && src->pread(f, sizeof f, to) == int64_t(sizeof f)) {
        memcpy(after, f, sizeof after);
        at = to;
    }
    return at;
}

static bool wavpack_dsd(Source& src, int64_t at)
{
    uint8_t b[32];
    int64_t pos = at;
    for (int k = 0; k <= 17 && pos - at <= 4 * 1024 * 1024; k++) {
        if (src.pread(b, sizeof b, pos) != int64_t(sizeof b) || memcmp(b, "wvpk", 4) || le32(b + 4) < 24)
            return false;
        if (le32(b + 20))
            return le32(b + 24) & 0x80000000u;
        pos += int64_t(le32(b + 4)) + 8;
    }
    return false;
}

static std::unique_ptr<Decoder> open_dsd(FileSource& src, bool dop)
{
    uint8_t h[16] = {};
    if (!src.ok() || src.pread(h, sizeof h, 0) != int64_t(sizeof h))
        return nullptr;
    std::unique_ptr<Decoder> d;
    if (is_dsd(h)) {
        d = make_dsd(dop);
    } else {
        uint8_t after[10];
        memcpy(after, h, sizeof after);
        int64_t at = past_id3(&src, after, false);
        if (memcmp(after, "wvpk", 4) || !wavpack_dsd(src, at))
            return nullptr;
        d = make_wavpack(dop, at);
    }
    std::string err;
    return d->open(&src, err) ? std::move(d) : nullptr;
}

bool dop_file(const std::string& path)
{
    if (stream_claimed(path))
        return false;
    fd::crash::PathScope at(path.c_str());
    FileSource src(path);
    std::unique_ptr<Decoder> d = open_dsd(src, true);
    return d && (d->format().pad & kDopFlag);
}

uint32_t dsd_pcm_file_rate(const std::string& path)
{
    if (stream_claimed(path))
        return 0;
    fd::crash::PathScope at(path.c_str());
    FileSource src(path);
    std::unique_ptr<Decoder> d = open_dsd(src, false);
    return d ? d->format().rate : 0;
}

static std::unique_ptr<Decoder> make_format(Source* src, std::string& err, bool dop, SeekData* seek = nullptr,
                                            bool exact = false)
{
    uint8_t h[64] = {};
    if (src->pread(h, sizeof h, 0) < 4) {
        err = "short file";
        return nullptr;
    }
    std::unique_ptr<Decoder> d;
    uint8_t after[10] = {};
    memcpy(after, h, sizeof after);
    StreamSource* ss = dynamic_cast<StreamSource*>(src);
    int64_t at = past_id3(src, after, !ss);
    Container c = Container::Flac;
    if (!memcmp(h, "MAC ", 4) || !memcmp(after, "MAC ", 4)) {
        d = make_ape();
        c = Container::Ape;
    } else if (is_dsd(h)) {
        d = make_dsd(dop);
        c = Container::Dsd;
    } else if (!memcmp(h, "fLaC", 4)) {
        d = make_flac();
    } else if (!memcmp(after, "fLaC", 4)) {
        d = make_flac(at);
    } else if ((!memcmp(h, "RIFF", 4) || !memcmp(h, "RF64", 4)) && !memcmp(h + 8, "WAVE", 4)) {
        d = make_wav();
        c = Container::Wav;
    } else if (!memcmp(h, "FORM", 4) && (!memcmp(h + 8, "AIFF", 4) || !memcmp(h + 8, "AIFC", 4))) {
        d = make_wav();
        c = Container::Aiff;
    } else if (!memcmp(h + 4, "ftyp", 4)) {
        d = make_mp4();
        c = Container::Mp4;
    } else if (!memcmp(h, "caff", 4)) {
        d = make_caf();
        c = Container::Caf;
    } else if (!memcmp(h, "OggS", 4) && 27u + h[26] + 8 <= sizeof h) {
        const uint8_t* p = h + 27 + h[26];
        if (!memcmp(p, "\x01vorbis", 7)) {
            d = make_vorbis();
            c = Container::Vorbis;
        } else if (!memcmp(p, "OpusHead", 8)) {
            d = make_opus();
            c = Container::Opus;
        }
    } else if (ss && is_adts_sync(h)) {
        d = make_adts();
        c = Container::Adts;
    } else if (!memcmp(h, "wvpk", 4)) {
        d = make_wavpack(dop);
        c = Container::WavPack;
    } else if (!memcmp(after, "wvpk", 4)) {
        d = make_wavpack(dop, at);
        c = Container::WavPack;
    } else if (!memcmp(h, "ID3", 3) || is_mp3_sync(h)) {
        d = make_mp3();
        c = Container::Mp3;
    }
    if (!d) {
        err = "unknown format";
        return nullptr;
    }
    if (ss && !ss->container_ok(c)) {
        err = "format not declared";
        return nullptr;
    }
    src->seek(0);
    d->set_seek(ss ? nullptr : seek, exact);
    if (!d->open(src, err))
        return nullptr;
    const PcmFormat& f = d->format();
    if (f.channels < 1 || f.channels > 2) {
        err = "unsupported channel count";
        return nullptr;
    }
    if (!f.rate || f.rate > kMaxRate) {
        err = "unsupported rate";
        return nullptr;
    }
    if (ss && ss->timed() && ss->declared_rate() && f.rate != ss->declared_rate()) {
        err = "rate not declared";
        return nullptr;
    }
    if (ss && !ss->format_ok(f, c)) {
        err = "format not declared";
        return nullptr;
    }
    return d;
}

namespace {

class TimedDecoder : public Decoder {
public:
    TimedDecoder(StreamSource* src, std::unique_ptr<Decoder> in, bool dop) : src_(src), in_(std::move(in)), dop_(dop)
    {
        fmt_ = in_->format();
        dsd_ = in_->dsd();
        length_ = src_->length_frames() ? src_->length_frames() : in_->length();
        pos_ = src_->start_frame();
    }
    bool open(Source*, std::string&) override { return true; }
    const std::string& error() const override { return err_.empty() && in_ ? in_->error() : err_; }
    bool route(bool pipe) override { return !in_ || in_->route(pipe); }
    void fade_out() override
    {
        if (in_)
            in_->fade_out();
    }
    void fade_back() override
    {
        if (in_)
            in_->fade_back();
    }
    double eq_load() const override { return in_ ? in_->eq_load() : 0; }
    int64_t read(void* dst, uint32_t frames) override
    {
        if (!in_)
            return -1;
        if (held_ && frames) {
            held_ = false;
            memcpy(dst, last_.data(), last_.size());
            pos_++;
            return 1;
        }
        int64_t n = in_->read(dst, frames);
        if (n > 0)
            pos_ += uint64_t(n);
        if ((n <= 0 && n != kReadAgain) || src_->aborted())
            broken_ = true;
        return n;
    }
    bool seek(uint64_t frame) override
    {
        if (in_ && !broken_ && frame == pos_)
            return true;
        held_ = false;
        last_.clear();
        in_.reset();
        broken_ = true;
        uint64_t ms = frame * 1000 / fmt_.rate;
        if (src_->seek_ms(uint32_t(std::min<uint64_t>(ms, UINT32_MAX))) < 0)
            return false;
        std::string err;
        std::unique_ptr<Decoder> d = make_format(src_, err, dop_);
        if (!d) {
            err_ = err;
            return false;
        }
        const PcmFormat& f = d->format();
        uint64_t at = src_->start_frame();
        if (f.rate != fmt_.rate || f.channels != fmt_.channels || f.bytes != fmt_.bytes || f.bits != fmt_.bits ||
            at > frame) {
            err_ = kTimedChanged;
            return false;
        }
        if (frame - at > uint64_t(kTimedSlackMs) * fmt_.rate / 1000) {
            err_ = "timed seek starts too early";
            return false;
        }
        in_ = std::move(d);
        pos_ = at;
        uint32_t fb = frame_bytes(fmt_);
        constexpr uint32_t kStep = 4096;
        if (pos_ < frame && scratch_.size() < size_t(kStep) * fb)
            scratch_.resize(size_t(kStep) * fb);
        while (pos_ < frame) {
            if (src_->stop_asked()) {
                src_->abort();
                return false;
            }
            int64_t n = in_->read(scratch_.data(), uint32_t(std::min<uint64_t>(kStep, frame - pos_)));
            if (n == kReadAgain)
                continue;
            if (n == 0 && !length_ && !last_.empty() && !src_->aborted()) {
                held_ = true;
                pos_--;
                break;
            }
            if (n <= 0)
                return false;
            last_.assign(scratch_.begin() + long(n - 1) * fb, scratch_.begin() + long(n) * fb);
            pos_ += uint64_t(n);
        }
        broken_ = false;
        return true;
    }

private:
    StreamSource* src_;
    std::unique_ptr<Decoder> in_;
    bool dop_;
    bool broken_ = false, held_ = false;
    uint64_t pos_ = 0;
    std::vector<uint8_t> scratch_, last_;
};

}

std::unique_ptr<Decoder> make_decoder(Source* src, std::string& err, bool dop, SeekData* seek, bool exact)
{
    std::unique_ptr<Decoder> d = make_format(src, err, dop, seek, exact);
    StreamSource* s = d ? dynamic_cast<StreamSource*>(src) : nullptr;
    if (!s || !s->timed())
        return d;
    return std::unique_ptr<Decoder>(new TimedDecoder(s, std::move(d), dop));
}

}
