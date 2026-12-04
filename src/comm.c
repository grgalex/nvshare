/*
 * Copyright (c) 2023 Georgios Alexopoulos
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 *
 * Communication primitives for nvshare.
 */

/*
 * Define _GNU_SOURCE before including any header file, as it affects it.
 * In this case, we need it for accept4().
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif /* _GNU_SOURCE */

#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <inttypes.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>

#include "comm.h"
#include "common.h"


/* Message types as strings, to be used when printing */
const char *message_type_string[] = {
	[REQ_LOCK] = "REQ_LOCK",
	[LOCK_RELEASED] = "LOCK_RELEASED",
	[SCHED_ON] = "SCHED_ON",
	[SCHED_OFF] = "SCHED_OFF",
	[LOCK_OK] = "LOCK_OK",
	[DROP_LOCK] = "DROP_LOCK",
	[SET_TQ] = "SET_TQ",
	[REGISTER] = "REGISTER",
};


/*
 * Unsigned 64 bit integer generator
 * Source: https://stackoverflow.com/a/33021408
 */
#define IMAX_BITS(m) ((m)/((m)%255+1) / 255%255*8 + 7-86/((m)%255+12))
#define RAND_MAX_WIDTH IMAX_BITS(RAND_MAX)
_Static_assert((RAND_MAX & (RAND_MAX + 1u)) == 0, "RAND_MAX not a Mersenne number");

uint64_t nvshare_generate_id(void) {
	uint64_t r = 0;
	for (int i = 0; i < 64; i += RAND_MAX_WIDTH) {
		r <<= RAND_MAX_WIDTH;
		r ^= (unsigned) rand();
	}
	return r;
}


const char *nvshare_get_sock_dir(void)
{
	const char *dir = getenv(ENV_NVSHARE_SOCK_DIR);

	return (dir != NULL && *dir != '\0') ? dir : NVSHARE_SOCK_DIR;
}

/* Stores the path to the nvshare-scheduler socket in sock_path. */
int nvshare_get_scheduler_path(char *sock_path)
{
	int ret;

	ret = snprintf(sock_path, NVSHARE_SOCK_PATH_MAX, "%s/scheduler.sock",
		       nvshare_get_sock_dir());
	if (ret < 0 || (size_t)ret >= NVSHARE_SOCK_PATH_MAX)
		return -1;
	return 0;
}


static int nvshare_unix_bind(int *sock, const char *path, int socket_type)
{
	int ret = 0;
	struct sockaddr_un addr;

	if ((*sock = socket(AF_UNIX, socket_type, 0)) < 0) {
		ret = -errno;
		log_info("Failed to create UNIX socket");
		goto out;
	}

	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	ret = strlcpy(addr.sun_path, path, sizeof(addr.sun_path));

	ret = unlink(path);
	if (ret < 0 && errno != ENOENT) {
		ret = -errno;
		log_info("Error deleting existing socket `%s'", path);
		goto out_with_sock;
	}

	ret = bind(*sock, (struct sockaddr *)&addr, sizeof(addr));
	if (ret < 0) {
		ret = -errno;
		log_info("Failed to bind UNIX socket to %s",
			path);
		goto out_with_sock;
	}

	return ret;

out_with_sock:
	close(*sock);
out:
	errno = -ret;
	return -1;
}


/* With timeout_sec, connecting and sending or receiving give up after it */
static int nvshare_unix_connect(int *sock, const char *path, int socket_type,
	int timeout_sec)
{
	struct timeval timeout = { .tv_sec = timeout_sec };
	int ret = 0;
	struct sockaddr_un addr;

	if ((*sock = socket(AF_UNIX, socket_type, 0)) < 0) {
		ret = -errno;
		log_info("Failed to create UNIX socket");
		goto out;
	}
	/* A stopped server's full listen queue blocks connect() until SNDTIMEO */
	if (timeout_sec > 0 &&
	    (setsockopt(*sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) != 0 ||
	     setsockopt(*sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) != 0)) {
		ret = -errno;
		log_debug("Failed to set a timeout on the socket: %s", strerror(-ret));
		goto out_with_sock;
	}

	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	ret = strlcpy(addr.sun_path, path, sizeof(addr.sun_path));

	ret = connect(*sock, (struct sockaddr *)&addr, sizeof(addr));
	if (ret != 0) {
		ret = -errno;
		log_debug("Failed to connect to UNIX socket at %s: %s", path,
			  strerror(-ret));
		goto out_with_sock;
	}

	return ret;

out_with_sock:
	close(*sock);
out:
	errno = -ret;
	return -1;
}


int nvshare_bind_and_listen(int *lsock, const char *sock_path)
{
	int bklog = 32;
	int ret = 0;

	ret = nvshare_unix_bind(lsock, sock_path, SOCK_STREAM | SOCK_NONBLOCK);
	if (ret < 0) goto out;

	ret = listen(*lsock, bklog);
	if (ret < 0) {
		ret = -errno;
		close(*lsock);
		goto out;
	}
	/* Should be 0 */
	return ret;
out:
	errno = -ret;
	return -1;
}


int nvshare_connect(int *rsock, const char *rpath, int timeout_sec)
{
	return RETRY_INTR(nvshare_unix_connect(rsock, rpath, SOCK_STREAM,
					       timeout_sec));
}


int nvshare_accept(int lsock, int *rsock)
{
	int sock;
	sock = RETRY_INTR(accept4(lsock, NULL, NULL, SOCK_NONBLOCK));
	if (sock < 0) {
		if (errno == ECONNABORTED)
			log_debug("accept() connection aborted prematurely");
		return -1;
	}

	*rsock = sock;
	return 0;
}


/* Send a message on a non-blocking socket. A gone peer is EPIPE, not SIGPIPE. */
ssize_t nvshare_send_noblock(int rsock, const void *msg_p, size_t count)
{
	return RETRY_INTR(send(rsock, msg_p, count, MSG_NOSIGNAL));
}


/* Receive a message from a non-blocking socket. */
ssize_t nvshare_receive_noblock(int rsock, void *msg_p, size_t count)
{
	/* Clear the message buffer */
	memset(msg_p, 0, count);
	return RETRY_INTR(read(rsock, msg_p, count));
}


/* Receive a message from a blocking socket. */
int nvshare_receive_block(int rsock, void *msg_p, size_t count)
{
	/* Clear the message buffer */
	memset(msg_p, 0, count);
	return read_whole(rsock, msg_p, count);
}

