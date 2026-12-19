#define DR_FLAC_IMPLEMENTATION
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_WAV_IMPLEMENTATION
#define DR_WAV_NO_STDIO
#define DRWAV_MAX_SAMPLE_RATE 768000
#define DR_FLAC_CRC16_LINE32 crc16_line32
#include <cstdint>
#include <cstring>

namespace {

struct Crc16Slices {
    uint16_t t[4][256];
};

constexpr Crc16Slices crc16_slices()
{
    Crc16Slices s{};
    for (int x = 0; x < 256; x++) {
        uint16_t r = uint16_t(x << 8);
        for (int b = 0; b < 8; b++)
            r = uint16_t((r & 0x8000) ? (r << 1) ^ 0x8005 : r << 1);
        s.t[0][x] = r;
    }
    for (int k = 1; k < 4; k++)
        for (int x = 0; x < 256; x++)
            s.t[k][x] = uint16_t((s.t[k - 1][x] << 8) ^ s.t[0][s.t[k - 1][x] >> 8]);
    return s;
}

constexpr Crc16Slices kCrc16 = crc16_slices();

inline uint16_t crc16_line32(uint16_t crc, uint32_t line)
{
    return uint16_t(kCrc16.t[3][(line >> 24) ^ (crc >> 8)] ^ kCrc16.t[2][((line >> 16) & 0xff) ^ (crc & 0xff)] ^
                    kCrc16.t[1][(line >> 8) & 0xff] ^ kCrc16.t[0][line & 0xff]);
}

}

#include "dr_flac.h"
#include "dr_wav.h"
#include "decoder.h"

namespace fa {

namespace {

struct DrIo {
    Source* src = nullptr;
    int64_t base = 0;
    bool failed = false;
};

size_t src_read(void* u, void* out, size_t n)
{
    DrIo* io = static_cast<DrIo*>(u);
    int64_t r = io->src->read(out, int64_t(n));
    if (r < 0)
        io->failed = true;
    return r > 0 ? size_t(r) : 0;
}

bool src_seek(void* u, int offset, int origin)
{
    DrIo* io = static_cast<DrIo*>(u);
    Source* s = io->src;
    int64_t from = origin == 0 ? io->base : origin == 1 ? s->tell() : s->size();
    return s->seek(from + offset);
}

drflac_bool32 flac_seek(void* u, int offset, drflac_seek_origin o)
{
    return src_seek(u, offset, o == DRFLAC_SEEK_SET ? 0 : o == DRFLAC_SEEK_CUR ? 1 : 2);
}

drflac_bool32 flac_tell(void* u, drflac_int64* c)
{
    DrIo* io = static_cast<DrIo*>(u);
    *c = io->src->tell() - io->base;
    return DRFLAC_TRUE;
}

drwav_bool32 wav_seek(void* u, int offset, drwav_seek_origin o)
{
    return src_seek(u, offset, o == DRWAV_SEEK_SET ? 0 : o == DRWAV_SEEK_CUR ? 1 : 2);
}

drwav_bool32 wav_tell(void* u, drwav_int64* c)
{
    *c = static_cast<DrIo*>(u)->src->tell();
    return DRWAV_TRUE;
}

class FlacDecoder : public Decoder {
public:
    explicit FlacDecoder(int64_t at) : at_(at) {}
    ~FlacDecoder() override
    {
        if (f_)
            drflac_close(f_);
    }
    bool open(Source* src, std::string& err) override
    {
        io_.src = src;
        io_.base = at_;
        if (!src->seek(at_)) {
            err = "flac seek failed";
            return false;
        }
        f_ = drflac_open(src_read, flac_seek, flac_tell, &io_, nullptr);
        if (!f_) {
            err = "flac open failed";
            return false;
        }
        fmt_.rate = f_->sampleRate;
        fmt_.channels = uint8_t(f_->channels);
        fmt_.bits = f_->bitsPerSample;
        fmt_.bytes = f_->bitsPerSample <= 16 ? 2 : 4;
        length_ = f_->totalPCMFrameCount;
        return true;
    }
    int64_t read(void* dst, uint32_t frames) override
    {
        uint64_t n = fmt_.bytes == 2 ? drflac_read_pcm_frames_s16(f_, frames, static_cast<drflac_int16*>(dst))
                                     : drflac_read_pcm_frames_s32(f_, frames, static_cast<drflac_int32*>(dst));
        return n == 0 && io_.failed ? -1 : int64_t(n);
    }
    bool seek(uint64_t frame) override
    {
        io_.failed = false;
        return drflac_seek_to_pcm_frame(f_, frame);
    }

private:
    DrIo io_;
    int64_t at_;
    drflac* f_ = nullptr;
};

class WavDecoder : public Decoder {
public:
    ~WavDecoder() override
    {
        if (open_)
            drwav_uninit(&w_);
    }
    bool open(Source* src, std::string& err) override
    {
        io_.src = src;
        bool ok = drwav_init(&w_, src_read, wav_seek, wav_tell, &io_, nullptr);
        std::string name = w_.container == drwav_container_aiff ? "aiff" : "wav";
        if (!ok) {
            err = name + " open failed";
            return false;
        }
        open_ = true;
        uint8_t m[4] = {};
        int64_t data = int64_t(w_.dataChunkDataPos);
        if (w_.container != drwav_container_aiff && src->pread(m, sizeof m, data) == int64_t(sizeof m) &&
            !memcmp(m, "wvpk", 4)) {
            err = "wavpack before 4.0";
            return false;
        }
        if (w_.translatedFormatTag == DR_WAVE_FORMAT_IEEE_FLOAT) {
            err = name + " is float pcm";
            return false;
        }
        if (w_.translatedFormatTag != DR_WAVE_FORMAT_PCM) {
            err = name + " is not integer pcm";
            return false;
        }
        fmt_.rate = w_.sampleRate;
        fmt_.channels = uint8_t(w_.channels);
        fmt_.bits = uint8_t(w_.bitsPerSample);
        fmt_.bytes = w_.bitsPerSample <= 16 ? 2 : 4;
        length_ = w_.totalPCMFrameCount;
        return true;
    }
    int64_t read(void* dst, uint32_t frames) override
    {
        uint64_t n = fmt_.bytes == 2 ? drwav_read_pcm_frames_s16(&w_, frames, static_cast<drwav_int16*>(dst))
                                     : drwav_read_pcm_frames_s32(&w_, frames, static_cast<drwav_int32*>(dst));
        return n == 0 && io_.failed ? -1 : int64_t(n);
    }
    bool seek(uint64_t frame) override
    {
        io_.failed = false;
        return drwav_seek_to_pcm_frame(&w_, frame);
    }

private:
    DrIo io_;
    drwav w_{};
    bool open_ = false;
};

}

std::unique_ptr<Decoder> make_flac(int64_t at)
{
    return std::unique_ptr<Decoder>(new FlacDecoder(at));
}

std::unique_ptr<Decoder> make_wav()
{
    return std::unique_ptr<Decoder>(new WavDecoder());
}

}
