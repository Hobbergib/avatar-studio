#include "pool.h"

#ifdef AV_PS4
extern "C" int scePthreadSetprio(pthread_t, int);
#endif

namespace av {

// The PS4 never interrupts a thread for another of the same rank, so slow
// work has to rank below drawing or it would hold up frames.
static void rankBelowDrawing() {
#ifdef AV_PS4
    scePthreadSetprio(pthread_self(), 760);  // 700 is normal, 767 lowest
#endif
}

bool startThread(pthread_t* t, void* (*fn)(void*), void* arg) {
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 1 << 20);
    int rc = pthread_create(t, &a, fn, arg);
    pthread_attr_destroy(&a);
    return rc == 0;
}

Pool::Pool(int workers, bool background) : background_(background) {
    pthread_cond_init(&go_, nullptr);
    pthread_cond_init(&done_, nullptr);
    for (int i = 0; i < workers; i++) {
        pthread_t t;
        if (startThread(&t, entry, this)) threads_.push_back(t);
    }
}
Pool::~Pool() {
    { Lock l(m_); stop_ = true; pthread_cond_broadcast(&go_); }
    for (pthread_t t : threads_) pthread_join(t, nullptr);
    pthread_cond_destroy(&go_);
    pthread_cond_destroy(&done_);
}
void* Pool::entry(void* self) {
    if (static_cast<Pool*>(self)->background_) rankBelowDrawing();
    static_cast<Pool*>(self)->work();
    return nullptr;
}

void Pool::drain(const std::function<void(int)>& fn, int n) {
    for (int i = next_++; i < n; i = next_++) fn(i);
}
void Pool::work() {
    unsigned seen = 0;
    for (;;) {
        const std::function<void(int)>* fn;
        int n;
        {
            Lock l(m_);
            while (!stop_ && round_ == seen) pthread_cond_wait(&go_, m_.raw());
            if (stop_) return;
            seen = round_;
            fn = fn_;
            n = n_;
        }
        drain(*fn, n);
        Lock l(m_);
        if (--busy_ == 0) pthread_cond_signal(&done_);
    }
}
void Pool::run(int n, const std::function<void(int)>& fn) {
    if (n <= 1 || threads_.empty()) {
        for (int i = 0; i < n; i++) fn(i);
        return;
    }
    Lock turn(turn_);
    {
        Lock l(m_);
        fn_ = &fn;
        n_ = n;
        next_ = 0;
        busy_ = int(threads_.size());
        round_++;
        pthread_cond_broadcast(&go_);
    }
    drain(fn, n);
    Lock l(m_);
    while (busy_) pthread_cond_wait(&done_, m_.raw());
}

Jobs::Jobs(int workers) {
    pthread_cond_init(&some_, nullptr);
    for (int i = 0; i < workers; i++) {
        pthread_t t;
        if (startThread(&t, entry, this)) threads_.push_back(t);
    }
}
Jobs::~Jobs() {
    { Lock l(m_); stop_ = true; pthread_cond_broadcast(&some_); }
    for (pthread_t t : threads_) pthread_join(t, nullptr);
    pthread_cond_destroy(&some_);
}
void* Jobs::entry(void* p) {
    rankBelowDrawing();
    Jobs* s = static_cast<Jobs*>(p);
    for (;;) {
        Job j;
        {
            Lock l(s->m_);
            while (!s->stop_ && s->urgent_.empty() && s->normal_.empty()) pthread_cond_wait(&s->some_, s->m_.raw());
            if (s->stop_) return nullptr;
            auto& q = s->urgent_.empty() ? s->normal_ : s->urgent_;
            j = std::move(q.front());
            q.pop_front();
        }
        j.work();
        Lock l(s->m_);
        s->finished_.push_back(std::move(j));
    }
}
void Jobs::post(bool urgent, std::function<void()> work, std::function<void()> done) {
    pending_++;
    Lock l(m_);
    (urgent ? urgent_ : normal_).push_back({std::move(work), std::move(done)});
    pthread_cond_signal(&some_);
}
void Jobs::collect() {
    std::vector<Job> f;
    { Lock l(m_); f.swap(finished_); }
    for (Job& j : f) { pending_--; j.done(); }
}

}  // namespace av
