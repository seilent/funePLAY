#include "session.h"

#include <iterator>
#include <set>

namespace fa {

void Session::feed(bool fresh, uint64_t frame, uint32_t rate, bool start)
{
    if (q_->empty())
        return;
    std::vector<QueueEntry> entries;
    std::vector<uint32_t> keys;
    uint32_t slot = q_->current_slot();
    if (fresh)
        refused_.clear();
    for (uint32_t n = 1; !fresh && n < q_->count(); n++) {
        uint32_t k = q_->key(q_->row_at(slot));
        std::vector<uint32_t> nx = q_->follow(slot, 1);
        if (k == stop_key_ || !refused_.count(k) || nx.empty() || nx[0] == slot)
            break;
        slot = nx[0];
    }
    if (slot != q_->current_slot()) {
        q_->select_slot(slot);
        frame = 0;
        rate = 0;
        pos_valid_ = false;
        start_pos_ = 0;
        start_pos_rate_ = 0;
    }
    uint32_t row = q_->row_at(slot);
    entries.push_back(entry(row));
    keys.push_back(q_->key(row));
    last_slot_ = slot;
    std::vector<uint32_t> ahead = q_->follow(slot, kFeedAhead);
    if (stop_key_ && stop_key_ != keys[0]) {
        size_t n = 0;
        while (n < ahead.size() && q_->key(q_->row_at(ahead[n])) != stop_key_)
            n++;
        if (n < ahead.size())
            ahead.resize(n + 1);
        else
            stop_key_ = keys[0];
    }
    if (stop_key_ == keys[0])
        ahead.clear();
    skipped_ = 0;
    for (uint32_t s : ahead) {
        uint32_t r = q_->row_at(s);
        uint32_t k = q_->key(r);
        last_slot_ = s;
        if (!fresh && k != stop_key_ && refused_.count(k)) {
            skipped_++;
            continue;
        }
        entries.push_back(entry(r, row));
        keys.push_back(k);
        row = r;
    }
    cur_key_ = keys[0];
    decoding_key_ = keys[0];
    cur_speed_ = entries[0].speed;
    fed_.clear();
    mark_fed(entries, keys, 1);
    feeds_++;
    if (fresh) {
        held_old_ = false;
        stop_count_ = q_->count();
        floor_gen_ = eng_->written_gen();
        if (status_ == Status::Playing && start_hook_)
            start_hook_();
        eng_->play(entries, 0, frame, &keys, rate);
        expecting_ = true;
        start_fed_ = true;
        pos_valid_ = false;
        start_pos_ = frame;
        start_pos_rate_ = rate;
    } else {
        stop_count_ = std::max(stop_count_, q_->count());
        eng_->edit(entries, 0, &keys, frame, rate, start);
    }
}

void Session::top_up()
{
    if (status_ == Status::Stopped || q_->empty() || live_held() || post_.on ||
        (stop_key_ && last_slot_ < q_->count() && q_->key(q_->row_at(last_slot_)) == stop_key_))
        return;
    uint32_t ahead = eng_->queued_ahead();
    if (ahead >= kFeedAhead / 2)
        return;
    std::vector<QueueEntry> entries;
    std::vector<uint32_t> keys;
    int64_t prev = last_slot_ < q_->count() ? int64_t(q_->row_at(last_slot_)) : -1;
    for (uint32_t s : q_->follow(last_slot_, kFeedAhead - ahead)) {
        uint32_t r = q_->row_at(s);
        entries.push_back(entry(r, prev));
        keys.push_back(q_->key(r));
        last_slot_ = s;
        prev = r;
        if (stop_key_ && keys.back() == stop_key_)
            break;
    }
    if (!entries.empty()) {
        std::set<uint32_t> ahead;
        for (uint32_t s : q_->follow(q_->current_slot(), uint32_t(fed_.size() + entries.size() + skipped_)))
            ahead.insert(q_->key(q_->row_at(s)));
        for (auto it = fed_.begin(); it != fed_.end();)
            it = ahead.count(it->first) ? std::next(it) : fed_.erase(it);
        mark_fed(entries, keys, 0);
        eng_->extend(entries, &keys);
    }
}

void Session::mark_fed(const std::vector<QueueEntry>& entries, const std::vector<uint32_t>& keys, size_t from)
{
    for (size_t i = from; i < entries.size() && i < keys.size(); i++)
        fed_[keys[i]] = {entries[i].gain, entries[i].tube, entries[i].gapless, entries[i].speed};
}

bool Session::fed_changed() const
{
    if (status_ == Status::Stopped || q_->empty() || fed_.empty() || post_.on)
        return false;
    uint32_t slot = q_->current_slot();
    int64_t prev = int64_t(q_->row_at(slot));
    for (uint32_t s : q_->follow(slot, uint32_t(fed_.size() + skipped_))) {
        uint32_t r = q_->row_at(s);
        uint32_t k = q_->key(r);
        if (k != stop_key_ && refused_.count(k))
            continue;
        auto it = fed_.find(k);
        if (it != fed_.end() && it->first != decoding_key_) {
            QueueEntry e = entry(r, prev);
            if (e.gain != it->second.gain || e.tube != it->second.tube || e.gapless != it->second.gapless ||
                e.speed != it->second.speed)
                return true;
        }
        prev = r;
    }
    return false;
}

void Session::follow_stop(uint32_t slot)
{
    if (stop_key_ && slot < q_->count())
        stop_key_ = q_->key(q_->row_at(slot));
}

void Session::play_slot(uint32_t slot, uint64_t frame, bool paused, uint32_t rate, bool postpone)
{
    guard();
    uint32_t was = q_->current_slot();
    if (!q_->select_slot(slot))
        return;
    if (slot != was)
        follow_stop(slot);
    ended_ = false;
    if ((paused && live_held()) || eng_->down()) {
        status_ = Status::Paused;
        cur_key_ = q_->key(q_->row_at(slot));
        expecting_ = false;
        pos_valid_ = false;
        start_pos_ = frame;
        start_pos_rate_ = rate;
        yielded_ = true;
        return;
    }
    if (postpone && !eng_->sole_owner() &&
        (status_ != Status::Playing || yielded_ || (decoding_key_ == cur_key_ && !eng_->fading()))) {
        bool loud = status_ == Status::Playing && !yielded_ && !eng_->paused();
        post_.on = true;
        post_.due = false;
        post_.paused = paused;
        post_.frame = frame;
        post_.rate = rate;
        post_.old_cur = held_old_ ? held_cur_ : cur_key_;
        post_.old_dec = held_old_ ? held_dec_ : decoding_key_;
        held_old_ = false;
        yielded_ = false;
        status_ = paused ? Status::Paused : Status::Playing;
        cur_key_ = decoding_key_ = q_->key(q_->row_at(slot));
        expecting_ = true;
        start_fed_ = false;
        pos_valid_ = false;
        start_pos_ = frame;
        start_pos_rate_ = rate;
        if (loud)
            eng_->quiet();
        return;
    }
    if (!paused)
        if (uint32_t owner = eng_->sole_owner())
            took_live_ = owner;
    yielded_ = false;
    if (paused && !eng_->paused())
        eng_->pause();
    status_ = paused ? Status::Paused : Status::Playing;
    feed(true, frame, rate);
    if (!paused && eng_->paused() && eng_->loss_word() == lost_seen_)
        eng_->resume();
}

void Session::lost(uint32_t word) { lost_seen_ = word; }

void Session::drop(bool stop)
{
    if (post_.on) {
        held_old_ = true;
        held_cur_ = post_.old_cur;
        held_dec_ = post_.old_dec;
    }
    post_ = {};
    if (stop)
        stop_all();
}

void Session::guard()
{
    if (!post_.on)
        return;
    drop();
    guards_++;
}

bool Session::release()
{
    if (!post_.on)
        return false;
    Postpone p = post_;
    post_ = {};
    if (q_->empty()) {
        stop_all();
        return false;
    }
    uint32_t fed = feeds_;
    play_slot(q_->current_slot(), p.frame, p.paused, p.rate, false);
    return feeds_ != fed;
}

void Session::pause()
{
    if (status_ != Status::Playing)
        return;
    eng_->pause();
    status_ = Status::Paused;
    if (post_.on)
        post_.paused = true;
}

void Session::yield()
{
    if (yielded_)
        return;
    yielded_ = true;
    if (status_ == Status::Stopped)
        return;
    start_pos_ = position();
    start_pos_rate_ = position_rate();
    pos_valid_ = false;
    expecting_ = false;
    status_ = Status::Paused;
}

void Session::park(uint32_t key)
{
    guard();
    if (status_ == Status::Stopped)
        return;
    if (q_->select_key(key))
        cur_key_ = key;
    if (status_ == Status::Playing)
        eng_->pause();
    start_pos_ = 0;
    start_pos_rate_ = 0;
    pos_valid_ = false;
    expecting_ = false;
    status_ = Status::Paused;
    yielded_ = true;
}

void Session::resume()
{
    if (eng_->down())
        return;
    if (post_.on) {
        if (post_.paused) {
            post_.paused = false;
            status_ = Status::Playing;
        }
        return;
    }
    if (yielded_) {
        play_slot(q_->current_slot(), start_pos_, false, start_pos_rate_);
        if (yielded_)
            stop_all();
        return;
    }
    if (status_ == Status::Paused) {
        if (start_hook_)
            start_hook_();
        eng_->resume();
        status_ = Status::Playing;
    } else if (status_ == Status::Stopped && !q_->empty()) {
        play_slot(q_->current_slot(), 0, false);
    }
}

void Session::toggle()
{
    if (status_ == Status::Playing)
        pause();
    else
        resume();
}

bool Session::next()
{
    int s = q_->next_slot();
    if (s < 0)
        return false;
    if (yielded_) {
        q_->select_slot(uint32_t(s));
        follow_stop(uint32_t(s));
        start_pos_ = 0;
        start_pos_rate_ = 0;
        return true;
    }
    play_slot(uint32_t(s), 0, status_ == Status::Paused, 1000);
    return true;
}

void Session::prev()
{
    int s = q_->prev_slot();
    if (s < 0) {
        seek(0);
    } else if (yielded_) {
        q_->select_slot(uint32_t(s));
        follow_stop(uint32_t(s));
        start_pos_ = 0;
        start_pos_rate_ = 0;
    } else {
        play_slot(uint32_t(s), 0, status_ == Status::Paused, 1000);
    }
}

void Session::seek(uint64_t frame, uint32_t rate)
{
    if (status_ == Status::Stopped)
        return;
    start_pos_ = frame;
    start_pos_rate_ = rate;
    if (post_.on) {
        post_.frame = frame;
        post_.rate = rate;
        return;
    }
    if (live_held())
        return;
    floor_gen_ = eng_->written_gen();
    eng_->seek_key(frame, cur_key_, rate);
    pos_valid_ = false;
}

void Session::requeue()
{
    if (status_ == Status::Stopped || live_held())
        return;
    if (q_->empty()) {
        guard();
        stop_all();
        return;
    }
    if (post_.on)
        return;
    if (q_->row_of_key(cur_key_) < 0)
        play_slot(q_->current_slot(), 0, status_ == Status::Paused, 1000);
    else if (q_->key(q_->row_at(q_->current_slot())) != cur_key_)
        feed(false, 0);
    else
        feed(false, position(), position_rate());
}

void Session::regain()
{
    if (live_held() || post_.on)
        return;
    if (status_ == Status::Paused && !q_->empty())
        play_slot(q_->current_slot(), position(), true, position_rate());
    else
        requeue();
}

void Session::respeed()
{
    if (status_ == Status::Stopped || live_held() || post_.on || q_->empty() || q_->row_of_key(cur_key_) < 0) {
        requeue();
        return;
    }
    uint64_t at = position();
    uint32_t rate = position_rate();
    if (status_ == Status::Paused) {
        play_slot(q_->current_slot(), at, true, rate);
        return;
    }
    uint32_t was = cur_speed_, slot = q_->current_slot();
    feed(false, at, rate, true);
    if (cur_speed_ == was || q_->current_slot() != slot)
        return;
    pos_valid_ = false;
    start_pos_ = at;
    start_pos_rate_ = rate;
}

void Session::stop_after(uint32_t key)
{
    if (key == stop_key_)
        return;
    stop_key_ = key;
    if (status_ == Status::Stopped || live_held() || post_.on || q_->empty() || q_->row_of_key(cur_key_) < 0)
        return;
    if (status_ == Status::Paused) {
        play_slot(q_->current_slot(), position(), true, position_rate());
        return;
    }
    feed(false, position(), position_rate());
}

void Session::stop_all()
{
    held_old_ = false;
    stop_key_ = 0;
    refused_.clear();
    if (!live_held())
        eng_->play({}, 0);
    status_ = Status::Stopped;
    yielded_ = false;
    ended_ = false;
    expecting_ = false;
    pos_valid_ = false;
    start_pos_ = 0;
    start_pos_rate_ = 0;
}

bool Session::run_stops(uint32_t run, uint32_t key)
{
    bool one = q_->repeat() == Repeat::One && key == cur_key_;
    uint32_t bound = std::max(stop_count_, q_->count());
    if (!run || run < (one ? 2u : bound))
        return false;
    q_->select_key(key);
    cur_key_ = key;
    stop_all();
    return true;
}

bool Session::handle(const EngineEvent& ev)
{
    if (ev.type == EngineEvent::Started)
        stale_started_ = false;
    if (post_.on) {
        if (ev.type == EngineEvent::Started)
            post_.due |= !eng_->stale(ev.gen) && ev.gen > floor_gen_ && ev.track != post_.old_cur;
        else if (ev.type == EngineEvent::Decoding)
            post_.due |= !eng_->stale(ev.token) && ev.track != post_.old_dec;
        else if (ev.type == EngineEvent::Ended)
            post_.due |= eng_->final_end(ev.gen);
        else if (ev.type == EngineEvent::OpenFailed)
            post_.due = true;
        return false;
    }
    if (status_ == Status::Stopped || yielded_)
        return false;
    if (ev.type == EngineEvent::Started) {
        stale_started_ = eng_->stale(ev.gen);
        if (stale_started_ || ev.gen <= floor_gen_ ||
            (expecting_ && ev.track != cur_key_ && !fed_.count(ev.track)))
            return false;
        expecting_ = false;
        pos_valid_ = true;
        stream_rate_ = ev.fmt.rate;
        pos_gen_ = ev.gen;
        pos_last_ = ev.frame;
        pos_speed_ = ev.speed;
        refused_.clear();
        if (q_->select_key(ev.track)) {
            if (ev.track != cur_key_) {
                auto it = fed_.find(ev.track);
                cur_speed_ = it != fed_.end() ? it->second.speed : speed_ ? speed_(q_->current_row()) : kStretchUnity;
            }
            cur_key_ = ev.track;
        }
        top_up();
        return true;
    } else if (ev.type == EngineEvent::Decoding) {
        decoding_key_ = ev.track;
        if (!eng_->stale(ev.token) && run_stops(ev.delay, ev.stream))
            return false;
        top_up();
    } else if (ev.type == EngineEvent::DecodeFailed || ev.type == EngineEvent::ReadFailed) {
        bool now = !eng_->stale(ev.token);
        if (now && expecting_ && ev.track == cur_key_)
            expecting_ = false;
        if (now && !ev.parks && run_stops(ev.delay, ev.stream))
            return false;
        top_up();
    } else if (ev.type == EngineEvent::OpenFailed && ev.gen && !eng_->stale(ev.gen)) {
        if (run_stops(ev.delay, ev.stream))
            return false;
        if (ev.token == 1)
            refused_.insert(ev.track);
    } else if (ev.type == EngineEvent::Ended) {
        if (!eng_->final_end(ev.gen))
            return false;
        if (stop_key_ && last_slot_ < q_->count() && q_->key(q_->row_at(last_slot_)) == stop_key_) {
            std::vector<uint32_t> nx = q_->follow(last_slot_, 1);
            if (!nx.empty() && q_->select_slot(nx[0]))
                cur_key_ = q_->key(q_->row_at(nx[0]));
            stop_key_ = 0;
            stop_hit_ = true;
            status_ = Status::Stopped;
            ended_ = nx.empty();
            pos_valid_ = false;
            start_pos_ = 0;
            start_pos_rate_ = 0;
        } else if (q_->follow(last_slot_, 1).empty()) {
            status_ = Status::Stopped;
            ended_ = true;
            pos_valid_ = false;
            start_pos_ = 0;
            start_pos_rate_ = 0;
        } else {
            top_up();
        }
    }
    return false;
}

uint32_t Session::speed() const
{
    if (!pos_valid_)
        return cur_speed_;
    PlayPos p = eng_->play_pos();
    if (p.gen == pos_gen_)
        pos_speed_ = p.speed;
    return pos_speed_;
}

uint64_t Session::position() const
{
    if (!pos_valid_)
        return start_pos_;
    PlayPos p = eng_->play_pos();
    if (p.gen == pos_gen_)
        pos_last_ = p.frame;
    return pos_last_;
}

void Session::restore(PlayState&& st, bool paused)
{
    q_->set(std::move(st.paths), int(st.index), false, st.spans);
    std::vector<Span>().swap(st.spans);
    if (!st.entry_origin.empty())
        q_->set_origins(st.origins, st.entry_origin);
    q_->set_repeat(st.repeat);
    if (st.shuffle) {
        q_->set_shuffle(true);
        q_->set_order(st.order);
    }
    q_->set_rev(st.rev);
    if (!q_->empty())
        play_slot(q_->current_slot(), st.position, paused, st.rate);
}

PlayState Session::snapshot() const
{
    PlayState st;
    for (uint32_t r = 0; r < q_->count(); r++) {
        st.paths.push_back(q_->path(r));
        st.spans.push_back(q_->span(r));
        st.entry_origin.push_back(q_->origin_index(r));
    }
    st.origins = q_->origins();
    if (q_->shuffle())
        st.order = q_->order();
    st.index = q_->current_row();
    st.position = status_ == Status::Stopped ? 0 : position();
    st.rate = status_ == Status::Stopped ? 0 : position_rate();
    st.shuffle = q_->shuffle();
    st.repeat = q_->repeat();
    st.playing = status_ == Status::Playing;
    st.rev = q_->rev();
    return st;
}

}
