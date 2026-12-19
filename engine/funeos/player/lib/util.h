#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <unistd.h>
#include <utility>
#include <vector>
#include "../core/plat.h"

namespace fd {

uint64_t hash64(std::string_view s, uint64_t salt = 0);
uint64_t hash64_join(std::string_view a, char sep, std::string_view b);
uint32_t crc32(const void* data, size_t n, uint32_t crc = 0);

uint32_t utf8_next(const char*& s, const char* end);
void utf8_put(std::string& out, uint32_t cp);
std::string latin1_to_utf8(const char* s, size_t n);
std::string utf16_to_utf8(const uint8_t* s, size_t n, bool big_endian);
bool utf8_valid(const char* s, size_t n);
bool text_hidden(uint32_t c);
inline bool text_control(uint32_t c)
{
    return c < 0x20 || (c >= 0x7f && c < 0xa0) || c == 0x200b || c == 0x200e || c == 0x200f ||
           (c >= 0x202a && c <= 0x202e) || (c >= 0x2066 && c <= 0x2069) || c == 0xfeff || c == 0x061c || c == 0x2028 ||
           c == 0x2029 || (c >= 0x2060 && c <= 0x2064) || (c >= 0xfff9 && c <= 0xfffb) || (c >= 0xe0000 && c <= 0xe007f);
}
int hex_nibble(char c);
std::string pct_decode(std::string_view s);
std::string trim(std::string_view s);
bool uuid_ok(std::string_view s);

inline std::string bt_masked(std::string_view s)
{
    std::string out(s);
    auto hex = [&out](size_t i) {
        char c = i < out.size() ? out[i] : 0;
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    };
    for (size_t i = 0; i + 17 <= out.size(); i++) {
        char sep = out[i + 2];
        bool hit = (sep == ':' || sep == '_') && !(i && hex(i - 1)) &&
                   !(i > 2 && out[i - 1] == sep && hex(i - 2) && hex(i - 3)) && !hex(i + 17) &&
                   !(i + 18 < out.size() && out[i + 17] == sep && hex(i + 18) && hex(i + 19));
        for (size_t k = 0; hit && k < 17; k++)
            hit = k % 3 == 2 ? out[i + k] == sep : hex(i + k);
        for (size_t k = 0; hit && k < 11; k++)
            if (k % 3 != 2)
                out[i + k] = 'x';
    }
    for (std::string_view p : {std::string_view("phone:"), std::string_view("eq-ear/")})
        for (size_t at = out.find(p); at != std::string::npos; at = out.find(p, at + p.size())) {
            size_t i = at + p.size();
            bool hit = !hex(i + 12);
            for (size_t k = 0; hit && k < 12; k++)
                hit = hex(i + k);
            for (size_t k = 0; hit && k < 8; k++)
                out[i + k] = 'x';
        }
    return out;
}

struct Segment {
    const void* p;
    size_t n;
};

enum class WriteForm : uint8_t { Replace, Fresh, Synced };

int open_staged(const std::string& tmp, mode_t mode);
bool write_staged(const std::string& tmp, const std::vector<Segment>& segs, mode_t mode = 0644,
                  WriteForm form = WriteForm::Replace);
bool write_atomic(const std::string& path, const void* data, size_t n, const std::string& tmp = "", mode_t mode = 0644,
                  WriteForm form = WriteForm::Replace, bool* landed = nullptr);
bool write_atomic(const std::string& path, const std::vector<Segment>& segs, const std::string& tmp = "",
                  mode_t mode = 0644, WriteForm form = WriteForm::Replace, bool* landed = nullptr);
size_t rename_in(const std::string& dir, const std::vector<std::pair<std::string, std::string>>& names, bool& synced);
bool fs_free(const std::string& dir, uint64_t& bytes);
bool urandom_read(void* out, size_t n);
bool fail_record(const std::string& path, const char* area, const std::string& what);
bool fsync_dir(const std::string& path);
bool fsync_file(int dir, const std::string& name);

inline ssize_t pwrite_at(int fd, const void* p, size_t n, off_t at) { return plat::pwrite_at(fd, p, n, at); }

bool read_file(const std::string& path, std::vector<uint8_t>& out, size_t cap, int flags = 0);
std::string read_small(const std::string& path);
std::string lock_pid(int dirfd, const std::string& path);
int renameat_noreplace(int from_dir, const char* from, int to_dir, const char* to);
std::string read_mark(const std::string& path);
int read_or_tmp(const std::string& path, std::vector<uint8_t>& out, size_t cap);
unsigned leftovers(const std::string& path);
std::string dir_of(const std::string& path);
std::string base_of(const std::string& path);
constexpr mode_t dir_mode(mode_t file) { return file | ((file & 0444) >> 2); }
constexpr int fdiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
constexpr int wrap(int a, int b) { return (a % b + b) % b; }
bool mkdirs(const std::string& path, mode_t mode = 0755);

void lower_priority(int nice_value, bool io_idle);
pid_t self_tid();
long anon_kb(const std::string& proc = "/proc/self");
#ifdef FD_PROCFS
long anon_swap_kb(const std::string& proc = "/proc/self");
#endif

}
