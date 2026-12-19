#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <sys/types.h>
#include <vector>

#include "util.h"

namespace fd {

struct ArtStat {
    uint64_t size = 0;
    int64_t mtime = 0;
};

class ArtFs {
public:
    virtual ~ArtFs() = default;
    virtual bool read(const std::string& path, std::vector<uint8_t>& out, size_t cap) = 0;
    virtual bool write_atomic(const std::string& path, const void* data, size_t n, mode_t mode = 0644,
                              WriteForm form = WriteForm::Replace, bool* landed = nullptr) = 0;
    virtual bool replace(const std::string& from, const std::string& to) = 0;
    virtual bool exists(const std::string& path) = 0;
    virtual bool stat(const std::string& path, ArtStat& out) = 0;
    virtual bool touch(const std::string& path, int64_t seconds) = 0;
    virtual bool list(const std::string& dir, const std::function<bool(std::string_view)>& each) = 0;
    virtual bool remove(const std::string& path) = 0;
    virtual bool rmdir(const std::string& path) = 0;
    virtual bool mkdirs(const std::string& path) = 0;
    virtual bool sync_dir(const std::string& path) = 0;
    virtual bool sync_file(const std::string& path) = 0;
    virtual int open_rw(const std::string& path, bool trunc) = 0;
    virtual int open_new(const std::string& path) = 0;
};

ArtFs& posix_art_fs();

}
