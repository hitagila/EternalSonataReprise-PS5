/* Threads and locks: pthreads on POSIX, SRWLOCK/CONDITION_VARIABLE on Windows. */
#ifndef RCOMP_PLATFORM_H
#define RCOMP_PLATFORM_H

#include <stdint.h>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
typedef SRWLOCK rc_mutex;
typedef CONDITION_VARIABLE rc_cond;
typedef HANDLE rc_thread;
#  define RC_MUTEX_INIT SRWLOCK_INIT
#  define RC_COND_INIT CONDITION_VARIABLE_INIT
#else
#  include <pthread.h>
typedef pthread_mutex_t rc_mutex;
typedef pthread_cond_t rc_cond;
typedef pthread_t rc_thread;
#  define RC_MUTEX_INIT PTHREAD_MUTEX_INITIALIZER
#  define RC_COND_INIT PTHREAD_COND_INITIALIZER
#endif

void rc_lock(rc_mutex* m);
void rc_unlock(rc_mutex* m);
/* Returns after a signal, the timeout or spuriously; the mutex is held again. */
void rc_cond_wait_ms(rc_cond* c, rc_mutex* m, int ms);
void rc_cond_broadcast(rc_cond* c);
int rc_thread_start(rc_thread* t, void (*fn)(void*), void* arg);
void rc_thread_join(rc_thread* t);
void rc_thread_detach(rc_thread* t);

#endif
