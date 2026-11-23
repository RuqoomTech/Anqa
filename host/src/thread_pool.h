// A pool of host worker threads on one core class, for the host's own work. Not part of
// phal_api: runtimes build their own from thread_create.
#pragma once

#include "phal.h"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <vector>

namespace anqa {

class ThreadPool {
public:
    using Task = void (*)(void* user);

    // Starts `workers` threads (0: cpu_count(core), the device's cores of that class) pinned to `core`
    // (PHAL_CORE_*). If some fail to start, the pool runs with the rest; check size().
    ThreadPool(uint32_t workers, int32_t core);
    // Runs every queued task, including ones queued by tasks meanwhile, then joins the workers.
    ~ThreadPool();
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    uint32_t size() const { return static_cast<uint32_t>(threads_.size()); }
    // Queues fn(user). Workers take tasks in queue order, but with more than one worker a later
    // task may start before an earlier one. False if fn is NULL, the pool has no workers, or
    // memory runs out. Any thread; once the destructor has started, only from a task.
    bool submit(Task fn, void* user);
    // Waits until the queue is empty and no task runs. Not from a task: it would wait for itself.
    void wait_idle();

private:
    struct Job {
        Task fn;
        void* user;
    };
    static void worker(void* self);

    std::mutex mutex_;
    std::condition_variable work_;  // a job was queued, or the pool is stopping
    std::condition_variable idle_;  // the queue emptied and the last task finished
    std::deque<Job> queue_;
    uint32_t running_ = 0;
    bool stopping_ = false;
    std::vector<phal_thread*> threads_;
};

}  // namespace anqa
