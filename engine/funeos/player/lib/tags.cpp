#include "tags.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <unordered_map>

#include "../audio/src/dsdrate.h"
#include "flacseek.h"
#include "index.h"
#include "ogg.h"
#include "util.h"

namespace fd {

namespace {

constexpr size_t kTextCap = 256 * 1024;
constexpr char kPictureKey[] = "METADATA_BLOCK_PICTURE=";
constexpr size_t kPictureKeyLen = sizeof kPictureKey - 1;
constexpr size_t kChapIdCap = 64, kTocCap = 64, kChapHead = 1024;
constexpr uint64_t kSyncScan = 64 * 1024;
constexpr uint64_t kWvWalk = 4 * 1024 * 1024, kWvSub = 64 * 1024;

const char* kGenres[] = {"Blues", "Classic Rock", "Country", "Dance", "Disco", "Funk", "Grunge", "Hip-Hop", "Jazz",
    "Metal", "New Age", "Oldies", "Other", "Pop", "R&B", "Rap", "Reggae", "Rock", "Techno", "Industrial", "Alternative",
    "Ska", "Death Metal", "Pranks", "Soundtrack", "Euro-Techno", "Ambient", "Trip-Hop", "Vocal", "Jazz+Funk", "Fusion",
    "Trance", "Classical", "Instrumental", "Acid", "House", "Game", "Sound Clip", "Gospel", "Noise", "Alternative Rock",
    "Bass", "Soul", "Punk", "Space", "Meditative", "Instrumental Pop", "Instrumental Rock", "Ethnic", "Gothic",
    "Darkwave", "Techno-Industrial", "Electronic", "Pop-Folk", "Eurodance", "Dream", "Southern Rock", "Comedy", "Cult",
    "Gangsta", "Top 40", "Christian Rap", "Pop/Funk", "Jungle", "Native American", "Cabaret", "New Wave",
    "Psychadelic", "Rave", "Showtunes", "Trailer", "Lo-Fi", "Tribal", "Acid Punk", "Acid Jazz", "Polka", "Retro",
    "Musical", "Rock & Roll", "Hard Rock"};
constexpr int kGenreCount = (int)(sizeof kGenres / sizeof kGenres[0]);

struct Reader {
    int fd;
    uint64_t size;
    bool lyrics = false;
    mutable int err = 0;
    mutable bool stopped = false;
    const std::atomic<bool>* stop = nullptr;

    bool get(uint64_t off, void* buf, size_t n) const
    {
        if (off > size || n > size - off)
            return false;
        uint8_t* p = (uint8_t*)buf;
        while (n > 0) {
            ssize_t r = pread(fd, p, n, (off_t)off);
            if (r < 0 && errno == EINTR)
                continue;
            if (r < 0 && !err)
                err = errno;
            if (r <= 0)
                return false;
            p += r;
            off += (uint64_t)r;
            n -= (size_t)r;
        }
        return true;
    }

    bool block(uint64_t off, size_t n, std::vector<uint8_t>& out) const
    {
        if (n > kTextCap)
            return false;
        out.resize(n);
        return n == 0 || get(off, out.data(), n);
    }
};

uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
uint32_t be24(const uint8_t* p) { return (uint32_t)p[0] << 16 | p[1] << 8 | p[2]; }
uint16_t be16(const uint8_t* p) { return (uint16_t)(p[0] << 8 | p[1]); }
uint32_t le32(const uint8_t* p) { return (uint32_t)p[3] << 24 | p[2] << 16 | p[1] << 8 | p[0]; }
uint16_t le16(const uint8_t* p) { return (uint16_t)(p[1] << 8 | p[0]); }
uint64_t be64(const uint8_t* p) { return (uint64_t)be32(p) << 32 | be32(p + 4); }
uint8_t channel_count(uint32_t n) { return (uint8_t)std::min<uint32_t>(n, 255); }
uint32_t syncsafe(const uint8_t* p) { return (uint32_t)(p[0] & 0x7F) << 21 | (p[1] & 0x7F) << 14 | (p[2] & 0x7F) << 7 | (p[3] & 0x7F); }

int leading_int(const std::string& s)
{
    int v = 0;
    size_t i = 0;
    while (i < s.size() && s[i] == ' ')
        i++;
    bool any = false;
    for (; i < s.size() && s[i] >= '0' && s[i] <= '9' && v < 100000; i++) {
        v = v * 10 + (s[i] - '0');
        any = true;
    }
    return any ? v : 0;
}

int year_of(const std::string& s)
{
    for (size_t i = 0; i + 4 <= s.size(); i++) {
        bool ok = true;
        for (size_t k = 0; k < 4; k++)
            ok = ok && s[i + k] >= '0' && s[i + k] <= '9';
        if (ok && (i + 4 == s.size() || s[i + 4] < '0' || s[i + 4] > '9'))
            return leading_int(s.substr(i, 4));
    }
    return 0;
}

std::string text8(const char* s, size_t n)
{
    if (n == 0)
        return {};
    size_t len = strnlen(s, n);
    if (utf8_valid(s, len))
        return trim(std::string_view(s, len));
    return trim(latin1_to_utf8(s, len));
}

void set_if_empty(std::string& dst, const std::string& v)
{
    if (dst.empty() && !v.empty())
        dst = v;
}

std::string genre_name(const std::string& g)
{
    std::string s = trim(g);
    if (s.empty())
        return s;
    if (s[0] == '(') {
        size_t close = s.find(')');
        if (close != std::string::npos) {
            std::string rest = trim(s.substr(close + 1));
            if (!rest.empty())
                return rest;
            s = s.substr(1, close - 1);
        }
    }
    bool digits = !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
    if (digits) {
        int n = leading_int(s);
        return n < kGenreCount ? kGenres[n] : "";
    }
    if (s == "RX")
        return "Remix";
    if (s == "CR")
        return "Cover";
    return s;
}

struct IdChap {
    std::string id, title;
    uint32_t start = 0;
};

struct IdToc {
    std::string id;
    bool top = false;
    std::vector<std::string> entries;
};

struct VChap {
    int64_t start = -1;
    std::string title;
};

struct Fields {
    bool lyrics_on = false;
    std::string title, album, album_artist, genre, track, disc, date, compilation;
    std::vector<std::string> artist, artists, mbids;
    std::string gain[4], r128[2], cuesheet;
    std::vector<std::string> lyrics[2];
    std::string isrc;
    bool opus = false;
    std::vector<IdChap> chaps;
    std::vector<IdToc> tocs;
    size_t toc_entries = 0;
    std::map<int, VChap> vchaps;
};

std::string chapter_title(std::string s)
{
    if (s.size() > kChapterTitleCap) {
        size_t n = kChapterTitleCap;
        while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80)
            n--;
        s.resize(n);
    }
    return s;
}

bool chapter_stamp(const std::string& s, uint32_t& ms)
{
    uint32_t part[3] = {}, frac = 0, mult = 100;
    size_t i = 0;
    for (int k = 0; k < 3; k++) {
        size_t from = i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9' && i - from < (k ? 2u : 3u))
            part[k] = part[k] * 10 + (uint32_t)(s[i++] - '0');
        if (i == from || (k && i - from != 2) || (k < 2 && (i >= s.size() || s[i++] != ':')))
            return false;
    }
    if (part[1] >= 60 || part[2] >= 60)
        return false;
    if (i < s.size() && s[i] == '.')
        for (i++; i < s.size() && s[i] >= '0' && s[i] <= '9'; i++, mult /= 10)
            frac += (uint32_t)(s[i] - '0') * mult;
    if (i != s.size())
        return false;
    ms = ((part[0] * 60 + part[1]) * 60 + part[2]) * 1000 + frac;
    return true;
}

void vorbis_chapter(Fields& f, const std::string& k, const std::string& v)
{
    size_t i = 7;
    int n = 0;
    while (i < k.size() && i < 11 && k[i] >= '0' && k[i] <= '9')
        n = n * 10 + (k[i++] - '0');
    if (i == 7 || (i != k.size() && k.compare(i, std::string::npos, "NAME") != 0))
        return;
    auto it = f.vchaps.find(n);
    if (it == f.vchaps.end()) {
        if (f.vchaps.size() >= kChapterCap)
            return;
        it = f.vchaps.emplace(n, VChap{}).first;
    }
    uint32_t ms;
    if (i == k.size() && it->second.start < 0 && chapter_stamp(v, ms))
        it->second.start = ms;
    else if (i != k.size() && it->second.title.empty())
        it->second.title = chapter_title(v);
}

void chapter_list(Fields& f, Tags& t)
{
    if (!t.chapters.empty())
        return;
    std::vector<Chapter> out;
    std::unordered_map<std::string, size_t> chap, toc;
    for (size_t i = 0; i < f.chaps.size(); i++)
        chap.emplace(f.chaps[i].id, i);
    for (size_t i = 0; i < f.tocs.size(); i++)
        toc.emplace(f.tocs[i].id, i);
    std::vector<uint8_t> reached(f.chaps.size()), seen(f.tocs.size());
    std::vector<size_t> walk;
    size_t hits = 0;
    for (size_t i = 0; i < f.tocs.size() && walk.empty(); i++)
        if (f.tocs[i].top)
            walk.push_back(i);
    while (!walk.empty()) {
        size_t k = walk.back();
        walk.pop_back();
        if (seen[k])
            continue;
        seen[k] = 1;
        for (const std::string& e : f.tocs[k].entries) {
            auto c = chap.find(e);
            if (c != chap.end()) {
                if (!reached[c->second]) {
                    reached[c->second] = 1;
                    hits++;
                }
                continue;
            }
            auto s = toc.find(e);
            if (s != toc.end())
                walk.push_back(s->second);
        }
    }
    for (size_t i = 0; i < f.chaps.size(); i++)
        if (!hits || reached[i])
            out.push_back({f.chaps[i].start, std::move(f.chaps[i].title)});
    for (auto& v : f.vchaps)
        if (v.second.start >= 0)
            out.push_back({(uint32_t)v.second.start, std::move(v.second.title)});
    std::stable_sort(out.begin(), out.end(),
                     [](const Chapter& a, const Chapter& b) { return a.start_ms < b.start_ms; });
    if (out.size() > kChapterCap)
        out.resize(kChapterCap);
    t.chapters = std::move(out);
}

constexpr size_t kLyricRaw = kTagLyricCap + 512;
constexpr size_t kLyricBytes = 4 * kTagLyricCap;

size_t lyric_raw(int enc) { return enc == 1 || enc == 2 ? 2 * kLyricRaw : kLyricRaw; }

void lyric(Fields& f, int k, std::string v)
{
    size_t kept = 0;
    for (const std::vector<std::string>& l : f.lyrics)
        for (const std::string& x : l)
            kept += x.size();
    if (f.lyrics_on && !v.empty() && v.size() <= kTagLyricCap && kept + v.size() <= kLyricBytes)
        f.lyrics[k].push_back(std::move(v));
}

size_t lyrics_key(const char* k, size_t n)
{
    for (const char* name : {"LYRICS=", "UNSYNCEDLYRICS=", "ISRC="}) {
        size_t len = strlen(name);
        if (n >= len && strncasecmp(k, name, len) == 0)
            return len;
    }
    return 0;
}

const char* kGainKeys[] = {"REPLAYGAIN_TRACK_GAIN", "REPLAYGAIN_ALBUM_GAIN", "REPLAYGAIN_TRACK_PEAK",
                           "REPLAYGAIN_ALBUM_PEAK", "R128_TRACK_GAIN",       "R128_ALBUM_GAIN"};

void upper(std::string& s)
{
    for (char& c : s)
        if (c >= 'a' && c <= 'z')
            c -= 32;
}

bool gain_tag(Fields& f, const std::string& k, const std::string& v)
{
    for (int i = 0; i < 6; i++)
        if (k == kGainKeys[i]) {
            set_if_empty(i < 4 ? f.gain[i] : f.r128[i - 4], v);
            return true;
        }
    return false;
}

void mbid_tag(Fields& f, const std::string& v)
{
    size_t a = 0;
    for (size_t b = 0; b <= v.size(); b++)
        if (b == v.size() || v[b] == '/' || v[b] == ';' || v[b] == ',') {
            std::string id = trim(std::string_view(v).substr(a, b - a));
            if (uuid_ok(id) && std::find(f.mbids.begin(), f.mbids.end(), id) == f.mbids.end())
                f.mbids.push_back(id);
            a = b + 1;
        }
}

bool decimal(const std::string& s, double& out)
{
    size_t i = 0;
    while (i < s.size() && s[i] == ' ')
        i++;
    bool neg = i < s.size() && s[i] == '-';
    if (i < s.size() && (s[i] == '-' || s[i] == '+'))
        i++;
    double v = 0, scale = 1;
    bool dot = false, any = false;
    for (; i < s.size(); i++) {
        if ((s[i] == '.' || s[i] == ',') && !dot) {
            dot = true;
            continue;
        }
        if (s[i] < '0' || s[i] > '9')
            break;
        any = true;
        if (dot)
            v += (s[i] - '0') * (scale /= 10);
        else if (v < 1e6)
            v = v * 10 + (s[i] - '0');
    }
    out = neg ? -v : v;
    return any;
}

constexpr double kGainLimitDb = 51;

bool centi_db(double db, int16_t& out)
{
    if (db < -kGainLimitDb || db > kGainLimitDb)
        return false;
    out = (int16_t)std::lround(db * 100);
    return true;
}

}

int16_t parse_gain(const std::string& s)
{
    double v;
    int16_t g = kNoGain;
    if (decimal(s, v))
        centi_db(v, g);
    return g;
}

uint16_t parse_peak(const std::string& s)
{
    double v;
    return decimal(s, v) && v > 0 ? (uint16_t)std::lround(std::clamp(v * kPeakOne, 1.0, 65535.0)) : 0;
}

int parse_year(const std::string& s) { return year_of(s); }

namespace {

void comment(Fields& f, const std::string& kv)
{
    size_t eq = kv.find('=');
    if (eq == std::string::npos)
        return;
    std::string k = kv.substr(0, eq), v = trim(std::string_view(kv).substr(eq + 1));
    for (char& c : k)
        if (c >= 'a' && c <= 'z')
            c -= 32;
    if (v.empty() || gain_tag(f, k, v))
        return;
    if (k == "TITLE")
        set_if_empty(f.title, v);
    else if (k == "ARTIST")
        f.artist.push_back(v);
    else if (k == "ARTISTS")
        f.artists.push_back(v);
    else if (k == "MUSICBRAINZ_ARTISTID")
        mbid_tag(f, v);
    else if (k == "ALBUMARTIST" || k == "ALBUM ARTIST")
        set_if_empty(f.album_artist, v);
    else if (k == "ALBUM")
        set_if_empty(f.album, v);
    else if (k == "GENRE")
        set_if_empty(f.genre, v);
    else if (k == "TRACKNUMBER")
        set_if_empty(f.track, v);
    else if (k == "DISCNUMBER")
        set_if_empty(f.disc, v);
    else if (k == "COMPILATION")
        set_if_empty(f.compilation, v);
    else if (k == "DATE" || k == "YEAR")
        set_if_empty(f.date, v);
    else if (k == "CUESHEET")
        set_if_empty(f.cuesheet, v);
    else if (k.compare(0, 7, "CHAPTER") == 0)
        vorbis_chapter(f, k, v);
    else if (k == "LYRICS")
        lyric(f, 0, v);
    else if (k == "UNSYNCEDLYRICS")
        lyric(f, 1, v);
    else if (k == "ISRC")
        set_if_empty(f.isrc, v);
}

template <class Get>
void vorbis_block(Get& get, uint64_t n, Fields& f)
{
    uint8_t w[4];
    if (n < 4 || !get(0, w, 4))
        return;
    uint64_t q = 4 + (uint64_t)le32(w);
    if (q + 4 > n || !get(q, w, 4))
        return;
    uint32_t count = le32(w);
    q += 4;
    std::string kv;
    char key[15];
    char pk[kPictureKeyLen] = {};
    for (uint32_t i = 0; i < count && q + 4 <= n && get(q, w, 4); i++) {
        uint64_t cl = le32(w);
        q += 4;
        if (cl > n - q)
            break;
        size_t kn = (size_t)std::min<uint64_t>(cl, sizeof key);
        if (f.lyrics_on && (cl > kLyricRaw || !get(q, key, kn) || !lyrics_key(key, kn))) {
            q += cl;
            continue;
        }
        size_t hn = 0;
        if (!f.lyrics_on) {
            if (cl > kTextCap) {
                q += cl;
                continue;
            }
            hn = (size_t)std::min<uint64_t>(cl, kPictureKeyLen);
            if (!get(q, pk, hn))
                break;
            size_t lk = lyrics_key(pk, hn);
            if ((hn == kPictureKeyLen && strncasecmp(pk, kPictureKey, hn) == 0) ||
                (lk && strncasecmp(pk, "ISRC=", lk) != 0)) {
                q += cl;
                continue;
            }
        }
        kv.assign(pk, hn);
        kv.resize((size_t)cl);
        if (cl > hn && !get(q + hn, &kv[hn], (size_t)cl - hn))
            break;
        q += cl;
        if (utf8_valid(kv.data(), kv.size()))
            comment(f, kv);
    }
}

std::string isrc_of(const std::string& v)
{
    std::string s;
    for (char c : v)
        if (c != '-' && c != ' ')
            s += c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
    if (s.size() != 12)
        return "";
    for (size_t i = 0; i < s.size(); i++) {
        bool alpha = s[i] >= 'A' && s[i] <= 'Z', digit = s[i] >= '0' && s[i] <= '9';
        if (i < 2 ? !alpha : i < 5 ? !alpha && !digit : !digit)
            return "";
    }
    return s;
}

void finish(Fields& f, Tags& t)
{
    t.title = f.title;
    t.album = f.album;
    t.album_artist = f.album_artist;
    t.genre = f.genre;
    t.artists = split_artists(f.artists.empty() ? f.artist : f.artists, f.album_artist);
    t.mbids = f.mbids;
    t.track = leading_int(f.track);
    t.disc = leading_int(f.disc);
    t.compilation = leading_int(f.compilation) != 0;
    t.year = year_of(f.date);
    for (int i = 0; i < 2; i++) {
        double v;
        int16_t& g = i ? t.album_gain : t.track_gain;
        if (f.opus && decimal(f.r128[i], v))
            centi_db(v / 256 + 5, g);
        else if (parse_gain(f.gain[i]) != kNoGain)
            g = parse_gain(f.gain[i]);
        if (uint16_t peak = parse_peak(f.gain[2 + i]))
            (i ? t.album_peak : t.track_peak) = peak;
    }
    t.cue_text = f.cuesheet;
    t.lyrics = std::move(f.lyrics[0]);
    t.lyrics.insert(t.lyrics.end(), f.lyrics[1].begin(), f.lyrics[1].end());
    t.isrc = isrc_of(f.isrc);
    chapter_list(f, t);
}

void picture(Tags& t, ArtKind k, uint64_t off, uint64_t len, int type, int& best)
{
    if (k == ArtKind::None || len == 0 || len > 0xFFFFFFFFu)
        return;
    int score = type == 3 ? 2 : 1;
    if (score <= best)
        return;
    best = score;
    t.art = {k, off, (uint32_t)len};
}

ArtKind sniff(const Reader& r, uint64_t off)
{
    uint8_t h[8];
    if (!r.get(off, h, sizeof h))
        return ArtKind::None;
    return art_kind_of(h, sizeof h);
}

std::string id3_text(const uint8_t* p, size_t n, int enc, size_t* used = nullptr)
{
    size_t end = n;
    if (enc == 1 || enc == 2) {
        for (size_t i = 0; i + 1 < n; i += 2)
            if (!p[i] && !p[i + 1]) {
                end = i;
                break;
            }
        if (used)
            *used = std::min(n, end + 2);
        if (enc == 1) {
            if (end >= 2 && p[0] == 0xFE && p[1] == 0xFF)
                return trim(utf16_to_utf8(p + 2, end - 2, true));
            if (end >= 2 && p[0] == 0xFF && p[1] == 0xFE)
                return trim(utf16_to_utf8(p + 2, end - 2, false));
            return trim(utf16_to_utf8(p, end, false));
        }
        return trim(utf16_to_utf8(p, end, true));
    }
    for (size_t i = 0; i < n; i++)
        if (!p[i]) {
            end = i;
            break;
        }
    if (used)
        *used = std::min(n, end + 1);
    if (enc == 3)
        return trim(std::string((const char*)p, end));
    return text8((const char*)p, end);
}

std::vector<std::string> id3_values(const uint8_t* p, size_t n)
{
    std::vector<std::string> out;
    if (n < 1)
        return out;
    int enc = p[0];
    size_t pos = 1;
    while (pos < n) {
        size_t used = 0;
        std::string v = id3_text(p + pos, n - pos, enc, &used);
        if (!v.empty())
            out.push_back(v);
        if (used == 0)
            break;
        pos += used;
    }
    return out;
}

void id3_chapter(Fields& f, const std::string& id, const std::vector<uint8_t>& b, int ver)
{
    const uint8_t* z = (const uint8_t*)memchr(b.data(), 0, b.size());
    if (!z)
        return;
    size_t at = (size_t)(z - b.data()) + 1;
    if (at - 1 > kChapIdCap)
        return;
    if (id == "CTOC") {
        if (f.tocs.size() >= kTocCap || b.size() < at + 2)
            return;
        IdToc toc;
        toc.id.assign((const char*)b.data(), at - 1);
        toc.top = b[at] & 2;
        for (at += 2; at < b.size() && f.toc_entries < 2 * kChapterCap;) {
            const uint8_t* e = (const uint8_t*)memchr(b.data() + at, 0, b.size() - at);
            if (!e)
                break;
            size_t n = (size_t)(e - (b.data() + at));
            if (n && n <= kChapIdCap) {
                toc.entries.emplace_back((const char*)b.data() + at, n);
                f.toc_entries++;
            }
            at += n + 1;
        }
        f.tocs.push_back(std::move(toc));
        return;
    }
    if (b.size() < at + 16 || f.chaps.size() >= kChapterCap)
        return;
    IdChap c;
    c.id.assign((const char*)b.data(), at - 1);
    c.start = be32(b.data() + at);
    for (at += 16; at + 10 <= b.size() && c.title.empty();) {
        const uint8_t* fh = b.data() + at;
        uint32_t len = ver == 4 ? syncsafe(fh + 4) : be32(fh + 4);
        if (fh[0] == 0 || len == 0 || len > b.size() - at - 10)
            break;
        if (memcmp(fh, "TIT2", 4) == 0) {
            std::vector<std::string> v = id3_values(fh + 10, len);
            if (!v.empty())
                c.title = chapter_title(v[0]);
        }
        at += 10 + len;
    }
    f.chaps.push_back(std::move(c));
}

void id3_txxx(Fields& f, const std::vector<uint8_t>& b)
{
    if (b.size() < 2)
        return;
    size_t used = 0;
    std::string k = id3_text(b.data() + 1, b.size() - 1, b[0], &used);
    upper(k);
    if (k != "MUSICBRAINZ ARTIST ID") {
        gain_tag(f, k, id3_text(b.data() + 1 + used, b.size() - 1 - used, b[0]));
        return;
    }
    std::vector<uint8_t> rest(1, b[0]);
    rest.insert(rest.end(), b.begin() + 1 + (long)std::min(used, b.size() - 1), b.end());
    for (const std::string& v : id3_values(rest.data(), rest.size()))
        mbid_tag(f, v);
}

void unsync_decode(std::vector<uint8_t>& b, size_t from)
{
    size_t o = from;
    uint8_t prev = 0;
    for (size_t i = from; i < b.size(); i++) {
        uint8_t c = b[i];
        if (!(i > from && prev == 0xFF && c == 0))
            b[o++] = c;
        prev = c;
    }
    b.resize(o);
}

size_t id3_extra(int ver, uint16_t flags)
{
    if (ver == 3)
        return flags & 0x20 ? 1 : 0;
    return ver == 4 ? (flags & 0x40 ? 1 : 0) + (flags & 0x01 ? 4 : 0) : 0;
}

void id3_lyrics(Fields& f, std::vector<uint8_t>& b, int ver, uint16_t flags, bool tag_unsync)
{
    size_t at = id3_extra(ver, flags);
    if (ver == 4 && ((flags & 0x02) || tag_unsync))
        unsync_decode(b, std::min(at, b.size()));
    if (b.size() < at + 4)
        return;
    int enc = b[at];
    size_t p = at + 4, used = 0;
    id3_text(b.data() + p, b.size() - p, enc, &used);
    p += used;
    lyric(f, 0, id3_text(b.data() + p, b.size() - p, enc));
}

void id3_frame(Fields& f, const std::string& id, std::vector<uint8_t>& b, int ver, uint16_t flags, bool tag_unsync)
{
    size_t at = std::min(id3_extra(ver, flags), b.size());
    if (ver == 4 && ((flags & 0x02) || tag_unsync))
        unsync_decode(b, at);
    b.erase(b.begin(), b.begin() + (long)at);
    if (id == "TXXX" || id == "TXX") {
        id3_txxx(f, b);
        return;
    }
    if (id == "CHAP" || id == "CTOC") {
        id3_chapter(f, id, b, ver);
        return;
    }
    std::vector<std::string> v = id3_values(b.data(), b.size());
    if (v.empty())
        return;
    if (id == "TIT2" || id == "TT2")
        set_if_empty(f.title, v[0]);
    else if (id == "TPE1" || id == "TP1") {
        if (f.artist.empty())
            f.artist = v;
    } else if (id == "TPE2" || id == "TP2")
        set_if_empty(f.album_artist, v[0]);
    else if (id == "TALB" || id == "TAL")
        set_if_empty(f.album, v[0]);
    else if (id == "TCON" || id == "TCO")
        set_if_empty(f.genre, genre_name(v[0]));
    else if (id == "TRCK" || id == "TRK")
        set_if_empty(f.track, v[0]);
    else if (id == "TPOS" || id == "TPA")
        set_if_empty(f.disc, v[0]);
    else if (id == "TCMP" || id == "TCP")
        set_if_empty(f.compilation, v[0]);
    else if (id == "TYER" || id == "TYE" || id == "TDRC" || id == "TDOR")
        set_if_empty(f.date, v[0]);
    else if (id == "TSRC" || id == "TRC")
        set_if_empty(f.isrc, v[0]);
}

struct Unsync {
    const Reader& r;
    uint64_t pos, end;
    uint8_t buf[4096];
    size_t have = 0, at = 0;
    bool ff = false;

    bool fill()
    {
        size_t n = (size_t)std::min<uint64_t>(sizeof buf, end - pos);
        if (!n || !r.get(pos, buf, n))
            return false;
        pos += n;
        have = n;
        at = 0;
        return true;
    }

    bool byte(uint8_t& c)
    {
        for (;;) {
            if (at == have && !fill())
                return false;
            c = buf[at++];
            bool drop = ff && c == 0;
            ff = c == 0xFF;
            if (!drop)
                return true;
        }
    }

    bool read(uint8_t* d, size_t n)
    {
        for (size_t i = 0; i < n; i++)
            if (!byte(d[i]))
                return false;
        return true;
    }

    bool skip(uint64_t n)
    {
        while (n) {
            if (at == have && !fill())
                return false;
            if (ff && buf[at] == 0) {
                ff = false;
                at++;
                continue;
            }
            size_t take = (size_t)std::min<uint64_t>(n, have - at);
            const uint8_t* p = (const uint8_t*)memchr(buf + at, 0xFF, take);
            size_t k = p ? (size_t)(p - (buf + at)) + 1 : take;
            ff = p != nullptr;
            at += k;
            n -= k;
        }
        return true;
    }
};

void id3_unsync_frames(const Reader& r, uint64_t pos, uint64_t end, int ver, bool ext, Fields& f)
{
    Unsync u{r, pos, end};
    uint8_t fh[10];
    if (ext && (!u.read(fh, 4) || !u.skip(be32(fh))))
        return;
    size_t hdr = ver == 2 ? 6 : 10;
    std::vector<uint8_t> buf;
    while (u.read(fh, hdr) && fh[0] != 0) {
        uint32_t len = ver == 2 ? be24(fh + 3) : be32(fh + 4);
        uint16_t flags = ver == 2 ? 0 : be16(fh + 8);
        std::string id((const char*)fh, ver == 2 ? 3 : 4);
        if (len == 0)
            return;
        size_t extra = id3_extra(ver, flags);
        bool chap = !r.lyrics && id == "CHAP";
        bool isrc = (id == "TSRC" || id == "TRC") && len <= kTextCap;
        bool want = r.lyrics ? id == "USLT" || id == "ULT" || isrc
                             : chap || ((id[0] == 'T' || id == "CTOC") && len <= kTextCap);
        if (!want || (flags & 0xC0) || len <= extra) {
            if (!u.skip(len))
                return;
            continue;
        }
        if (!r.lyrics || isrc) {
            size_t n = chap ? std::min<size_t>(len, kChapHead) : len;
            buf.resize(n);
            if (!u.read(buf.data(), n) || !u.skip(len - n))
                return;
            id3_frame(f, id, buf, ver, flags, false);
            continue;
        }
        buf.resize(extra + 1);
        if (!u.read(buf.data(), buf.size()))
            return;
        if (len > lyric_raw(buf[extra]) + extra) {
            if (!u.skip(len - buf.size()))
                return;
            continue;
        }
        buf.resize(len);
        if (!u.read(buf.data() + extra + 1, len - extra - 1))
            return;
        id3_lyrics(f, buf, ver, flags, false);
    }
}

uint64_t parse_id3v2(const Reader& r, uint64_t base, Fields& f, Tags& t, int& best)
{
    uint8_t h[10];
    if (!r.get(base, h, 10) || memcmp(h, "ID3", 3) != 0 || h[3] < 2 || h[3] > 4)
        return 0;
    int ver = h[3];
    uint32_t size = syncsafe(h + 6);
    uint64_t total = 10 + (uint64_t)size + (h[5] & 0x10 ? 10 : 0);
    bool unsync_all = (h[5] & 0x80) && ver < 4;
    uint64_t pos = base + 10, end = base + 10 + size;
    if (end > r.size)
        end = r.size;
    if (unsync_all) {
        id3_unsync_frames(r, pos, end, ver, ver == 3 && (h[5] & 0x40), f);
        return total;
    }
    if ((h[5] & 0x40) && ver >= 3) {
        uint8_t e[4];
        if (!r.get(pos, e, 4))
            return total;
        pos += ver == 4 ? syncsafe(e) : 4 + be32(e);
    }
    std::vector<uint8_t> buf;
    int hdr = ver == 2 ? 6 : 10;
    while (pos + hdr <= end) {
        uint8_t fh[10];
        if (!r.get(pos, fh, (size_t)hdr))
            break;
        if (fh[0] == 0)
            break;
        std::string id((const char*)fh, ver == 2 ? 3 : 4);
        uint32_t len = ver == 2 ? be24(fh + 3) : ver == 4 ? syncsafe(fh + 4) : be32(fh + 4);
        uint16_t flags = ver == 2 ? 0 : be16(fh + 8);
        uint64_t data = pos + hdr;
        if (len == 0 || data + len > end)
            break;
        pos = data + len;
        bool compressed = ver == 3 ? (flags & 0xC0) != 0 : ver == 4 ? (flags & 0x0C) != 0 : false;
        if (compressed)
            continue;
        if (r.lyrics && (id == "USLT" || id == "ULT")) {
            size_t extra = id3_extra(ver, flags);
            uint8_t enc;
            bool fu = ver == 4 && ((flags & 0x02) || (h[5] & 0x80));
            if (len > extra && r.get(data + extra, &enc, 1) && len <= lyric_raw(enc) * (fu ? 2 : 1) + extra &&
                r.block(data, len, buf))
                id3_lyrics(f, buf, ver, flags, h[5] & 0x80);
            continue;
        }
        if (r.lyrics && (id == "TSRC" || id == "TRC")) {
            if (len <= kTextCap && r.block(data, len, buf))
                id3_frame(f, id, buf, ver, flags, h[5] & 0x80);
            continue;
        }
        if (r.lyrics)
            continue;
        bool pic = id == "APIC" || id == "PIC";
        if (pic) {
            uint8_t ph[512];
            size_t n = std::min<size_t>(sizeof ph, len);
            if (!r.get(data, ph, n) || n < 4 || (ver == 4 && (flags & 0x02)))
                continue;
            int enc = ph[0];
            size_t p = 1;
            if (ver == 2) {
                p = 4;
            } else {
                while (p < n && ph[p])
                    p++;
                p++;
            }
            if (p >= n)
                continue;
            int type = ph[p++];
            size_t used = 0;
            id3_text(ph + p, n - p, enc, &used);
            p += used;
            if (p >= n)
                continue;
            picture(t, sniff(r, data + p), data + p, len - p, type, best);
            continue;
        }
        bool chap = id == "CHAP";
        if ((id[0] != 'T' && !chap && id != "CTOC") || (!chap && len > kTextCap))
            continue;
        if (!r.block(data, chap ? std::min<size_t>(len, kChapHead) : len, buf))
            break;
        id3_frame(f, id, buf, ver, flags, h[5] & 0x80);
    }
    return total;
}

void parse_id3v1(const Reader& r, Fields& f)
{
    if (r.size < 128)
        return;
    uint8_t b[128];
    if (!r.get(r.size - 128, b, 128) || memcmp(b, "TAG", 3) != 0)
        return;
    set_if_empty(f.title, text8((const char*)b + 3, 30));
    std::string a = text8((const char*)b + 33, 30);
    if (f.artist.empty() && !a.empty())
        f.artist.push_back(a);
    set_if_empty(f.album, text8((const char*)b + 63, 30));
    set_if_empty(f.date, text8((const char*)b + 93, 4));
    if (b[125] == 0 && b[126] != 0 && f.track.empty())
        f.track = std::to_string(b[126]);
    if (b[127] < kGenreCount)
        set_if_empty(f.genre, kGenres[b[127]]);
}

template <class Get>
bool picture_block(Get& get, uint64_t data, uint64_t len, int& type, uint64_t& at, uint64_t& n)
{
    uint8_t ph[8];
    if (len < 32 || !get(data, ph, 8))
        return false;
    type = (int)be32(ph);
    uint32_t ml = be32(ph + 4);
    if (ml >= 256)
        return false;
    uint8_t dl[4];
    uint64_t q = data + 8 + ml;
    if (!get(q, dl, 4))
        return false;
    q += 4 + be32(dl) + 16;
    uint8_t ll[4];
    if (q + 4 > data + len || !get(q, ll, 4))
        return false;
    n = be32(ll);
    at = q + 4;
    return at + n <= data + len;
}

bool names_track(const Fields& f)
{
    if (f.lyrics_on)
        return !f.lyrics[0].empty() || !f.lyrics[1].empty() || !f.isrc.empty();
    return !f.title.empty() || !f.artist.empty() || !f.artists.empty() || !f.album.empty() || !f.album_artist.empty();
}

void fill_names(Fields& f, Fields& id3)
{
    for (auto m : {&Fields::title, &Fields::album, &Fields::album_artist, &Fields::genre, &Fields::track, &Fields::disc,
                   &Fields::date, &Fields::compilation, &Fields::cuesheet, &Fields::isrc})
        set_if_empty(f.*m, id3.*m);
    for (int i = 0; i < 4; i++)
        set_if_empty(f.gain[i], id3.gain[i]);
    for (auto m : {&Fields::artist, &Fields::artists, &Fields::mbids})
        if ((f.*m).empty())
            f.*m = std::move(id3.*m);
    if (f.lyrics[0].empty() && f.lyrics[1].empty())
        for (int i = 0; i < 2; i++)
            f.lyrics[i] = std::move(id3.lyrics[i]);
    if (f.chaps.empty() && f.tocs.empty() && f.vchaps.empty()) {
        f.chaps = std::move(id3.chaps);
        f.tocs = std::move(id3.tocs);
        f.toc_entries = id3.toc_entries;
    }
}

bool flac(const Reader& r, uint64_t start, Tags& t, Fields& id3, const ArtRef& id3art)
{
    uint8_t h[4];
    if (!r.get(start, h, 4) || memcmp(h, "fLaC", 4) != 0)
        return false;
    Fields f{r.lyrics};
    int best = 0;
    uint64_t pos = start + 4;
    std::vector<uint8_t> buf;
    for (int guard = 0; guard < 4096; guard++) {
        uint8_t bh[4];
        if (!r.get(pos, bh, 4))
            break;
        bool last = bh[0] & 0x80;
        int type = bh[0] & 0x7F;
        uint32_t len = be24(bh + 1);
        uint64_t data = pos + 4;
        if (type == 0 && len >= 18) {
            uint8_t s[18];
            if (r.get(data, s, 18)) {
                uint32_t rate = (uint32_t)s[10] << 12 | s[11] << 4 | s[12] >> 4;
                int bps = ((s[12] & 1) << 4 | s[13] >> 4) + 1;
                uint64_t total = (uint64_t)(s[13] & 0x0F) << 32 | be32(s + 14);
                t.rate = rate;
                t.depth = (uint8_t)bps;
                t.channels = (uint8_t)(((s[12] >> 1) & 7) + 1);
                if (rate)
                    t.dur_ms = (uint32_t)(total * 1000 / rate);
            }
        } else if (type == 4 && (r.lyrics || len > kTextCap)) {
            auto get = [&r, data](uint64_t o, void* b, size_t k) { return r.get(data + o, b, k); };
            vorbis_block(get, len, f);
        } else if (type == 4 && r.block(data, len, buf)) {
            auto get = [&buf](uint64_t o, void* b, size_t k) {
                if (o > buf.size() || k > buf.size() - o)
                    return false;
                memcpy(b, buf.data() + o, k);
                return true;
            };
            vorbis_block(get, buf.size(), f);
        } else if (type == 5 && len <= kTextCap) {
            t.cue_block.resize(len);
            if (!r.get(data, t.cue_block.data(), len))
                t.cue_block.clear();
        } else if (type == 6) {
            int ptype;
            uint64_t at, plen;
            auto get = [&r](uint64_t o, void* b, size_t k) { return r.get(o, b, k); };
            if (picture_block(get, data, len, ptype, at, plen))
                picture(t, sniff(r, at), at, plen, ptype, best);
        }
        pos = data + len;
        if (last)
            break;
    }
    t.codec = Codec::Flac;
    if (!names_track(f)) {
        if (names_track(id3))
            fill_names(f, id3);
        if (t.art.kind == ArtKind::None)
            t.art = id3art;
    }
    finish(f, t);
    return true;
}

constexpr size_t kOggArtCap = 8u << 20;

int b64_value(uint8_t c)
{
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 26;
    if (c >= '0' && c <= '9')
        return c - '0' + 52;
    if (c == '+')
        return 62;
    if (c == '/')
        return 63;
    return -1;
}

struct Base64 {
    OggPackets& p;
    uint64_t left;
    uint64_t pos = 0;
    uint8_t out[3] = {};
    int have = 0, used = 0;
    bool done = false;

    bool quantum()
    {
        uint8_t in[4];
        if (done || left < 4 || p.read(in, 4) != 4)
            return false;
        left -= 4;
        uint32_t w = 0;
        int pad = 0;
        for (int i = 0; i < 4; i++) {
            int v = in[i] == '=' && i >= 2 ? 0 : pad ? -1 : b64_value(in[i]);
            if (v < 0)
                return false;
            if (in[i] == '=')
                pad++;
            w = w << 6 | (uint32_t)v;
        }
        out[0] = (uint8_t)(w >> 16);
        out[1] = (uint8_t)(w >> 8);
        out[2] = (uint8_t)w;
        have = 3 - pad;
        used = 0;
        done = pad > 0;
        return true;
    }

    bool get(uint64_t off, void* dst, size_t n)
    {
        uint8_t* d = (uint8_t*)dst;
        if (off < pos)
            return false;
        while (pos < off + n) {
            if (used == have && !quantum())
                return false;
            if (pos >= off)
                d[pos - off] = out[used];
            used++;
            pos++;
        }
        return true;
    }
};

void ogg_picture_value(OggPackets& p, uint64_t chars, uint64_t at, Tags& t, int& best, uint64_t target,
                       std::vector<uint8_t>* image)
{
    Base64 b{p, chars};
    auto get = [&b](uint64_t o, void* d, size_t k) { return b.get(o, d, k); };
    int type;
    uint64_t data, n;
    if ((!image || at == target) && picture_block(get, 0, chars / 4 * 3, type, data, n) && n >= 8 &&
        n <= kOggArtCap) {
        if (image) {
            image->resize((size_t)n);
            if (!b.get(data, image->data(), image->size()) || art_kind_of(image->data(), image->size()) == ArtKind::None)
                image->clear();
        } else {
            uint8_t head[8];
            if ((type == 3 ? 2 : 1) > best && at && b.get(data, head, sizeof head) &&
                art_kind_of(head, sizeof head) != ArtKind::None)
                picture(t, ArtKind::Ogg, at, chars, type, best);
        }
    }
    p.skip(b.left);
}

std::string codec_name(const uint8_t* p, size_t n)
{
    std::string name;
    for (size_t i = 0; i < n; i++) {
        char c = (char)p[i];
        if (c >= 'A' && c <= 'Z')
            name += (char)(c - 'A' + 'a');
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            name += c;
    }
    return name;
}

std::string ogg_codec(const uint8_t* h, size_t n)
{
    if (n < 8 || (n < 16 && memcmp(h, "\x01vorbis", 7) == 0) || (n < 19 && memcmp(h, "OpusHead", 8) == 0))
        return "";
    if (memcmp(h, "OpusHead", 8) == 0)
        return "opus " + std::to_string(h[8] >> 4);
    return codec_name(h, 8);
}

bool ogg(const Reader& r, Tags& t, uint64_t target, std::vector<uint8_t>* image)
{
    OggPackets p(r.fd, r.size, &r.err, r.stop, &r.stopped);
    uint8_t h[19];
    if (!p.open())
        return false;
    size_t hn = p.read(h, sizeof h);
    bool opus = hn >= 19 && memcmp(h, "OpusHead", 8) == 0 && (h[8] >> 4) == 0;
    if (!opus && (hn < 16 || memcmp(h, "\x01vorbis", 7) != 0)) {
        t.unplayable = ogg_codec(h, hn);
        return false;
    }
    uint8_t channels = opus ? h[9] : h[11];
    uint32_t rate = opus ? 48000 : le32(h + 12);
    if (rate < 1 || rate > 768000)
        rate = 0;
    uint32_t preskip = opus ? le16(h + 10) : 0;
    Fields f{r.lyrics};
    f.opus = opus;
    int best = 0;
    const char* magic = opus ? "OpusTags" : "\x03vorbis";
    size_t ml = opus ? 8 : 7;
    uint8_t m[8], w[4];
    if (p.next() && p.read(m, ml) == ml && memcmp(m, magic, ml) == 0 && p.read(w, 4) == 4 && p.skip(le32(w)) &&
        p.read(w, 4) == 4) {
        uint32_t count = le32(w);
        std::string kv;
        for (uint32_t i = 0; i < count && !p.bad(); i++) {
            if (p.read(w, 4) != 4)
                break;
            uint32_t len = le32(w);
            uint64_t at = p.tell();
            char key[kPictureKeyLen];
            size_t kn = std::min<size_t>(len, kPictureKeyLen);
            if (p.read(key, kn) != kn)
                break;
            if (kn == kPictureKeyLen && strncasecmp(key, kPictureKey, kn) == 0) {
                ogg_picture_value(p, len - kn, at, t, best, target, image);
                if (image && at == target)
                    return true;
            } else if (image || len > kTextCap || (r.lyrics && (len > kLyricRaw || !lyrics_key(key, kn)))) {
                if (!p.skip(len - kn))
                    break;
            } else {
                kv.assign(key, kn);
                kv.resize(len);
                if (p.read(&kv[kn], len - kn) != len - kn)
                    break;
                if (utf8_valid(kv.data(), kv.size()))
                    comment(f, kv);
            }
        }
    }
    if (image)
        return true;
    t.rate = rate;
    t.channels = channels;
    t.codec = opus ? Codec::Opus : Codec::Vorbis;
    uint64_t g;
    if (rate && !r.lyrics && ogg_last_granule(r.fd, r.size, p.serial(), g, &r.err) && g < (1ull << 48)) {
        g = opus ? (g > preskip ? g - preskip : 0) : g;
        t.dur_ms = (uint32_t)std::min<uint64_t>(g * 1000 / rate, 0xFFFFFFFFu);
    }
    finish(f, t);
    return true;
}

const int kBitrates[2][3][16] = {
    {{0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448, 0},
        {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0},
        {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0}},
    {{0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256, 0},
        {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0},
        {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0}}};
const int kRates[3] = {44100, 48000, 32000};
constexpr uint64_t kMpegSlack = 4, kMpegRun = 8, kMpegAhead = 8 << 10;

std::atomic<uint32_t> g_walk_cap{kMp3WalkCap};

struct MpegFrame {
    uint32_t kind = 0;
    int rate = 0, kbps = 0, spf = 0;
    bool mono = false;
    size_t side = 0, len = 0;
};

struct MpegWalk {
    uint64_t frames = 0, bytes = 0;
    bool capped = false;
};

bool mpeg_frame(const uint8_t* p, MpegFrame& h)
{
    if (p[0] != 0xFF || (p[1] & 0xE0) != 0xE0)
        return false;
    int vid = p[1] >> 3 & 3, layer = p[1] >> 1 & 3, bri = p[2] >> 4, sri = p[2] >> 2 & 3, pad = p[2] >> 1 & 1;
    if (vid == 1 || layer == 0 || bri == 0 || bri == 15 || sri == 3)
        return false;
    bool v1 = vid == 3;
    int lay = 3 - layer;
    h.kind = (uint32_t)(p[1] & 0x1E) << 8 | (p[2] & 0x0C);
    h.rate = kRates[sri] >> (vid == 3 ? 0 : vid == 2 ? 1 : 2);
    h.kbps = kBitrates[v1 ? 0 : 1][lay][bri];
    h.spf = lay == 0 ? 384 : lay == 1 ? 1152 : v1 ? 1152 : 576;
    h.mono = (p[3] >> 6) == 3;
    h.side = lay == 2 ? (v1 ? (h.mono ? 17 : 32) : (h.mono ? 9 : 17)) : 0;
    h.len = lay == 0 ? (size_t)(12 * h.kbps * 1000 / h.rate + pad) * 4
                     : (size_t)(h.spf / 8 * h.kbps * 1000 / h.rate + pad);
    return true;
}

int mpeg_tag(const uint8_t* p, size_t room, const MpegFrame& h)
{
    size_t x = 4 + h.side;
    if (x + 4 <= room && (memcmp(p + x, "Xing", 4) == 0 || memcmp(p + x, "Info", 4) == 0))
        return 1;
    return room >= 40 && memcmp(p + 36, "VBRI", 4) == 0 ? 2 : 0;
}

bool mpeg_pair(const uint8_t* p, size_t room, MpegFrame& h)
{
    MpegFrame g;
    return mpeg_frame(p, h) && (h.len + 4 > room || (mpeg_frame(p + h.len, g) && g.kind == h.kind));
}

int mpeg_line(const Reader& r, uint64_t at, uint64_t end, const MpegFrame& h, double mean, uint64_t n)
{
    uint64_t q = at + (uint64_t)(double(n) * mean), lo = q > at + kMpegSlack ? q - kMpegSlack : at;
    std::vector<uint8_t> buf;
    size_t want = (size_t)std::min<uint64_t>(end > lo ? end - lo : 0, (kMpegRun + 1) * (h.len + 4) + 2 * kMpegSlack);
    if (!r.block(lo, want, buf))
        return -1;
    for (size_t i = 0; i <= 2 * kMpegSlack && i + 4 <= buf.size(); i++) {
        size_t p = i;
        uint64_t k = n;
        MpegFrame f;
        while (k <= n + kMpegRun && p + 4 <= buf.size() && mpeg_frame(&buf[p], f) && f.kind == h.kind &&
               f.kbps == h.kbps && std::fabs(double(lo + p - at) - double(k) * mean) <= kMpegSlack) {
            p += f.len;
            k++;
        }
        if (k > n + kMpegRun)
            return 1;
    }
    return 0;
}

int mpeg_cbr(const Reader& r, uint64_t at, uint64_t end, const MpegFrame& h)
{
    double mean = double(h.spf) / 8 * h.kbps * 1000 / h.rate;
    uint64_t total = (uint64_t)(double(end - at) / mean);
    if (total <= 2 * kMpegRun + 2)
        return 0;
    int mid = mpeg_line(r, at, end, h, mean, total / 2);
    return mid <= 0 ? mid : mpeg_line(r, at, end, h, mean, total - kMpegRun - 2);
}

bool mpeg_walk(const Reader& r, uint64_t at, uint64_t end, const MpegFrame& h, uint64_t cap, MpegWalk& w)
{
    std::vector<uint8_t> buf(kSyncScan);
    uint64_t first = at, base = at, have = 0;
    bool synced = true;
    while (at + 4 <= end) {
        if (at + kMpegAhead > base + have && base + have < end) {
            if (r.stop && r.stop->load(std::memory_order_relaxed)) {
                r.stopped = true;
                return false;
            }
            if (at - first >= cap) {
                w.capped = true;
                break;
            }
            if (at > base)
                posix_fadvise(r.fd, (off_t)base, (off_t)(at - base), POSIX_FADV_DONTNEED);
            have = std::min<uint64_t>(kSyncScan, end - at);
            if (!r.get(at, buf.data(), (size_t)have))
                return false;
            base = at;
        }
        const uint8_t* p = &buf[at - base];
        MpegFrame f;
        bool ok = (synced ? mpeg_frame(p, f) : mpeg_pair(p, (size_t)(base + have - at), f)) && f.kind == h.kind &&
                  at + f.len <= end;
        if (ok) {
            w.frames += !mpeg_tag(p, (size_t)(base + have - at), f);
            at += f.len;
        } else {
            at++;
        }
        synced = ok;
    }
    w.bytes = at - first;
    return true;
}

void mpeg_duration(const Reader& r, uint64_t start, uint64_t end, Tags& t)
{
    std::vector<uint8_t> buf;
    uint64_t scan = std::min<uint64_t>(kSyncScan, end > start ? end - start : 0);
    if (scan < 4 || !r.block(start, (size_t)scan, buf))
        return;
    for (size_t i = 0; i + 4 <= buf.size(); i++) {
        MpegFrame h;
        if (!mpeg_pair(buf.data() + i, buf.size() - i, h))
            continue;
        t.rate = (uint32_t)h.rate;
        t.channels = h.mono ? 1 : 2;
        size_t x = i + 4 + h.side;
        uint64_t at = start + i, span = end - at;
        uint32_t frames = 0, bytes = 0;
        int tag = mpeg_tag(buf.data() + i, buf.size() - i, h);
        if (tag == 1 && x + 12 <= buf.size()) {
            uint32_t flags = be32(&buf[x + 4]);
            size_t bx = x + 8 + (flags & 1 ? 4 : 0);
            if (flags & 1)
                frames = be32(&buf[x + 8]);
            if (flags & 2 && bx + 4 <= buf.size())
                bytes = be32(&buf[bx]);
        } else if (tag == 2 && i + 4 + 32 + 18 <= buf.size()) {
            frames = be32(&buf[i + 36 + 14]);
            bytes = be32(&buf[i + 36 + 10]);
        }
        if (frames && !(bytes && span > bytes + std::max<uint64_t>(kSyncScan, bytes / 100))) {
            t.dur_ms = (uint32_t)((uint64_t)frames * h.spf * 1000 / h.rate);
            return;
        }
        int cbr = mpeg_cbr(r, at, end, h);
        if (cbr < 0)
            return;
        if (cbr) {
            t.dur_ms = (uint32_t)(span * 8 / (uint64_t)h.kbps);
            return;
        }
        MpegWalk w;
        timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        bool ok = mpeg_walk(r, at, end, h, g_walk_cap.load(std::memory_order_relaxed), w);
        if (r.stopped)
            return;
        clock_gettime(CLOCK_MONOTONIC, &b);
        t.walked = true;
        t.walk_ms = (uint32_t)((b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000);
        if (!ok || !w.frames || !w.bytes)
            return;
        uint64_t n = w.capped ? (uint64_t)(double(w.frames) * double(span) / double(w.bytes)) : w.frames;
        t.dur_ms = (uint32_t)std::min<uint64_t>(n * h.spf * 1000 / h.rate, 0xFFFFFFFFu);
        t.dur_est = w.capped;
        return;
    }
}

void parse_apev2(const Reader& r, uint64_t end, Fields& f, Tags& t, int& best);

bool mp3(const Reader& r, Tags& t)
{
    Fields f{r.lyrics};
    int best = 0;
    uint64_t start = 0;
    for (int k = 0; k < kFlacId3Tags; k++) {
        uint64_t n = parse_id3v2(r, start, f, t, best);
        if (!n)
            break;
        start += n;
    }
    parse_id3v1(r, f);
    uint64_t end = r.size;
    uint8_t tail[3];
    if (r.size >= 128 && r.get(r.size - 128, tail, 3) && memcmp(tail, "TAG", 3) == 0)
        end -= 128;
    if (r.lyrics)
        parse_apev2(r, end, f, t, best);
    else
        mpeg_duration(r, start, end, t);
    t.codec = Codec::Mp3;
    finish(f, t);
    return true;
}

struct Mp4 {
    const Reader& r;
    Fields f;
    Tags& t;
    int best = 0;
    uint32_t timescale = 0;
    uint64_t duration = 0;

    bool atom(uint64_t pos, uint64_t end, uint64_t& body, uint64_t& next, char type[5]) const
    {
        uint8_t h[16];
        if (pos + 8 > end || !r.get(pos, h, 8))
            return false;
        uint64_t size = be32(h);
        memcpy(type, h + 4, 4);
        type[4] = 0;
        body = pos + 8;
        if (size == 1) {
            if (!r.get(pos + 8, h + 8, 8))
                return false;
            size = be64(h + 8);
            body = pos + 16;
        } else if (size == 0) {
            size = end - pos;
        }
        if (size < body - pos || size > end - pos)
            return false;
        next = pos + size;
        return true;
    }

    void freeform(uint64_t body, uint64_t end)
    {
        uint64_t b, next;
        char dt[5];
        std::string mean, name, value;
        std::vector<std::string> values;
        int guard = 0;
        for (uint64_t p = body; guard < 16 && atom(p, end, b, next, dt); p = next, guard++) {
            std::string* s = strcmp(dt, "mean") == 0 ? &mean : strcmp(dt, "name") == 0 ? &name
                             : strcmp(dt, "data") == 0 ? &value
                                                       : nullptr;
            uint64_t skip = s == &value ? 8 : 4;
            std::vector<uint8_t> buf;
            if (s && next - b >= skip && next - b - skip <= 1024 && r.block(b + skip, (size_t)(next - b - skip), buf)) {
                s->assign(buf.begin(), buf.end());
                if (s == &value)
                    values.push_back(value);
            }
        }
        upper(name);
        if (mean == "com.apple.iTunes" && name == "MUSICBRAINZ ARTIST ID")
            for (const std::string& v : values)
                mbid_tag(f, v);
        else if (mean == "com.apple.iTunes" && name == "ISRC")
            set_if_empty(f.isrc, trim(value));
        else if (mean == "com.apple.iTunes")
            gain_tag(f, name, trim(value));
    }

    void item(const char* type, uint64_t body, uint64_t end)
    {
        uint64_t b, next;
        char dt[5];
        int guard = 0;
        if (strcmp(type, "----") == 0) {
            freeform(body, end);
            return;
        }
        for (uint64_t p = body; guard < 64 && atom(p, end, b, next, dt); p = next, guard++) {
            if (strcmp(dt, "data") != 0 || next - b < 8)
                continue;
            uint8_t h[8];
            if (!r.get(b, h, 8))
                return;
            uint32_t kind = be32(h) & 0xFFFFFF;
            uint64_t v = b + 8, n = next - v;
            if (strcmp(type, "covr") == 0) {
                picture(t, sniff(r, v), v, n, 3, best);
                return;
            }
            if ((strcmp(type, "trkn") == 0 || strcmp(type, "disk") == 0) && n >= 4) {
                uint8_t d[4];
                if (r.get(v, d, 4)) {
                    std::string s = std::to_string(be16(d + 2));
                    set_if_empty(strcmp(type, "trkn") == 0 ? f.track : f.disc, s);
                }
                return;
            }
            if (strcmp(type, "gnre") == 0 && n >= 2) {
                uint8_t d[2];
                if (r.get(v, d, 2) && be16(d) >= 1 && be16(d) <= kGenreCount)
                    set_if_empty(f.genre, kGenres[be16(d) - 1]);
                return;
            }
            if (strcmp(type, "cpil") == 0 && kind == 21 && n >= 1) {
                uint8_t d;
                if (r.get(v, &d, 1))
                    set_if_empty(f.compilation, d ? "1" : "0");
                return;
            }
            if (strcmp(type, "stik") == 0 && n >= 1) {
                uint8_t d;
                if (r.get(v + n - 1, &d, 1))
                    t.stik2 = d == 2;
                return;
            }
            std::vector<uint8_t> buf;
            bool skip = r.lyrics && (strcmp(type, "\xA9lyr") != 0 || n > kLyricRaw);
            if (kind != 1 || skip || !r.block(v, (size_t)n, buf))
                return;
            std::string s = trim(std::string(buf.begin(), buf.end()));
            if (!utf8_valid(s.data(), s.size()))
                return;
            if (strcmp(type, "\xA9nam") == 0)
                set_if_empty(f.title, s);
            else if (strcmp(type, "\xA9" "ART") == 0) {
                if (f.artist.empty())
                    f.artist.push_back(s);
            } else if (strcmp(type, "aART") == 0)
                set_if_empty(f.album_artist, s);
            else if (strcmp(type, "\xA9" "alb") == 0)
                set_if_empty(f.album, s);
            else if (strcmp(type, "\xA9gen") == 0)
                set_if_empty(f.genre, s);
            else if (strcmp(type, "\xA9" "day") == 0)
                set_if_empty(f.date, s);
            else if (strcmp(type, "\xA9lyr") == 0)
                lyric(f, 0, s);
            return;
        }
    }

    struct Stream {
        uint32_t rate = 0;
        uint8_t depth = 0, channels = 0;
    };

    void stsd(uint64_t body, uint64_t end)
    {
        uint64_t b, next;
        char ty[5];
        uint8_t e[64];
        if (!atom(body + 8, end, b, next, ty) || (strcmp(ty, "mp4a") != 0 && strcmp(ty, "alac") != 0) ||
            next - b < 28 || !r.get(b, e, 28))
            return;
        bool alac = strcmp(ty, "alac") == 0;
        if (t.codec == Codec::None)
            t.codec = alac ? Codec::Alac : Codec::Aac;
        uint16_t version = be16(e + 8);
        uint64_t skip = version == 0 ? 28 : version == 1 ? 44 : version == 2 ? 64 : 0;
        Stream s;
        s.rate = be32(e + 24) >> 16;
        s.depth = (uint8_t)be16(e + 18);
        if (version < 2)
            s.channels = channel_count(be16(e + 16));
        if (version == 2) {
            if (next - b < skip || !r.get(b + 28, e + 28, 36))
                return;
            uint64_t rb = be64(e + 32);
            double rate;
            memcpy(&rate, &rb, sizeof rate);
            s.rate = rate >= 1 && rate <= 1e7 ? (uint32_t)(rate + 0.5) : 0;
            s.depth = (uint8_t)std::min<uint32_t>(be32(e + 48), 255);
            s.channels = channel_count(be32(e + 40));
        }
        if (skip && next - b >= skip)
            codec_config(alac, b + skip, next, s, 0);
        if (!t.depth)
            t.depth = s.depth;
        if (!t.rate)
            t.rate = s.rate;
        if (!t.channels)
            t.channels = s.channels;
    }

    void codec_config(bool alac, uint64_t pos, uint64_t end, Stream& s, int level) const
    {
        uint64_t b, next;
        char ty[5];
        for (int guard = 0; guard < 16 && atom(pos, end, b, next, ty); guard++, pos = next) {
            if (strcmp(ty, "wave") == 0 && level == 0) {
                codec_config(alac, b, next, s, 1);
                return;
            }
            if (alac && strcmp(ty, "alac") == 0) {
                uint8_t c[28];
                if (next - b >= 28 && r.get(b, c, 28)) {
                    if (c[9])
                        s.depth = c[9];
                    if (c[13])
                        s.channels = c[13];
                    if (be32(c + 24) >= 1 && be32(c + 24) <= 10000000)
                        s.rate = be32(c + 24);
                }
                return;
            }
            if (!alac && strcmp(ty, "esds") == 0) {
                std::vector<uint8_t> d;
                uint32_t rate = 0;
                if (next - b > 4 && r.block(b + 4, (size_t)std::min<uint64_t>(next - b - 4, 256), d))
                    if (uint8_t n = esds_config(d, s.channels, rate))
                        s.channels = n;
                if (rate && s.rate != 2 * rate)
                    s.rate = rate;
                return;
            }
        }
    }

    static bool descriptor(const std::vector<uint8_t>& d, size_t& at, uint8_t tag, size_t& end)
    {
        if (at >= end || d[at] != tag)
            return false;
        at++;
        size_t len = 0;
        for (int i = 0; i < 4; i++) {
            if (at >= end)
                return false;
            uint8_t c = d[at++];
            len = len << 7 | (c & 0x7F);
            if (!(c & 0x80))
                break;
        }
        if (len > end - at)
            return false;
        end = at + len;
        return true;
    }

    static uint8_t esds_config(const std::vector<uint8_t>& d, uint16_t entry, uint32_t& rate)
    {
        static const uint32_t kAacRates[13] = {96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                               22050, 16000, 12000, 11025, 8000,  7350};
        size_t at = 0, end = d.size();
        if (!descriptor(d, at, 3, end) || end - at < 3)
            return 0;
        uint8_t flags = d[at + 2];
        at += 3;
        if (flags & 0x80)
            at += 2;
        if ((flags & 0x40) && at < end)
            at += 1 + d[at];
        if (flags & 0x20)
            at += 2;
        if (at > end || !descriptor(d, at, 4, end) || end - at < 13)
            return 0;
        at += 13;
        if (!descriptor(d, at, 5, end))
            return 0;
        uint64_t bits = 0;
        int have = 0;
        auto take = [&](int n) {
            while (have < n && at < end) {
                bits = bits << 8 | d[at++];
                have += 8;
            }
            if (have < n)
                return -1;
            have -= n;
            return (int)(bits >> have & ((1u << n) - 1));
        };
        auto frequency = [&]() {
            int i = take(4);
            if (i == 15) {
                int x = take(24);
                return x < 0 ? -1 : x >= 1 && x <= 10000000 ? x : 0;
            }
            return i < 0 ? -1 : i < 13 ? (int)kAacRates[i] : 0;
        };
        int aot = take(5);
        if (aot == 31) {
            int x = take(6);
            aot = x < 0 ? -1 : 32 + x;
        }
        int freq = aot < 0 ? -1 : frequency();
        if (freq < 0)
            return 0;
        rate = (uint32_t)freq;
        int config = take(4);
        if (config < 0)
            return 0;
        if (aot == 5 || aot == 29) {
            int ext = frequency();
            if (ext > 0)
                rate = (uint32_t)ext;
        }
        if (aot == 29 || (config == 1 && entry == 2))
            return 2;
        static const uint8_t kConfig[16] = {0, 1, 2, 3, 4, 5, 6, 8, 0, 0, 0, 7, 8, 24, 8, 0};
        return kConfig[config];
    }

    struct Trak {
        uint32_t id = 0, chap = 0, scale = 0;
        char handler[5] = {};
        uint64_t box[5][2] = {};
    };

    std::vector<Chapter> chpl_;
    uint64_t moov_ = 0, moov_end_ = 0;
    bool chap_ = false;

    static uint32_t ms_of(uint64_t v, uint64_t scale) { return (uint32_t)std::min<uint64_t>(v / scale, UINT32_MAX); }

    void chpl(uint64_t body, uint64_t end)
    {
        uint8_t h[9];
        if (!chpl_.empty() || end - body < 9 || !r.get(body, h, 9))
            return;
        uint64_t at = body + (h[0] == 1 ? 9 : 5);
        uint32_t n = h[0] == 1 ? be32(h + 5) : h[4];
        char title[256];
        for (uint32_t i = 0; i < n && at + 9 <= end && chpl_.size() < kChapterCap; i++) {
            uint8_t e[9];
            if (!r.get(at, e, 9))
                break;
            size_t len = e[8];
            if (len > end - at - 9 || !r.get(at + 9, title, len))
                break;
            chpl_.push_back({ms_of(be64(e), 10000), chapter_title(text8(title, len))});
            at += 9 + len;
        }
    }

    void trak(uint64_t pos, uint64_t end, Trak& k, int depth) const
    {
        static const char* const kTables[5] = {"stts", "stsc", "stsz", "stco", "co64"};
        uint64_t b, next;
        char ty[5];
        uint8_t h[24];
        for (int guard = 0; guard < 256 && depth < 4 && atom(pos, end, b, next, ty); guard++, pos = next) {
            if (strcmp(ty, "mdia") == 0 || strcmp(ty, "minf") == 0 || strcmp(ty, "stbl") == 0 ||
                strcmp(ty, "tref") == 0)
                trak(b, next, k, depth + 1);
            else if (strcmp(ty, "tkhd") == 0 && next - b >= 24 && r.get(b, h, 24))
                k.id = be32(h + (h[0] == 1 ? 20 : 12));
            else if (strcmp(ty, "mdhd") == 0 && next - b >= 24 && r.get(b, h, 24))
                k.scale = be32(h + (h[0] == 1 ? 20 : 12));
            else if (strcmp(ty, "hdlr") == 0 && !k.handler[0] && next - b >= 12 && r.get(b, h, 12))
                memcpy(k.handler, h + 8, 4);
            else if (strcmp(ty, "chap") == 0 && !k.chap && next - b >= 4 && r.get(b, h, 4))
                k.chap = be32(h);
            for (int i = 0; i < 5; i++)
                if (strcmp(ty, kTables[i]) == 0 && !k.box[i][0]) {
                    k.box[i][0] = b;
                    k.box[i][1] = next;
                }
        }
    }

    bool rows(const uint64_t box[2], size_t skip, size_t width, std::vector<uint8_t>& out, uint32_t& n) const
    {
        uint8_t c[4];
        if (!box[0] || box[1] - box[0] < skip || !r.get(box[0] + skip - 4, c, 4))
            return false;
        n = std::min<uint32_t>(be32(c), (uint32_t)kChapterCap);
        if ((uint64_t)n * width > box[1] - box[0] - skip)
            return false;
        out.resize((size_t)n * width);
        return out.empty() || r.get(box[0] + skip, out.data(), out.size());
    }

    std::vector<Chapter> text_track() const
    {
        std::vector<Chapter> out;
        std::vector<Trak> traks;
        uint64_t b, next, p = moov_;
        char ty[5];
        for (int guard = 0; guard < 4096 && moov_end_ && traks.size() < 64 && atom(p, moov_end_, b, next, ty);
             guard++, p = next)
            if (strcmp(ty, "trak") == 0) {
                traks.emplace_back();
                trak(b, next, traks.back(), 0);
            }
        const Trak *snd = nullptr, *tx = nullptr;
        for (const Trak& k : traks)
            if (!snd && strcmp(k.handler, "soun") == 0)
                snd = &k;
        for (const Trak& k : traks)
            if (snd && snd->chap && k.id == snd->chap &&
                (strcmp(k.handler, "text") == 0 || strcmp(k.handler, "sbtl") == 0))
                tx = &k;
        if (!tx || !tx->scale)
            return out;
        bool wide = tx->box[4][0] != 0;
        std::vector<uint8_t> tts, tsc, tsz, tco;
        uint32_t ntts, ntsc, nsz, nco;
        uint8_t fixed[4];
        if (!rows(tx->box[0], 8, 8, tts, ntts) || !rows(tx->box[1], 8, 12, tsc, ntsc) ||
            !rows(tx->box[wide ? 4 : 3], 8, wide ? 8 : 4, tco, nco) || !tx->box[2][0] ||
            tx->box[2][1] - tx->box[2][0] < 12 || !r.get(tx->box[2][0] + 4, fixed, 4))
            return out;
        uint32_t size = be32(fixed);
        if (size) {
            uint8_t c[4];
            if (!r.get(tx->box[2][0] + 8, c, 4))
                return out;
            nsz = std::min<uint32_t>(be32(c), (uint32_t)kChapterCap);
        } else if (!rows(tx->box[2], 12, 4, tsz, nsz)) {
            return out;
        }
        if (!ntsc || !nco)
            return out;
        uint64_t time = 0, off = wide ? be64(tco.data()) : be32(tco.data());
        uint32_t ts = 0, ts_left = ntts ? be32(tts.data()) : 0, sc = 0, chunk = 1, in_chunk = 0;
        uint8_t buf[2 + kChapterTitleCap];
        for (uint32_t i = 0; i < nsz; i++) {
            while (!ts_left && ++ts < ntts)
                ts_left = be32(tts.data() + ts * 8);
            if (!ts_left)
                break;
            uint32_t len = size ? size : be32(tsz.data() + i * 4);
            size_t want = std::min<size_t>(len, sizeof buf);
            std::string title;
            if (want >= 2 && r.get(off, buf, want)) {
                size_t n = std::min<size_t>(be16(buf), want - 2);
                if (n >= 2 && buf[2] == 0xFE && buf[3] == 0xFF)
                    title = utf16_to_utf8(buf + 4, n - 2, true);
                else if (n >= 2 && buf[2] == 0xFF && buf[3] == 0xFE)
                    title = utf16_to_utf8(buf + 4, n - 2, false);
                else
                    title = text8((const char*)buf + 2, n);
            }
            out.push_back({ms_of(time * 1000, tx->scale), chapter_title(trim(title))});
            time += be32(tts.data() + ts * 8 + 4);
            ts_left--;
            off += len;
            while (sc + 1 < ntsc && be32(tsc.data() + (sc + 1) * 12) <= chunk)
                sc++;
            if (++in_chunk < be32(tsc.data() + sc * 12 + 4))
                continue;
            in_chunk = 0;
            if (++chunk > nco)
                break;
            off = wide ? be64(tco.data() + (chunk - 1) * 8) : be32(tco.data() + (chunk - 1) * 4);
            while (sc + 1 < ntsc && be32(tsc.data() + (sc + 1) * 12) <= chunk)
                sc++;
        }
        return out;
    }

    void chapters()
    {
        std::vector<Chapter> qt = chap_ ? text_track() : std::vector<Chapter>();
        t.chapters = qt.size() > chpl_.size() ? std::move(qt) : std::move(chpl_);
        std::stable_sort(t.chapters.begin(), t.chapters.end(),
                         [](const Chapter& a, const Chapter& b) { return a.start_ms < b.start_ms; });
    }

    void walk(uint64_t pos, uint64_t end, int depth)
    {
        uint64_t b, next;
        char ty[5];
        for (int guard = 0; guard < 4096 && atom(pos, end, b, next, ty); guard++, pos = next) {
            if (depth > 8)
                return;
            if (strcmp(ty, "moov") == 0 && !moov_end_) {
                moov_ = b;
                moov_end_ = next;
            }
            if (strcmp(ty, "moov") == 0 || strcmp(ty, "udta") == 0 || strcmp(ty, "trak") == 0 ||
                strcmp(ty, "mdia") == 0 || strcmp(ty, "minf") == 0 || strcmp(ty, "stbl") == 0 ||
                strcmp(ty, "tref") == 0) {
                walk(b, next, depth + 1);
            } else if (strcmp(ty, "chap") == 0) {
                chap_ = true;
            } else if (strcmp(ty, "chpl") == 0 && !r.lyrics) {
                chpl(b, next);
            } else if (strcmp(ty, "meta") == 0) {
                walk(b + 4, next, depth + 1);
            } else if (strcmp(ty, "ilst") == 0) {
                uint64_t ib, inext;
                char it[5];
                int items = 0;
                for (uint64_t p = b; items < 4096 && atom(p, next, ib, inext, it); p = inext, items++)
                    item(it, ib, inext);
            } else if (strcmp(ty, "mvhd") == 0) {
                uint8_t h[32];
                if (r.get(b, h, 32)) {
                    if (h[0] == 1) {
                        timescale = be32(h + 20);
                        duration = be64(h + 24);
                    } else {
                        timescale = be32(h + 12);
                        duration = be32(h + 16);
                    }
                }
            } else if (strcmp(ty, "stsd") == 0) {
                stsd(b, next);
            }
        }
    }
};

bool mp4(const Reader& r, Tags& t)
{
    uint8_t h[8];
    if (!r.get(4, h, 4) || memcmp(h, "ftyp", 4) != 0)
        return false;
    Mp4 m{r, {r.lyrics}, t};
    m.walk(0, r.size, 0);
    if (m.timescale)
        t.dur_ms = (uint32_t)(m.duration * 1000 / m.timescale);
    if (!r.lyrics)
        m.chapters();
    finish(m.f, t);
    return true;
}

bool wav(const Reader& r, Tags& t)
{
    uint8_t h[12];
    if (!r.get(0, h, 12) || memcmp(h, "RIFF", 4) != 0 || memcmp(h + 8, "WAVE", 4) != 0)
        return false;
    Fields f{r.lyrics};
    int best = 0;
    uint64_t pos = 12, data_len = 0;
    uint32_t byte_rate = 0;
    std::vector<uint8_t> buf;
    for (int guard = 0; guard < 1024 && pos + 8 <= r.size; guard++) {
        uint8_t c[8];
        if (!r.get(pos, c, 8))
            break;
        uint32_t len = le32(c + 4);
        uint64_t body = pos + 8;
        if (memcmp(c, "fmt ", 4) == 0 && len >= 16) {
            uint8_t fm[16];
            if (r.get(body, fm, 16)) {
                t.channels = channel_count(le16(fm + 2));
                t.rate = le32(fm + 4);
                byte_rate = le32(fm + 8);
                t.depth = (uint8_t)le16(fm + 14);
            }
        } else if (memcmp(c, "data", 4) == 0) {
            data_len = std::min<uint64_t>(len, r.size - body);
        } else if (memcmp(c, "LIST", 4) == 0 && len >= 4 && r.block(body, len, buf) && memcmp(buf.data(), "INFO", 4) == 0) {
            size_t q = 4;
            while (q + 8 <= buf.size()) {
                uint32_t sl = le32(&buf[q + 4]);
                if (sl > buf.size() - q - 8)
                    break;
                std::string id((const char*)&buf[q], 4);
                std::string v = text8((const char*)buf.data() + q + 8, sl);
                if (id == "INAM")
                    set_if_empty(f.title, v);
                else if (id == "IART" && f.artist.empty() && !v.empty())
                    f.artist.push_back(v);
                else if (id == "IPRD")
                    set_if_empty(f.album, v);
                else if (id == "IGNR")
                    set_if_empty(f.genre, v);
                else if (id == "ICRD")
                    set_if_empty(f.date, v);
                else if (id == "ITRK" || id == "IPRT")
                    set_if_empty(f.track, v);
                q += 8 + sl + (sl & 1);
            }
        } else if (memcmp(c, "id3 ", 4) == 0 || memcmp(c, "ID3 ", 4) == 0) {
            parse_id3v2(r, body, f, t, best);
        }
        pos = body + len + (len & 1);
    }
    if (byte_rate)
        t.dur_ms = (uint32_t)(data_len * 1000 / byte_rate);
    t.codec = Codec::Wav;
    finish(f, t);
    return true;
}

uint32_t aiff_rate(const uint8_t* p)
{
    uint32_t e = be16(p);
    if (e < 16383 || e > 16383 + 31)
        return 0;
    return (uint32_t)(be64(p + 2) >> (63 - (e - 16383)));
}

bool aiff(const Reader& r, Tags& t)
{
    uint8_t h[12];
    if (!r.get(0, h, 12) || memcmp(h, "FORM", 4) != 0 ||
        (memcmp(h + 8, "AIFF", 4) != 0 && memcmp(h + 8, "AIFC", 4) != 0))
        return false;
    Fields f{r.lyrics};
    int best = 0;
    uint64_t pos = 12, frames = 0;
    std::string name, auth;
    std::vector<uint8_t> buf;
    for (int guard = 0; guard < 1024 && pos + 8 <= r.size; guard++) {
        uint8_t c[8];
        if (!r.get(pos, c, 8))
            break;
        uint32_t len = be32(c + 4);
        uint64_t body = pos + 8;
        if (memcmp(c, "COMM", 4) == 0 && len >= 18) {
            uint8_t cm[18];
            if (r.get(body, cm, 18)) {
                t.channels = channel_count(be16(cm));
                frames = be32(cm + 2);
                t.depth = (uint8_t)std::min<uint32_t>(be16(cm + 6), 255);
                t.rate = aiff_rate(cm + 8);
            }
        } else if (memcmp(c, "NAME", 4) == 0 && r.block(body, len, buf)) {
            name = text8((const char*)buf.data(), buf.size());
        } else if (memcmp(c, "AUTH", 4) == 0 && r.block(body, len, buf)) {
            auth = text8((const char*)buf.data(), buf.size());
        } else if (memcmp(c, "ID3 ", 4) == 0 || memcmp(c, "id3 ", 4) == 0) {
            parse_id3v2(r, body, f, t, best);
        }
        pos = body + len + (len & 1);
    }
    set_if_empty(f.title, name);
    if (f.artist.empty() && !auth.empty())
        f.artist.push_back(auth);
    if (t.rate)
        t.dur_ms = (uint32_t)(frames * 1000 / t.rate);
    t.codec = Codec::Aiff;
    finish(f, t);
    return true;
}

bool caf(const Reader& r, Tags& t)
{
    uint8_t h[32];
    if (!r.get(0, h, 8) || memcmp(h, "caff", 4) != 0)
        return false;
    Fields f{r.lyrics};
    uint64_t pos = 8, data = 0, frames = 0;
    uint32_t bpp = 0, flags = 0, bits = 0, cookie_bits = 0;
    bool alac = false, lpcm = false, pakt = false;
    std::string codec;
    std::vector<uint8_t> buf;
    for (int guard = 0; guard < 1024 && pos + 12 <= r.size; guard++) {
        if (!r.get(pos, h, 12))
            break;
        int64_t size = (int64_t)be64(h + 4);
        uint64_t body = pos + 12, left = r.size - body;
        if (size < -1)
            break;
        uint64_t len = size < 0 ? left : (uint64_t)size;
        if (memcmp(h, "desc", 4) == 0 && len >= 32 && r.get(body, h, 32)) {
            uint64_t rb = be64(h);
            double rate;
            memcpy(&rate, &rb, sizeof rate);
            t.rate = rate >= 1 && rate <= 1e7 ? (uint32_t)(rate + 0.5) : 0;
            alac = memcmp(h + 8, "alac", 4) == 0;
            flags = be32(h + 12);
            lpcm = memcmp(h + 8, "lpcm", 4) == 0 && !(flags & 1);
            codec = codec_name(h + 8, 4) + (memcmp(h + 8, "lpcm", 4) == 0 && (flags & 1) ? " float" : "");
            bpp = be32(h + 16);
            t.channels = channel_count(be32(h + 24));
            bits = be32(h + 28);
        } else if (memcmp(h, "kuki", 4) == 0 && r.block(body, std::min<uint64_t>(len, 48), buf)) {
            size_t at = 0;
            for (const char* atom : {"frma", "alac"})
                if (buf.size() >= at + 12 && memcmp(&buf[at + 4], atom, 4) == 0)
                    at += 12;
            if (buf.size() >= at + 24)
                cookie_bits = buf[at + 5];
        } else if (memcmp(h, "pakt", 4) == 0 && len >= 24 && r.get(body, h, 24)) {
            int64_t valid = (int64_t)be64(h + 8);
            pakt = valid >= 0;
            frames = pakt ? (uint64_t)valid : 0;
        } else if (memcmp(h, "data", 4) == 0 && len >= 4) {
            data = std::min(len, left) - 4;
        } else if (memcmp(h, "info", 4) == 0 && len >= 4 && r.block(body, len, buf)) {
            uint32_t count = be32(buf.data());
            size_t q = 4;
            for (uint32_t i = 0; i < count && q < buf.size(); i++) {
                size_t k = strnlen((const char*)&buf[q], buf.size() - q);
                if (q + k + 1 >= buf.size())
                    break;
                size_t v = strnlen((const char*)&buf[q + k + 1], buf.size() - q - k - 1);
                std::string key((const char*)&buf[q], k), value = text8((const char*)&buf[q + k + 1], v);
                if (key == "track number" || key == "track")
                    key = "TRACKNUMBER";
                else if (key == "recorded date")
                    key = "DATE";
                comment(f, key + "=" + value);
                q += k + v + 2;
            }
        }
        if (size < 0 || len >= left)
            break;
        pos = body + len;
    }
    if (!alac && !lpcm) {
        t.unplayable = codec;
        return false;
    }
    if (alac) {
        static const uint8_t kAlacBits[] = {0, 16, 20, 24, 32};
        t.depth = (uint8_t)(cookie_bits ? cookie_bits : flags <= 4 ? kAlacBits[flags] : 0);
    } else {
        t.depth = (uint8_t)std::min<uint32_t>(bits, 255);
        if (!pakt && bpp)
            frames = data / bpp;
    }
    if (t.rate)
        t.dur_ms = (uint32_t)std::min<uint64_t>(std::min<uint64_t>(frames, 1ull << 40) * 1000 / t.rate, UINT32_MAX);
    t.codec = alac ? Codec::Alac : Codec::Caf;
    finish(f, t);
    return true;
}

void parse_apev2(const Reader& r, uint64_t end, Fields& f, Tags& t, int& best)
{
    uint8_t ft[32];
    if (end < 32 || !r.get(end - 32, ft, 32) || memcmp(ft, "APETAGEX", 8) != 0)
        return;
    uint32_t size = le32(ft + 12), count = le32(ft + 16);
    if (size < 32 || size > end)
        return;
    uint64_t pos = end - size;
    for (uint32_t i = 0; i < count && i < 256; i++) {
        uint8_t ih[8];
        if (pos + 8 >= end - 32 || !r.get(pos, ih, 8))
            break;
        uint32_t vlen = le32(ih), flags = le32(ih + 4);
        uint8_t kb[256];
        size_t kn = (size_t)std::min<uint64_t>(sizeof kb, end - 32 - (pos + 8));
        if (!kn || !r.get(pos + 8, kb, kn))
            break;
        const uint8_t* nul = (const uint8_t*)memchr(kb, 0, kn);
        if (!nul)
            break;
        std::string key((const char*)kb, (size_t)(nul - kb));
        uint64_t vpos = pos + 8 + key.size() + 1;
        if (vpos + vlen > end - 32)
            break;
        std::string up = key;
        for (char& c : up)
            if (c >= 'a' && c <= 'z')
                c -= 32;
        if (((flags >> 1) & 3) == 1 && up == "COVER ART (FRONT)" && vlen > 1) {
            uint8_t nb[256];
            size_t nn = (size_t)std::min<uint64_t>(sizeof nb, vlen);
            const uint8_t* z = r.get(vpos, nb, nn) ? (const uint8_t*)memchr(nb, 0, nn) : nullptr;
            uint64_t at = z ? vpos + (uint64_t)(z - nb) + 1 : vpos + vlen;
            if (at < vpos + vlen)
                picture(t, sniff(r, at), at, vpos + vlen - at, 3, best);
        } else if (((flags >> 1) & 3) == 0 && vlen <= kTextCap &&
                   (!f.lyrics_on || ((up == "LYRICS" || up == "UNSYNCEDLYRICS") && vlen <= kLyricRaw) ||
                    up == "ISRC")) {
            std::vector<uint8_t> v;
            if (r.block(vpos, vlen, v)) {
                if (up == "TRACK")
                    up = "TRACKNUMBER";
                else if (up == "DISC")
                    up = "DISCNUMBER";
                size_t a = 0;
                for (size_t b = 0; b <= v.size(); b++)
                    if (b == v.size() || v[b] == 0) {
                        comment(f, up + "=" + std::string((const char*)v.data() + a, b - a));
                        a = b + 1;
                    }
            }
        }
        pos = vpos + vlen;
    }
}

bool ape(const Reader& r, Tags& t)
{
    Fields f{r.lyrics};
    int best = 0;
    uint64_t start = 0;
    for (int k = 0; k < kFlacId3Tags; k++) {
        uint64_t n = parse_id3v2(r, start, f, t, best);
        if (!n)
            break;
        start += n;
    }
    uint8_t h[76];
    if (!r.get(start, h, sizeof h) || memcmp(h, "MAC ", 4) != 0)
        return false;
    uint16_t ver = le16(h + 4);
    uint32_t bpf = 0, final = 0, frames = 0;
    if (ver >= 3980) {
        uint32_t desc = le32(h + 8);
        uint8_t hd[24];
        if (!r.get(start + desc, hd, 24))
            return false;
        bpf = le32(hd + 4);
        final = le32(hd + 8);
        frames = le32(hd + 12);
        t.depth = (uint8_t)le16(hd + 16);
        t.channels = channel_count(le16(hd + 18));
        t.rate = le32(hd + 20);
    } else {
        uint16_t comp = le16(h + 6), flags = le16(h + 8);
        t.channels = channel_count(le16(h + 10));
        t.rate = le32(h + 12);
        frames = le32(h + 24);
        final = le32(h + 28);
        t.depth = flags & 1 ? 8 : flags & 8 ? 24 : 16;
        bpf = ver >= 3950 ? 73728 * 4 : ver >= 3900 || (ver >= 3800 && comp >= 4000) ? 73728 : 9216;
    }
    if (frames && t.rate)
        t.dur_ms = (uint32_t)(((uint64_t)(frames - 1) * bpf + final) * 1000 / t.rate);
    uint64_t end = r.size;
    uint8_t tail[3];
    if (r.size >= 128 && r.get(r.size - 128, tail, 3) && memcmp(tail, "TAG", 3) == 0)
        end -= 128;
    parse_apev2(r, end, f, t, best);
    parse_id3v1(r, f);
    t.codec = Codec::Ape;
    finish(f, t);
    return true;
}

bool wv(const Reader& r, Tags& t)
{
    static const uint32_t kRates[15] = {6000,  8000,  9600,  11025, 12000, 16000, 22050, 24000,
                                        32000, 44100, 48000, 64000, 88200, 96000, 192000};
    Fields f{r.lyrics};
    int best = 0;
    uint64_t start = 0;
    for (int k = 0; k < kFlacId3Tags; k++) {
        uint64_t n = parse_id3v2(r, start, f, t, best);
        if (!n)
            break;
        start += n;
    }
    uint8_t h[32];
    uint64_t pos = start;
    for (int k = 0;; k++) {
        if (!r.get(pos, h, sizeof h) || memcmp(h, "wvpk", 4) != 0 || le32(h + 4) < 24)
            return false;
        uint16_t ver = le16(h + 8);
        if (ver < 0x402 || ver > 0x410)
            return false;
        if (le32(h + 20))
            break;
        pos += (uint64_t)le32(h + 4) + 8;
        if (k == 17 || pos - start > kWvWalk)
            return false;
    }
    uint32_t flags = le32(h + 24), index = (flags >> 23) & 15, shift = 0;
    uint64_t rate = index < 15 ? kRates[index] : 44100;
    uint64_t n = std::min<uint64_t>(le32(h + 4) - 24, kWvSub);
    n = std::min<uint64_t>(n, r.size - std::min<uint64_t>(r.size, pos + 32));
    std::vector<uint8_t> b;
    if (n && r.block(pos + 32, (size_t)n, b)) {
        size_t i = 0;
        while (i + 2 <= b.size()) {
            uint8_t id = b[i];
            size_t len = (size_t)b[i + 1] << 1;
            i += 2;
            if (id & 0x80) {
                if (i + 2 > b.size())
                    break;
                len += (size_t)b[i] << 9 | (size_t)b[i + 1] << 17;
                i += 2;
            }
            size_t data = (id & 0x40) && len ? len - 1 : len;
            if ((id & 0x3f) == 0x27 && (data == 3 || data == 4) && i + data <= b.size())
                rate = b[i] | (uint32_t)b[i + 1] << 8 | (uint32_t)b[i + 2] << 16 |
                       (data == 4 ? (uint32_t)(b[i + 3] & 0x7f) << 24 : 0);
            else if ((id & 0x3f) == 0x0e && data && i < b.size())
                shift = b[i];
            i += len;
        }
    }
    uint64_t total = le32(h + 12) == UINT32_MAX ? 0 : le32(h + 12) + ((uint64_t)h[11] << 32) - h[11];
    if (le32(h + 16) || h[10])
        total = 0;
    t.channels = flags & 4 ? 1 : 2;
    uint64_t per = rate;
    if (flags & 0x80000000u) {
        per = shift <= 31 && rate << shift <= UINT32_MAX / 8 ? rate << shift : 0;
        t.rate = per && fa::dsd_rate_ratio((uint32_t)(per << 3)) ? (uint32_t)(per << 3) : 0;
        t.depth = 1;
    } else {
        int bits = (int)((flags & 3) + 1) * 8 - (int)((flags >> 13) & 31);
        t.rate = (uint32_t)rate;
        t.depth = (uint8_t)(bits > 1 ? bits : 0);
    }
    if (total && t.rate && per)
        t.dur_ms = (uint32_t)(total * 1000 / per);
    uint64_t end = r.size;
    uint8_t tail[3];
    if (r.size >= 128 && r.get(r.size - 128, tail, 3) && memcmp(tail, "TAG", 3) == 0)
        end -= 128;
    parse_apev2(r, end, f, t, best);
    parse_id3v1(r, f);
    t.codec = Codec::WavPack;
    finish(f, t);
    return true;
}

bool dsf(const Reader& r, Tags& t)
{
    uint8_t h[80];
    if (!r.get(0, h, sizeof h) || memcmp(h, "DSD ", 4) != 0 || memcmp(h + 28, "fmt ", 4) != 0)
        return false;
    Fields f{r.lyrics};
    int best = 0;
    t.channels = channel_count(le32(h + 52));
    t.rate = le32(h + 56);
    t.depth = 1;
    uint64_t samples = (uint64_t)le32(h + 64) | (uint64_t)le32(h + 68) << 32;
    if (t.rate)
        t.dur_ms = (uint32_t)(samples * 1000 / t.rate);
    uint64_t meta = (uint64_t)le32(h + 20) | (uint64_t)le32(h + 24) << 32;
    if (meta)
        parse_id3v2(r, meta, f, t, best);
    t.codec = Codec::Dsf;
    finish(f, t);
    return true;
}

bool dff(const Reader& r, Tags& t)
{
    uint8_t h[16];
    if (!r.get(0, h, 16) || memcmp(h, "FRM8", 4) != 0 || memcmp(h + 12, "DSD ", 4) != 0)
        return false;
    Fields f{r.lyrics};
    int best = 0;
    uint64_t end = std::min<uint64_t>(12 + be64(h + 4), r.size), pos = 16, data = 0;
    uint32_t channels = 0;
    t.depth = 1;
    for (int guard = 0; guard < 256 && pos + 12 <= end; guard++) {
        uint8_t c[12];
        if (!r.get(pos, c, 12))
            break;
        uint64_t len = be64(c + 4), body = pos + 12;
        if (memcmp(c, "PROP", 4) == 0) {
            uint64_t q = body + 4, qe = std::min(end, body + len);
            for (int g = 0; g < 64 && q + 12 <= qe; g++) {
                uint8_t s[16];
                if (!r.get(q, s, 16))
                    break;
                uint64_t sl = be64(s + 4);
                if (memcmp(s, "FS  ", 4) == 0)
                    t.rate = be32(s + 12);
                else if (memcmp(s, "CHNL", 4) == 0)
                    channels = be16(s + 12);
                q += 12 + sl + (sl & 1);
            }
        } else if (memcmp(c, "DSD ", 4) == 0 || memcmp(c, "DST ", 4) == 0) {
            data = memcmp(c, "DSD ", 4) == 0 ? len : 0;
        } else if (memcmp(c, "ID3 ", 4) == 0) {
            parse_id3v2(r, body, f, t, best);
        } else if (memcmp(c, "DIIN", 4) == 0) {
            uint64_t q = body, qe = std::min(end, body + len);
            for (int g = 0; g < 64 && q + 16 <= qe; g++) {
                uint8_t s[16];
                if (!r.get(q, s, 16))
                    break;
                uint64_t sl = be64(s + 4);
                uint32_t n = be32(s + 12);
                std::vector<uint8_t> v;
                if ((memcmp(s, "DITI", 4) == 0 || memcmp(s, "DIAR", 4) == 0) && n <= sl - 4 && r.block(q + 16, n, v)) {
                    std::string text = text8((const char*)v.data(), v.size());
                    if (memcmp(s, "DITI", 4) == 0)
                        set_if_empty(f.title, text);
                    else if (f.artist.empty() && !text.empty())
                        f.artist.push_back(text);
                }
                q += 12 + sl + (sl & 1);
            }
        }
        pos = body + len + (len & 1);
    }
    t.channels = channel_count(channels);
    if (data && channels && t.rate)
        t.dur_ms = (uint32_t)(data / channels * 8 * 1000 / t.rate);
    t.codec = Codec::Dff;
    finish(f, t);
    return true;
}

}

Format format_of(const char* name)
{
    const char* dot = strrchr(name, '.');
    if (!dot)
        return Format::None;
    dot++;
    if (strcasecmp(dot, "flac") == 0)
        return Format::Flac;
    if (strcasecmp(dot, "mp3") == 0)
        return Format::Mp3;
    if (strcasecmp(dot, "m4a") == 0 || strcasecmp(dot, "mp4") == 0 || (strcasecmp(dot, "m4b") == 0 && books_on()))
        return Format::Mp4;
    if (strcasecmp(dot, "wav") == 0)
        return Format::Wav;
    if (strcasecmp(dot, "aif") == 0 || strcasecmp(dot, "aiff") == 0 || strcasecmp(dot, "aifc") == 0)
        return Format::Aiff;
    if (strcasecmp(dot, "caf") == 0)
        return Format::Caf;
    if (strcasecmp(dot, "ape") == 0)
        return Format::Ape;
    if (strcasecmp(dot, "wv") == 0)
        return Format::WavPack;
    if (strcasecmp(dot, "dsf") == 0)
        return Format::Dsf;
    if (strcasecmp(dot, "dff") == 0)
        return Format::Dff;
    if (strcasecmp(dot, "ogg") == 0 || strcasecmp(dot, "oga") == 0 || strcasecmp(dot, "opus") == 0)
        return Format::Ogg;
    return Format::None;
}

ArtKind art_kind_of(const uint8_t* h, size_t n)
{
    if (n >= 3 && h[0] == 0xFF && h[1] == 0xD8 && h[2] == 0xFF)
        return ArtKind::Jpeg;
    if (n >= 8 && memcmp(h, "\x89PNG\r\n\x1a\n", 8) == 0)
        return ArtKind::Png;
    return ArtKind::None;
}

std::vector<std::string> split_artists(const std::vector<std::string>& values, const std::string& album_artist)
{
    std::vector<std::string> names;
    for (const std::string& raw : values) {
        std::string text = trim(raw);
        if (text.empty())
            continue;
        std::vector<std::string> parts;
        if (!album_artist.empty() && strcasecmp(text.c_str(), album_artist.c_str()) == 0) {
            parts.push_back(text);
        } else {
            std::string s;
            for (size_t i = 0; i < text.size(); i++) {
                if (text.compare(i, 3, " / ") == 0) {
                    s += "; ";
                    i += 2;
                } else if (text.compare(i, 2, ", ") == 0) {
                    s += "; ";
                    i += 1;
                } else {
                    s += text[i];
                }
            }
            size_t a = 0;
            while (a <= s.size()) {
                size_t b = s.find("; ", a);
                if (b == std::string::npos)
                    b = s.size();
                if (b > a)
                    parts.push_back(s.substr(a, b - a));
                a = b + 2;
            }
        }
        for (const std::string& p : parts) {
            std::string name = trim(p);
            if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end())
                names.push_back(name);
        }
    }
    return names;
}

namespace {

bool parse(const Reader& r, Format fmt, Tags& t)
{
    switch (fmt) {
    case Format::Flac: {
        uint64_t start = 0, last = 0;
        Fields f{r.lyrics};
        int best = 0;
        Tags id3;
        for (int k = 0; k < kFlacId3Tags; k++) {
            uint64_t n = parse_id3v2(r, start, f, id3, best);
            if (!n)
                break;
            last = start;
            start += n;
        }
        auto get = [&r](uint64_t o, void* b, size_t n) { return r.get(o, b, n); };
        if (start)
            start = flac_start(get, r.size, last + 10, start);
        return flac(r, start, t, f, id3.art);
    }
    case Format::Mp3:
        return mp3(r, t);
    case Format::Mp4:
        return mp4(r, t);
    case Format::Wav:
        return wav(r, t);
    case Format::Aiff:
        return aiff(r, t);
    case Format::Caf:
        return caf(r, t);
    case Format::Ape:
        return ape(r, t);
    case Format::WavPack:
        return wv(r, t);
    case Format::Dsf:
        return dsf(r, t);
    case Format::Dff:
        return dff(r, t);
    case Format::Ogg:
        return ogg(r, t, 0, nullptr);
    case Format::None:
        break;
    }
    return false;
}

}

bool read_tags(int fd, uint64_t size, Format fmt, Tags& t, int* err, const std::atomic<bool>* stop, bool* stopped)
{
    Reader r{fd, size};
    r.stop = stop;
    bool ok = parse(r, fmt, t);
    if (err)
        *err = r.err;
    if (stopped)
        *stopped = r.stopped;
    return ok;
}

void set_mp3_walk_cap(uint32_t bytes)
{
    g_walk_cap.store(bytes, std::memory_order_relaxed);
}

std::vector<std::string> read_lyrics(int fd, uint64_t size, Format fmt, std::string* isrc)
{
    Reader r{fd, size, true};
    Tags t;
    parse(r, fmt, t);
    if (isrc)
        *isrc = std::move(t.isrc);
    return std::move(t.lyrics);
}

bool ogg_picture(int fd, uint64_t size, std::vector<uint8_t>& out, int* err, const std::atomic<bool>* stop,
                 bool* stopped)
{
    Reader r{fd, size};
    r.stop = stop;
    Tags t;
    out.clear();
    bool ok = ogg(r, t, 0, nullptr) && t.art.kind == ArtKind::Ogg;
    Tags skip;
    ok = ok && ogg(r, skip, t.art.off, &out) && !out.empty();
    if (err)
        *err = r.err;
    if (stopped)
        *stopped = r.stopped;
    return ok;
}

}
