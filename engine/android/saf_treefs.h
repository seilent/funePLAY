#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "../funeos/player/lib/treefs.h"
#include "listwriter.h"
#include "remover.h"

namespace fp {

enum class SafErr : uint8_t { Ok, Gone, Revoked, Unmounted, Io, Timeout, Taken };

struct SafDoc {
    std::string id, name, mime;
    int64_t size = -1, modified_ms = 0;
    int32_t flags = 0;
};

constexpr int32_t kSafRenames = 0x40;

class SafLister {
public:
    virtual ~SafLister() = default;
    virtual void roots(std::vector<uint32_t>& out) const = 0;
    virtual SafErr state(uint32_t root, bool fresh, std::string& tree) const = 0;
    virtual SafErr doc(uint32_t root, const std::string& id, SafDoc& out) const = 0;
    virtual SafErr children(uint32_t root, const std::string& id, std::vector<SafDoc>& out) const = 0;
    virtual SafErr open(uint32_t root, const std::string& id, int& fd) const = 0;
    virtual RootAccess access(uint32_t root) const = 0;
    virtual SafErr remove(uint32_t root, const std::string& id) const = 0;
    virtual SafErr create(uint32_t root, const std::string& parent, const std::string& name, bool dir,
                          std::string& id) const = 0;
    virtual SafErr open_write(uint32_t root, const std::string& id, int& fd) const = 0;
    virtual SafErr rename(uint32_t root, const std::string& id, const std::string& name, std::string& out) const = 0;
    virtual void release() const = 0;
};

constexpr int64_t kSafBoundMs = 5000;
constexpr int64_t kSafLateMs = kSafBoundMs + 1000;
constexpr const char* kSafDirMime = "vnd.android.document/directory";

class SafTreeFs : public fd::TreeFs, public Remover, public CardFs {
public:
    SafTreeFs(std::string vroot, const SafLister& lister, std::function<int64_t()> now_ms = {});

    fd::TreeRes root(const std::string& path) const override;
    fd::TreeRes list(const std::string& dir, std::vector<fd::TreeEnt>& out) const override;
    fd::TreeRes open(const std::string& path, int& fd) const override;
    fd::TreeRes read(const std::string& path, std::vector<uint8_t>& out, size_t cap) const override;
    RootAccess access(const std::string& root) const override;
    int unlink(const std::string& path, int64_t size) const override;
    void release() const override;
    int stat(const std::string& path, CardStat& out) const override;
    int write(const std::string& path, const std::vector<uint8_t>& bytes, bool fresh_only) const override;
    int rename(const std::string& from, const std::string& to) const override;
    void drop_root(uint32_t root) const;

private:
    struct Child {
        std::string id;
        bool dir = false;
        int64_t modified = 0;
    };
    struct Dir {
        std::string id;
        int64_t modified = 0;
        std::map<std::string, Child> kids;
        bool stale = false;
    };
    struct Where {
        bool vroot = false, ok = false;
        uint32_t root = 0;
        std::string rel;
    };

    Where where(const std::string& path) const;
    fd::TreeRes fault(uint32_t root, SafErr e) const;
    fd::TreeRes resolve(uint32_t root, const std::string& tree, const std::string& rel, Child& out) const;
    fd::TreeRes fetch(uint32_t root, const std::string& rel, const std::string& id, std::vector<SafDoc>& out) const;
    fd::TreeRes start(const Where& w, std::string& tree) const;
    fd::TreeRes open_doc(const Where& w, int& fd) const;
    fd::TreeRes fresh(uint32_t root, const std::string& id, SafDoc& out) const;
    void forget(uint32_t root, const std::string& rel) const;
    void unseen(uint32_t root, const std::string& rel) const;
    int found(const Where& w, std::string& tree, Child& out) const;
    int folder(uint32_t root, const std::string& tree, const std::string& rel, Child& out) const;
    int put(uint32_t root, const Child& dir, const std::string& name, const std::vector<uint8_t>& bytes,
            std::string& id) const;
    void drop(const std::string& key) const;
    int64_t mtime(uint32_t root, const std::string& rel, const std::string& id) const;

    std::string vroot_;
    const SafLister& lister_;
    std::function<int64_t()> now_;
    mutable std::mutex mu_;
    mutable std::map<std::string, Dir> dirs_;
};

}
