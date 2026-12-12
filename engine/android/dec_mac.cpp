#include <algorithm>
#include <climits>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "../funeos/player/audio/src/decoder.h"
#include "../funeos/player/lib/flacseek.h"

#include "All.h"
#include "IAPEIO.h"
#include "MACLib.h"
#include "APEInfo.h"

namespace fa {

namespace {

constexpr uint32_t kApeMaxFrameBlocks = 73728 * 4;
constexpr int64_t kApeMinVersion = 3980;
constexpr int64_t kApeMaxVersion = 3990;
constexpr int64_t kApeOddVersion = 4110;
constexpr int64_t kApeMaxFrames = 1 << 20;
constexpr uint32_t kApeDropBlocks = 4096;
constexpr uint64_t kApeWrapBytes = uint64_t(1) << 32;

using Info = APE::IAPEInfo;

uint32_t le16(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8; }
uint32_t le32(const uint8_t* p) { return le16(p) | le16(p + 2) << 16; }

uint32_t id3_size(const uint8_t* h)
{
    if (memcmp(h, "ID3", 3) != 0)
        return 0;
    uint32_t n = uint32_t(h[6] & 0x7f) << 21 | uint32_t(h[7] & 0x7f) << 14 | uint32_t(h[8] & 0x7f) << 7 | (h[9] & 0x7f);
    return n + 10 + ((h[5] & 0x10) ? 10 : 0);
}

class SourceIo : public APE::IAPEIO {
public:
    explicit SourceIo(Source* src) : src_(src) {}

    int Open(const APE::str_utfn*, bool) override { return APE_ERROR_UNDEFINED; }
    int Close() override { return APE_ERROR_SUCCESS; }
    int Read(void* dst, APE::int64 n, APE::int64* got) override
    {
        int64_t r = src_->read(dst, n);
        if (got)
            *got = r > 0 ? r : 0;
        return r < 0 ? APE_ERROR_IO_READ : APE_ERROR_SUCCESS;
    }
    int Write(const void*, APE::int64, APE::int64*) override { return APE_ERROR_IO_WRITE; }
    int Seek(APE::int64 at, APE::SeekMethod how) override
    {
        int64_t to = how == APE::SeekFileBegin   ? at
                     : how == APE::SeekFileCurrent ? src_->tell() + at
                                                   : src_->size() - (at < 0 ? -at : at);
        return src_->seek(to) ? APE_ERROR_SUCCESS : APE_ERROR_IO_READ;
    }
    int Create(const APE::str_utfn*) override { return APE_ERROR_UNDEFINED; }
    int Delete() override { return APE_ERROR_UNDEFINED; }
    int SetEOF() override { return APE_ERROR_UNDEFINED; }
    unsigned char* GetBuffer(int* n) override
    {
        if (n)
            *n = 0;
        return nullptr;
    }
    APE::int64 GetPosition() override { return src_->tell(); }
    APE::int64 GetSize() override { return src_->size(); }

private:
    Source* src_;
};

class MacDecoder : public Decoder {
public:
    explicit MacDecoder(bool any_level) : any_level_(any_level) {}

    bool open(Source* src, std::string& err) override
    {
        uint64_t size = uint64_t(std::max<int64_t>(0, src->size()));
        uint8_t h[10] = {};
        uint32_t junk = 0;
        for (int k = 0; k < fd::kFlacId3Tags && src->pread(h, sizeof h, junk) == int64_t(sizeof h); k++) {
            uint32_t n = id3_size(h);
            if (!n || uint64_t(junk) + n >= size || uint64_t(junk) + n > uint64_t(INT_MAX))
                break;
            junk += n;
        }
        uint8_t buf[512] = {};
        if (src->pread(buf, sizeof buf, junk) < 76 || memcmp(buf, "MAC ", 4) != 0) {
            err = "ape header";
            return false;
        }
        int64_t version = int16_t(le16(buf + 4));
        if (version < kApeMinVersion) {
            err = "ape version " + std::to_string(version) + " has no frame crc";
            return false;
        }
        if (version > kApeMaxVersion && version != kApeOddVersion) {
            err = "ape version " + std::to_string(version);
            return false;
        }
        if (le32(buf + 8) < 52 || le32(buf + 8) > sizeof buf - 24 || le32(buf + 12) < 24) {
            err = "ape descriptor";
            return false;
        }
        uint64_t first = uint64_t(junk) + le32(buf + 8) + le32(buf + 12) + le32(buf + 16) + le32(buf + 20);
        uint64_t table = uint64_t(junk) + le32(buf + 8) + le32(buf + 12);
        uint64_t points = le32(buf + 16) / 4;
        if (points > uint64_t(kApeMaxFrames) || points > (size > table ? (size - table) / 4 : 0)) {
            err = "ape seek table";
            return false;
        }
        io_.reset(new SourceIo(src));
        int rc = APE_ERROR_UNDEFINED;
        std::unique_ptr<Info> info;
        try {
            info.reset(CreateIAPEInfo(&rc, io_.get()));
        } catch (...) {
            info.reset();
        }
        if (!info || rc != APE_ERROR_SUCCESS || !info->GetFileInfo() || info->GetFileInfo()->nJunkHeaderBytes != int(junk)) {
            err = "ape header";
            return false;
        }
        int64_t bits = get(*info, Info::APE_INFO_BITS_PER_SAMPLE);
        int64_t channels = get(*info, Info::APE_INFO_CHANNELS);
        int64_t rate = get(*info, Info::APE_INFO_SAMPLE_RATE);
        int64_t frames = get(*info, Info::APE_INFO_TOTAL_FRAMES);
        int64_t per = get(*info, Info::APE_INFO_BLOCKS_PER_FRAME);
        int64_t last = get(*info, Info::APE_INFO_FINAL_FRAME_BLOCKS);
        if ((bits != 16 && bits != 24) || channels < 1 || channels > 2 || rate <= 0 || rate > 384000 || frames <= 0 ||
            per <= 0 || per > 73728 * 64 || last <= 0 || last > per ||
            (get(*info, Info::APE_INFO_FORMAT_FLAGS) & APE_FORMAT_FLAG_FLOATING_POINT)) {
            err = "ape format";
            return false;
        }
        int64_t level = get(*info, Info::APE_INFO_COMPRESSION_LEVEL);
        if (level % 1000 || level < 1000 || level > 5000) {
            err = "ape level " + std::to_string(level);
            return false;
        }
        uint64_t load = uint64_t(rate) * uint64_t(channels);
        if (!any_level_ && (level >= 5000 || (level >= 4000 && load > 96000))) {
            err = "ape level " + std::to_string(level) + " at " + std::to_string(rate) +
                  " Hz is outside the decode budget";
            return false;
        }
        if (!any_level_ && per > kApeMaxFrameBlocks) {
            err = "ape frame of " + std::to_string(per) + " blocks is over the hold";
            return false;
        }
        if (frames > kApeMaxFrames || info->GetFileInfo()->nSeekTableElements < frames) {
            err = "ape seek table";
            return false;
        }
        std::vector<uint8_t> raw(size_t(frames) * 4);
        if (src->pread(raw.data(), int64_t(raw.size()), int64_t(junk) + le32(buf + 8) + le32(buf + 12)) !=
            int64_t(raw.size())) {
            err = "ape seek table";
            return false;
        }
        std::vector<uint64_t> seeks(static_cast<size_t>(frames));
        int64_t at = int64_t(first);
        for (int64_t i = 0; i < frames; i++) {
            int64_t s = get(*info, Info::APE_INFO_SEEK_BYTE, i);
            bool falls = i && le32(&raw[size_t(i) * 4]) < le32(&raw[size_t(i - 1) * 4]);
            if (s < at || (falls && size < kApeWrapBytes)) {
                err = "ape seek table";
                return false;
            }
            seeks[size_t(i)] = uint64_t(s);
            at = s;
        }
        uint64_t end = size;
        if (le32(buf + 24) && !le32(buf + 28))
            end = first + le32(buf + 24);
        cut_ = uint64_t(frames);
        for (int64_t i = 0; i < frames; i++)
            if ((i + 1 < frames ? seeks[size_t(i + 1)] : end) > size) {
                cut_ = uint64_t(i);
                break;
            }
        rc = APE_ERROR_UNDEFINED;
        try {
            dec_.reset(CreateIAPEDecompressEx2(info.release(), -1, -1, &rc));
        } catch (...) {
            dec_.reset();
        }
        if (!dec_ || rc != APE_ERROR_SUCCESS) {
            err = "ape header";
            return false;
        }
        fmt_.rate = uint32_t(rate);
        fmt_.channels = uint8_t(channels);
        fmt_.bits = uint8_t(bits);
        fmt_.bytes = bits == 16 ? 2 : 4;
        per_ = uint64_t(per);
        length_ = uint64_t(frames - 1) * per_ + uint64_t(last);
        return true;
    }

    int64_t read(void* dst, uint32_t frames) override
    {
        if (failed_)
            return -1;
        uint64_t n = std::min<uint64_t>({frames, per_ - pos_ % per_, length_ - pos_});
        if (!n)
            return 0;
        uint64_t f = pos_ / per_;
        if (f >= cut_) {
            err_ = "ape truncated";
            failed_ = true;
            return -1;
        }
        uint8_t* out = static_cast<uint8_t*>(dst);
        APE::int64 got = 0;
        int rc = APE_ERROR_UNDEFINED;
        try {
            rc = dec_->GetData(out, APE::int64(n), &got);
        } catch (...) {
            rc = APE_ERROR_UNDEFINED;
        }
        bool next = f + 1 == cut_ && (rc == APE_ERROR_INPUT_FILE_TOO_SMALL || rc == APE_ERROR_IO_READ) &&
                    uint64_t(got) == n;
        if ((rc != APE_ERROR_SUCCESS && !next) || got < 0 || uint64_t(got) > n) {
            err_ = rc == APE_ERROR_INVALID_CHECKSUM ? "ape frame crc" : "ape frame error " + std::to_string(rc);
            failed_ = true;
            return -1;
        }
        if (fmt_.bits == 24)
            widen(out, size_t(got) * fmt_.channels);
        pos_ += uint64_t(got);
        return int64_t(got);
    }

    bool seek(uint64_t frame) override
    {
        if (frame >= length_)
            return false;
        uint64_t start = frame - frame % per_;
        int rc = APE_ERROR_UNDEFINED;
        try {
            rc = dec_->Seek(APE::int64(start));
        } catch (...) {
            rc = APE_ERROR_UNDEFINED;
        }
        failed_ = rc != APE_ERROR_SUCCESS;
        if (failed_) {
            err_ = "ape seek error " + std::to_string(rc);
            return false;
        }
        err_.clear();
        pos_ = start;
        if (pos_ < frame)
            drop_.resize(size_t(kApeDropBlocks) * fmt_.channels * fmt_.bytes);
        while (pos_ < frame) {
            if (read(drop_.data(), uint32_t(std::min<uint64_t>(kApeDropBlocks, frame - pos_))) <= 0)
                return false;
        }
        return true;
    }

private:
    static int64_t get(Info& i, Info::APE_INFO_FIELDS f, int64_t param = 0) { return int64_t(i.GetInfo(f, param)); }

    static void widen(uint8_t* p, size_t samples)
    {
        for (size_t i = samples; i-- > 0;) {
            uint32_t v = uint32_t(p[3 * i]) << 8 | uint32_t(p[3 * i + 1]) << 16 | uint32_t(p[3 * i + 2]) << 24;
            memcpy(p + 4 * i, &v, sizeof v);
        }
    }

    std::unique_ptr<SourceIo> io_;
    std::unique_ptr<APE::IAPEDecompress> dec_;
    std::vector<uint8_t> drop_;
    uint64_t per_ = 1;
    uint64_t cut_ = 0;
    uint64_t pos_ = 0;
    bool any_level_ = false;
    bool failed_ = false;
};

}

std::unique_ptr<Decoder> make_ape(bool any_level)
{
    return std::unique_ptr<Decoder>(new MacDecoder(any_level));
}

}
