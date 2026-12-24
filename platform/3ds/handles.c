/* The table of open files of the C library (devkitPro's libsysbase, handle_manager.c) with the records of platform/common/handles.h.
   All six functions of that file are here, so that the linker does not take the library's. */
#include <errno.h>
#include <reent.h>
#include <stdlib.h>
#include <sys/iosupport.h>
#include <sys/lock.h>
#include "../common/handles.h"

enum { HANDLES = 1024 };
_Static_assert(sizeof(__handle) <= offsetof(FileRecord, part), "the library's words fit in front of the driver's");

static __handle standard[3] = {{STD_IN, 1, NULL}, {STD_OUT, 1, NULL}, {STD_ERR, 1, NULL}};
static __handle *handles[HANDLES] = {&standard[0], &standard[1], &standard[2]};
__LOCK_INIT(static, handleLock);

/* declared nowhere that a program may include */
int __alloc_handle(int device);
__handle *__get_handle(int fd);
void __release_handle(int fd);

static void handle_free(__handle *h)
{
	if (h != NULL && !(h >= standard && h < standard + 3)) {
		FileRecord_give((FileRecord *)h, free);
	}
}

int __alloc_handle(int device)
{
	int fd = 0;
	__lock_acquire(handleLock);
	while (fd < HANDLES && handles[fd] != NULL) {
		fd++;
	}
	if (fd == HANDLES) {
		errno = ENFILE;
		fd = -1;
	} else {
		FileRecord *r = FileRecord_take(devoptab_list[device]->structSize, malloc);
		if (r == NULL) {
			errno = ENOMEM;
			fd = -1;
		} else {
			__handle *h = (__handle *)r;
			h->device = (unsigned)device;
			h->refcount = 1;
			h->fileStruct = r->part;
			handles[fd] = h;
		}
	}
	__lock_release(handleLock);
	return fd;
}

__handle *__get_handle(int fd)
{
	if (fd < 0 || fd >= HANDLES) {
		return NULL;
	}
	__lock_acquire(handleLock);
	__handle *h = handles[fd];
	__lock_release(handleLock);
	return h;
}

void __release_handle(int fd)
{
	if (fd < 0 || fd >= HANDLES) {
		return;
	}
	__lock_acquire(handleLock);
	handle_free(handles[fd]);
	handles[fd] = NULL;
	__lock_release(handleLock);
}

int _close_r(struct _reent *r, int fd)
{
	if (fd < 0 || fd >= HANDLES) {
		r->_errno = EBADF;
		return -1;
	}
	__lock_acquire(handleLock);
	__handle *h = handles[fd];
	handles[fd] = NULL;
	const bool last = h != NULL && --h->refcount == 0;
	__lock_release(handleLock);
	if (h == NULL) {
		r->_errno = EBADF;
		return -1;
	}
	int ret = 0;
	if (last) {
		if (devoptab_list[h->device]->close_r != NULL) {
			ret = devoptab_list[h->device]->close_r(r, h->fileStruct);
		}
		__lock_acquire(handleLock);
		handle_free(h);
		__lock_release(handleLock);
	}
	return ret;
}

int dup(int fd)
{
	int to = -1;
	__lock_acquire(handleLock);
	__handle *h = fd >= 0 && fd < HANDLES ? handles[fd] : NULL;
	if (h == NULL) {
		errno = EBADF;
	} else {
		to = 0;
		while (to < HANDLES && handles[to] != NULL) {
			to++;
		}
		if (to == HANDLES) {
			errno = EMFILE;
			to = -1;
		} else {
			h->refcount++;
			handles[to] = h;
		}
	}
	__lock_release(handleLock);
	return to;
}

int dup2(int fd, int to)
{
	if (__get_handle(fd) == NULL || to < 0 || to >= HANDLES) {
		errno = EBADF;
		return -1;
	}
	if (fd == to) {
		return to;
	}
	if (__get_handle(to) != NULL) {
		_close_r(_REENT, to);
	}
	__lock_acquire(handleLock);
	handles[fd]->refcount++;
	handles[to] = handles[fd];
	__lock_release(handleLock);
	return to;
}
