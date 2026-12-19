#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace fd {

struct M3uItem {
    std::string text, rel;
    bool entry = false;
    uint32_t ref = 0xFFFFFFFFu;
    uint16_t cue = 0;
    uint32_t run = 1;
};

struct M3u {
    std::string bom, eol = "\n";
    std::vector<M3uItem> items;
};

struct M3uMove {
    std::string from, to;
};

constexpr const char* kCueDirective = "#FUNEOS-CUE:";

std::string m3u_fold(std::string s);
int m3u_cue(const std::string& line);
std::string clean_rel(const std::string& path);
std::string m3u_rel(std::string line, const std::string& dir, const std::string& root);
std::string m3u_tail(const std::string& text);
M3u m3u_parse(const std::vector<uint8_t>& raw, const std::string& dir, const std::string& root);
std::vector<std::string> m3u_rows(const M3u& m);
std::vector<uint8_t> m3u_bytes(const M3u& m);
std::string m3u_relative(const std::string& rel, const std::string& dir);
size_t m3u_insert(M3u& m, size_t before, const std::string& rel, const std::string& dir, int cue = 0);
size_t m3u_unit(const M3u& m, size_t i);
void m3u_erase(M3u& m, size_t i);
size_t m3u_remove(M3u& m, const std::string& rel);
void m3u_swap(M3u& m, size_t a, size_t b);
void m3u_split(M3u& m, size_t i, const std::vector<int>& cues);
bool m3u_relink(M3u& m, const std::string& dir, const std::vector<M3uMove>& moved, bool fold);

}
