/* TCP sockets for flash.net.Socket and XMLSocket (tools/as2c/lib_native/flash/net/NativeSocket.as): the console's own (soc:u,
   through libctru's BSD sockets), Winsock and the BSD sockets of a PC. No call waits, except for the look-up of a host's name:
   open() returns at once and state() tells how the connection is getting on; the library asks once a frame.
   A web page has no TCP sockets: there every open() fails, as without a network. */
#include "flash.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { NET_CONNECTING, NET_CONNECTED, NET_CLOSED, NET_FAILED };

/* ADAPTATION: off unless the game's port.json says "network": true: every connection fails then, as without a network. The servers old
   games name are gone and their addresses can be anybody's by now; and the console's socket service takes 1 MB at the first one */
bool NativeSocket_allowed;

#if defined(__EMSCRIPTEN__)

int32_t NativeSocket_open(const char *host, int32_t port)
{
	(void)host, (void)port;
	return -1;
}
int32_t NativeSocket_state(int32_t id) { (void)id; return NET_FAILED; }
int32_t NativeSocket_receive(int32_t id, As3Bytes *into) { (void)id, (void)into; return 0; }
int32_t NativeSocket_send(int32_t id, As3Bytes *from, uint32_t at) { (void)id, (void)from, (void)at; return -1; }
void NativeSocket_close(int32_t id) { (void)id; }
int32_t NativeSocket_listen(int32_t port) { (void)port; return -1; }
int32_t NativeSocket_accept(int32_t id) { (void)id; return -1; }
int32_t NativeSocket_port(int32_t id) { (void)id; return 0; }

#else

#ifdef _WIN32
#define NOGDI /* (its Rectangle is not flash.geom's) */
#define NOUSER
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#ifdef _MSC_VER
#pragma comment(lib, "ws2_32.lib")
#endif
typedef SOCKET NetHandle;
#define NET_NONE INVALID_SOCKET
#define net_closeHandle closesocket
#define net_poll WSAPoll
static bool net_later(void)
{
	int e = WSAGetLastError();
	return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
}
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int NetHandle;
#define NET_NONE (-1)
#define net_closeHandle close
#define net_poll poll
static bool net_later(void)
{
	return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS || errno == EINTR;
}
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0 /* a send to a closed connection is an error, not a signal that ends the program (Linux) */
#endif

#ifdef __3DS__
#include <3ds.h>
#include <malloc.h>
#define NET_ROOM 0x100000 /* what the socket service works in: taken when the first socket is opened, kept */
#endif

enum { NET_MOST = 16 };
static struct {
	NetHandle handle;
	bool used;
	int state;
} net[NET_MOST];

static bool net_start(void)
{
	static int ready; /* 0 not tried, 1 there, -1 no network */
	if (!NativeSocket_allowed) {
		return false;
	}
	if (ready != 0) {
		return ready > 0;
	}
	ready = 1;
#if defined(__3DS__)
	u32 *room = memalign(0x1000, NET_ROOM);
	if (room == NULL || R_FAILED(socInit(room, NET_ROOM))) {
		free(room);
		as3_report("sockets: the console's network is not there");
		ready = -1;
	} else {
		atexit((void (*)(void))socExit);
	}
#elif defined(_WIN32)
	WSADATA data;
	ready = WSAStartup(MAKEWORD(2, 2), &data) == 0 ? 1 : -1;
#endif
	return ready > 0;
}

static bool net_noWait(NetHandle h)
{
#ifdef _WIN32
	u_long on = 1;
	return ioctlsocket(h, FIONBIO, &on) == 0;
#else
	int flags = fcntl(h, F_GETFL, 0);
	return flags >= 0 && fcntl(h, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
}

static int32_t net_keep(NetHandle h, int state)
{
	for (int32_t i = 0; i < NET_MOST; i++) {
		if (!net[i].used) {
			net[i].used = true, net[i].handle = h, net[i].state = state;
			return i;
		}
	}
	net_closeHandle(h);
	return -1;
}

static bool net_is(int32_t id)
{
	return id >= 0 && id < NET_MOST && net[id].used;
}

/* a connection to host:port that is being made; -1: it cannot be (no network, no such host) */
int32_t NativeSocket_open(const char *host, int32_t port)
{
	if (host == NULL || port < 0 || port > 65535 || !net_start()) {
		return -1;
	}
	struct addrinfo hints, *found = NULL;
	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	char service[8];
	snprintf(service, sizeof service, "%d", (int)port);
	if (getaddrinfo(host, service, &hints, &found) != 0 || found == NULL) {
		return -1;
	}
	NetHandle h = socket(AF_INET, SOCK_STREAM, 0);
	int state = NET_CONNECTING;
	if (h != NET_NONE) {
		if (!net_noWait(h)) {
			net_closeHandle(h);
			h = NET_NONE;
		} else if (connect(h, found->ai_addr, (socklen_t)found->ai_addrlen) == 0) {
			state = NET_CONNECTED;
		} else if (!net_later()) {
			net_closeHandle(h);
			h = NET_NONE;
		}
	}
	freeaddrinfo(found);
	return h == NET_NONE ? -1 : net_keep(h, state);
}

int32_t NativeSocket_state(int32_t id)
{
	if (!net_is(id)) {
		return NET_FAILED;
	}
	if (net[id].state == NET_CONNECTING) {
		struct pollfd p;
		memset(&p, 0, sizeof p);
		p.fd = net[id].handle, p.events = POLLOUT;
		if (net_poll(&p, 1, 0) > 0) {
			int error = 0;
			socklen_t size = sizeof error;
			bool bad = getsockopt(net[id].handle, SOL_SOCKET, SO_ERROR, (void *)&error, &size) != 0 || error != 0;
			net[id].state = bad || !(p.revents & POLLOUT) ? NET_FAILED : NET_CONNECTED;
		}
	}
	return net[id].state;
}

/* what has come so far is put at the end of `into`; how much. The other side's end: the state is CLOSED from then on */
int32_t NativeSocket_receive(int32_t id, As3Bytes *into)
{
	if (into == NULL || !net_is(id) || net[id].state != NET_CONNECTED) {
		return 0;
	}
	int32_t all = 0;
	char part[2048];
	while (all < 1 << 20) { /* (the rest with the next frame) */
		int n = (int)recv(net[id].handle, part, sizeof part, 0);
		if (n <= 0) {
			if (n == 0 || !net_later()) {
				net[id].state = NET_CLOSED;
			}
			break;
		}
		uint32_t at = into->length;
		As3Bytes_set_length(into, at + (uint32_t)n);
		As3Bytes_copyIn(into, at, part, (uint32_t)n);
		all += n;
	}
	return all;
}

/* the bytes of `from` from `at` on; how many were taken (the others: again with the next frame), -1: the connection is gone */
int32_t NativeSocket_send(int32_t id, As3Bytes *from, uint32_t at)
{
	if (from == NULL || !net_is(id) || net[id].state != NET_CONNECTED) {
		return -1;
	}
	int32_t all = 0;
	char part[2048];
	while (at < from->length) {
		uint32_t n = from->length - at < sizeof part ? from->length - at : (uint32_t)sizeof part;
		As3Bytes_copyOut(from, at, part, n);
		int sent = (int)send(net[id].handle, part, n, MSG_NOSIGNAL);
		if (sent <= 0) {
			return sent < 0 && !net_later() ? -1 : all;
		}
		at += (uint32_t)sent, all += sent;
	}
	return all;
}

void NativeSocket_close(int32_t id)
{
	if (net_is(id)) {
		net_closeHandle(net[id].handle);
		net[id].used = false;
	}
}

/* the other end, for the tests: a socket of this machine alone that waits for connections (port 0: any free one) */
int32_t NativeSocket_listen(int32_t port)
{
	if (!net_start()) {
		return -1;
	}
	struct sockaddr_in at;
	memset(&at, 0, sizeof at);
	at.sin_family = AF_INET;
	at.sin_port = htons((uint16_t)port);
	at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	NetHandle h = socket(AF_INET, SOCK_STREAM, 0);
	if (h == NET_NONE) {
		return -1;
	}
	if (bind(h, (struct sockaddr *)&at, sizeof at) != 0 || listen(h, 4) != 0 || !net_noWait(h)) {
		net_closeHandle(h);
		return -1;
	}
	return net_keep(h, NET_CONNECTED);
}

/* a connection that has come in, -1: none yet */
int32_t NativeSocket_accept(int32_t id)
{
	if (!net_is(id)) {
		return -1;
	}
	NetHandle h = accept(net[id].handle, NULL, NULL);
	if (h == NET_NONE) {
		return -1;
	}
	net_noWait(h);
	return net_keep(h, NET_CONNECTED);
}

/* the port of this end */
int32_t NativeSocket_port(int32_t id)
{
	struct sockaddr_in at;
	socklen_t size = sizeof at;
	memset(&at, 0, sizeof at);
	if (!net_is(id) || getsockname(net[id].handle, (struct sockaddr *)&at, &size) != 0) {
		return 0;
	}
	return ntohs(at.sin_port);
}

#endif
