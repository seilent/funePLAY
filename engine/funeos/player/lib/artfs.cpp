#include "artfs.h"

#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "util.h"

namespace fd {

namespace {

class PosixArtFs : public ArtFs {
public:
    bool read(const std::string& path, std::vector<uint8_t>& out, size_t cap) override
    {
        return read_file(path, out, cap);
    }

    bool write_atomic(const std::string& path, const void* data, size_t n, mode_t mode, WriteForm form,
                      bool* landed) override
    {
        return fd::write_atomic(path, data, n, path + ".tmp", mode, form, landed);
    }

    bool replace(const std::string& from, const std::string& to) override
    {
        return ::rename(from.c_str(), to.c_str()) == 0;
    }

    bool exists(const std::string& path) override { return access(path.c_str(), F_OK) == 0; }

    bool stat(const std::string& path, ArtStat& out) override
    {
        struct stat st;
        if (::stat(path.c_str(), &st) != 0)
            return false;
        out.size = (uint64_t)st.st_size;
        out.mtime = (int64_t)st.st_mtime;
        return true;
    }

    bool touch(const std::string& path, int64_t seconds) override
    {
        struct timespec ts[2] = {{(time_t)seconds, 0}, {(time_t)seconds, 0}};
        return utimensat(AT_FDCWD, path.c_str(), ts, 0) == 0;
    }

    bool list(const std::string& dir, const std::function<bool(std::string_view)>& each) override
    {
        DIR* d = opendir(dir.c_str());
        if (!d)
            return false;
        for (;;) {
            errno = 0;
            dirent* e = readdir(d);
            if (!e || !each(e->d_name)) {
                int err = e ? 0 : errno;
                closedir(d);
                errno = err;
                return err == 0;
            }
        }
    }

    bool remove(const std::string& path) override { return ::unlink(path.c_str()) == 0; }

    bool rmdir(const std::string& path) override { return ::rmdir(path.c_str()) == 0; }

    bool mkdirs(const std::string& path) override { return fd::mkdirs(path); }

    bool sync_dir(const std::string& path) override { return fsync_dir(path); }

    bool sync_file(const std::string& path) override { return fsync_file(AT_FDCWD, path); }

    int open_rw(const std::string& path, bool trunc) override
    {
        return ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | (trunc ? O_TRUNC : 0), 0644);
    }

    int open_new(const std::string& path) override
    {
        return ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
    }
};

}

ArtFs& posix_art_fs()
{
    static PosixArtFs fs;
    return fs;
}

}
