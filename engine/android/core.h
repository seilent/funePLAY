#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "../funeos/player/audio/src/engine.h"
#include "../funeos/player/audio/src/pipesink.h"
#include "../funeos/player/audio/src/queue.h"
#include "../funeos/player/audio/src/session.h"
#include "../funeos/player/lib/persist.h"
#include "../funeos/player/lib/playlog.h"
#include "aaudio_sink.h"
#include "deleter.h"
#include "eqstate.h"
#include "shelf.h"
#include "usb/usb_dac.h"
#include "usb/usb_sink.h"
#include "volume.h"
#include "wire.h"

namespace fp {

constexpr int64_t kRouteTimeoutMs = 2000;
constexpr int64_t kRouteCapMs = 6000;
constexpr int64_t kHostCallMs = 5000;
constexpr int64_t kRouteSliceMs = 10;
constexpr int64_t kRerouteTagMs = 1000;
constexpr int64_t kSaveEveryMs = 10000;
constexpr int64_t kRestartMs = 3000;
constexpr size_t kEventsKept = 256;
constexpr int64_t kPollMs = kScanPollMs;
constexpr int64_t kLeaveSettleMs = 2500;
constexpr int32_t kNoCheck = INT32_MIN;
constexpr char kReplugDac[] = "replug the dac";
constexpr char kRouteRefused[] = "route refused";
constexpr size_t kFailsKept = 64;
constexpr int32_t kBalanceLimit = 20;
constexpr int64_t kReplugMs = 10000;

constexpr uint8_t offer_bit(w::Output o)
{
    return uint8_t(1u << uint8_t(o));
}
constexpr uint8_t kOffersAll =
    offer_bit(w::Output::System) | offer_bit(w::Output::BitPerfect) | offer_bit(w::Output::Usb);

struct FailRecord {
    fa::PcmFormat fmt;
    bool held_back = false, replug = false, timed = false;
    const char* why = nullptr;
    const char* sink = nullptr;
};

struct RouteReq {
    Route route = Route::System;
    fa::PcmFormat fmt;
};

struct BtOut {
    int32_t id = -1;
    std::string addr;
    std::string name;
};

struct Sinks {
    bool bt = false;
    int32_t bt_id = -1;
    std::string bt_addr;
    bool wired = false;
    std::vector<BtOut> bt_outs;
    bool bonds_known = false;
    std::vector<std::string> bonds;
};

class CoreHost {
public:
    virtual ~CoreHost() = default;
    virtual void route(const RouteReq& r, w::RouteAnswer& a) = 0;
    virtual void clear_route() = 0;
    virtual int open(const std::string& path) = 0;
    virtual void stream_at_most(int pct, int32_t opened) = 0;
    virtual void stream_set(int pct) = 0;
    virtual Scaled scale(int fd, int64_t offset, int64_t length, int side, std::vector<uint8_t>& out) = 0;
};

enum class RatePolicy : uint8_t { Request, Keep };

struct CoreConfig {
    std::string files;
    std::string cache;
    std::string tree;
    std::string boot;
    const fd::TreeFs* fs = nullptr;
    const Remover* remover = nullptr;
    const CardFs* card = nullptr;
    int64_t lease_ms = 60000;
    std::function<std::unique_ptr<OutStream>()> stream;
    std::function<int64_t()> clock;
    RootTable* roots = nullptr;
    CoreHost* host = nullptr;
    std::function<void(uint32_t)> drop_root;
    std::function<PhotoRes(int, int64_t, uint32_t, uint16_t, uint16_t, int, int, bool, std::vector<uint8_t>&)>
        photo_card;
    std::function<PhotoRes(const std::string&, int, int, std::vector<uint8_t>&)> photo_fetched;
    UsbConfig usb;
    std::function<void(const fa::EngineEvent&)> on_event;
    std::function<void()> before_cmds;
    std::function<EqImport(const std::string&, const std::atomic<bool>*)> eq_fit;
    std::function<void(const fa::EqProfile&, bool, fa::EqPeaks&)> eq_scan;
    uint8_t offers = kOffersAll;
    RatePolicy rate_policy = RatePolicy::Request;
    bool system_ask = false;
};

class Router {
public:
    enum class Wait { Queued, Running, Done };

    Router(CoreHost* host, AAudioSink& sink, std::function<int64_t()> now_ms);
    ~Router();
    void start();
    void stop();
    uint64_t ask(const RouteReq& r);
    Wait poll(uint64_t ticket, w::RouteAnswer& a, int64_t& started);
    void drop(uint64_t ticket);
    void clear(bool always = false);
    void added();
    void dac(std::function<void()> job);
    std::shared_ptr<std::atomic<bool>> cap(int pct, int32_t opened);
    void set_stream(int pct);
    bool fast(const fa::PcmFormat& f, w::RouteAnswer& a);
    void unfast();
    bool stuck();
    int64_t now() const { return now_ms_(); }
    uint32_t asks() const { return asks_.load(); }
    uint32_t clears() const { return clears_.load(); }

private:
    enum class Kind { Ask, Clear, Added, Run };
    struct Job {
        Kind kind = Kind::Ask;
        uint64_t ticket = 0;
        RouteReq req;
        bool always = false;
        std::function<void()> run;
    };
    struct Lane {
        std::mutex mu;
        std::condition_variable cv;
        std::deque<Job> jobs;
        int64_t busy_since = -1;
        bool quit = false;
        std::thread th;
    };
    struct Held {
        bool on = false, fast = false;
        fa::PcmFormat fmt;
        w::RouteAnswer a;
    };
    void run(Lane& lane);
    void route(Job& j, std::unique_lock<std::mutex>& l);
    void unroute(const Job& j, std::unique_lock<std::mutex>& l);
    void tag();
    void post(Lane& lane, Job j);

    CoreHost* host_;
    AAudioSink& sink_;
    std::function<int64_t()> now_ms_;
    Lane audio_, dac_;
    std::map<uint64_t, w::RouteAnswer> answers_;
    std::map<uint64_t, int64_t> started_;
    std::vector<uint64_t> dropped_;
    Held held_;
    uint64_t next_ = 1, busy_ = 0;
    int64_t untag_at_ = -1;
    std::atomic<uint32_t> asks_{0}, clears_{0};
};

class Gate : public fa::Sink {
public:
    Gate(fa::RouteSink& route, AAudioSink& primary, Router& router, DacSlot* slot = nullptr,
         const std::atomic<bool>* dop = nullptr, UsbSink* usb = nullptr)
        : route_(route), primary_(primary), router_(router), slot_(slot), dop_(dop), usb_(usb)
    {
    }
    void set_route(Route r) { want_ = r; }
    Route want() const { return want_.load(); }
    void abort();
    bool pop(const fa::PcmFormat& fmt, FailRecord& out);
    uint32_t failed() const { return failed_.load(); }
    void clear_fails();
    bool asking() const { return asking_.load(); }
    bool bit_perfect() const { return bit_perfect_.load(); }
    void clear_at_close();
    void check_device(int32_t id) { check_ = id; }
    void end_check() { check_ = kNoCheck; }
    int32_t checking() const { return check_.load(); }
    void settle(bool on) { settle_ = on; }
    void cap_next(int pct) { cap_ = pct; }
    void cap_all(int pct) { max_ = pct; }
    void set_system_ask(bool on) { system_ask_ = on; }

    bool open(const fa::PcmFormat& in, fa::SinkInfo& info, const fa::SinkRequest& req = fa::SinkRequest{}) override;
    bool prepare() override { return route_.prepare(); }
    int write(const void* data, uint32_t frames) override { return route_.write(data, frames); }
    bool position(uint32_t& delay, timespec& ts) override { return route_.position(delay, ts); }
    bool flush() override { return route_.flush(); }
    void drain() override { route_.drain(); }
    void close() override;
    uint32_t xruns() const override { return route_.xruns(); }
    bool stalled() const override { return route_.stalled(); }
    void waiting(fa::Wait kind) override { route_.waiting(kind); }
    bool dac() const override { return route_.dac(); }
    bool next_dac() const override { return route_.next_dac(); }
    bool lpa() const override { return route_.lpa(); }
    bool native_rate(const fa::PcmFormat& f) const override { return route_.native_rate(f); }
    int poll_fd() const override { return route_.poll_fd(); }
    bool broken() const override { return route_.broken(); }
    void bind_quit(const std::atomic<bool>* q) override { quit_ = q; }
    bool retune(const fa::PcmFormat& in, fa::SinkInfo& info) override { return route_.retune(in, info); }
    bool open_refused() const override { return refused_; }

private:
    bool ask(const fa::PcmFormat& in, Route route, w::RouteAnswer& a, FailRecord& f);
    bool hold(const fa::PcmFormat& in, FailRecord& f);
    bool stopping() const;
    bool fail(const FailRecord& f);

    fa::RouteSink& route_;
    AAudioSink& primary_;
    Router& router_;
    DacSlot* slot_;
    const std::atomic<bool>* dop_;
    UsbSink* usb_;
    std::atomic<Route> want_{Route::System};
    std::atomic<const std::atomic<bool>*> quit_{nullptr};
    std::atomic<bool> aborted_{false}, asking_{false}, bit_perfect_{false};
    std::atomic<bool> opened_{false}, clear_{false};
    std::atomic<int32_t> check_{kNoCheck};
    std::atomic<bool> settle_{false};
    std::atomic<int> cap_{-1};
    std::atomic<int> max_{100};
    bool refused_ = false, system_ask_ = false;
    std::mutex fail_mu_;
    std::deque<FailRecord> fails_;
    std::atomic<uint32_t> failed_{0};
};

class Outbox {
public:
    void put(w::Out m);
    bool take(w::Out& m);
    void close();
    size_t size();
    size_t passes();

private:
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<w::Out> q_;
    size_t events_ = 0;
    bool closed_ = false;
};

class Core {
public:
    explicit Core(CoreConfig c);
    ~Core();
    Core(const Core&) = delete;
    Core& operator=(const Core&) = delete;

    bool start();
    void stop();
    void post(int64_t id, w::Call c);
    void refuse(int64_t id, const char* why);
    bool take(w::Out& out) { return out_.take(out); }
    void duck(bool on);
    void level(int index);
    void added_output()
    {
        gate_.end_check();
        router_.added();
    }
    void clear_preference() { router_.clear(); }
    void usb_gone(const std::string& name);
    void usb_attached(const std::string& name);
    void usb_granted(const std::string& name, bool take);
    void port_gone(int32_t id);
    void port_back(int32_t id);
    void sinks(const Sinks& s);
    void choose_dop(bool on);
    bool release_dac(int64_t wait_ms);
    void offers(uint8_t outputs);
    bool offers_taken(int64_t wait_ms);
    bool flush(int64_t wait_ms);
    std::string usb_word() const;
    uint32_t failed_opens() const { return gate_.failed(); }
    uint32_t sound_saves() const { return sound_saves_.load(); }
    bool engine_events_ready() const;
    uint32_t read_kib() const { return eng_.read_kib(); }
    bool engine_stale(uint32_t gen) const { return eng_.stale(gen); }
    size_t queued_passes() { return out_.passes(); }
    void ejected(std::vector<uint32_t> roots);
    void mounted(std::vector<uint32_t> roots);
    w::State state() const;
    std::vector<w::Item> items() const;
    bool query(uint32_t gen, const w::Query& q, w::Answer& out);
    bool art(uint32_t gen, const w::ArtRef& r, int side, ArtFd& out) { return shelf_.art(gen, r, side, out); }
    bool on_output_thread() const;
    AAudioSink& primary() { return primary_; }
    Gate& gate() { return gate_; }
    Router& router() { return router_; }
    Shelf& shelf() { return shelf_; }
    DacSlot& slot() { return slot_; }
    UsbSink& usb() { return usb_; }
    const EqStore& eq() const { return eq_; }

private:
    struct Cmd {
        int64_t id;
        w::Call call;
    };
    struct Vol {
        bool out;
        std::vector<uint32_t> roots;
    };
    struct Dop {
        bool on;
    };
    struct Fact {
        enum Kind : uint8_t { Attach, Grant, Outs, Gone, PortGone, PortBack } kind = Attach;
        std::string name;
        bool take = false;
        Sinks outs;
        int32_t port = -1;
    };
    enum class Newest : uint8_t { None, Usb, Bt, Wired };
    struct Replug {
        bool on = false, playing = false, hit = false, armed = false;
        Dac dac;
        std::string name;
        int64_t gone_ms = -1;
        int32_t port = -1;
    };
    struct BookRestore {
        bool on = false, position = false;
        uint32_t saved = 0, rev = 0, key = 0;
    };

    void ctl_main();
    void drain_cmds();
    void drain_vols();
    void drain_dacs();
    void drain_offers();
    void drain_flush();
    void drain_facts();
    void on_fact(const Fact& f);
    void fact(Fact f);
    void prioritize(const std::string& take, bool outputs);
    bool usb_wanted() const;
    bool bt_wins() const;
    void flip(w::Output o, bool check, bool resuming = false);
    void enter_usb(const std::string& name, bool plug);
    int level_cap() const;
    void use_dac(const std::string& name);
    void grant(const std::string& name);
    void dac_gone(const std::string& name);
    bool aim_stream(int32_t id);
    void place();
    void apply_level();
    void arm_back();
    void open_replug();
    void unplugged(const Dac& d, int level);
    void drain_eq();
    void drain_dels();
    void del_viewed();
    bool deleting(const View& v, uint32_t t) const;
    void on_dac(const DacNote& n);
    void current(const Dac& d, const std::string& name);
    bool dop_offered() const;
    bool dop_wanted() const;
    void note(DacNote n);
    void gone(const std::vector<uint32_t>& roots);
    void back(const std::vector<uint32_t>& roots);
    void release();
    bool on_roots(uint32_t row, const std::vector<uint32_t>& roots) const;
    bool under_roots(const std::string& path, const std::vector<uint32_t>& roots) const;
    size_t play_through();
    void drain_events();
    void tick(int64_t now_ms);
    int64_t due(int64_t now_ms) const;
    w::Reply run(const w::Call& c, int64_t id, bool& owed);
    ListingTracks track_set(const w::Call& c, std::vector<uint64_t>& ids);
    struct Build {
        int64_t id = 0;
        std::vector<Pick> picks;
        int start = -1;
        w::Opt<w::Listing> origin;
        bool shuffle = false;
        std::shared_ptr<const View> view;
        int64_t pos_ms = 0;
        uint64_t book = 0;
    };
    bool build_tracks(const std::vector<uint32_t>& rows, const std::shared_ptr<const View>& v, int index, Build& b,
                      bool& keep, bool& refused);
    bool book_start(const View& v, uint32_t album, const std::vector<uint32_t>& tracks, int& start, Build& b);
    bool book() const;
    bool book_queue() const;
    bool book_state(const fa::PlayState& st) const;
    bool stretches() const;
    uint32_t speed_of(uint64_t id) const;
    uint32_t applied_speed() const;
    bool set_book_speed(uint32_t pct);
    bool spot_of(const View& v, uint32_t t, int64_t pos_ms, BookSpot& out) const;
    void write_spot(int64_t pos_ms, bool leave);
    uint32_t stepped(const BookSpot& b, uint32_t ms) const;
    bool book_spot(uint64_t id, uint64_t& track, uint32_t& ms, uint32_t& speed) const;
    bool spot_ahead() const;
    bool idle_restore() const;
    void keep_music(fa::Repeat r);
    fa::Repeat music() const;
    void step_back();
    bool restore_book(uint32_t saved);
    void settle_restore();
    void book_end(uint32_t t);
    void skip_to(uint32_t slot, int64_t ms);
    bool skip_ms(int64_t ms);
    w::Opt<int64_t> book_rest() const;
    w::Reply start_build(Build& b);
    w::Reply play_tracks(const std::vector<uint32_t>& rows, const std::shared_ptr<const View>& v, int index,
                         int64_t pos_ms, const w::Opt<w::Listing>& origin, bool shuffle);
    w::Reply request_tracks(const std::vector<uint32_t>& rows, const std::shared_ptr<const View>& v, int index,
                            const w::Opt<w::Listing>& origin, bool shuffle);
    void start_queue(std::vector<Pick>& picks, int start, const w::Opt<w::Listing>& origin, bool shuffle);
    w::Reply add_tracks(const std::vector<uint32_t>& rows, const std::shared_ptr<const View>& v, bool next,
                        const w::Opt<w::Listing>& origin);
    w::Reply move(int32_t from, int32_t to, int64_t revision);
    w::Reply remove(int32_t index, int64_t revision);
    w::Reply play_at(int32_t index, int64_t revision);
    w::Reply play_next_at(int32_t slot, int64_t revision);
    void clear();
    void resume();
    void fed(bool take, const std::function<void()>& call);
    bool requeue_feeds() const;
    bool regain_feeds() const;
    void seek_ms(int64_t ms, bool follow = false);
    w::Reply update(const w::Sound& s);
    w::Reply volume(int index);
    w::Reply set_dop(bool on);
    void end_leave(bool resume);
    bool deferred(const w::Call& c);
    void apply_eq();
    int eq_output() const;
    void reply_eq();
    w::Reply delete_tracks(const w::Call& c, int64_t id, bool& owed);
    int32_t reply_deleted(const DelBatch& b);
    void set_route(w::Output o, bool check = true, bool resuming = false);
    bool offered(w::Output o) const;
    w::Output routed() const;
    w::Output shown() const;
    bool apply_dop();
    void on_event(const fa::EngineEvent& ev);
    void lost(bool timed);
    void out_lost();
    void unshow();
    void sync();
    void emit(const w::Event& e);
    void edited();
    void rebase();
    uint64_t id_at_row(uint32_t row) const;
    uint64_t current_id() const;
    uint32_t current_track() const;
    uint32_t track_rate() const;
    int64_t duration_ms() const;
    int64_t position_ms() const;
    int32_t gain_of(uint32_t row) const;
    int8_t tube_of(uint32_t row) const;
    bool continues(uint32_t prev, uint32_t row) const;
    w::Sound sound() const;
    void restore(w::ResumeMode mode);
    void restore_modes(bool off);
    void save_start_state(uint32_t index, bool shuffle, fa::Repeat repeat, uint32_t rev, uint32_t save);
    void resolve_rows();
    void save_queue();
    void unsave_queue();
    void save_state();
    void save_sound();
    void load_sound();
    void save_play();
    bool load_play();
    w::Reply set_play(const w::PlayPrefs& p);
    void track_play(int64_t now_ms);
    void edge(fd::PlayEdge::Kind k, uint32_t key, int64_t pos);
    void count_fail(uint32_t key);
    void wake();
    int64_t now_ms() const;

    CoreConfig c_;
    fd::Persist persist_;
    Shelf shelf_;
    AAudioSink primary_;
    std::atomic<bool> dop_now_{false};
    DacSlot slot_;
    UsbSink usb_;
    fa::RouteSink route_;
    Router router_;
    Gate gate_;
    fa::Engine eng_;
    fa::PlayQueue q_;
    fa::Session session_;
    VolumeOwner volume_;
    fd::PlayTracker tracker_;
    std::vector<fd::PlayEdge> edges_;
    uint64_t recorded_ = 0;
    Outbox out_;
    EqStore eq_;
    Deleter del_;
    std::vector<std::string> deleted_;
    std::unordered_set<uint64_t> del_guard_;
    std::mutex del_mu_;
    std::vector<uint64_t> del_fresh_, del_armed_;
    uint32_t del_ask_ = 0;
    int64_t rescan_at_ = -1;
    std::thread ctl_;
    std::atomic<bool> quit_{false};
    int wake_fd_ = -1;
    bool started_ = false;

    std::mutex cmd_mu_;
    std::deque<Cmd> cmds_;
    std::deque<Vol> vols_;
    std::deque<DacNote> notes_;
    std::deque<Dop> dops_;
    std::deque<Fact> facts_q_;
    std::vector<uint32_t> held_roots_;
    bool held_ = false;
    uint8_t offers_next_ = kOffersAll;
    uint64_t offers_posted_ = 0, offers_applied_ = 0;
    std::condition_variable offers_cv_;
    uint64_t flush_posted_ = 0, flush_done_ = 0;
    std::condition_variable flush_cv_;

    mutable std::mutex st_mu_;
    w::State shown_;
    std::vector<w::Item> items_;
    std::string usb_word_;
    bool synced_ = false;

    std::vector<uint64_t> row_ids_;
    Build build_;
    int64_t builds_ = 0;
    uint32_t rng_ = 0;
    w::Opt<w::Listing> origin_;
    w::Sound sound_;
    uint8_t offers_ = kOffersAll;
    w::Opt<w::Output> echo_;
    int64_t echo_until_ = -1;
    uint32_t eq_gen_[kEqOutputs] = {};
    int eq_dsd_ = 0;
    w::Anchor anchor_;
    std::vector<int64_t> sig_;
    uint32_t seq_ = 0;
    w::Opt<w::Format> in_, out_fmt_;
    bool resampled_ = false;
    bool bit_perfect_ = false;
    bool stretched_ = false;
    bool was_playing_ = false;
    bool route_dirty_ = false;
    bool refeed_ = false;
    bool refeed_start_ = false;
    bool gone_ = false;
    bool no_output_ = false;
    uint32_t out_first_ = 0;
    bool moved_ = true;
    bool dop_ = false;
    bool ducked_ = false;
    uint32_t last_key_ = 0;
    uint32_t last_key_save_ = 0;
    uint32_t saved_rev_ = 0;
    bool queue_saved_ = false;
    int64_t last_save_ = 0;
    uint64_t flush_taken_ = 0;
    fa::Session::Status last_status_ = fa::Session::Status::Stopped;
    uint32_t xruns_ = 0;
    uint32_t starts_ = 0;
    std::atomic<int> duck_want_{-1};
    std::atomic<int> level_{-1};
    uint32_t shown_rev_ = 0;
    bool rev_shown_ = false;
    Dac current_, held_dac_, probed_;
    std::string current_name_, held_name_, probed_name_;
    bool has_current_ = false, has_held_ = false, has_probed_ = false;
    std::vector<uint32_t> run_keys_;
    w::Fails fails_;
    bool fail_edge_ = true;
    int64_t stopped_ms_ = 0;
    bool idle_posted_ = false;
    bool leaving_ = false;
    bool leave_resume_ = false;
    int64_t leave_at_ = -1;
    std::string check_name_;
    std::vector<std::string> dacs_, granted_, taken_;
    std::string use_name_;
    Sinks outs_;
    bool facts_ = false;
    Newest newest_ = Newest::None;
    int32_t bt_out_ = -1;
    std::string bt_out_addr_;
    std::map<std::string, int> bt_levels_;
    Replug replug_;
    bool power_on_ = false;
    bool boot_ = false;
    bool lost_play_ = false;
    bool back_ = false;
    std::string back_name_;
    int32_t back_out_ = -1;
    w::Opt<std::string> dac_why_;
    std::atomic<uint32_t> sound_saves_{0};
    w::PlayPrefs play_;
    uint32_t through_key_ = 0;
    uint32_t through_wait_ = 0;
    uint32_t save_ = 0;
    int music_ = -1;
    uint32_t idle_key_ = 0;
    std::unordered_map<uint64_t, int64_t> paused_at_;
    fa::PlayState frozen_;
    uint32_t kept_rev_ = 0;
    BookRestore book_restore_;
    std::vector<int64_t> rest_at_;
    w::Opt<int64_t> rest_;
};

}
