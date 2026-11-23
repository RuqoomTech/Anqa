#include "thread_pool.h"

#include "host_internal.h"

#include <new>

namespace anqa {

ThreadPool::ThreadPool(uint32_t workers, int32_t core) {
    if (workers == 0) workers = cpu_count(core);
    threads_.reserve(workers);
    for (uint32_t i = 0; i < workers; ++i) {
        phal_thread* t = nullptr;
        if (thread_create(worker, this, "anqa-pool", core, &t) != PHAL_OK) {
            log(PHAL_LOG_WARN, "ThreadPool: a worker failed to start");
            break;
        }
        threads_.push_back(t);
    }
}

ThreadPool::~ThreadPool() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    work_.notify_all();
    for (phal_thread* t : threads_) thread_join(t);
}

bool ThreadPool::submit(Task fn, void* user) {
    if (!fn || threads_.empty()) return false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        try {
            queue_.push_back(Job{fn, user});
        } catch (const std::bad_alloc&) {
            return false;
        }
    }
    work_.notify_one();
    return true;
}

void ThreadPool::wait_idle() {
    std::unique_lock<std::mutex> lock(mutex_);
    idle_.wait(lock, [this] { return queue_.empty() && running_ == 0; });
}

void ThreadPool::worker(void* self) {
    auto* pool = static_cast<ThreadPool*>(self);
    std::unique_lock<std::mutex> lock(pool->mutex_);
    for (;;) {
        pool->work_.wait(lock, [pool] { return pool->stopping_ || !pool->queue_.empty(); });
        if (pool->queue_.empty()) return;  // stopping, and nothing left to run
        const Job job = pool->queue_.front();
        pool->queue_.pop_front();
        ++pool->running_;
        lock.unlock();
        job.fn(job.user);
        lock.lock();
        --pool->running_;
        if (pool->queue_.empty() && pool->running_ == 0) pool->idle_.notify_all();
    }
}

}  // namespace anqa
