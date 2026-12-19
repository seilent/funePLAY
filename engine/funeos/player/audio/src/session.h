#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <utility>
#include <vector>
#include "engine.h"
#include "queue.h"
#include "state.h"

namespace fa {

constexpr uint32_t kFeedAhead = 16;

class Session {
public:
    enum class Status : uint8_t { Stopped, Playing, Paused };

    Session(Engine* eng, PlayQueue* q) : eng_(eng), q_(q) {}

    void play_slot(uint32_t slot, uint64_t frame, bool paused, uint32_t rate = 0, bool postpone = false);
    bool release();
    void drop(bool stop = false);
    bool postponed() const { return post_.on; }
    bool release_due() const { return post_.due; }
    uint32_t guards() const { return guards_; }
    void toggle();
    void pause();
    void resume();
    bool next();
    void prev();
    void seek(uint64_t frame, uint32_t rate = 0);
    void requeue();
    void regain();
    void respeed();
    void stop_after(uint32_t key);
    uint32_t stop_key() const { return stop_key_; }
    bool take_stop() { return std::exchange(stop_hit_, false); }
    bool stop_hit() const { return stop_hit_; }
    void set_gain(std::function<int32_t(uint32_t)> f) { gain_ = std::move(f); }
    void set_speed(std::function<uint32_t(uint32_t)> f) { speed_ = std::move(f); }
    void set_tube(std::function<int8_t(uint32_t)> f) { tube_ = std::move(f); }
    void set_gapless(std::function<bool(uint32_t, uint32_t)> f) { gapless_ = std::move(f); }
    void set_resolve(std::function<void(uint32_t)> f) { resolve_ = std::move(f); }
    void set_index(std::function<std::shared_ptr<const Mp3Index>(uint32_t)> f) { index_ = std::move(f); }
    void set_exact(std::function<bool(uint32_t)> f) { exact_ = std::move(f); }
    void set_start_hook(std::function<void()> f) { start_hook_ = std::move(f); }
    void yield();
    void park(uint32_t key);
    bool yielded() const { return yielded_; }
    bool ended() const { return ended_; }
    uint32_t took_live() const { return took_live_; }
    bool handle(const EngineEvent& ev);
    bool stale_started() const { return stale_started_; }
    void restore(const PlayState& st, bool paused) { restore(PlayState(st), paused); }
    void restore(PlayState&& st, bool paused);
    PlayState snapshot() const;

    Status status() const { return status_; }
    bool starting() const { return status_ == Status::Playing && expecting_ && start_fed_ && !post_.on && !yielded_; }
    uint64_t position() const;
    uint32_t position_rate() const { return pos_valid_ ? stream_rate_ : start_pos_rate_; }
    uint32_t speed() const;
    bool pos_valid() const { return pos_valid_; }
    uint32_t current_key() const { return cur_key_; }
    bool fed_changed() const;
    uint32_t feeds() const { return feeds_; }
    size_t fed_size() const { return fed_.size(); }
    std::vector<uint32_t> fed_keys() const
    {
        std::vector<uint32_t> out;
        for (const auto& f : fed_)
            out.push_back(f.first);
        return out;
    }
    uint32_t decoding_key() const { return decoding_key_; }
    void lost(uint32_t word);
    uint32_t lost_seen() const { return lost_seen_; }
    bool loss_clear() const { return eng_->loss_word() == lost_seen_; }

private:
    void feed(bool fresh, uint64_t frame, uint32_t rate = 0, bool start = false);
    void top_up();
    void stop_all();
    void follow_stop(uint32_t slot);
    void guard();
    bool run_stops(uint32_t run, uint32_t key);
    bool live_held() const { return yielded_ || eng_->sole_owner() != 0; }
    QueueEntry entry(uint32_t row, int64_t prev = -1) const
    {
        if (resolve_)
            resolve_(row);
        QueueEntry e(q_->path(row), gain_ ? gain_(row) : 0);
        if (tube_)
            e.tube = tube_(row);
        e.begin_ms = q_->span(row).begin_ms;
        e.end_ms = q_->span(row).end_ms;
        e.gapless = prev >= 0 && gapless_ && gapless_(uint32_t(prev), row);
        e.exact = e.begin_ms || e.end_ms || (exact_ && exact_(row));
        if (e.exact && index_)
            e.index = index_(row);
        if (speed_)
            e.speed = speed_(row);
        return e;
    }

    Engine* eng_;
    PlayQueue* q_;
    std::function<int32_t(uint32_t)> gain_;
    std::function<uint32_t(uint32_t)> speed_;
    std::function<int8_t(uint32_t)> tube_;
    std::function<bool(uint32_t, uint32_t)> gapless_;
    std::function<void(uint32_t)> resolve_;
    std::function<std::shared_ptr<const Mp3Index>(uint32_t)> index_;
    std::function<bool(uint32_t)> exact_;
    std::function<void()> start_hook_;
    void mark_fed(const std::vector<QueueEntry>& entries, const std::vector<uint32_t>& keys, size_t from);

    struct Fed {
        int32_t gain;
        int8_t tube;
        bool gapless;
        uint32_t speed;
    };
    std::map<uint32_t, Fed> fed_;
    std::set<uint32_t> refused_;
    uint32_t skipped_ = 0;
    uint32_t feeds_ = 0, decoding_key_ = 0;
    Status status_ = Status::Stopped;
    uint32_t cur_key_ = 0;
    uint32_t last_slot_ = 0;
    bool expecting_ = false, start_fed_ = false;
    bool pos_valid_ = false;
    bool yielded_ = false;
    bool ended_ = false;
    uint64_t start_pos_ = 0;
    uint32_t start_pos_rate_ = 0;
    uint32_t stream_rate_ = 0;
    uint32_t pos_gen_ = 0;
    uint32_t floor_gen_ = 0;
    mutable uint64_t pos_last_ = 0;
    mutable uint32_t pos_speed_ = kStretchUnity;
    uint32_t cur_speed_ = kStretchUnity;
    uint32_t stop_count_ = 0, stop_key_ = 0;
    bool stale_started_ = false, stop_hit_ = false;
    uint32_t took_live_ = 0, guards_ = 0, held_cur_ = 0, held_dec_ = 0;
    uint32_t lost_seen_ = 0;
    bool held_old_ = false;
    struct Postpone {
        bool on = false, due = false, paused = false;
        uint64_t frame = 0;
        uint32_t rate = 0, old_cur = 0, old_dec = 0;
    } post_;
};

}
