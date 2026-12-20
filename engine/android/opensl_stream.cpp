#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <android/api-level.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>

#include "../funeos/player/audio/src/thread.h"
#include "../funeos/player/core/log.h"
#include "aaudio_sink.h"
#include "sinkramp.h"

namespace fp {

namespace {

constexpr uint32_t kSlots = kBursts;
constexpr uint32_t kRing = fa::kHistFrames;
constexpr int64_t kSecNs = 1000000000;
constexpr jint kFrameRefs = 16;

class SlesOut;

struct Block {
    std::mutex mu;
    bool closed = true;
    bool armed = false;
    bool saw = false;
    int32_t gen = 0;
    int32_t armed_id = 0;
    int32_t seen = 0;
    std::shared_ptr<std::atomic<bool>> gone;
    SlesOut* out = nullptr;
};

class Frame {
public:
    explicit Frame(JNIEnv* env) : env_(env), on_(env && env->PushLocalFrame(kFrameRefs) == JNI_OK) {}
    ~Frame()
    {
        clear();
        if (on_)
            env_->PopLocalFrame(nullptr);
    }
    Frame(const Frame&) = delete;
    Frame& operator=(const Frame&) = delete;

    bool on() const { return on_; }

    void clear()
    {
        if (env_ && env_->ExceptionCheck())
            env_->ExceptionClear();
    }

private:
    JNIEnv* env_;
    bool on_;
};

std::mutex g_mu;
SLObjectItf g_engine = nullptr;
SLEngineItf g_eng = nullptr;
SLObjectItf g_mix = nullptr;

void refused(const char* step, SLresult r)
{
    fd::log_info("funeplayer: opensl %s %u\n", step, unsigned(r));
}

bool engine_up(SLEngineItf& eng, SLObjectItf& mix)
{
    std::lock_guard<std::mutex> l(g_mu);
    if (!g_mix) {
        SLObjectItf e = nullptr;
        SLresult r = slCreateEngine(&e, 0, nullptr, 0, nullptr, nullptr);
        if (r != SL_RESULT_SUCCESS || !e) {
            refused("engine", r);
            return false;
        }
        SLEngineItf ei = nullptr;
        SLObjectItf m = nullptr;
        const char* step = "engine realize";
        r = (*e)->Realize(e, SL_BOOLEAN_FALSE);
        if (r == SL_RESULT_SUCCESS) {
            step = "engine interface";
            r = (*e)->GetInterface(e, SL_IID_ENGINE, &ei);
        }
        if (r == SL_RESULT_SUCCESS) {
            step = "mix";
            r = (*ei)->CreateOutputMix(ei, &m, 0, nullptr, nullptr);
        }
        if (r == SL_RESULT_SUCCESS) {
            step = "mix realize";
            r = (*m)->Realize(m, SL_BOOLEAN_FALSE);
            if (r != SL_RESULT_SUCCESS)
                (*m)->Destroy(m);
        }
        if (r != SL_RESULT_SUCCESS) {
            refused(step, r);
            (*e)->Destroy(e);
            return false;
        }
        g_engine = e;
        g_eng = ei;
        g_mix = m;
    }
    eng = g_eng;
    mix = g_mix;
    return true;
}

SLuint32 mask_of(uint32_t ch)
{
    constexpr SLuint32 kFront = SL_SPEAKER_FRONT_LEFT | SL_SPEAKER_FRONT_RIGHT;
    constexpr SLuint32 kQuad = kFront | SL_SPEAKER_BACK_LEFT | SL_SPEAKER_BACK_RIGHT;
    constexpr SLuint32 kSix = kQuad | SL_SPEAKER_FRONT_CENTER | SL_SPEAKER_LOW_FREQUENCY;
    switch (ch) {
    case 1:
        return SL_SPEAKER_FRONT_CENTER;
    case 2:
        return kFront;
    case 3:
        return kFront | SL_SPEAKER_FRONT_CENTER;
    case 4:
        return kQuad;
    case 5:
        return kQuad | SL_SPEAKER_FRONT_CENTER;
    case 6:
        return kSix;
    case 7:
        return kSix | SL_SPEAKER_BACK_CENTER;
    case 8:
        return kSix | SL_SPEAKER_SIDE_LEFT | SL_SPEAKER_SIDE_RIGHT;
    }
    return 0;
}

void refill(SLAndroidSimpleBufferQueueItf, void* ctx);

class SlesOut : public OutStream {
public:
    explicit SlesOut(SlesHost host) : host_(std::move(host)), blk_(new Block) { blk_->out = this; }
    ~SlesOut() override { close(); }

    bool open(const StreamConfig& c, std::shared_ptr<std::atomic<bool>> gone) override
    {
        close();
        SLuint32 mask = mask_of(c.channels);
        uint64_t hz = uint64_t(c.rate) * 1000;
        if ((c.enc != Enc::I16 && c.enc != Enc::Float) || !mask || !c.rate || hz > UINT32_MAX) {
            fd::log_info("funeplayer: opensl format rate %u ch %u enc %d\n", c.rate, c.channels, int(c.enc));
            return false;
        }
        auto* env = static_cast<JNIEnv*>(host_.attach());
        if (!env) {
            fd::log_info("funeplayer: opensl attach\n");
            return false;
        }
        Frame frame(env);
        if (!frame.on()) {
            fd::log_info("funeplayer: opensl local frame\n");
            return false;
        }
        SLEngineItf eng = nullptr;
        SLObjectItf mix = nullptr;
        if (!engine_up(eng, mix))
            return false;
        SLDataLocator_AndroidSimpleBufferQueue loc{SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE, kSlots};
        SLuint32 milli = SLuint32(hz);
        SLDataFormat_PCM pcm{SL_DATAFORMAT_PCM, c.channels, milli, SL_PCMSAMPLEFORMAT_FIXED_16,
                             SL_PCMSAMPLEFORMAT_FIXED_16, mask, SL_BYTEORDER_LITTLEENDIAN};
        SLAndroidDataFormat_PCM_EX ex{SL_ANDROID_DATAFORMAT_PCM_EX, c.channels, milli, SL_PCMSAMPLEFORMAT_FIXED_32,
                                      SL_PCMSAMPLEFORMAT_FIXED_32, mask, SL_BYTEORDER_LITTLEENDIAN,
                                      SL_ANDROID_PCM_REPRESENTATION_FLOAT};
        SLDataSource src{&loc, c.enc == Enc::I16 ? static_cast<void*>(&pcm) : static_cast<void*>(&ex)};
        SLDataLocator_OutputMix out{SL_DATALOCATOR_OUTPUTMIX, mix};
        SLDataSink snk{&out, nullptr};
        const SLInterfaceID ids[] = {SL_IID_ANDROIDSIMPLEBUFFERQUEUE, SL_IID_ANDROIDCONFIGURATION};
        const SLboolean req[] = {SL_BOOLEAN_TRUE, SL_BOOLEAN_TRUE};
        SLObjectItf p = nullptr;
        SLresult r = (*eng)->CreateAudioPlayer(eng, &p, &src, &snk, SLuint32(sizeof ids / sizeof ids[0]), ids, req);
        if (r != SL_RESULT_SUCCESS || !p) {
            refused("player", r);
            return false;
        }
        SLAndroidConfigurationItf cfg = nullptr;
        jobject proxy = nullptr;
        auto drop = [&]() {
            frame.clear();
            if (proxy)
                (*cfg)->ReleaseJavaProxy(cfg, SL_ANDROID_JAVA_PROXY_ROUTING);
            (*p)->Destroy(p);
            return false;
        };
        auto fail = [&](const char* step, SLresult why) {
            refused(step, why);
            return drop();
        };
        r = (*p)->GetInterface(p, SL_IID_ANDROIDCONFIGURATION, &cfg);
        if (r != SL_RESULT_SUCCESS)
            return fail("config", r);
        SLint32 type = SL_ANDROID_STREAM_MEDIA;
        r = (*cfg)->SetConfiguration(cfg, SL_ANDROID_KEY_STREAM_TYPE, &type, sizeof type);
        if (r != SL_RESULT_SUCCESS)
            return fail("stream type", r);
        if (android_get_device_api_level() >= __ANDROID_API_N_MR1__) {
            SLuint32 mode = SL_ANDROID_PERFORMANCE_POWER_SAVING;
            r = (*cfg)->SetConfiguration(cfg, SL_ANDROID_KEY_PERFORMANCE_MODE, &mode, sizeof mode);
            if (r != SL_RESULT_SUCCESS)
                return fail("performance mode", r);
        }
        r = (*cfg)->AcquireJavaProxy(cfg, SL_ANDROID_JAVA_PROXY_ROUTING, &proxy);
        if (r != SL_RESULT_SUCCESS || !proxy) {
            proxy = nullptr;
            return fail("proxy", r);
        }
        r = (*p)->Realize(p, SL_BOOLEAN_FALSE);
        if (r != SL_RESULT_SUCCESS)
            return fail("realize", r);
        SLPlayItf play = nullptr;
        SLAndroidSimpleBufferQueueItf bq = nullptr;
        r = (*p)->GetInterface(p, SL_IID_PLAY, &play);
        if (r == SL_RESULT_SUCCESS)
            r = (*p)->GetInterface(p, SL_IID_ANDROIDSIMPLEBUFFERQUEUE, &bq);
        if (r != SL_RESULT_SUCCESS)
            return fail("interfaces", r);
        r = (*bq)->RegisterCallback(bq, refill, blk_);
        if (r != SL_RESULT_SUCCESS)
            return fail("callback", r);
        frame.clear();
        int32_t routed = host_.route(proxy, c.device);
        if (routed == kTrackRefused) {
            fd::log_info("funeplayer: opensl route refused named %d\n", c.device);
            return drop();
        }
        player_ = p;
        cfg_ = cfg;
        play_ = play;
        bq_ = bq;
        proxy_ = proxy;
        rate_ = c.rate;
        enc_ = c.enc;
        fb_ = c.channels * enc_bytes(c.enc);
        burst_ = std::max<uint32_t>(1, uint32_t(uint64_t(rate_) * kSinkTickMs / 1000));
        ring_.assign(size_t(kRing) * fb_, 0);
        slots_.assign(size_t(kSlots) * burst_ * fb_, 0);
        listening_ = false;
        std::lock_guard<std::mutex> l(blk_->mu);
        dev_ = c.device > 0 ? c.device : routed;
        blk_->closed = false;
        blk_->armed = false;
        blk_->saw = false;
        blk_->gen++;
        blk_->gone = std::move(gone);
        head_ = count_ = 0;
        rd_ = wr_ = read_ = 0;
        cap_ = kSlots * burst_;
        playing_ = stopping_ = dry_ = restarted_ = done_one_ = first_ = false;
        from_ = From::Open;
        base_ = last_head_ = presented_ = moved_ns_ = 0;
        xruns_ = 0;
        fd::log_info("funeplayer: opensl open rate %u ch %u enc %s slot %u named %d routed %d\n", rate_, c.channels,
                     enc_ == Enc::I16 ? "i16" : "float", burst_, c.device, routed);
        return true;
    }

    void close() override
    {
        if (!player_)
            return;
        auto* env = static_cast<JNIEnv*>(host_.attach());
        {
            std::lock_guard<std::mutex> l(blk_->mu);
            blk_->closed = true;
            blk_->armed = false;
            blk_->gone.reset();
            playing_ = false;
        }
        if (listening_)
            host_.disarm(proxy_, handle());
        if (!env)
            fd::log_info("funeplayer: opensl attach\n");
        {
            Frame frame(env);
            (*cfg_)->ReleaseJavaProxy(cfg_, SL_ANDROID_JAVA_PROXY_ROUTING);
            (*player_)->Destroy(player_);
        }
        player_ = nullptr;
        cfg_ = nullptr;
        play_ = nullptr;
        bq_ = nullptr;
        proxy_ = nullptr;
        listening_ = false;
        std::lock_guard<std::mutex> l(blk_->mu);
        fd::log_info("funeplayer: opensl close xruns %u read %lld presented %lld\n", xruns_,
                     static_cast<long long>(read_), static_cast<long long>(presented_));
        std::vector<uint8_t>().swap(ring_);
        std::vector<uint8_t>().swap(slots_);
        count_ = 0;
    }

    uint32_t rate() const override { return player_ ? rate_ : 0; }

    int32_t device() const override
    {
        if (!player_)
            return -1;
        std::lock_guard<std::mutex> l(blk_->mu);
        return dev_;
    }

    uint32_t burst() const override { return player_ ? burst_ : 0; }
    uint32_t capacity() const override { return player_ ? kRing : 0; }

    uint32_t set_buffer(uint32_t frames) override
    {
        if (!player_)
            return 0;
        std::lock_guard<std::mutex> l(blk_->mu);
        cap_ = std::min(std::max(frames, kSlots * burst_), kRing);
        return cap_;
    }

    int32_t write(const void* data, uint32_t frames, int64_t) override
    {
        if (!player_)
            return -1;
        std::lock_guard<std::mutex> l(blk_->mu);
        int64_t held = wr_ - read_;
        uint32_t n = held < int64_t(cap_) ? std::min(frames, uint32_t(int64_t(cap_) - held)) : 0;
        put_l(static_cast<const uint8_t*>(data), n);
        if (playing_) {
            bool dry = dry_ && count_ == 0;
            top_up_l();
            if (dry && count_) {
                dry_ = false;
                restarted_ = true;
            }
        }
        return int32_t(n);
    }

    bool start() override
    {
        if (!player_ || !host_.attach())
            return false;
        int32_t gen = 0;
        {
            std::lock_guard<std::mutex> l(blk_->mu);
            if (from_ == From::Open || from_ == From::Flush)
                rebase_l(read_, from_ == From::Open ? "open" : "flush");
            else if (from_ == From::Stop)
                rebase_l(presented_, "stop");
            dry_ = restarted_ = false;
            if (from_ != From::Pause)
                last_head_ = 0;
            playing_ = true;
            top_up_l();
            SLresult r = (*play_)->SetPlayState(play_, SL_PLAYSTATE_PLAYING);
            if (r != SL_RESULT_SUCCESS) {
                playing_ = false;
                lost_l("play", r);
                return false;
            }
            from_ = From::Play;
            moved_ns_ = clock_->now_ns();
            if (first_)
                return true;
            first_ = true;
            gen = blk_->gen;
        }
        int32_t id = host_.arm(proxy_, handle(), gen);
        listening_ = true;
        std::lock_guard<std::mutex> l(blk_->mu);
        if (id == kTrackRefused) {
            fd::log_info("funeplayer: opensl arm refused\n");
            if (blk_->gone)
                blk_->gone->store(true);
            return true;
        }
        fd::log_info("funeplayer: opensl routed %d\n", id);
        dev_ = id;
        if (blk_->closed || blk_->gen != gen)
            return true;
        blk_->armed = true;
        blk_->armed_id = id;
        if (blk_->saw && blk_->seen != id) {
            fd::log_info("funeplayer: opensl rerouted %d %d\n", id, blk_->seen);
            blk_->armed = false;
            if (blk_->gone)
                blk_->gone->store(true);
        }
        return true;
    }

    bool pause(int64_t, const std::atomic<bool>*) override
    {
        if (!player_)
            return false;
        std::lock_guard<std::mutex> l(blk_->mu);
        SLresult r = (*play_)->SetPlayState(play_, SL_PLAYSTATE_PAUSED);
        if (r != SL_RESULT_SUCCESS) {
            lost_l("pause", r);
            return false;
        }
        playing_ = false;
        from_ = From::Pause;
        return true;
    }

    bool flush(int64_t, const std::atomic<bool>*) override
    {
        if (!player_)
            return false;
        std::lock_guard<std::mutex> l(blk_->mu);
        SLresult r = (*bq_)->Clear(bq_);
        if (r != SL_RESULT_SUCCESS) {
            lost_l("clear", r);
            return false;
        }
        rd_ = wr_;
        head_ = count_ = 0;
        read_ = wr_;
        presented_ = std::max(presented_, read_);
        done_one_ = dry_ = restarted_ = false;
        last_head_ = 0;
        from_ = From::Flush;
        return true;
    }

    bool stop(int64_t timeout_ns, const std::atomic<bool>* quit) override
    {
        if (!player_)
            return false;
        int64_t until = clock_->now_ns() + timeout_ns;
        bool wait = false;
        {
            std::lock_guard<std::mutex> l(blk_->mu);
            wait = playing_;
            stopping_ = playing_;
        }
        int64_t slice = int64_t(burst_) * kSecNs / rate_;
        while (wait) {
            {
                std::lock_guard<std::mutex> l(blk_->mu);
                if (read_ == wr_)
                    break;
            }
            int64_t left = until - clock_->now_ns();
            if (left <= 0 || (quit && quit->load()))
                break;
            clock_->wait(std::min(left, slice));
        }
        std::lock_guard<std::mutex> l(blk_->mu);
        stopping_ = false;
        SLresult r = (*play_)->SetPlayState(play_, SL_PLAYSTATE_STOPPED);
        playing_ = false;
        from_ = From::Stop;
        if (r != SL_RESULT_SUCCESS) {
            lost_l("stop", r);
            return false;
        }
        return true;
    }

    int64_t written() const override
    {
        if (!player_)
            return 0;
        std::lock_guard<std::mutex> l(blk_->mu);
        return wr_;
    }

    int64_t read() const override
    {
        if (!player_)
            return 0;
        std::lock_guard<std::mutex> l(blk_->mu);
        return read_;
    }

    bool timestamp(int64_t& frame, int64_t& ns) const override
    {
        if (!player_)
            return false;
        std::lock_guard<std::mutex> l(blk_->mu);
        if (!playing_ || !done_one_)
            return false;
        SLmillisecond ms = 0;
        if ((*play_)->GetPosition(play_, &ms) != SL_RESULT_SUCCESS)
            return false;
        int64_t head = int64_t(ms) * rate_ / 1000;
        if (head < last_head_)
            rebase_l(restarted_ ? presented_ : presented_ - head, restarted_ ? "dry" : "reset");
        restarted_ = false;
        last_head_ = head;
        int64_t f = std::min(std::max(base_ + head, presented_), read_);
        if (f > presented_) {
            presented_ = f;
            moved_ns_ = clock_->now_ns();
        }
        frame = presented_;
        ns = moved_ns_;
        return true;
    }

    uint32_t xruns() const override
    {
        if (!player_)
            return 0;
        std::lock_guard<std::mutex> l(blk_->mu);
        return xruns_;
    }

    bool has_i32() const override { return false; }
    std::shared_ptr<StreamClock> clock() const override { return clock_; }

    void done_l()
    {
        SLAndroidSimpleBufferQueueState st{};
        if ((*bq_)->GetState(bq_, &st) != SL_RESULT_SUCCESS || st.count >= count_)
            return;
        while (count_ > st.count) {
            read_ += slot_frames_[head_];
            head_ = (head_ + 1) % kSlots;
            count_--;
        }
        done_one_ = true;
        if (!playing_)
            return;
        top_up_l();
        if (!count_ && wr_ == rd_) {
            dry_ = true;
            if (!stopping_)
                xruns_++;
        }
    }

private:
    enum class From : uint8_t { Open, Flush, Stop, Pause, Play };

    int64_t handle() const { return int64_t(reinterpret_cast<intptr_t>(blk_)); }

    void rebase_l(int64_t base, const char* why) const
    {
        base_ = base;
        fd::log_info("funeplayer: opensl rebase %s base %lld\n", why, static_cast<long long>(base));
    }

    void lost_l(const char* step, SLresult r)
    {
        refused(step, r);
        if (blk_->gone)
            blk_->gone->store(true);
    }

    void put_l(const uint8_t* src, uint32_t n)
    {
        uint32_t at = uint32_t(wr_ % kRing);
        uint32_t a = std::min(n, kRing - at);
        memcpy(&ring_[size_t(at) * fb_], src, size_t(a) * fb_);
        if (n > a)
            memcpy(ring_.data(), src + size_t(a) * fb_, size_t(n - a) * fb_);
        wr_ += n;
    }

    void take_l(uint8_t* dst, uint32_t n)
    {
        uint32_t at = uint32_t(rd_ % kRing);
        uint32_t a = std::min(n, kRing - at);
        memcpy(dst, &ring_[size_t(at) * fb_], size_t(a) * fb_);
        if (n > a)
            memcpy(dst + size_t(a) * fb_, ring_.data(), size_t(n - a) * fb_);
        rd_ += n;
    }

    void top_up_l()
    {
        while (count_ < kSlots && wr_ > rd_) {
            uint32_t s = (head_ + count_) % kSlots;
            uint32_t n = uint32_t(std::min<int64_t>(burst_, wr_ - rd_));
            uint8_t* slot = slots_.data() + size_t(s) * burst_ * fb_;
            take_l(slot, n);
            slot_frames_[s] = n;
            count_++;
            SLresult r = (*bq_)->Enqueue(bq_, slot, n * fb_);
            if (r != SL_RESULT_SUCCESS) {
                count_--;
                lost_l("enqueue", r);
                return;
            }
        }
    }

    SlesHost host_;
    Block* blk_;
    SLObjectItf player_ = nullptr;
    SLAndroidConfigurationItf cfg_ = nullptr;
    SLPlayItf play_ = nullptr;
    SLAndroidSimpleBufferQueueItf bq_ = nullptr;
    jobject proxy_ = nullptr;
    bool listening_ = false;
    uint32_t rate_ = 0, fb_ = 0, burst_ = 0;
    Enc enc_ = Enc::I16;
    std::vector<uint8_t> ring_, slots_;
    uint32_t slot_frames_[kSlots] = {};
    uint32_t head_ = 0, count_ = 0, cap_ = 0;
    int64_t rd_ = 0, wr_ = 0, read_ = 0;
    int32_t dev_ = -1;
    bool playing_ = false, stopping_ = false, dry_ = false, done_one_ = false, first_ = false;
    mutable bool restarted_ = false;
    From from_ = From::Open;
    mutable int64_t base_ = 0, last_head_ = 0, presented_ = 0, moved_ns_ = 0;
    uint32_t xruns_ = 0;
    std::shared_ptr<StreamClock> clock_ = mono_clock();
};

void refill(SLAndroidSimpleBufferQueueItf, void* ctx)
{
    auto* b = static_cast<Block*>(ctx);
    std::lock_guard<std::mutex> l(b->mu);
    if (!b->closed && b->out)
        b->out->done_l();
}

}

std::unique_ptr<OutStream> make_opensl_stream(SlesHost host)
{
    return std::unique_ptr<OutStream>(new SlesOut(std::move(host)));
}

void opensl_routed(int64_t handle, int32_t gen, int32_t id)
{
    auto* b = reinterpret_cast<Block*>(intptr_t(handle));
    std::lock_guard<std::mutex> l(b->mu);
    if (b->closed || b->gen != gen)
        return;
    if (!b->armed) {
        b->saw = true;
        b->seen = id;
        return;
    }
    if (id == b->armed_id)
        return;
    fd::log_info("funeplayer: opensl rerouted %d %d\n", b->armed_id, id);
    b->armed = false;
    if (b->gone)
        b->gone->store(true);
}

}
