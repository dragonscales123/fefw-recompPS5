// SPDX-License-Identifier: GPL-3.0-or-later
// dav1d's threads without Windows: pthreads, with the runtime's hook that third_party/dav1d/src/win32/thread.c has (called on each thread
// as it starts, 1, and before it ends, 0). dav1d's lib.c is compiled with pthread_create renamed to the function here.
#include <pthread.h>
#include <stdlib.h>

void (*dav1d_nxrt_thread_hook)(int begin) = NULL;

struct start { void *(*func)(void *); void *arg; };

static void *entry(void *p) {
    const struct start s = *(struct start *)p;
    void (*const hook)(int) = dav1d_nxrt_thread_hook;
    free(p);
    if (hook) hook(1);
    void *const r = s.func(s.arg);
    if (hook) hook(0);
    return r;
}

int dav1d_nxrt_pthread_create(pthread_t *thread, const pthread_attr_t *attr, void *(*func)(void *), void *arg) {
    struct start *const s = malloc(sizeof *s);
    if (!s) return 12;      // ENOMEM
    s->func = func;
    s->arg = arg;
    const int e = pthread_create(thread, attr, entry, s);
    if (e) free(s);
    return e;
}
