#include "eq.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../../board/board.h"
#include "dsdrate.h"

namespace fa {

const uint32_t kEqRateList[kEqRates] = {8000,  11025, 12000,  16000,  22050,  24000,  32000,  44100,  48000,
                                        64000, 88200, 96000,  176400, 192000, 352800, 384000, 705600, 768000};

static std::string lower(std::string s)
{
    for (char& c : s)
        c = char(tolower((unsigned char)c));
    return s;
}

static std::vector<std::string> tokens(const std::string& line)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : line) {
        if (isspace((unsigned char)c) || c == ':') {
            if (!cur.empty())
                out.push_back(lower(cur));
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty())
        out.push_back(lower(cur));
    return out;
}

static bool number(const std::string& s, double& v)
{
    if (s.empty())
        return false;
    char* end = nullptr;
    v = strtod(s.c_str(), &end);
    return end && *end == 0 && std::isfinite(v);
}

static double clampv(double v, double lo, double hi, const char* what, bool& logged, std::vector<std::string>* log)
{
    double c = std::min(hi, std::max(lo, v));
    if (c != v && !logged) {
        logged = true;
        if (log) {
            char b[96];
            snprintf(b, sizeof b, "%s %g clamped to %g", what, v, c);
            log->push_back(b);
        }
    }
    return c;
}

static bool parse_filter(const std::vector<std::string>& t, EqBand& b)
{
    if (t.size() < 3 || t[0] != "filter")
        return false;
    double n;
    if (!number(t[1], n))
        return false;
    if (t[2] == "off") {
        b = EqBand{};
        return true;
    }
    if (t[2] != "on" || t.size() != 12)
        return false;
    const std::string& ty = t[3];
    if (ty == "pk")
        b.type = BandType::Peak;
    else if (ty == "lsc" || ty == "ls")
        b.type = BandType::LowShelf;
    else if (ty == "hsc" || ty == "hs")
        b.type = BandType::HighShelf;
    else
        return false;
    if (t[4] != "fc" || t[6] != "hz" || t[7] != "gain" || t[9] != "db" || t[10] != "q")
        return false;
    return number(t[5], b.freq) && number(t[8], b.gain) && number(t[11], b.q);
}

bool parse_autoeq(const std::string& text, EqProfile& out, std::vector<std::string>* log)
{
    out = EqProfile{};
    bool have_preamp = false;
    double preamp = 0;
    int nfilters = 0;
    int dropped = 0;
    bool lg_gain = false, lg_freq = false, lg_q = false, lg_pre = false;
    size_t pos = 0;
    int lineno = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        if (nl == std::string::npos)
            nl = text.size();
        std::string line = text.substr(pos, nl - pos);
        pos = nl + 1;
        lineno++;
        std::vector<std::string> t = tokens(line);
        if (t.empty())
            continue;
        if (t[0] == "preamp") {
            double v;
            if (t.size() == 3 && number(t[1], v) && t[2] == "db") {
                preamp = v;
                have_preamp = true;
                continue;
            }
        } else if (t[0] == "filter") {
            EqBand b;
            if (parse_filter(t, b)) {
                if (nfilters >= kEqStageBands) {
                    dropped++;
                    continue;
                }
                if (b.type != BandType::Off) {
                    b.gain = clampv(b.gain, -24, 12, "gain", lg_gain, log);
                    b.freq = clampv(b.freq, 20, 20000, "freq", lg_freq, log);
                    b.q = clampv(b.q, 0.1, 10, "q", lg_q, log);
                }
                out.bands[nfilters++] = b;
                continue;
            }
        }
        if (log) {
            char b[64];
            snprintf(b, sizeof b, "line %d skipped", lineno);
            log->push_back(b);
        }
    }
    if (dropped && log) {
        char b[64];
        snprintf(b, sizeof b, "%d filters past %d dropped", dropped, kEqStageBands);
        log->push_back(b);
    }
    if (nfilters == 0) {
        if (log)
            log->push_back("no valid filters");
        return false;
    }
    out.count = nfilters;
    out.auto_preamp = !have_preamp;
    if (have_preamp) {
        out.preamp = clampv(preamp, -24, 0, "preamp", lg_pre, log);
    } else {
        double sum = 0;
        for (int i = 0; i < nfilters; i++)
            if (out.bands[i].type != BandType::Off && out.bands[i].gain > 0)
                sum += out.bands[i].gain;
        out.preamp = sum > 0 ? std::max(-24.0, -sum) : 0;
    }
    return true;
}

bool load_autoeq(const char* path, EqProfile& out, std::vector<std::string>* log)
{
    FILE* f = fopen(path, "rb");
    if (!f) {
        if (log)
            log->push_back(std::string("cannot open ") + path);
        return false;
    }
    std::string text;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0 && text.size() < (1u << 20))
        text.append(buf, n);
    fclose(f);
    return parse_autoeq(text, out, log);
}

bool design_biquad(const EqBand& band, double rate, BiquadCoef& c)
{
    if (band.type == BandType::Off || band.gain == 0 || band.freq >= 0.49 * rate || band.q <= 0)
        return false;
    const double pi = 3.14159265358979323846;
    double A = pow(10.0, band.gain / 40.0);
    double w0 = 2 * pi * band.freq / rate;
    double cw = cos(w0), sw = sin(w0);
    double alpha = sw / (2 * band.q);
    double b0, b1, b2, a0, a1, a2;
    if (band.type == BandType::MatchedPeak) {
        double g = A * A, z = 1 / (2 * band.q * A);
        double r = z <= 1 ? cos(sqrt(1 - z * z) * w0) : cosh(sqrt(z * z - 1) * w0);
        a1 = -2 * exp(-z * w0) * r;
        a2 = exp(-2 * z * w0);
        double A0 = (1 + a1 + a2) * (1 + a1 + a2), A1 = (1 - a1 + a2) * (1 - a1 + a2), A2 = -4 * a2;
        double p1 = sin(w0 / 2) * sin(w0 / 2), p0 = 1 - p1, p2 = 4 * p0 * p1;
        double R1 = (A0 * p0 + A1 * p1 + A2 * p2) * g * g, R2 = (-A0 + A1 + 4 * (p0 - p1) * A2) * g * g;
        double B0 = A0, B2 = (R1 - R2 * p1 - B0) / (4 * p1 * p1), B1 = R2 + B0 + 4 * (p1 - p0) * B2;
        double W = (sqrt(B0) + sqrt(std::max(B1, 0.0))) / 2;
        if (B1 < 0 || W * W + B2 < 0)
            return false;
        b0 = (W + sqrt(W * W + B2)) / 2;
        b1 = (sqrt(B0) - sqrt(B1)) / 2;
        b2 = -B2 / (4 * b0);
        c = BiquadCoef{b0, b1, b2, a1, a2};
        return true;
    }
    if (band.type == BandType::Peak) {
        b0 = 1 + alpha * A;
        b1 = -2 * cw;
        b2 = 1 - alpha * A;
        a0 = 1 + alpha / A;
        a1 = -2 * cw;
        a2 = 1 - alpha / A;
    } else {
        double sa = 2 * sqrt(A) * alpha;
        if (band.type == BandType::LowShelf) {
            b0 = A * ((A + 1) - (A - 1) * cw + sa);
            b1 = 2 * A * ((A - 1) - (A + 1) * cw);
            b2 = A * ((A + 1) - (A - 1) * cw - sa);
            a0 = (A + 1) + (A - 1) * cw + sa;
            a1 = -2 * ((A - 1) + (A + 1) * cw);
            a2 = (A + 1) + (A - 1) * cw - sa;
        } else {
            b0 = A * ((A + 1) + (A - 1) * cw + sa);
            b1 = -2 * A * ((A - 1) + (A + 1) * cw);
            b2 = A * ((A + 1) + (A - 1) * cw - sa);
            a0 = (A + 1) - (A - 1) * cw + sa;
            a1 = 2 * ((A - 1) - (A + 1) * cw);
            a2 = (A + 1) - (A - 1) * cw - sa;
        }
    }
    c.b0 = b0 / a0;
    c.b1 = b1 / a0;
    c.b2 = b2 / a0;
    c.a1 = a1 / a0;
    c.a2 = a2 / a0;
    return true;
}

static int32_t qv(double v, int frac)
{
    double r = std::nearbyint(ldexp(v, frac));
    if (r >= 2147483647.0)
        return INT32_MAX;
    if (r <= -2147483648.0)
        return INT32_MIN;
    return int32_t(r);
}

static const int kShifts[] = {16, 12, 8, 4, 0, -1, -2};

static double mag2(const BiquadCoef& c, double cr, double ci, double c2r, double c2i)
{
    double nr = c.b0 + c.b1 * cr + c.b2 * c2r, ni = c.b1 * ci + c.b2 * c2i;
    double dr = 1 + c.a1 * cr + c.a2 * c2r, di = c.a1 * ci + c.a2 * c2i;
    return (nr * nr + ni * ni) / (dr * dr + di * di);
}

static double mag(const BiquadCoef& c, double w) { return sqrt(mag2(c, cos(w), -sin(w), cos(2 * w), -sin(2 * w))); }

static double curve_mag2(const BiquadCoef* c, int n, double cr, double sn)
{
    double m = 1;
    for (int k = 0; k < n; k++)
        m *= mag2(c[k], cr, -sn, 2 * cr * cr - 1, -2 * sn * cr);
    return m;
}

double curve_mag2(const BiquadCoef* c, int n, double w) { return curve_mag2(c, n, cos(w), sin(w)); }

constexpr int kLoudPoints = 240;
constexpr uint32_t kLoudRate = 352800;

struct LoudTable {
    double w[kLoudPoints], cr[kLoudPoints], sn[kLoudPoints];
    double sum = 0;
};

static LoudTable make_loud_table()
{
    const double pi = 3.14159265358979323846;
    const BiquadCoef k[2] = {
        {1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585},
        {1, -2, 1, -1.99004745483398, 0.99007225036621}};
    LoudTable t;
    for (int i = 0; i < kLoudPoints; i++) {
        double f = 20 * pow(1000.0, (i + 0.5) / kLoudPoints), w = 2 * pi * f / kLoudRate;
        t.w[i] = curve_mag2(k, 2, 2 * pi * f / 48000);
        t.cr[i] = cos(w);
        t.sn[i] = sin(w);
        t.sum += t.w[i];
    }
    return t;
}

static std::atomic<uint32_t> g_scans{0};

static double peak_db(const EqProfile& p, bool boosts)
{
    const double pi = 3.14159265358979323846;
    g_scans++;
    double base = boosts ? 1 : 0, peak = base;
    for (uint32_t rate : kEqRateList) {
        BiquadCoef c[kEqSetBands];
        double centre[kEqSetBands];
        int n = 0;
        for (const EqBand& b : p.bands)
            if ((boosts ? b.gain > 0 : b.gain != 0) && design_biquad(b, rate, c[n]))
                centre[n++] = 2 * pi * b.freq / rate;
        if (!n)
            continue;
        auto at = [&](double w) { return curve_mag2(c, n, w); };
        double lo = 2 * pi * 10 / rate;
        int steps = int(ceil(24 * log2(pi / lo)));
        double ratio = pow(pi / lo, 1.0 / steps), best = base, bw = 0, w = lo;
        for (int i = 0; i <= steps; i++, w *= ratio) {
            double m = at(std::min(w, pi));
            if (m > best) {
                best = m;
                bw = w;
            }
        }
        for (int k = 0; k < n; k++)
            best = std::max(best, at(centre[k]));
        if (bw > 0) {
            double a = bw / ratio, b = std::min(bw * ratio, pi);
            for (int i = 0; i < 40; i++) {
                double m1 = a + (b - a) * 0.381966, m2 = b - (b - a) * 0.381966;
                if (at(m1) < at(m2))
                    a = m1;
                else
                    b = m2;
            }
            best = std::max(best, at((a + b) / 2));
        }
        peak = std::max(peak, best);
    }
    return peak > 0 ? 10 * log10(peak) : 0;
}

double eq_boost_peak(const EqProfile& p) { return peak_db(p, true); }

double eq_true_peak(const EqProfile& p) { return peak_db(p, false); }

uint32_t eq_scans() { return g_scans.load(); }

static bool same_band(const EqBand& a, const EqBand& b)
{
    return a.type == b.type && (a.type == BandType::Off || (a.freq == b.freq && a.gain == b.gain && a.q == b.q));
}

bool EqPeaks::fits(const EqProfile& set, bool two) const
{
    if (!has_tp || (two && !has_pp))
        return false;
    for (int i = 0; i < kEqSetBands; i++)
        if (!same_band(bands[i], set.bands[i]))
            return false;
    return true;
}

bool EqPeaks::operator==(const EqPeaks& o) const
{
    if (has_tp != o.has_tp || has_pp != o.has_pp || tp != o.tp || pp != o.pp)
        return false;
    for (int i = 0; i < kEqSetBands; i++)
        if (!same_band(bands[i], o.bands[i]))
            return false;
    return true;
}

void eq_scan_peaks(const EqProfile& set, bool two, EqPeaks& out)
{
    std::copy(set.bands, set.bands + kEqSetBands, out.bands);
    out.tp = eq_true_peak(set);
    out.pp = two ? eq_boost_peak(set) : 0;
    out.has_tp = true;
    out.has_pp = two;
}

static double cut_tenth(double db) { return -ceil(std::max(0.0, db) * 10 - 1e-9) / 10; }

static bool eq_idle(const EqProfile* p)
{
    if (!p || (!p->auto_preamp && p->preamp != 0))
        return false;
    for (int i = 0; i < p->count && i < kEqStageBands; i++)
        if (p->bands[i].type != BandType::Off && p->bands[i].gain != 0 && p->bands[i].q > 0)
            return false;
    return true;
}

EqStages eq_merge(const EqProfile* correction, const EqProfile* user, EqProfile& out)
{
    EqStages s{eq_idle(correction) ? nullptr : correction, eq_idle(user) ? nullptr : user};
    out = EqProfile();
    out.count = kEqSetBands;
    for (int i = 0; s.correction && i < s.correction->count && i < kEqStageBands; i++)
        out.bands[i] = s.correction->bands[i];
    for (int i = 0; s.user && i < s.user->count && i < kEqStageBands; i++)
        out.bands[kEqStageBands + i] = s.user->bands[i];
    return s;
}

EqLevel eq_level(const EqStages& s, double tp, double pp)
{
    EqLevel v;
    if (!s.two()) {
        const EqProfile* one = s.correction ? s.correction : s.user;
        v.preamp = one ? one->preamp : 0;
        v.auto_preamp = one && one->auto_preamp;
    } else if (s.correction->auto_preamp && s.user->auto_preamp) {
        v.preamp = pp > 0 ? cut_tenth(std::max(tp, pp - 6.02) + 0.1) : 0;
        v.auto_preamp = true;
    } else {
        double pre = s.correction->preamp + s.user->preamp;
        v.preamp = pre + cut_tenth(std::max({0.0, tp + pre, pp + pre - 6.02}));
    }
    v.peak = v.preamp + tp;
    return v;
}

EqStages combine_eq(const EqProfile* correction, const EqProfile* user, EqProfile& out, EqPeaks* cache)
{
    EqStages s = eq_merge(correction, user, out);
    EqPeaks scan;
    EqPeaks& pk = cache ? *cache : scan;
    if (s.two() && !pk.fits(out, true))
        eq_scan_peaks(out, true, pk);
    EqLevel v = eq_level(s, s.two() ? pk.tp : 0, s.two() ? pk.pp : 0);
    out.preamp = v.preamp;
    out.auto_preamp = v.auto_preamp;
    return s;
}

int eq_tenths_up(double db) { return int(ceil(db * 10 - 1e-9)); }

static double response_db(const EqProfile* p, uint32_t rate, double w)
{
    if (!p)
        return 0;
    BiquadCoef c[kEqSetBands];
    int n = 0;
    for (int i = 0; i < p->count && i < kEqSetBands; i++)
        if (p->bands[i].type != BandType::Off && design_biquad(p->bands[i], rate, c[n]))
            n++;
    return p->preamp + 10 * log10(curve_mag2(c, n, w));
}

bool eq_louder(const EqProfile* a, const EqProfile* b, double margin_db)
{
    const double pi = 3.14159265358979323846;
    for (uint32_t rate : kEqRateList) {
        std::vector<double> ws;
        double lo = 2 * pi * 10 / rate;
        int steps = int(ceil(24 * log2(pi / lo)));
        double ratio = pow(pi / lo, 1.0 / steps), w = lo;
        for (int i = 0; i <= steps; i++, w *= ratio)
            ws.push_back(std::min(w, pi));
        for (const EqProfile* p : {a, b})
            for (int i = 0; p && i < p->count && i < kEqSetBands; i++)
                if (p->bands[i].type != BandType::Off && p->bands[i].freq < rate / 2.0)
                    ws.push_back(2 * pi * p->bands[i].freq / rate);
        for (double x : ws)
            if (response_db(a, rate, x) > response_db(b, rate, x) + margin_db)
                return true;
    }
    return false;
}

static bool direct_ok(const BiquadCoef& c, const BiquadCoef& d, double w0)
{
    const double ws[] = {w0, w0 / 2, w0 * 2, w0 / 8, 1e-3, 1.0, 2.0};
    for (double w : ws) {
        if (w <= 0 || w >= 3.1)
            continue;
        if (fabs(20 * log10(mag(d, w) / mag(c, w))) > 0.001)
            return false;
    }
    return true;
}

bool quantize_biquad(const BiquadCoef& c, BiquadQ& q, double w0)
{
    double md = std::max({fabs(c.b0), fabs(c.b1), fabs(c.b2), fabs(c.a1), fabs(c.a2)});
    for (int f = kCoefFrac; f >= kCoefFrac - 1; f--) {
        if (md >= ldexp(1.0, 31 - f) * (1 - 1e-9))
            continue;
        BiquadQ t{{qv(c.b0, f), qv(c.b1, f), qv(c.b2, f), qv(c.a1, f), qv(c.a2, f)}, 0, int16_t(f), 0};
        if (direct_ok(c, dequantize_biquad(t), w0)) {
            q = t;
            return true;
        }
        break;
    }
    double c1 = c.b1 + 2 * c.b0;
    double c0 = c.b0 + c.b1 + c.b2;
    double d1 = c.a1 + 2;
    double d0 = 1 + c.a1 + c.a2;
    double m = std::max({fabs(c1), fabs(c0), fabs(d1), fabs(d0)});
    if (fabs(c.b0) > 4)
        return false;
    for (int sh : kShifts) {
        if (m < ldexp(1.0, 2 - sh) * (1 - 1e-9)) {
            int fs = kCoefFrac + sh;
            q = BiquadQ{{qv(c.b0, kCoefFrac), qv(c1, fs), qv(c0, fs), qv(d1, fs), qv(d0, fs)}, 1, int16_t(sh), 0};
            return true;
        }
    }
    return false;
}

BiquadCoef dequantize_biquad(const BiquadQ& q)
{
    if (!q.delta) {
        int f = q.shift;
        return BiquadCoef{ldexp(q.k[0], -f), ldexp(q.k[1], -f), ldexp(q.k[2], -f), ldexp(q.k[3], -f),
                          ldexp(q.k[4], -f)};
    }
    int fs = kCoefFrac + q.shift;
    double b0 = ldexp(q.k[0], -kCoefFrac);
    double c1 = ldexp(q.k[1], -fs);
    double c0 = ldexp(q.k[2], -fs);
    double d1 = ldexp(q.k[3], -fs);
    double d0 = ldexp(q.k[4], -fs);
    double b1 = c1 - 2 * b0;
    double a1 = d1 - 2;
    return BiquadCoef{b0, b1, c0 - c1 + b0, a1, d0 - d1 + 1};
}

int32_t db_to_q(double db)
{
    double g = pow(10.0, db / 20.0) * double(1u << kCoefFrac);
    if (g >= 2147483647.0)
        return 2147483647;
    return int32_t(lrint(g));
}

double eq_loudness(const EqRateRow& row, double preamp_db)
{
    if (row.rate != kLoudRate)
        return preamp_db;
    static const LoudTable kLoud = make_loud_table();
    BiquadCoef c[kEqSetBands];
    for (uint32_t i = 0; i < row.count; i++)
        c[i] = dequantize_biquad(row.bq[i]);
    double s = 0;
    for (int k = 0; k < kLoudPoints; k++)
        s += kLoud.w[k] * curve_mag2(c, int(row.count), kLoud.cr[k], kLoud.sn[k]);
    double l = preamp_db + 10 * log10(s / kLoud.sum);
    return std::isfinite(l) ? l : preamp_db;
}

static bool build_rows(const EqProfile* p, EqRateRow* rows, int16_t& loud_n)
{
    bool active = false;
    int32_t pre = p && p->preamp != 0 ? db_to_q(p->preamp) : 1 << kCoefFrac;
    for (int r = 0; r < kEqRates; r++) {
        EqRateRow& row = rows[r];
        row.rate = kEqRateList[r];
        row.count = 0;
        row.preamp_q = pre;
        if (!p)
            continue;
        for (int i = 0; i < kEqSetBands; i++) {
            const EqBand& b = p->bands[i];
            BiquadCoef c;
            BiquadQ q;
            if (design_biquad(b, row.rate, c) && quantize_biquad(c, q, 2 * 3.14159265358979323846 * b.freq / row.rate)) {
                q.slot = uint8_t(i);
                row.bq[row.count++] = q;
            }
        }
        if (row.count)
            active = true;
    }
    const EqRateRow* lr = std::find_if(rows, rows + kEqRates, [](const EqRateRow& r) { return r.rate == kLoudRate; });
    loud_n = p ? int16_t(lround(std::clamp(-2 * eq_loudness(*lr, p->preamp), -510.0, 510.0))) : 0;
    return active || pre != (1 << kCoefFrac);
}

EqSet* build_eq_set(const EqProfile* p, const EqProfile* correction)
{
    EqSet* s = new EqSet();
    s->active = build_rows(p, s->rows, s->loud_n);
    s->has_correction = correction != nullptr;
    build_rows(correction, s->correction, s->correction_loud_n);
    return s;
}

const EqRateRow* eq_row(const EqSet* set, uint32_t rate, bool correction)
{
    if (!set || (correction && !set->has_correction))
        return nullptr;
    for (const EqRateRow& r : correction ? set->correction : set->rows)
        if (r.rate == rate)
            return &r;
    return nullptr;
}

double eq_fixed(bool pipe, uint32_t rate, int dsd)
{
    const fd::board::EqCost& c = fd::board::kEqCost;
    const double at[5] = {44100, 96000, 192000, 352800, 384000};
    auto curve = [&](const double* v) {
        if (rate <= at[0])
            return v[0];
        for (int i = 1; i < 5; i++)
            if (rate <= at[i])
                return v[i - 1] + (v[i] - v[i - 1]) * (rate - at[i - 1]) / (at[i] - at[i - 1]);
        return v[4] * rate / at[4];
    };
    double dec = dsd ? c.dsd[std::min(dsd, 4) - 1] * rate / kDsdOut441 : c.pcm * rate / 1000;
    return dec + curve(c.out) + (pipe ? curve(c.pipe) + c.ldac : 0);
}

int eq_budget(bool pipe, uint32_t rate, int dsd, double load)
{
    const fd::board::EqCost& c = fd::board::kEqCost;
    double room = c.budget - eq_fixed(pipe, rate, dsd) - load;
    if (room <= 0)
        return 0;
    return std::min(kEqSetBands, int(room / (c.band * rate / 1000)));
}

void eq_reset(EqState& st)
{
    memset(&st, 0, sizeof st);
}

template <int F>
__attribute__((noinline)) static void direct_run(const BiquadQ& q, int32_t* st, int32_t* p, uint32_t frames, uint32_t stride)
{
    constexpr uint32_t mask = (uint32_t(1) << F) - 1;
    const int32_t b0 = q.k[0], b1 = q.k[1], b2 = q.k[2], a1 = q.k[3], a2 = q.k[4];
    int32_t x1 = st[0], x2 = st[1], y1 = st[2], y2 = st[3];
    uint32_t err = uint32_t(st[4]);
    for (uint32_t i = 0; i < frames; i++, p += stride) {
        int32_t x = *p;
        int64_t t = err;
        t += int64_t(b0) * x;
        t += int64_t(b1) * x1;
        t += int64_t(b2) * x2;
        t -= int64_t(a1) * y1;
        t -= int64_t(a2) * y2;
        err = uint32_t(t) & mask;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = clamp_sig(t >> F);
        *p = y1;
    }
    st[0] = x1;
    st[1] = x2;
    st[2] = y1;
    st[3] = y2;
    st[4] = int32_t(err);
}

template <int S>
__attribute__((noinline)) static void delta_run(const BiquadQ& q, int32_t* st, int32_t* p, uint32_t frames, uint32_t stride)
{
    constexpr int F = S < 0 ? kCoefFrac + S : kCoefFrac;
    constexpr int R = S < 0 ? 0 : S;
    constexpr int L = S < 0 ? -S : 0;
    constexpr uint32_t mask = (uint32_t(1) << F) - 1;
    const int32_t b0 = q.k[0], c1 = q.k[1], c0 = q.k[2], d1 = q.k[3], d0 = q.k[4];
    int32_t x1 = st[0], x2 = st[1], y1 = st[2], y2 = st[3];
    uint32_t err = uint32_t(st[4]);
    for (uint32_t i = 0; i < frames; i++, p += stride) {
        int32_t x = *p;
        int64_t a = int64_t(c1) * (x1 - x2);
        a += int64_t(c0) * x2;
        a -= int64_t(d1) * (y1 - y2);
        a -= int64_t(d0) * y2;
        int64_t m = int64_t(b0) * (x - 2 * x1 + x2);
        int64_t t = (S < 0 ? (m >> L) + a : m + (a >> R)) + err;
        err = uint32_t(t) & mask;
        int32_t base = 2 * y1 - y2;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = clamp_sig((t >> F) + base);
        *p = y1;
    }
    st[0] = x1;
    st[1] = x2;
    st[2] = y1;
    st[3] = y2;
    st[4] = int32_t(err);
}

template <int F, bool P>
__attribute__((noinline)) static void direct_run(const BiquadQ& q, int32_t* sl, int32_t* sr, int32_t* p, uint32_t frames,
                                                 int32_t pre)
{
    constexpr uint32_t mask = (uint32_t(1) << F) - 1;
    const int32_t b0 = q.k[0], b1 = q.k[1], b2 = q.k[2], a1 = q.k[3], a2 = q.k[4];
    int32_t lx1 = sl[0], lx2 = sl[1], ly1 = sl[2], ly2 = sl[3];
    int32_t rx1 = sr[0], rx2 = sr[1], ry1 = sr[2], ry2 = sr[3];
    uint32_t lerr = uint32_t(sl[4]), rerr = uint32_t(sr[4]);
    for (uint32_t i = 0; i < frames; i++, p += 2) {
        int32_t xl = p[0], xr = p[1];
        if (P) {
            xl = clamp_sig((int64_t(xl) * pre) >> kCoefFrac);
            xr = clamp_sig((int64_t(xr) * pre) >> kCoefFrac);
        }
        int64_t tl = lerr;
        tl += int64_t(b0) * xl;
        tl += int64_t(b1) * lx1;
        tl += int64_t(b2) * lx2;
        tl -= int64_t(a1) * ly1;
        tl -= int64_t(a2) * ly2;
        int64_t tr = rerr;
        tr += int64_t(b0) * xr;
        tr += int64_t(b1) * rx1;
        tr += int64_t(b2) * rx2;
        tr -= int64_t(a1) * ry1;
        tr -= int64_t(a2) * ry2;
        lerr = uint32_t(tl) & mask;
        rerr = uint32_t(tr) & mask;
        lx2 = lx1;
        lx1 = xl;
        ly2 = ly1;
        ly1 = clamp_sig(tl >> F);
        rx2 = rx1;
        rx1 = xr;
        ry2 = ry1;
        ry1 = clamp_sig(tr >> F);
        p[0] = ly1;
        p[1] = ry1;
    }
    sl[0] = lx1;
    sl[1] = lx2;
    sl[2] = ly1;
    sl[3] = ly2;
    sl[4] = int32_t(lerr);
    sr[0] = rx1;
    sr[1] = rx2;
    sr[2] = ry1;
    sr[3] = ry2;
    sr[4] = int32_t(rerr);
}

template <int S, bool P>
__attribute__((noinline)) static void delta_run(const BiquadQ& q, int32_t* sl, int32_t* sr, int32_t* p, uint32_t frames,
                                                int32_t pre)
{
    constexpr int F = S < 0 ? kCoefFrac + S : kCoefFrac;
    constexpr int R = S < 0 ? 0 : S;
    constexpr int L = S < 0 ? -S : 0;
    constexpr uint32_t mask = (uint32_t(1) << F) - 1;
    const int32_t b0 = q.k[0], c1 = q.k[1], c0 = q.k[2], d1 = q.k[3], d0 = q.k[4];
    int32_t lx1 = sl[0], lx2 = sl[1], ly1 = sl[2], ly2 = sl[3];
    int32_t rx1 = sr[0], rx2 = sr[1], ry1 = sr[2], ry2 = sr[3];
    uint32_t lerr = uint32_t(sl[4]), rerr = uint32_t(sr[4]);
    for (uint32_t i = 0; i < frames; i++, p += 2) {
        int32_t xl = p[0], xr = p[1];
        if (P) {
            xl = clamp_sig((int64_t(xl) * pre) >> kCoefFrac);
            xr = clamp_sig((int64_t(xr) * pre) >> kCoefFrac);
        }
        int64_t al = int64_t(c1) * (lx1 - lx2);
        al += int64_t(c0) * lx2;
        al -= int64_t(d1) * (ly1 - ly2);
        al -= int64_t(d0) * ly2;
        int64_t ml = int64_t(b0) * (xl - 2 * lx1 + lx2);
        int64_t tl = (S < 0 ? (ml >> L) + al : ml + (al >> R)) + lerr;
        int64_t ar = int64_t(c1) * (rx1 - rx2);
        ar += int64_t(c0) * rx2;
        ar -= int64_t(d1) * (ry1 - ry2);
        ar -= int64_t(d0) * ry2;
        int64_t mr = int64_t(b0) * (xr - 2 * rx1 + rx2);
        int64_t tr = (S < 0 ? (mr >> L) + ar : mr + (ar >> R)) + rerr;
        lerr = uint32_t(tl) & mask;
        rerr = uint32_t(tr) & mask;
        int32_t lbase = 2 * ly1 - ly2;
        int32_t rbase = 2 * ry1 - ry2;
        lx2 = lx1;
        lx1 = xl;
        ly2 = ly1;
        ly1 = clamp_sig((tl >> F) + lbase);
        rx2 = rx1;
        rx1 = xr;
        ry2 = ry1;
        ry1 = clamp_sig((tr >> F) + rbase);
        p[0] = ly1;
        p[1] = ry1;
    }
    sl[0] = lx1;
    sl[1] = lx2;
    sl[2] = ly1;
    sl[3] = ly2;
    sl[4] = int32_t(lerr);
    sr[0] = rx1;
    sr[1] = rx2;
    sr[2] = ry1;
    sr[3] = ry2;
    sr[4] = int32_t(rerr);
}

void eq_run(const EqRateRow& row, EqState& st, int32_t* buf, uint32_t frames, uint32_t channels, int32_t pre)
{
    if (channels == 2 && row.count) {
        for (uint32_t b = 0; b < row.count; b++) {
            const BiquadQ& q = row.bq[b];
            int32_t* l = st.s[q.slot][0];
            int32_t* r = st.s[q.slot][1];
            bool g = !b && pre != kUnityGain;
            if (!q.delta) {
                if (q.shift == kCoefFrac && g)
                    direct_run<kCoefFrac, true>(q, l, r, buf, frames, pre);
                else if (q.shift == kCoefFrac)
                    direct_run<kCoefFrac, false>(q, l, r, buf, frames, pre);
                else if (g)
                    direct_run<kCoefFrac - 1, true>(q, l, r, buf, frames, pre);
                else
                    direct_run<kCoefFrac - 1, false>(q, l, r, buf, frames, pre);
                continue;
            }
            switch (q.shift) {
            case 16:
                if (g)
                    delta_run<16, true>(q, l, r, buf, frames, pre);
                else
                    delta_run<16, false>(q, l, r, buf, frames, pre);
                break;
            case 12:
                if (g)
                    delta_run<12, true>(q, l, r, buf, frames, pre);
                else
                    delta_run<12, false>(q, l, r, buf, frames, pre);
                break;
            case 8:
                if (g)
                    delta_run<8, true>(q, l, r, buf, frames, pre);
                else
                    delta_run<8, false>(q, l, r, buf, frames, pre);
                break;
            case 4:
                if (g)
                    delta_run<4, true>(q, l, r, buf, frames, pre);
                else
                    delta_run<4, false>(q, l, r, buf, frames, pre);
                break;
            case 0:
                if (g)
                    delta_run<0, true>(q, l, r, buf, frames, pre);
                else
                    delta_run<0, false>(q, l, r, buf, frames, pre);
                break;
            case -1:
                if (g)
                    delta_run<-1, true>(q, l, r, buf, frames, pre);
                else
                    delta_run<-1, false>(q, l, r, buf, frames, pre);
                break;
            default:
                if (g)
                    delta_run<-2, true>(q, l, r, buf, frames, pre);
                else
                    delta_run<-2, false>(q, l, r, buf, frames, pre);
                break;
            }
        }
        return;
    }
    if (pre != kUnityGain)
        gain_run(pre, buf, frames * channels);
    for (uint32_t b = 0; b < row.count; b++) {
        const BiquadQ& q = row.bq[b];
        for (uint32_t ch = 0; ch < channels; ch++) {
            int32_t* s = st.s[q.slot][ch];
            int32_t* p = buf + ch;
            if (!q.delta) {
                if (q.shift == kCoefFrac)
                    direct_run<kCoefFrac>(q, s, p, frames, channels);
                else
                    direct_run<kCoefFrac - 1>(q, s, p, frames, channels);
                continue;
            }
            switch (q.shift) {
            case 16:
                delta_run<16>(q, s, p, frames, channels);
                break;
            case 12:
                delta_run<12>(q, s, p, frames, channels);
                break;
            case 8:
                delta_run<8>(q, s, p, frames, channels);
                break;
            case 4:
                delta_run<4>(q, s, p, frames, channels);
                break;
            case 0:
                delta_run<0>(q, s, p, frames, channels);
                break;
            case -1:
                delta_run<-1>(q, s, p, frames, channels);
                break;
            default:
                delta_run<-2>(q, s, p, frames, channels);
                break;
            }
        }
    }
}

void gain_run(int32_t gain_q, int32_t* buf, uint32_t samples)
{
    for (uint32_t i = 0; i < samples; i++)
        buf[i] = clamp_sig((int64_t(buf[i]) * gain_q) >> kCoefFrac);
}

void gain_ramp(int32_t from_q, int32_t to_q, int32_t* buf, uint32_t frames, uint32_t channels)
{
    if (!frames)
        return;
    int64_t step = ((int64_t(to_q) - from_q) * 65536) / int64_t(frames), acc = int64_t(from_q) * 65536;
    for (uint32_t f = 0; f < frames; f++) {
        acc += step;
        int64_t g = f + 1 == frames ? to_q : acc >> 16;
        for (uint32_t ch = 0; ch < channels; ch++, buf++)
            *buf = clamp_sig((int64_t(*buf) * g) >> kCoefFrac);
    }
}

}
