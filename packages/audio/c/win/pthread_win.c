#include "pthread.h"

#include <errno.h>
#include <process.h>
#include <stdlib.h>

#ifndef ETIMEDOUT
#define ETIMEDOUT 138
#endif

struct bym_win_thread {
    HANDLE h;
    unsigned id;
};

typedef struct {
    void *(*fn)(void *);
    void *arg;
} bym_win_job;

static unsigned __stdcall bym_win_tramp(void *p) {
    bym_win_job *j = (bym_win_job *)p;
    void *(*fn)(void *) = j->fn;
    void *arg = j->arg;
    free(j);
    fn(arg);
    return 0;
}

int clock_gettime(int clk_id, struct timespec *tp) {
    if (clk_id != CLOCK_REALTIME) return -1;
    FILETIME ft;
    ULARGE_INTEGER u;
    uint64_t ticks;
    GetSystemTimePreciseAsFileTime(&ft);
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    ticks = u.QuadPart - 116444736000000000ULL;
    tp->tv_sec = (time_t)(ticks / 10000000ULL);
    tp->tv_nsec = (long)((ticks % 10000000ULL) * 100ULL);
    return 0;
}

int pthread_create(pthread_t *th, const void *attr, void *(*fn)(void *), void *arg) {
    struct bym_win_thread *t;
    bym_win_job *j;
    (void)attr;
    t = (struct bym_win_thread *)malloc(sizeof *t);
    j = (bym_win_job *)malloc(sizeof *j);
    if (!t || !j) {
        free(t);
        free(j);
        return ENOMEM;
    }
    j->fn = fn;
    j->arg = arg;
    t->h = (HANDLE)_beginthreadex(NULL, 0, bym_win_tramp, j, 0, &t->id);
    if (!t->h) {
        free(t);
        free(j);
        return EAGAIN;
    }
    *th = t;
    return 0;
}

int pthread_join(pthread_t th, void **ret) {
    if (!th) return -1;
    WaitForSingleObject(th->h, INFINITE);
    CloseHandle(th->h);
    free(th);
    if (ret) *ret = NULL;
    return 0;
}

int pthread_detach(pthread_t th) {
    if (!th) return -1;
    CloseHandle(th->h);
    free(th);
    return 0;
}

int pthread_mutex_init(pthread_mutex_t *m, const void *attr) {
    (void)attr;
    InitializeSRWLock(m);
    return 0;
}

int pthread_mutex_lock(pthread_mutex_t *m) {
    AcquireSRWLockExclusive(m);
    return 0;
}

int pthread_mutex_unlock(pthread_mutex_t *m) {
    ReleaseSRWLockExclusive(m);
    return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *m) {
    (void)m;
    return 0;
}

int pthread_cond_init(pthread_cond_t *cv, const void *attr) {
    (void)attr;
    InitializeConditionVariable(cv);
    return 0;
}

int pthread_cond_wait(pthread_cond_t *cv, pthread_mutex_t *m) {
    SleepConditionVariableSRW(cv, m, INFINITE, 0);
    return 0;
}

int pthread_cond_timedwait(pthread_cond_t *cv, pthread_mutex_t *m, const struct timespec *at) {
    for (;;) {
        struct timespec now;
        int64_t ns;
        DWORD ms;
        clock_gettime(CLOCK_REALTIME, &now);
        ns = ((int64_t)at->tv_sec - (int64_t)now.tv_sec) * 1000000000LL +
             ((int64_t)at->tv_nsec - (int64_t)now.tv_nsec);
        if (ns <= 0) return ETIMEDOUT;
        int64_t wait_ms = (ns + 999999) / 1000000;
        ms = wait_ms >= (int64_t)INFINITE ? (INFINITE - 1u) : (DWORD)wait_ms;
        if (SleepConditionVariableSRW(cv, m, ms, 0)) return 0;
        if (GetLastError() != ERROR_TIMEOUT) return -1;
    }
}

int pthread_cond_broadcast(pthread_cond_t *cv) {
    WakeAllConditionVariable(cv);
    return 0;
}

int pthread_cond_destroy(pthread_cond_t *cv) {
    (void)cv;
    return 0;
}

int pthread_rwlock_init(pthread_rwlock_t *l, const void *attr) {
    (void)attr;
    InitializeSRWLock(l);
    return 0;
}

int pthread_rwlock_rdlock(pthread_rwlock_t *l) {
    AcquireSRWLockExclusive(l);
    return 0;
}

int pthread_rwlock_wrlock(pthread_rwlock_t *l) {
    AcquireSRWLockExclusive(l);
    return 0;
}

int pthread_rwlock_unlock(pthread_rwlock_t *l) {
    ReleaseSRWLockExclusive(l);
    return 0;
}

int pthread_rwlock_destroy(pthread_rwlock_t *l) {
    (void)l;
    return 0;
}
