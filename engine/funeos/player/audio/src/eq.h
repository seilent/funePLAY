#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace fa {

constexpr int kEqStageBands = 10;
constexpr int kEqSetBands = 2 * kEqStageBands;
constexpr int kEqMaxChannels = 2;
constexpr int kSigFrac = 27;
constexpr int kCoefFrac = 29;
constexpr int32_t kSigMax = (1 << 28) - 1;
constexpr int32_t kUnityGain = 1 << kCoefFrac;

enum class BandType : uint8_t { Off, Peak, LowShelf, HighShelf, MatchedPeak };

enum class EqOut : uint8_t { Dac, Pipe };
constexpr int kEqOuts = 2;

struct EqBand {
    BandType type = BandType::Off;
    double freq = 1000;
    double gain = 0;
    double q = 1.41;
};

struct EqProfile {
    double preamp = 0;
    EqBand bands[kEqSetBands];
    int count = kEqStageBands;
    bool auto_preamp = false;
};

bool parse_autoeq(const std::string& text, EqProfile& out, std::vector<std::string>* log);
bool load_autoeq(const char* path, EqProfile& out, std::vector<std::string>* log);

struct BiquadCoef {
    double b0, b1, b2, a1, a2;
};

struct EqPeaks {
    EqBand bands[kEqSetBands];
    double tp = 0, pp = 0;
    bool has_tp = false, has_pp = false;
    bool fits(const EqProfile& set, bool two) const;
    bool operator==(const EqPeaks& o) const;
};

struct EqStages {
    const EqProfile* correction = nullptr;
    const EqProfile* user = nullptr;
    bool two() const { return correction && user; }
};

struct EqLevel {
    double preamp = 0, peak = 0;
    bool auto_preamp = false;
};

bool design_biquad(const EqBand& band, double rate, BiquadCoef& out);
double curve_mag2(const BiquadCoef* c, int n, double w);
double eq_boost_peak(const EqProfile& p);
double eq_true_peak(const EqProfile& p);
uint32_t eq_scans();
void eq_scan_peaks(const EqProfile& set, bool two, EqPeaks& out);
EqStages eq_merge(const EqProfile* correction, const EqProfile* user, EqProfile& out);
EqLevel eq_level(const EqStages& s, double tp, double pp);
EqStages combine_eq(const EqProfile* correction, const EqProfile* user, EqProfile& out, EqPeaks* cache = nullptr);
int eq_tenths_up(double db);
bool eq_louder(const EqProfile* a, const EqProfile* b, double margin_db);

constexpr int kGraphicPoints = 127;
constexpr size_t kGraphicMinPoints = 31;
constexpr size_t kGraphicMaxPoints = 1024;
extern const double kGraphicFreqs[kGraphicPoints];

enum class EqFitEnd { Done, Cancelled, Boost };

struct EqFitStats {
    int iterations = 0, trials = 0, max_trials = 0, points = 0;
    long evals = 0;
    double rms = 0, boost = 0;
};

bool parse_graphiceq(const std::string& text, std::vector<double>& freqs, std::vector<double>& gains,
                     std::vector<std::string>* log);
void eq_response(const EqProfile& p, double rate, const double* freqs, int n, double* db);
struct EqFitOptions {
    const std::atomic<bool>* cancel = nullptr;
    int budget_ms = 2500;
    int max_iters = 200;
    std::function<void(int)> on_iteration;
};

EqFitEnd fit_graphiceq(const std::vector<double>& freqs, const std::vector<double>& gains, EqProfile& out,
                       const EqFitOptions& opt, EqFitStats* stats);

struct BiquadQ {
    int32_t k[5];
    int16_t delta;
    int16_t shift;
    uint8_t slot;
};

bool quantize_biquad(const BiquadCoef& c, BiquadQ& out, double w0);
BiquadCoef dequantize_biquad(const BiquadQ& q);

struct EqRateRow {
    uint32_t rate;
    uint32_t count;
    int32_t preamp_q;
    BiquadQ bq[kEqSetBands];
};

double eq_loudness(const EqRateRow& row, double preamp_db);

constexpr int kEqRates = 18;
extern const uint32_t kEqRateList[kEqRates];

struct EqSet {
    bool active;
    bool has_correction;
    int16_t loud_n;
    int16_t correction_loud_n;
    EqRateRow rows[kEqRates];
    EqRateRow correction[kEqRates];
};

EqSet* build_eq_set(const EqProfile* profile, const EqProfile* correction = nullptr);
const EqRateRow* eq_row(const EqSet* set, uint32_t rate, bool correction = false);
double eq_fixed(bool pipe, uint32_t rate, int dsd);
int eq_budget(bool pipe, uint32_t rate, int dsd, double load);
int32_t db_to_q(double db);

constexpr int kEqCapDsdShift = 28;
inline uint32_t eq_cap(int level, uint32_t rate, int dsd)
{
    return uint32_t(level) | rate << 2 | uint32_t(dsd) << kEqCapDsdShift;
}
inline uint32_t eq_cap_rate(uint32_t cap) { return (cap >> 2) & ((1u << (kEqCapDsdShift - 2)) - 1); }
inline int eq_cap_dsd(uint32_t cap) { return int(cap >> kEqCapDsdShift); }

struct EqState {
    int32_t s[kEqSetBands][kEqMaxChannels][5];
};

inline int32_t clamp_sig(int64_t v)
{
    if (uint64_t(v + kSigMax) > uint64_t(2 * kSigMax))
        return v < 0 ? -kSigMax : kSigMax;
    return int32_t(v);
}

void eq_reset(EqState& st);
void eq_run(const EqRateRow& row, EqState& st, int32_t* buf, uint32_t frames, uint32_t channels,
            int32_t pre = kUnityGain);
void gain_run(int32_t gain_q, int32_t* buf, uint32_t samples);
void gain_ramp(int32_t from_q, int32_t to_q, int32_t* buf, uint32_t frames, uint32_t channels);

}
