/* Part of Come2Store, Copyright (C) 2026 Come2play, GPL v3. */
/* FFmpeg threads would get the console's small default stack. (The linker redirects pthread_create here: --wrap; idea from OrbisMozi, MIT.) */
#include <pthread.h>
#ifdef __ORBIS__
int __real_pthread_create(pthread_t*, const pthread_attr_t*, void* (*)(void*), void*);
int __wrap_pthread_create(pthread_t* t, const pthread_attr_t* a, void* (*fn)(void*), void* arg) {
    if (a) return __real_pthread_create(t, a, fn, arg);
    pthread_attr_t own;
    pthread_attr_init(&own);
    pthread_attr_setstacksize(&own, 2 * 1024 * 1024);
    int rc = __real_pthread_create(t, &own, fn, arg);
    pthread_attr_destroy(&own);
    return rc;
}
#endif
