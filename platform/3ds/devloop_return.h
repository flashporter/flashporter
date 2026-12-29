/* Adapted from KClough/devloop-3ds (https://github.com/KClough/devloop-3ds).
 * devloop_return.h: call devloop_return() once at the start of a test build. When the program exits,
 * the 3DS starts the Dev Loop receiver (/3ds/devloop.3dsx) again instead of the Homebrew Launcher.
 * Leave it out of released builds.
 *
 * It talks to hb:ldr, Luma3DS's homebrew loader: command 2 sets the next program, command 3 its arguments.
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include <3ds.h>
#include <stdio.h>
#include <string.h>

#ifndef DEVLOOP_PLAIN
#ifdef AS3_PLAIN
#define DEVLOOP_PLAIN AS3_PLAIN
#else
#define DEVLOOP_PLAIN
#endif
#endif

static inline Result devloop_next(const char *path, const void *argv, u32 argv_size)
{
	Handle h;
	Result rc = svcConnectToPort(&h, "hb:ldr");
	if (R_FAILED(rc)) {
		return rc;
	}
	u32 *c = getThreadCommandBuffer();
	c[0] = IPC_MakeHeader(2, 0, 2);
	c[1] = IPC_Desc_StaticBuffer(strlen(path) + 1, 0);
	c[2] = (u32)path;
	rc = svcSendSyncRequest(h);
	if (R_SUCCEEDED(rc)) {
		rc = c[1];
	}
	if (R_SUCCEEDED(rc)) {
		c[0] = IPC_MakeHeader(3, 0, 2);
		c[1] = IPC_Desc_StaticBuffer(argv_size, 1);
		c[2] = (u32)argv;
		rc = svcSendSyncRequest(h);
		if (R_SUCCEEDED(rc)) {
			rc = c[1];
		}
	}
	svcCloseHandle(h);
	return rc;
}

/* path: "/3ds/name.3dsx" */
static inline Result devloop_start(const char *path)
{
	static DEVLOOP_PLAIN u32 argv[0x400 / 4]; /* argc, then the strings */
	memset(argv, 0, sizeof argv);
	argv[0] = 1;
	snprintf((char *)&argv[1], sizeof argv - 4, "sdmc:%s", path);
	return devloop_next(path, argv, sizeof argv);
}

static inline Result devloop_return(void)
{
	return devloop_start("/3ds/devloop.3dsx");
}
