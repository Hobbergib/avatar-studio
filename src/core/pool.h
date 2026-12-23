// Threads: a pool that splits drawing across cores, and a queue for slow
// work (decoding, copying) that must never hold up a frame.
#pragma once
#include <pthread.h>
#include <atomic>
#include <deque>
#include <functional>
#include <vector>

namespace av {

bool startThread(pthread_t* t, void* (*fn)(void*), void* arg);  // 1 MB stack

class Mutex {
public:
    Mutex() { pthread_mutex_init(&m_, nullptr); }
    ~Mutex() { pthread_mutex_destroy(&m_); }
    void lock() { pthread_mutex_lock(&m_); }
    void unlock() { pthread_mutex_unlock(&m_); }
    pthread_mutex_t* raw() { return &m_; }
private:
    pthread_mutex_t m_;
};
struct Lock {
    explicit Lock(Mutex& m) : m_(m) { m_.lock(); }
    ~Lock() { m_.unlock(); }
    Mutex& m_;
};

class Pool {
public:
    // `background`: the workers give way to drawing.
    explicit Pool(int workers, bool background = false);
    ~Pool();
    // Runs fn(0) .. fn(n - 1) across the workers and this thread; returns when
    // all are done. Several threads may call it: they take turns.
    void run(int n, const std::function<void(int)>& fn);
private:
    static void* entry(void* self);
    void work();
    void drain(const std::function<void(int)>& fn, int n);
    Mutex turn_, m_;
    pthread_cond_t go_, done_;
    std::vector<pthread_t> threads_;
    const std::function<void(int)>* fn_ = nullptr;
    int n_ = 0, busy_ = 0;
    unsigned round_ = 0;
    bool stop_ = false, background_;
    std::atomic<int> next_{0};
};

class Jobs {
public:
    explicit Jobs(int workers);
    ~Jobs();
    // work() runs on a background thread, then done() runs inside collect().
    // Urgent jobs go ahead of the others.
    void post(bool urgent, std::function<void()> work, std::function<void()> done);
    void collect();
    int pending() const { return pending_; }
private:
    struct Job { std::function<void()> work, done; };
    static void* entry(void* self);
    Mutex m_;
    pthread_cond_t some_;
    std::deque<Job> urgent_, normal_;
    std::vector<Job> finished_;
    std::vector<pthread_t> threads_;
    std::atomic<int> pending_{0};
    bool stop_ = false;
};

}  // namespace av
