// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: TCP sockets on POSIX and on Windows (winsock) — the SSH connection to the module and the page server on
 * 127.0.0.1 (ponf.h).
 */
#include "ponf.h"
#include <string.h>
#include <errno.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#endif

int net_init(void)
{
#ifdef _WIN32
	WSADATA w;
	return WSAStartup(MAKEWORD(2, 2), &w) ? -1 : 0;
#else
	signal(SIGPIPE, SIG_IGN);      /* a peer that closes must not end the program: send() answers EPIPE */
	return 0;
#endif
}

static int sock_err(void)
{
#ifdef _WIN32
	return WSAGetLastError();
#else
	return errno;
#endif
}

int net_set_nonblock(sock_t s, bool on)
{
#ifdef _WIN32
	u_long v = on;
	return ioctlsocket(s, FIONBIO, &v) ? -1 : 0;
#else
	int f = fcntl(s, F_GETFL, 0);
	if (f < 0)
		return -1;
	return fcntl(s, F_SETFL, on ? f | O_NONBLOCK : f & ~O_NONBLOCK) ? -1 : 0;
#endif
}

int net_wait(sock_t s, bool want_read, bool want_write, unsigned timeout_ms)
{
	fd_set r, w;
	struct timeval tv = { (long)(timeout_ms / 1000), (long)(timeout_ms % 1000) * 1000L };
	FD_ZERO(&r);
	FD_ZERO(&w);
	if (want_read)
		FD_SET(s, &r);
	if (want_write)
		FD_SET(s, &w);
	int n = select((int)s + 1, want_read ? &r : NULL, want_write ? &w : NULL, NULL, &tv);
	return n < 0 ? (sock_err() == EINTR ? 0 : -1) : n > 0;
}

/* a non-blocking connect's end: 1 it ended (connected or failed: SO_ERROR says which), 0 the time ran out, -1 select failed.
 * Linux and macOS report a failed connect as WRITABLE; Windows reports it in the EXCEPT set only (a refused port would
 * otherwise wait the whole timeout), so both sets are watched */
static int connect_wait(sock_t s, unsigned timeout_ms)
{
	fd_set w, x;
	struct timeval tv = { (long)(timeout_ms / 1000), (long)(timeout_ms % 1000) * 1000L };
	FD_ZERO(&w);
	FD_ZERO(&x);
	FD_SET(s, &w);
	FD_SET(s, &x);
	int n = select((int)s + 1, NULL, &w, &x, &tv);
	return n < 0 ? (sock_err() == EINTR ? 0 : -1) : n > 0;
}

/* a connect's failure in words, by its socket error: refused (a host that answers, nothing on the port) · no route (no host
 * answers there, or this computer has no way to it) · anything else by the system's own text */
static void connect_errmsg(char *err, size_t errlen, const char *host, const char *port, int e)
{
#ifdef _WIN32
	bool refused = e == WSAECONNREFUSED, noroute = e == WSAEHOSTUNREACH || e == WSAENETUNREACH;
#else
	bool refused = e == ECONNREFUSED, noroute = e == EHOSTUNREACH || e == ENETUNREACH;
#endif
	if (refused) {
		snprintf(err, errlen, "%s port %s refused the connection", host, port);
		return;
	}
	if (noroute) {
		snprintf(err, errlen, "no route to %s: is the module powered and on this computer's network?", host);
		return;
	}
	char sys[160] = "";
#ifdef _WIN32
	if (!FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, (DWORD)e, 0, sys, sizeof sys, NULL))
		snprintf(sys, sizeof sys, "error %d", e);
	for (size_t n = strlen(sys); n && (sys[n - 1] == '\r' || sys[n - 1] == '\n' || sys[n - 1] == '.'); n--)
		sys[n - 1] = 0;
#else
	snprintf(sys, sizeof sys, "%s", strerror(e));
#endif
	snprintf(err, errlen, "%s port %s cannot be reached: %s", host, port, sys);
}

sock_t net_connect(const char *host, const char *port, unsigned timeout_ms, char *err, size_t errlen)
{
	struct addrinfo hints, *res = NULL, *a;
	memset(&hints, 0, sizeof hints);
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	int g = getaddrinfo(host, port, &hints, &res);
	if (g) {
		snprintf(err, errlen, "the address %s cannot be resolved", host);
		return SOCK_BAD;
	}
	sock_t s = SOCK_BAD;
	snprintf(err, errlen, "no answer from %s port %s", host, port);
	for (a = res; a; a = a->ai_next) {
		s = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
		if (s == SOCK_BAD)
			continue;
		net_set_nonblock(s, true);
		int r = connect(s, a->ai_addr, (int)a->ai_addrlen);
		int e = r ? sock_err() : 0;
#ifdef _WIN32
		bool pending = r && e == WSAEWOULDBLOCK;
#else
		bool pending = r && e == EINPROGRESS;
#endif
		if (r == 0 || (pending && connect_wait(s, timeout_ms) == 1)) {
			int so = 0;
			socklen_t sl = sizeof so;
			int gso = getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&so, &sl);
			if (gso == 0 && so == 0) {
				int one = 1;
				setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
				break;
			}
			connect_errmsg(err, errlen, host, port, gso == 0 ? so : sock_err());
		} else if (pending) {
			snprintf(err, errlen, "no answer from %s port %s within %u s", host, port, timeout_ms / 1000);
		} else {
			connect_errmsg(err, errlen, host, port, e);
		}
		net_close(s);
		s = SOCK_BAD;
	}
	freeaddrinfo(res);
	return s;
}

sock_t net_listen_local(unsigned short *port, char *err, size_t errlen)
{
	struct sockaddr_in a;
	sock_t s = socket(AF_INET, SOCK_STREAM, 0);
	if (s == SOCK_BAD) {
		snprintf(err, errlen, "cannot open a socket");
		return SOCK_BAD;
	}
	memset(&a, 0, sizeof a);
	a.sin_family = AF_INET;
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);        /* 127.0.0.1 only: nothing on the network can reach the pages */
	a.sin_port = htons(*port);
	socklen_t al = sizeof a;
	if (bind(s, (struct sockaddr *)&a, sizeof a) || listen(s, 8) || getsockname(s, (struct sockaddr *)&a, &al)) {
		snprintf(err, errlen, "cannot listen on 127.0.0.1 port %u", *port);
		net_close(s);
		return SOCK_BAD;
	}
	*port = ntohs(a.sin_port);
	return s;
}

sock_t net_accept(sock_t s)
{
	return accept(s, NULL, NULL);
}

long net_send(sock_t s, const void *p, size_t n)
{
	return (long)send(s, (const char *)p, (int)n, 0);
}

long net_recv(sock_t s, void *p, size_t n)
{
	return (long)recv(s, (char *)p, (int)n, 0);
}

void net_close(sock_t s)
{
#ifdef _WIN32
	closesocket(s);
#else
	close(s);
#endif
}
