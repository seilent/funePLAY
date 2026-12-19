#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <sys/types.h>
#include <thread>
#include <vector>

#include "hold.h"
#include "index.h"

namespace fd {

struct PersistMade {
    uint64_t seq = 0;
    std::string name;
    int err = 0;
};

using PersistFiles = std::vector<std::pair<std::string, std::vector<uint8_t>>>;

constexpr int kBatchKept = -1;

enum class MoveAt : uint8_t { Old, Tmp, New };

struct PersistBatch {
    std::vector<int> errs, dirs;
    MoveAt at = MoveAt::Old;
    bool done = false;
};

int rename_excl(int dir, const char* from, const char* to);
int rename_list(int dir, const char* from, const char* to, bool noreplace);
bool list_taken(int dir, const std::string& from, const std::string& to);
bool persist_leftover(const std::string& name);

class Persist {
public:
    ~Persist();
    void start();
    void stop();
    uint64_t write(const std::string& path, std::vector<uint8_t> data, const std::string& tmp = "", mode_t mode = 0644,
                   WriteForm form = WriteForm::Replace);
    uint64_t write(const std::string& path, std::shared_ptr<const void> owner, std::vector<Segment> segs,
                   mode_t mode = 0644, WriteForm form = WriteForm::Replace);
    uint64_t remove(const std::string& path, const std::string& keep);
    uint64_t remove_batch(const std::string& root, std::vector<std::string> paths, std::vector<std::string> dirs,
                          std::function<bool()> card);
    bool take_batch(uint64_t seq, PersistBatch& out);
    uint64_t move_list(const std::string& root, const std::string& from, const std::string& to,
                       std::function<bool()> card);
    std::function<int(int, const char*, const char*, bool)> rename_at = rename_list;
    void set_batch_hook(std::function<void(const char*, const std::string&)> f) { batch_hook_ = std::move(f); }
    uint64_t call(std::function<void()> fn);
    uint64_t call(const std::string& path, std::function<void()> fn, std::function<void()> failed,
                  bool gated = true);
    uint64_t write_new(const std::string& dir, const std::string& base, const std::string& ext, std::vector<uint8_t> data);
    uint64_t write_dir(const std::string& dir, const std::string& base, PersistFiles files);
    std::vector<PersistMade> take_made(const std::vector<uint64_t>& seqs);
    void fail_made(int err) { fail_made_ = err; }
    void hold(const std::string& prefix, HoldKind kind = HoldKind::Release);
    bool held() const { return holding_.load() && ack_.load() == gen_.load(); }
    bool holding() const { return holding_.load(); }
    pid_t tid() const { return tid_.load(); }
    bool cpu_clock(clockid_t& id);
    uint64_t done_below();
    void wait_done(uint64_t seq);
    std::vector<uint64_t> take_failed(const std::vector<uint64_t>& seqs);
    void gate(int jobs);
    void set_card_gate(std::function<bool()> begin, std::function<void()> end);
    void set_card_root(const std::string& root) { card_root_ = root; }
    void set_wrote(std::function<void(const std::string&)> f) { wrote_ = std::move(f); }
    uint64_t card_writes() const { return card_writes_.load(); }
    size_t queued();

private:
    struct Job {
        std::string path, tmp, keep, dir, base, ext;
        bool unlink = false, made = false, tree = false, ungated = false;
        mode_t mode = 0644;
        WriteForm form = WriteForm::Replace;
        std::function<void()> fn, failed;
        PersistFiles files;
        std::vector<uint8_t> data;
        std::shared_ptr<const void> owner;
        std::vector<Segment> segs;
        uint64_t seq = 0;
        std::vector<uint64_t> replaced;
    };
    uint64_t push(Job j);
    uint64_t below() const;
    void fail(const Job& j);
    void run();
    bool under(const std::string& path) const;
    bool card_job(const Job& j) const;
    bool stop_at(const std::string& path, const std::function<bool()>& card);
    void run_batch(const std::string& root, const std::vector<std::string>& paths,
                   const std::vector<std::string>& dirs, const std::function<bool()>& card, PersistBatch& b);
    int run_move(const std::string& root, const std::string& from, const std::string& to,
                 const std::function<bool()>& card, MoveAt& at);
    int drop_folder(const std::string& root, const std::string& dir,
                    const std::function<bool(const std::string&)>& stop);

    std::thread th_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::deque<Job> q_;
    std::string held_, busy_;
    uint64_t next_ = 1, busy_seq_ = 0;
    std::vector<uint64_t> failed_;
    std::vector<PersistMade> made_;
    std::vector<dev_t> rofs_;
    std::function<bool()> card_begin_;
    std::function<void()> card_end_;
    int gate_ = -1;
    bool quit_ = false, gone_ = false;
    std::atomic<bool> holding_{false};
    std::atomic<int> fail_made_{0};
    std::atomic<uint32_t> gen_{0}, ack_{0};
    std::atomic<uint32_t> card_writes_{0};
    std::string card_root_;
    std::function<void(const std::string&)> wrote_;
    std::function<void(const char*, const std::string&)> batch_hook_;
    std::mutex batch_mu_;
    std::vector<std::pair<uint64_t, std::shared_ptr<PersistBatch>>> batches_;
    std::atomic<pid_t> tid_{0};
};

bool remove_tmp(const std::string& dir, const std::string& keep = "");
std::string write_new_file(const std::string& dir, const std::string& base, const std::string& ext,
                           const std::vector<uint8_t>& data, int& err);
std::string commit_dir(const std::string& tmp, const std::string& base, int& err,
                       const std::function<void(const std::string&)>& before = {});
size_t backup_prefix_len(const std::string& name);
void remove_tmp_backups(const std::string& dir);

}
