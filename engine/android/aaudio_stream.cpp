#include <aaudio/AAudio.h>
#include <android/api-level.h>
#include <dlfcn.h>

#include <algorithm>
#include <ctime>

#include "../funeos/player/core/log.h"
#include "aaudio_sink.h"

namespace fp {

namespace {

constexpr int kI32Api = 31;
constexpr int64_t kSliceNs = 10000000;

using SetInt = void (*)(AAudioStreamBuilder*, int32_t);

struct Api {
    aaudio_result_t (*create_builder)(AAudioStreamBuilder**);
    void (*set_direction)(AAudioStreamBuilder*, aaudio_direction_t);
    void (*set_device)(AAudioStreamBuilder*, int32_t);
    void (*set_rate)(AAudioStreamBuilder*, int32_t);
    void (*set_channels)(AAudioStreamBuilder*, int32_t);
    void (*set_format)(AAudioStreamBuilder*, aaudio_format_t);
    void (*set_sharing)(AAudioStreamBuilder*, aaudio_sharing_mode_t);
    void (*set_performance)(AAudioStreamBuilder*, aaudio_performance_mode_t);
    void (*set_error_callback)(AAudioStreamBuilder*, AAudioStream_errorCallback, void*);
    aaudio_result_t (*open_stream)(AAudioStreamBuilder*, AAudioStream**);
    aaudio_result_t (*delete_builder)(AAudioStreamBuilder*);
    aaudio_format_t (*format)(AAudioStream*);
    int32_t (*channels)(AAudioStream*);
    aaudio_result_t (*close)(AAudioStream*);
    int32_t (*rate)(AAudioStream*);
    int32_t (*device)(AAudioStream*);
    int32_t (*burst)(AAudioStream*);
    int32_t (*capacity)(AAudioStream*);
    aaudio_result_t (*set_buffer)(AAudioStream*, int32_t);
    int32_t (*buffer)(AAudioStream*);
    aaudio_result_t (*write)(AAudioStream*, const void*, int32_t, int64_t);
    aaudio_result_t (*start)(AAudioStream*);
    aaudio_result_t (*pause)(AAudioStream*);
    aaudio_result_t (*flush)(AAudioStream*);
    aaudio_result_t (*stop)(AAudioStream*);
    int64_t (*written)(AAudioStream*);
    int64_t (*read)(AAudioStream*);
    aaudio_result_t (*timestamp)(AAudioStream*, clockid_t, int64_t*, int64_t*);
    int32_t (*xruns)(AAudioStream*);
    aaudio_stream_state_t (*state)(AAudioStream*);
    aaudio_result_t (*wait_state)(AAudioStream*, aaudio_stream_state_t, aaudio_stream_state_t*, int64_t);
    SetInt usage;
    SetInt content;
};

template <class F>
bool sym(void* h, const char* name, F& f)
{
    f = reinterpret_cast<F>(dlsym(h, name));
    return f != nullptr;
}

bool load(Api& a)
{
    void* h = dlopen("libaaudio.so", RTLD_NOW | RTLD_LOCAL);
    if (!h) {
        fd::log_info("funeplayer: aaudio not loaded: %s\n", dlerror());
        return false;
    }
    bool ok = sym(h, "AAudio_createStreamBuilder", a.create_builder) &&
              sym(h, "AAudioStreamBuilder_setDirection", a.set_direction) &&
              sym(h, "AAudioStreamBuilder_setDeviceId", a.set_device) &&
              sym(h, "AAudioStreamBuilder_setSampleRate", a.set_rate) &&
              sym(h, "AAudioStreamBuilder_setChannelCount", a.set_channels) &&
              sym(h, "AAudioStreamBuilder_setFormat", a.set_format) &&
              sym(h, "AAudioStreamBuilder_setSharingMode", a.set_sharing) &&
              sym(h, "AAudioStreamBuilder_setPerformanceMode", a.set_performance) &&
              sym(h, "AAudioStreamBuilder_setErrorCallback", a.set_error_callback) &&
              sym(h, "AAudioStreamBuilder_openStream", a.open_stream) &&
              sym(h, "AAudioStreamBuilder_delete", a.delete_builder) &&
              sym(h, "AAudioStream_getFormat", a.format) && sym(h, "AAudioStream_getChannelCount", a.channels) &&
              sym(h, "AAudioStream_close", a.close) && sym(h, "AAudioStream_getSampleRate", a.rate) &&
              sym(h, "AAudioStream_getDeviceId", a.device) && sym(h, "AAudioStream_getFramesPerBurst", a.burst) &&
              sym(h, "AAudioStream_getBufferCapacityInFrames", a.capacity) &&
              sym(h, "AAudioStream_setBufferSizeInFrames", a.set_buffer) &&
              sym(h, "AAudioStream_getBufferSizeInFrames", a.buffer) && sym(h, "AAudioStream_write", a.write) &&
              sym(h, "AAudioStream_requestStart", a.start) && sym(h, "AAudioStream_requestPause", a.pause) &&
              sym(h, "AAudioStream_requestFlush", a.flush) && sym(h, "AAudioStream_requestStop", a.stop) &&
              sym(h, "AAudioStream_getFramesWritten", a.written) &&
              sym(h, "AAudioStream_getFramesRead", a.read) && sym(h, "AAudioStream_getTimestamp", a.timestamp) &&
              sym(h, "AAudioStream_getXRunCount", a.xruns) && sym(h, "AAudioStream_getState", a.state) &&
              sym(h, "AAudioStream_waitForStateChange", a.wait_state);
    if (!ok) {
        fd::log_info("funeplayer: aaudio not loaded: %s\n", dlerror());
        a = {};
        dlclose(h);
        return false;
    }
    sym(h, "AAudioStreamBuilder_setUsage", a.usage);
    sym(h, "AAudioStreamBuilder_setContentType", a.content);
    return true;
}

const Api* api()
{
    static Api a;
    static const bool ok = load(a);
    return ok ? &a : nullptr;
}

aaudio_format_t format_of(Enc e)
{
    return e == Enc::I16 ? AAUDIO_FORMAT_PCM_I16
           : e == Enc::I32 ? AAUDIO_FORMAT_PCM_I32
           : e == Enc::Float ? AAUDIO_FORMAT_PCM_FLOAT
                             : AAUDIO_FORMAT_PCM_I24_PACKED;
}

void on_error(AAudioStream*, void* user, aaudio_result_t)
{
    if (user)
        static_cast<std::atomic<bool>*>(user)->store(true);
}

class AAudioOut : public OutStream {
public:
    AAudioOut()
    {
        a_ = api();
        i32_ = android_get_device_api_level() >= kI32Api;
    }
    ~AAudioOut() override { close(); }

    bool open(const StreamConfig& c, std::shared_ptr<std::atomic<bool>> gone) override
    {
        close();
        if (!a_)
            return false;
        gone_ = std::move(gone);
        AAudioStreamBuilder* b = nullptr;
        if (a_->create_builder(&b) != AAUDIO_OK || !b)
            return false;
        a_->set_direction(b, AAUDIO_DIRECTION_OUTPUT);
        if (c.device > 0)
            a_->set_device(b, c.device);
        a_->set_rate(b, int32_t(c.rate));
        a_->set_channels(b, int32_t(c.channels));
        a_->set_format(b, format_of(c.enc));
        a_->set_sharing(b, AAUDIO_SHARING_MODE_SHARED);
        a_->set_performance(b, AAUDIO_PERFORMANCE_MODE_POWER_SAVING);
        if (a_->usage)
            a_->usage(b, AAUDIO_USAGE_MEDIA);
        if (a_->content)
            a_->content(b, AAUDIO_CONTENT_TYPE_MUSIC);
        a_->set_error_callback(b, on_error, gone_.get());
        aaudio_result_t r = a_->open_stream(b, &s_);
        a_->delete_builder(b);
        if (r != AAUDIO_OK || !s_) {
            s_ = nullptr;
            return false;
        }
        if (a_->format(s_) != format_of(c.enc) || a_->channels(s_) != int32_t(c.channels)) {
            close();
            return false;
        }
        return true;
    }

    void close() override
    {
        if (!s_)
            return;
        a_->close(s_);
        s_ = nullptr;
        gone_.reset();
    }

    uint32_t rate() const override { return s_ ? uint32_t(a_->rate(s_)) : 0; }
    int32_t device() const override { return s_ ? a_->device(s_) : -1; }
    uint32_t burst() const override { return s_ ? uint32_t(a_->burst(s_)) : 0; }
    uint32_t capacity() const override { return s_ ? uint32_t(a_->capacity(s_)) : 0; }

    uint32_t set_buffer(uint32_t frames) override
    {
        if (!s_)
            return 0;
        aaudio_result_t r = a_->set_buffer(s_, int32_t(frames));
        return r > 0 ? uint32_t(r) : uint32_t(a_->buffer(s_));
    }

    int32_t write(const void* data, uint32_t frames, int64_t timeout_ns) override
    {
        if (!s_)
            return -1;
        int32_t r = a_->write(s_, data, int32_t(frames), timeout_ns);
        disconnected(r);
        return r;
    }

    bool start() override
    {
        if (!s_)
            return false;
        aaudio_result_t r = a_->start(s_);
        disconnected(r);
        return r == AAUDIO_OK;
    }

    bool pause(int64_t timeout_ns, const std::atomic<bool>* quit) override
    {
        return s_ && a_->pause(s_) == AAUDIO_OK && reach(AAUDIO_STREAM_STATE_PAUSED, timeout_ns, quit);
    }

    bool flush(int64_t timeout_ns, const std::atomic<bool>* quit) override
    {
        return s_ && a_->flush(s_) == AAUDIO_OK && reach(AAUDIO_STREAM_STATE_FLUSHED, timeout_ns, quit);
    }

    bool stop(int64_t timeout_ns, const std::atomic<bool>* quit) override
    {
        return s_ && a_->stop(s_) == AAUDIO_OK && reach(AAUDIO_STREAM_STATE_STOPPED, timeout_ns, quit);
    }

    int64_t written() const override { return s_ ? a_->written(s_) : 0; }
    int64_t read() const override { return s_ ? a_->read(s_) : 0; }

    bool timestamp(int64_t& frame, int64_t& ns) const override
    {
        return s_ && a_->timestamp(s_, CLOCK_MONOTONIC, &frame, &ns) == AAUDIO_OK;
    }

    uint32_t xruns() const override
    {
        int32_t n = s_ ? a_->xruns(s_) : 0;
        return n > 0 ? uint32_t(n) : 0;
    }

    bool has_i32() const override { return i32_; }
    std::shared_ptr<StreamClock> clock() const override { return clock_; }

private:
    bool reach(aaudio_stream_state_t want, int64_t timeout_ns, const std::atomic<bool>* quit)
    {
        int64_t until = clock_->now_ns() + timeout_ns;
        aaudio_stream_state_t st = a_->state(s_);
        while (st != want) {
            if (st == AAUDIO_STREAM_STATE_DISCONNECTED || st == AAUDIO_STREAM_STATE_CLOSED || (quit && quit->load()))
                return false;
            int64_t left = until - clock_->now_ns();
            if (left <= 0)
                return false;
            aaudio_stream_state_t next = st;
            aaudio_result_t r = a_->wait_state(s_, st, &next, std::min(left, kSliceNs));
            if (r != AAUDIO_OK && r != AAUDIO_ERROR_TIMEOUT)
                return false;
            st = r == AAUDIO_OK ? next : a_->state(s_);
        }
        return true;
    }

    void disconnected(aaudio_result_t r)
    {
        if (r == AAUDIO_ERROR_DISCONNECTED && gone_)
            gone_->store(true);
    }

    const Api* a_ = nullptr;
    AAudioStream* s_ = nullptr;
    std::shared_ptr<std::atomic<bool>> gone_;
    std::shared_ptr<StreamClock> clock_ = mono_clock();
    bool i32_ = false;
};

}

std::unique_ptr<OutStream> make_aaudio_stream()
{
    return std::unique_ptr<OutStream>(new AAudioOut());
}

}
