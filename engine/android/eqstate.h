#pragma once
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "../funeos/player/audio/src/eq.h"
#include "eqimport.h"
#include "wire.h"

namespace fp {

constexpr char kEqOff[] = "off";
constexpr char kEqCustom[] = "custom";
constexpr char kEqDefault[] = "default";
constexpr char kEqStateFile[] = "eqs.bin";
constexpr int kEqOutputs = 2, kEqSlots = 2 * kEqOutputs;
constexpr int kEqHeadphones = 0, kEqBluetooth = 1, kEqBtCorrection = kEqSlots - 1;

inline int eq_correction_slot(int out) { return out + kEqOutputs; }

using w::EqAnswer;
using w::EqPart;

struct EqFilter {
    fa::BandType type = fa::BandType::Peak;
    int32_t milli_hz = 1000000;
    int gain10 = 0;
    int q100 = 140;
    bool operator==(const EqFilter& o) const
    {
        return type == o.type && milli_hz == o.milli_hz && gain10 == o.gain10 && q100 == o.q100;
    }
};

struct EqCurve {
    int preamp10 = 0;
    std::vector<EqFilter> filters;
    bool operator==(const EqCurve& o) const { return preamp10 == o.preamp10 && filters == o.filters; }
};

struct EqLevels {
    int level = 0;
    uint32_t rate = 0;
    int dsd = 0;
    bool dop = false;
    int dop_trim = 0;
    bool has_peak = false;
    int peak10 = 0;
    bool has_preamp = false;
    int preamp10 = 0;
    bool has_alone = false;
    int alone_peak10 = 0;
    bool corrected = false;
};

struct EqResult {
    EqAnswer answer = EqAnswer::Done;
    std::string name;
    std::vector<std::string> log;
    std::string text;
};

struct EqSlot {
    bool on = true;
    std::string key = kEqOff;
    EqCurve custom;
    std::string origin;
    bool operator==(const EqSlot& o) const
    {
        return on == o.on && key == o.key && custom == o.custom && origin == o.origin;
    }
};

struct EqReply {
    int64_t id = 0;
    EqResult result;
};

struct EqStoreConfig {
    std::string dir;
    int cap = 0;
    std::function<void()> wake;
    std::function<EqImport(const std::string&, const std::atomic<bool>*)> fit;
    std::function<void(const fa::EqProfile&, bool, fa::EqPeaks&)> scan;
    std::function<int(int, const char*, const char*, bool)> rename_at;
};

class EqStore {
public:
    explicit EqStore(EqStoreConfig c);
    ~EqStore();
    EqStore(const EqStore&) = delete;
    EqStore& operator=(const EqStore&) = delete;

    void load();
    bool on(int s) const { return slots_[size_t(s)].on; }
    const std::string& key(int s) const { return slots_[size_t(s)].key; }
    std::string origin(int s) const;
    std::vector<std::string> presets() const;
    bool missing(int s) const;
    const EqCurve* shown(int s) const;
    std::unique_ptr<fa::EqSet> make_set(int out) const;
    uint32_t generation(int out) const { return outs_[size_t(out)].gen; }
    const EqLevels& levels(int out) const { return outs_[size_t(out)].levels; }
    const std::string& headset() const { return headset_; }
    const std::string& headset_name() const { return headset_name_; }
    uint32_t target() const { return target_; }
    bool following() const { return follow_; }
    const std::string& default_key() const { return bt_default().key; }
    int fit_from() const { return fitting_ ? fit_from_ : -1; }
    const std::string& fit_name() const { return fit_name_; }

    EqResult set_on(int s, bool on, int64_t now);
    EqResult pick(int s, const std::string& key, int64_t now);
    EqResult set_preamp(int s, int preamp10, int64_t now);
    EqResult set_filter(int s, int index, EqPart part, int value, int64_t now);
    EqResult add_filter(int s, const EqFilter& f, int64_t now);
    EqResult remove_filter(int s, int64_t now);
    EqResult save_preset(int s, int64_t now);
    EqResult reset_custom(int s, int64_t now);
    EqResult delete_preset(const std::string& key, int64_t now);
    EqResult update_preset(int s, const std::string& name, int64_t now);
    EqResult rename_preset(const std::string& key, const std::string& name, int64_t now);
    void mark(int s, int64_t id);
    EqResult restore(int s, int64_t id, int64_t now);
    EqResult export_text(const std::string& key) const;
    bool import(int64_t id, int s, const std::string& name, const std::string& text, int64_t now, EqResult& r);
    bool set_output(int out, uint32_t cap, bool dop_now, int dsd, int trim);
    void set_headset(const std::string& key, const std::string& name);
    std::vector<std::string> headsets() const;
    void forget_headset(const std::string& key, int64_t now);

    bool land(int64_t now);
    bool take_reply(EqReply& out);
    int64_t due() const;
    bool tick(int64_t now);
    void flush();
    void stop();

private:
    struct Preset {
        std::string name;
        EqCurve curve;
    };

    struct Undo {
        std::array<EqSlot, kEqSlots> slots;
        std::vector<Preset> presets;
        EqSlot bt_default;
        std::map<std::string, EqSlot> owns;
    };

    struct Mark {
        int64_t id = 0;
        EqSlot slot;
        uint32_t target = 0;
        bool follow = false;
    };

    enum Stage { kUser, kCorrection, kStages };

    struct Want {
        bool stage[kStages] = {false, false};
        fa::EqProfile curve[kStages];
    };

    enum Kind { kPair, kAlone, kSet, kKinds };

    struct ScanJob {
        bool want = false;
        uint32_t gen = 0;
        fa::EqProfile set;
        Want from;
    };

    struct ScanDone {
        bool done = false;
        uint32_t gen = 0;
        Want from;
        fa::EqPeaks peaks;
    };

    struct Out {
        Want want;
        uint32_t want_gen = 0, applied_gen = 0, gen = 0;
        bool has_set = false, two = false;
        fa::EqProfile set, alone;
        fa::EqPeaks pair, alone_peaks;
        EqLevels levels;
    };

    const Preset* find(const std::string& name) const;
    const Preset* named(const std::string& name) const;
    bool full() const;
    bool taken(const std::string& name) const;
    std::string next_name() const;
    std::string import_name(const std::string& base) const;
    std::string preset_path(const std::string& name) const;
    bool unsaved(const EqCurve& c) const;
    void add(const std::string& name, const EqCurve& c);
    bool write_preset(const std::string& name, const EqCurve& c) const;
    Undo point() const;
    void undo(Undo u);
    EqCurve* editable(int s, EqResult& r);
    void adopt(int s, const std::string& name, const EqCurve& c, int64_t now, EqResult& r);
    void fitted(const EqImport& got, int64_t now);
    void changed(int s, int64_t now);
    void refresh(bool here = false);
    bool fits(int out, const Want& w) const;
    void apply(int out, const Want& w, uint32_t gen);
    void queue(int out, Kind k, uint32_t gen, const fa::EqProfile& set, const Want& w);
    const EqSlot& bt_default() const { return headset_.empty() ? slots_[kEqBtCorrection] : bt_default_; }
    EqResult pick_default(int64_t now);
    void unfork(int64_t now);
    bool write_state() const;
    void start_worker();
    void end_worker();
    void run();

    EqStoreConfig c_;
    std::array<EqSlot, kEqSlots> slots_;
    std::array<Mark, kEqSlots> marks_;
    std::vector<Preset> presets_;
    bool wanted_on_[kEqSlots] = {};
    EqCurve wanted_[kEqSlots];
    std::array<Out, kEqOutputs> outs_;
    EqSlot bt_default_;
    std::map<std::string, EqSlot> owns_;
    std::string headset_, headset_name_;
    bool follow_ = false;
    uint32_t target_ = 0;
    bool dirty_ = false, stuck_ = false;
    int64_t changed_ = 0;
    bool fitting_ = false;
    int64_t fit_id_ = 0;
    int fit_slot_ = kEqHeadphones, fit_from_ = kEqHeadphones;
    std::string fit_name_, fit_key_;
    bool owed_ = false;
    EqReply reply_;

    std::thread th_;
    std::mutex mu_;
    std::condition_variable cv_;
    bool quit_ = false, fit_want_ = false, fit_done_ = false;
    std::string fit_text_;
    EqImport fit_got_;
    ScanJob jobs_[kEqOutputs][kKinds];
    ScanDone dones_[kEqOutputs][kKinds];
    std::atomic<bool> cancel_{false};
};

}
