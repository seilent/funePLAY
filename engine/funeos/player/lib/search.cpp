#include "search.h"

#include <cstring>
#include <pthread.h>
#include <unistd.h>
#include <unordered_map>

#include "kana.h"
#include "util.h"

namespace fd {

namespace {

const char kExtA[] = "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiii**jjkkkllllllllllnnnnnnnnnoooooo@@rrrrrrssssssss"
                     "ttttttuuuuuuuuuuuuwwyyyzzzzzzs";
static_assert(sizeof kExtA == 129);

bool alnum(uint32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
bool wordy(uint32_t c) { return alnum(c) || c >= 0x80; }
bool punct(uint32_t c) { return c > ' ' && c < 0x7F && !alnum(c); }
bool kana(uint32_t c) { return c >= 0x3041 && c <= 0x30FF; }

uint32_t dakuten(uint32_t h)
{
    if (h == 0x3046)
        return 0x3094;
    if (h >= 0x304B && h <= 0x3062 && (h - 0x304B) % 2 == 0)
        return h + 1;
    if (h == 0x3064 || h == 0x3066 || h == 0x3068 || h == 0x309D)
        return h + 1;
    if (h >= 0x306F && h <= 0x307B && (h - 0x306F) % 3 == 0)
        return h + 1;
    return 0;
}

uint32_t handakuten(uint32_t h) { return h >= 0x306F && h <= 0x307B && (h - 0x306F) % 3 == 0 ? h + 2 : 0; }

void put_base(std::vector<uint32_t>& v, uint32_t c)
{
    if (c >= 0xE0 && c <= 0xFF) {
        static const char kLatin1[] = "aaaaaa*ceeeeiiii\x01nooooo\x02ouuuuy\x03y";
        char b = kLatin1[c - 0xE0];
        if (b == '*') {
            v.push_back('a');
            v.push_back('e');
        } else if (b >= 'a') {
            v.push_back((uint32_t)b);
        } else {
            v.push_back(c);
        }
        return;
    }
    if (c == 0xDF) {
        v.push_back('s');
        v.push_back('s');
        return;
    }
    if (c >= 0x100 && c <= 0x17F) {
        char b = kExtA[c - 0x100];
        if (b == '*') {
            v.push_back('i');
            v.push_back('j');
        } else if (b == '@') {
            v.push_back('o');
            v.push_back('e');
        } else {
            v.push_back((uint32_t)b);
        }
        return;
    }
    v.push_back(c);
}

struct Kana {
    const char* r;
    const char* k;
};

const Kana kRomaji[] = {
    {"a", "あ"}, {"i", "い"}, {"u", "う"}, {"e", "え"}, {"o", "お"},
    {"ka", "か"}, {"ki", "き"}, {"ku", "く"}, {"ke", "け"}, {"ko", "こ"},
    {"kya", "きゃ"}, {"kyu", "きゅ"}, {"kyo", "きょ"},
    {"ga", "が"}, {"gi", "ぎ"}, {"gu", "ぐ"}, {"ge", "げ"}, {"go", "ご"},
    {"gya", "ぎゃ"}, {"gyu", "ぎゅ"}, {"gyo", "ぎょ"},
    {"sa", "さ"}, {"si", "し"}, {"shi", "し"}, {"su", "す"}, {"se", "せ"}, {"so", "そ"},
    {"sha", "しゃ"}, {"sya", "しゃ"}, {"shu", "しゅ"}, {"syu", "しゅ"}, {"sho", "しょ"}, {"syo", "しょ"}, {"she", "しぇ"},
    {"za", "ざ"}, {"zi", "じ"}, {"ji", "じ"}, {"zu", "ず"}, {"ze", "ぜ"}, {"zo", "ぞ"},
    {"ja", "じゃ"}, {"zya", "じゃ"}, {"jya", "じゃ"}, {"ju", "じゅ"}, {"zyu", "じゅ"}, {"jyu", "じゅ"},
    {"jo", "じょ"}, {"zyo", "じょ"}, {"jyo", "じょ"}, {"je", "じぇ"},
    {"ta", "た"}, {"ti", "ち"}, {"chi", "ち"}, {"tu", "つ"}, {"tsu", "つ"}, {"te", "て"}, {"to", "と"},
    {"cha", "ちゃ"}, {"tya", "ちゃ"}, {"chu", "ちゅ"}, {"tyu", "ちゅ"}, {"cho", "ちょ"}, {"tyo", "ちょ"}, {"che", "ちぇ"},
    {"da", "だ"}, {"di", "ぢ"}, {"du", "づ"}, {"de", "で"}, {"do", "ど"},
    {"dya", "ぢゃ"}, {"dyu", "ぢゅ"}, {"dyo", "ぢょ"},
    {"na", "な"}, {"ni", "に"}, {"nu", "ぬ"}, {"ne", "ね"}, {"no", "の"},
    {"nya", "にゃ"}, {"nyu", "にゅ"}, {"nyo", "にょ"},
    {"ha", "は"}, {"hi", "ひ"}, {"hu", "ふ"}, {"fu", "ふ"}, {"he", "へ"}, {"ho", "ほ"},
    {"hya", "ひゃ"}, {"hyu", "ひゅ"}, {"hyo", "ひょ"},
    {"fa", "ふぁ"}, {"fi", "ふぃ"}, {"fe", "ふぇ"}, {"fo", "ふぉ"},
    {"ba", "ば"}, {"bi", "び"}, {"bu", "ぶ"}, {"be", "べ"}, {"bo", "ぼ"},
    {"bya", "びゃ"}, {"byu", "びゅ"}, {"byo", "びょ"},
    {"pa", "ぱ"}, {"pi", "ぴ"}, {"pu", "ぷ"}, {"pe", "ぺ"}, {"po", "ぽ"},
    {"pya", "ぴゃ"}, {"pyu", "ぴゅ"}, {"pyo", "ぴょ"},
    {"ma", "ま"}, {"mi", "み"}, {"mu", "む"}, {"me", "め"}, {"mo", "も"},
    {"mya", "みゃ"}, {"myu", "みゅ"}, {"myo", "みょ"},
    {"ya", "や"}, {"yu", "ゆ"}, {"yo", "よ"},
    {"ra", "ら"}, {"ri", "り"}, {"ru", "る"}, {"re", "れ"}, {"ro", "ろ"},
    {"rya", "りゃ"}, {"ryu", "りゅ"}, {"ryo", "りょ"},
    {"wa", "わ"}, {"wo", "を"},
    {"vu", "ゔ"},
};

bool vowel(char c) { return c == 'a' || c == 'i' || c == 'u' || c == 'e' || c == 'o'; }

size_t cps(std::string_view s)
{
    size_t n = 0;
    for (char c : s)
        n += ((unsigned char)c & 0xC0) != 0x80;
    return n;
}

uint32_t first_cp(std::string_view s)
{
    const char* p = s.data();
    return s.empty() ? 0 : utf8_next(p, p + s.size());
}

bool found(std::string_view text, std::string_view w, bool anywhere, bool short_word)
{
    for (size_t at = text.find(w); at != std::string_view::npos; at = text.find(w, at + 1)) {
        if (anywhere)
            return true;
        if (at > 0 && alnum((unsigned char)text[at - 1]))
            continue;
        size_t end = at + w.size();
        if (short_word && end < text.size() && alnum((unsigned char)text[end]))
            continue;
        return true;
    }
    return false;
}

}

std::string search_fold(std::string_view s)
{
    std::vector<uint32_t> v;
    v.reserve(s.size());
    const char* p = s.data();
    const char* end = p + s.size();
    while (p < end) {
        uint32_t c = nfkc(utf8_next(p, end));
        if (c == 0x2018 || c == 0x2019)
            c = '\'';
        if (c < 0x30F7 || c > 0x30FA)
            c = to_hiragana(c);
        if (c == 0x3099 || c == 0x309B || c == 0x309A || c == 0x309C) {
            uint32_t prev = v.empty() ? 0 : v.back();
            uint32_t to = c == 0x3099 || c == 0x309B ? dakuten(prev) : handakuten(prev);
            if (to)
                v.back() = to;
            continue;
        }
        if (c == 0x30FC)
            continue;
        if (c >= 0x300 && c <= 0x36F) {
            if (!v.empty() && v.back() < 0x80 && alnum(v.back()))
                continue;
            v.push_back(c);
            continue;
        }
        put_base(v, lower(c));
    }
    std::string out;
    out.reserve(v.size());
    bool space = false;
    for (size_t i = 0; i < v.size(); i++) {
        uint32_t c = v[i];
        if (punct(c) && (c == '\'' || c == '-') && i > 0 && i + 1 < v.size() && wordy(v[i - 1]) && wordy(v[i + 1]))
            continue;
        if (c <= ' ' || punct(c)) {
            space = !out.empty();
            continue;
        }
        if (space)
            out.push_back(' ');
        space = false;
        utf8_put(out, c);
    }
    return out;
}

std::string romaji_kana(std::string_view w)
{
    std::string out;
    size_t i = 0, n = w.size();
    while (i < n) {
        char c = w[i];
        char next = i + 1 < n ? w[i + 1] : 0;
        if (c == '-' || c == '\'') {
            i++;
            continue;
        }
        if (c < 'a' || c > 'z')
            return "";
        if (c == 'n' && !vowel(next) && next != 'y') {
            out += "ん";
            if (next == '\'')
                i += 2;
            else if (next == 'n') {
                char after = i + 2 < n ? w[i + 2] : 0;
                i += vowel(after) || after == 'y' ? 1 : 2;
            } else
                i++;
            continue;
        }
        if (!vowel(c) && c == next) {
            out += "っ";
            i++;
            continue;
        }
        if (c == 't' && next == 'c' && i + 2 < n && w[i + 2] == 'h') {
            out += "っ";
            i++;
            continue;
        }
        const Kana* hit = nullptr;
        size_t len = 0;
        for (const Kana& k : kRomaji) {
            size_t l = strlen(k.r);
            if (l > len && i + l <= n && w.compare(i, l, k.r) == 0) {
                hit = &k;
                len = l;
            }
        }
        if (!hit)
            return "";
        out += hit->k;
        i += len;
    }
    return out;
}

std::vector<SearchTerm> search_terms(std::string_view query)
{
    std::vector<uint32_t> q;
    const char* p = query.data();
    const char* end = p + query.size();
    while (p < end) {
        uint32_t c = nfkc(utf8_next(p, end));
        q.push_back(c == 0x2018 || c == 0x2019 ? '\'' : c);
    }
    std::vector<std::string> words(1);
    for (size_t i = 0; i < q.size(); i++) {
        uint32_t c = q[i];
        bool split = c <= ' ' || (c < 0x80 && strchr("!\"%&()+;<>{}", (int)c));
        if ((c == '\'' || c == '-') && !(i > 0 && i + 1 < q.size() && wordy(q[i - 1]) && wordy(q[i + 1])))
            split = true;
        if (split) {
            if (!words.back().empty())
                words.emplace_back();
            continue;
        }
        utf8_put(words.back(), lower(c));
    }
    std::vector<SearchTerm> out;
    for (const std::string& w : words) {
        if (out.size() >= kSearchKeywords)
            break;
        SearchTerm t;
        t.latin = search_fold(w);
        if (t.latin.empty())
            continue;
        bool roman = !w.empty();
        for (char c : w)
            roman = roman && ((c >= 'a' && c <= 'z') || c == '-' || c == '\'');
        if (roman) {
            t.kana = search_fold(romaji_kana(w));
            if (cps(t.kana) < 2)
                t.kana.clear();
        }
        out.push_back(std::move(t));
    }
    return out;
}

bool search_match(std::string_view text, std::string_view w)
{
    if (w.empty())
        return false;
    uint32_t f = first_cp(w);
    return found(text, w, kana(f) || han(f), w.size() == 1);
}

std::shared_ptr<const SearchIndex> SearchIndex::build(const std::shared_ptr<const Snapshot>& sp)
{
    const Snapshot& s = *sp;
    std::shared_ptr<SearchIndex> x(new SearchIndex());
    x->of_ = sp;
    x->artists_ = s.artists();
    x->albums_ = s.albums();
    x->tracks_ = s.tracks();
    size_t n = (size_t)x->artists_ + x->albums_ + x->tracks_;
    x->off_.reserve(n + 1);
    x->off_.push_back(0);
    auto add = [&](const char* str) {
        std::string f = search_fold(str);
        x->text_.insert(x->text_.end(), f.begin(), f.end());
        x->off_.push_back((uint32_t)x->text_.size());
    };
    for (uint32_t a = 0; a < x->artists_; a++)
        add(s.str(s.artist(a).name));
    for (uint32_t b = 0; b < x->albums_; b++)
        add(s.str(s.album(b).title));
    for (uint32_t t = 0; t < x->tracks_; t++)
        add(s.str(s.track(t).title));
    std::unordered_map<uint32_t, uint32_t> seen;
    x->by_artist_.resize(x->albums_);
    for (uint32_t b = 0; b < x->albums_; b++) {
        auto it = seen.emplace(s.album(b).artist, (uint32_t)x->off_.size() - 1);
        if (it.second)
            add(s.str(s.album(b).artist));
        x->by_artist_[b] = it.first->second;
    }
    x->text_.shrink_to_fit();
    x->off_.shrink_to_fit();
    return x;
}

std::shared_ptr<const SearchHits> SearchIndex::find(const Snapshot& s, std::string_view query) const
{
    return run(s, search_terms(query));
}

std::shared_ptr<const SearchHits> SearchIndex::run(const Snapshot& s, const std::vector<SearchTerm>& terms) const
{
    auto hits = std::make_shared<SearchHits>();
    if (terms.empty() || s.artists() != artists_ || s.albums() != albums_ || s.tracks() != tracks_)
        return hits;
    std::vector<uint8_t> artist_ok(artists_, 1), album_ok(albums_, 1), song_ok(tracks_, 1);
    std::vector<uint8_t> am(artists_), bm(albums_), um(off_.size() - 1 - (artists_ + albums_ + tracks_), 2);
    uint32_t extra = artists_ + albums_ + tracks_;
    for (const SearchTerm& t : terms) {
        auto m = [&](uint32_t i) {
            std::string_view str = at(i);
            return search_match(str, t.latin) || (!t.kana.empty() && search_match(str, t.kana));
        };
        std::fill(um.begin(), um.end(), 2);
        for (uint32_t a = 0; a < artists_; a++)
            am[a] = m(a);
        for (uint32_t b = 0; b < albums_; b++) {
            uint32_t u = by_artist_[b] - extra;
            if (um[u] == 2)
                um[u] = m(by_artist_[b]);
            bm[b] = m(artists_ + b) || um[u];
        }
        for (uint32_t k = 0; k < tracks_; k++) {
            if (!song_ok[k])
                continue;
            bool ok = m(artists_ + albums_ + k);
            uint32_t al = s.track(k).album;
            ok = ok || (al < albums_ && bm[al]);
            for (uint32_t j = s.track(k).artist_first; !ok && j < s.track_artists_end(k); j++)
                ok = s.track_artist(j) < artists_ && am[s.track_artist(j)];
            song_ok[k] = ok;
        }
        for (uint32_t a = 0; a < artists_; a++)
            artist_ok[a] &= am[a];
        for (uint32_t b = 0; b < albums_; b++)
            album_ok[b] &= bm[b];
    }
    for (uint32_t i = 0; i < s.music_artists(); i++)
        if (artist_ok[s.artist_order(i)])
            hits->artists.push_back(s.artist_order(i));
    for (uint32_t i = 0; i < s.music_albums(); i++)
        if (album_ok[s.album_order(i)])
            hits->albums.push_back(s.album_order(i));
    for (uint32_t i = 0; i < s.music_tracks(); i++)
        if (song_ok[s.song_order(i)])
            hits->songs.push_back(s.song_order(i));
    return hits;
}

}

namespace fd {

SearchWorker::~SearchWorker() { stop(); }

bool SearchWorker::start()
{
    if (th_.joinable())
        return true;
    efd_ = plat::wake_open();
    if (!plat::wake_ok(efd_))
        return false;
    quit_ = false;
    th_ = std::thread([this] { run(); });
    plat::name_thread(th_.native_handle(), "fd-search");
    return true;
}

void SearchWorker::stop()
{
    {
        std::lock_guard<std::mutex> l(mu_);
        quit_ = true;
    }
    cv_.notify_all();
    if (th_.joinable())
        th_.join();
    if (plat::wake_ok(efd_)) {
        plat::wake_close(efd_);
        efd_ = plat::kNoWake;
    }
}

void SearchWorker::submit(std::shared_ptr<const SearchIndex> index, std::shared_ptr<const Snapshot> snap,
                          const std::string& query)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        if (busy_ && busy_index_ == index && busy_query_ == query)
            return;
        for (const SearchJob& j : want_)
            if (j.index == index && j.query == query)
                return;
        want_.push_back({std::move(index), std::move(snap), query, nullptr});
    }
    cv_.notify_all();
}

bool SearchWorker::take(SearchJob& out)
{
    if (plat::wake_ok(efd_))
        plat::wake_drain(plat::wake_fd(efd_));
    std::lock_guard<std::mutex> l(mu_);
    if (done_.empty())
        return false;
    out = std::move(done_.front());
    done_.pop_front();
    if (!done_.empty() && plat::wake_ok(efd_))
        plat::wake_signal(efd_);
    return true;
}

bool SearchWorker::idle() const
{
    std::lock_guard<std::mutex> l(mu_);
    return want_.empty() && done_.empty() && !busy_;
}

void SearchWorker::hold(bool on)
{
    {
        std::lock_guard<std::mutex> l(mu_);
        held_ = on;
    }
    cv_.notify_all();
}

void SearchWorker::run()
{
    plat::enter_thread("fd-search", plat::Role::Search);
    lower_priority(10, false);
    std::unique_lock<std::mutex> l(mu_);
    for (;;) {
        cv_.wait(l, [this] { return quit_ || (!want_.empty() && !held_); });
        if (quit_)
            return;
        SearchJob j = std::move(want_.front());
        want_.pop_front();
        busy_ = true;
        busy_index_ = j.index;
        busy_query_ = j.query;
        l.unlock();
        j.hits = j.index && j.snap ? j.index->find(*j.snap, j.query) : std::make_shared<const SearchHits>();
        l.lock();
        busy_ = false;
        busy_index_.reset();
        busy_query_.clear();
        done_.push_back(std::move(j));
        plat::wake_signal(efd_);
    }
}

}
