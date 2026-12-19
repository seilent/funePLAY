#pragma once
#include <cstdint>
#include <string>
#include <sys/types.h>

namespace fd {

enum class HoldKind { Release, Gone };

enum class AppendKind { Proven, Copy, Restart };

class CardUser {
public:
    virtual ~CardUser() {}
    virtual void card_hold() = 0;
    virtual bool card_held() = 0;
    virtual pid_t card_holder() = 0;
    virtual void card_resume() = 0;
    virtual void card_dir(const std::string& path) = 0;
    virtual void card_writable(bool on) = 0;
    virtual void card_masked(bool on) = 0;
    virtual void card_key(uint64_t key) = 0;
    virtual void card_unkeyed() {}
    virtual void card_append(AppendKind a) { (void)a; }
};

}
