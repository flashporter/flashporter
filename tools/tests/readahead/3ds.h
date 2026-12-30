/* Only on the host fixture's include path. The queue, file I/O and worker loop
   are flash/readahead.c. A condition variable controls publication without sleeps. */
#include <pthread.h>
#include <assert.h>
#include <unistd.h>
#include <sched.h>
typedef pthread_mutex_t LightLock;
typedef int s32;
typedef pthread_t *Thread;
#define LightLock_Init(m) assert(!pthread_mutex_init(m, NULL))
#define LightLock_Lock(m) assert(!pthread_mutex_lock(m))
#define LightLock_Unlock(m) assert(!pthread_mutex_unlock(m))
#define CUR_THREAD_HANDLE 0
#define U64_MAX UINT64_MAX
#define svcGetThreadPriority(p, h) (*(p) = 32)
#define APT_CheckNew3DS(p) (*(p) = true)
static pthread_t testReader;
static _Thread_local int reader_thread;
static void (*threadMain)(void *);
static void *entry_point(void *arg)
{
	reader_thread = 1;
	threadMain(arg);
	return NULL;
}
static Thread start_reader(void (*fn)(void *), void *arg)
{
	threadMain = fn;
	assert(!pthread_create(&testReader, NULL, entry_point, arg));
	return &testReader;
}
#define threadCreate(fn, arg, size, prio, core, detached) start_reader(fn, arg)
#define threadJoin(th, limit) assert(!pthread_join(*(th), NULL))
#define threadFree(th) ((void)0)
static void test_yield(void);
#define svcSleepThread(n) test_yield()
#ifdef _WIN32
#define fmemopen(data, size, mode) NULL
#endif
