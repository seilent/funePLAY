#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include "dsdrate.h"
#include "format.h"
#include "source.h"

namespace fa {

constexpr int64_t kReadAgain = -2;
constexpr uint32_t kMaxRate = 768000;
constexpr uint32_t kTimedSlackMs = 10000;
inline constexpr char kTimedChanged[] = "timed seek changed the stream";

struct SeekData;

class Decoder {
public:
    virtual ~Decoder() {}
    virtual bool open(Source* src, std::string& err) = 0;
    virtual int64_t read(void* dst, uint32_t frames) = 0;
    virtual bool seek(uint64_t frame) = 0;
    const PcmFormat& format() const { return fmt_; }
    uint64_t length() const { return length_; }
    virtual const std::string& error() const { return err_; }
    virtual uint64_t end_slack() const { return 0; }
    virtual void fade_out() {}
    virtual void fade_back() {}
    virtual bool route(bool) { return true; }
    virtual double eq_load() const { return 0; }
    bool dsd() const { return dsd_; }
    void set_seek(SeekData* data, bool exact)
    {
        seek_ = data;
        exact_ = exact;
    }

protected:
    PcmFormat fmt_;
    uint64_t length_ = 0;
    bool dsd_ = false;
    std::string err_;
    SeekData* seek_ = nullptr;
    bool exact_ = false;
};

std::unique_ptr<Decoder> make_decoder(Source* src, std::string& err, bool dop = false, SeekData* seek = nullptr,
                                      bool exact = false);
bool dop_file(const std::string& path);
uint32_t dsd_pcm_file_rate(const std::string& path);

std::unique_ptr<Decoder> make_flac(int64_t at = 0);
std::unique_ptr<Decoder> make_wav();
std::unique_ptr<Decoder> make_mp3();
void set_mp3_toc_floor(uint32_t bytes);
std::unique_ptr<Decoder> make_mp4();
std::unique_ptr<Decoder> make_adts();
std::unique_ptr<Decoder> make_caf();
std::unique_ptr<Decoder> make_vorbis();
std::unique_ptr<Decoder> make_opus();
std::unique_ptr<Decoder> make_ape(bool any_level = false);
std::unique_ptr<Decoder> make_wavpack(bool dop, int64_t at = 0);

class DsdProbe {
public:
    virtual ~DsdProbe() {}
    virtual void frames(const int32_t* l, const int32_t* r, uint32_t n) = 0;
};

std::unique_ptr<Decoder> make_dsd(bool dop = false, DsdProbe* probe = nullptr);
std::unique_ptr<Decoder> make_dsd_stream(bool dop, uint32_t channels, uint32_t dsd_rate, uint64_t bytes);


}
