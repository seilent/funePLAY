#pragma once
#include <cstdint>
#include <pthread.h>
#include <sys/eventfd.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define FD_PROCFS 1

namespace fd::plat {

using WakeFd = int;
constexpr WakeFd kNoWake = -1;

inline WakeFd wake_open() { return ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC); }
inline bool wake_ok(WakeFd w) { return w >= 0; }
inline int wake_fd(WakeFd w) { return w; }
inline void wake_close(WakeFd w) { ::close(w); }

inline void wake_signal(WakeFd w)
{
    uint64_t one = 1;
    ssize_t n = ::write(w, &one, sizeof one);
    (void)n;
}

inline void wake_drain(int fd)
{
    uint64_t v;
    ssize_t n = ::read(fd, &v, sizeof v);
    (void)n;
}

inline void name_thread(pthread_t th, const char* name) { pthread_setname_np(th, name); }
inline void enter_thread(const char*, Role) {}

inline int cpu_clock(pthread_t th, clockid_t* id) { return pthread_getcpuclockid(th, id); }

inline pid_t self_tid() { return (pid_t)::syscall(SYS_gettid); }
inline int set_nice(pid_t self, int nice) { return ::setpriority(PRIO_PROCESS, (id_t)self, nice); }
inline int get_nice() { return ::getpriority(PRIO_PROCESS, (id_t)self_tid()); }
inline void set_io_idle(pid_t self) { ::syscall(SYS_ioprio_set, 1, (int)self, 3 << 13); }

constexpr unsigned kRenameNoReplace = 1;

inline long rename_noreplace(int from_dir, const char* from, int to_dir, const char* to)
{
    return ::syscall(SYS_renameat2, from_dir, from, to_dir, to, kRenameNoReplace);
}

inline ssize_t pwrite_at(int fd, const void* p, size_t n, off_t at)
{
#if defined(__aarch64__)
    return ::syscall(SYS_pwrite64, (long)fd, p, n, (long)at);
#else
    return ::pwrite(fd, p, n, at);
#endif
}

}
