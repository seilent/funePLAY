#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include "../../board/board.h"
#include "format.h"
#include "waker.h"

namespace fa {

class Source {
public:
    virtual ~Source() {}
    virtual int64_t read(void* dst, int64_t n) = 0;
    virtual bool seek(int64_t pos) = 0;
    virtual int64_t tell() const = 0;
    virtual int64_t size() const = 0;
    virtual int64_t pread(void* dst, int64_t n, int64_t off) = 0;
    virtual const uint8_t* borrow(int64_t) { return nullptr; }
};

enum class Ready : uint8_t { Yes, Wait, End, Failed, Moved, Changed };
enum class StreamRole : uint8_t { Next, Current, Fade, FadeIn };
enum class Container : uint8_t { Flac, Mp4, Wav, Aiff, Caf, Mp3, Vorbis, Opus, Ape, Dsd, Adts, WavPack };

class StreamSource;

class StreamWaiter {
public:
    virtual ~StreamWaiter() {}
    virtual bool wait(StreamSource& s, int64_t off, int64_t n) = 0;
    virtual bool stop() { return false; }
};

class StreamSource : public Source {
public:
    int64_t read(void* dst, int64_t n) override;
    bool seek(int64_t pos) override;
    int64_t tell() const override { return pos_; }
    int64_t pread(void* dst, int64_t n, int64_t off) override;

    virtual Ready ready_at(int64_t off, int64_t n) = 0;
    virtual int64_t copy_at(void* dst, int64_t n, int64_t off) = 0;
    virtual void want_at(int64_t off, int64_t n, Waker* w) = 0;
    virtual bool in_window(int64_t off) const = 0;
    virtual bool timed() const = 0;
    virtual uint64_t ahead() const = 0;
    virtual bool full() const = 0;
    virtual uint32_t rate() const = 0;
    virtual int64_t seek_ms(uint32_t) { return -1; }
    virtual uint64_t start_frame() const { return 0; }
    virtual uint64_t length_frames() const { return 0; }
    virtual uint64_t delay_frames() const { return 0; }
    virtual void set_role(StreamRole) {}
    virtual bool container_ok(Container c) const
    {
        return c != Container::Ape && c != Container::Dsd && c != Container::Adts && c != Container::WavPack;
    }
    virtual bool format_ok(const PcmFormat&, Container) const { return true; }
    virtual uint32_t declared_rate() const { return 0; }
    virtual bool budgeted() const { return false; }
    virtual uint32_t stream_id() const { return 0; }
    virtual bool failed() const { return false; }
    virtual void refuse() const {}
    virtual bool side_reads() const { return false; }
    virtual std::shared_ptr<StreamSource> side_reader() { return nullptr; }

    Ready ready(int64_t n) { return ready_at(pos_, n); }
    void set_waiter(StreamWaiter* w) { waiter_ = w; }
    StreamWaiter* waiter() const { return waiter_; }
    bool aborted() const { return aborted_; }
    void clear_abort() { aborted_ = false; }
    void abort() { aborted_ = true; }
    bool stop_asked() const { return waiter_ && waiter_->stop(); }

protected:
    int64_t pos_ = 0;

private:
    StreamWaiter* waiter_ = nullptr;
    bool aborted_ = false;
};

using SourceOpener = std::function<std::shared_ptr<StreamSource>(const std::string& path, StreamSource* replaces)>;

void register_stream(const std::string& prefix, SourceOpener opener);
void unregister_stream(const std::string& prefix);
bool stream_claimed(const std::string& path);
void hold_stream(const std::string& prefix, bool on);
void gone_stream(const std::string& prefix, bool on);
bool stream_held(const std::string& path);
bool stream_gone(const std::string& path);
std::shared_ptr<StreamSource> open_stream(const std::string& path, StreamSource* replaces = nullptr);

class ReadAhead {
public:
    explicit ReadAhead(uint32_t capacity = fd::board::kMem.read_ahead, uint32_t chunk = fd::board::kMem.read_chunk);
    ~ReadAhead();
    ReadAhead(const ReadAhead&) = delete;
    ReadAhead& operator=(const ReadAhead&) = delete;

    static std::atomic<int> inject_fail;
    static std::atomic<int> inject_eio_at;

    bool ok() const { return buf_ != nullptr; }
    bool open_current(const std::string& path, bool carry = false);
    bool open_next(const std::string& path);
    void adopt_current(const std::string& path, std::shared_ptr<StreamSource> s);
    bool has_next() const { return slot_[1].kind != Slot::Kind::None; }
    bool rotate();
    void close_all();
    void trim();
    bool pump();
    Source* current();
    StreamSource* current_stream() { return slot_[0].stream.get(); }
    const std::string& current_path() const { return slot_[0].path; }
    uint64_t bytes_read() const { return bytes_read_; }
    uint64_t reads() const { return reads_; }
    bool current_id(int64_t& size, int64_t& mtime) const;

private:
    struct Slot {
        enum class Kind : uint8_t { None, File, Stream } kind = Kind::None;
        int fd = -1;
        int64_t size = 0;
        int64_t bytes = 0;
        int64_t mtime = 0;
        int64_t pos = 0;
        int64_t hold = -1;
        int64_t file_lo = 0;
        int64_t file_hi = 0;
        uint64_t ring_lo = 0;
        bool started = false;
        bool failed = false;
        std::string path;
        std::shared_ptr<StreamSource> stream;
    };
    class Stream : public Source {
    public:
        explicit Stream(ReadAhead* ra) : ra_(ra) {}
        int64_t read(void* dst, int64_t n) override;
        bool seek(int64_t pos) override;
        int64_t tell() const override;
        int64_t size() const override;
        int64_t pread(void* dst, int64_t n, int64_t off) override;
        const uint8_t* borrow(int64_t n) override;

    private:
        ReadAhead* ra_;
    };

    static void close_slot(Slot& s);
    uint64_t end_abs() const;
    void reclaim();
    bool fill(Slot& s, uint64_t at);
    void reset_at(int64_t pos);

    uint8_t* buf_;
    uint32_t cap_;
    uint32_t chunk_;
    Slot slot_[2];
    Stream stream_;
    uint64_t bytes_read_ = 0;
    uint64_t reads_ = 0;
};

}
