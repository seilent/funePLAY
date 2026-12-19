#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace fd {

constexpr int kFlacId3Tags = 64;
constexpr uint64_t kFlacSeek = 64 * 1024;

template <class Get> uint64_t flac_start(const Get& get, uint64_t size, uint64_t lo, uint64_t at)
{
    uint8_t h[4];
    if (get(at, h, sizeof h) && !memcmp(h, "fLaC", 4))
        return at;
    lo = std::max(lo, at > kFlacSeek ? at - kFlacSeek : 0);
    uint64_t hi = std::min(size, at + kFlacSeek);
    if (lo + 8 > hi)
        return at;
    std::vector<uint8_t> w(size_t(hi - lo));
    if (!get(lo, w.data(), w.size()))
        return at;
    for (size_t i = 0; i + 8 <= w.size(); i++)
        if (!memcmp(&w[i], "fLaC", 4) && !(w[i + 4] & 0x7f) && !w[i + 5] && !w[i + 6] && w[i + 7] == 34)
            return lo + i;
    return at;
}

}
