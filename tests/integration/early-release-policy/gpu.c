/*
 * Copyright (c) 2026 Georgios Alexopoulos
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
 * A fake GPU for the early release tests: a kernel launched with
 * cuLaunchKernel(f, MS, CALL_MS, ...) runs for MS ms after the ones before it,
 * and the call itself takes CALL_MS ms. cuCtxSynchronize() waits for the
 * kernels. Processes record their kernels in $FAKE_GPU_FILE, and a launch
 * prints OVERLAP if another process still has kernels running.
 */

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <time.h>
#include <unistd.h>
static long long busy_until;	/* ns, CLOCK_REALTIME */

static long long now_ns(void)
{
	struct timespec t;

	clock_gettime(CLOCK_REALTIME, &t);
	return t.tv_sec * 1000000000LL + t.tv_nsec;
}

/* Record our busy_until; flag an overlap with another process. */
static void publish(void)
{
	char buf[128] = {0};
	long long other_until;
	int other_pid, fd;
	ssize_t n;

	fd = open(getenv("FAKE_GPU_FILE"), O_RDWR | O_CREAT, 0644);
	if (fd < 0 || flock(fd, LOCK_EX) != 0) {
		perror("fake gpu file");
		exit(10);
	}
	n = read(fd, buf, sizeof(buf) - 1);
	if (n > 0 && sscanf(buf, "%d %lld", &other_pid, &other_until) == 2 &&
	    other_pid != getpid() && other_until > now_ns())
		fprintf(stderr, "OVERLAP pid %d busy for %lld ms more\n",
			other_pid, (other_until - now_ns()) / 1000000);
	snprintf(buf, sizeof(buf), "%d %lld\n", getpid(), busy_until);
	if (ftruncate(fd, 0) != 0 || pwrite(fd, buf, strlen(buf), 0) < 0) {
		perror("fake gpu file");
		exit(10);
	}
	close(fd);
}

int cuLaunchKernel(void *f, unsigned int gx, unsigned int gy, unsigned int gz,
		   unsigned int bx, unsigned int by, unsigned int bz,
		   unsigned int shm, void *stream, void **params, void **extra)
{
	(void)f; (void)gz; (void)bx; (void)by; (void)bz; (void)shm;
	(void)stream; (void)params; (void)extra;
	if (gy > 1) {
		struct timespec t = { gy / 1000, (gy % 1000) * 1000000L };
		nanosleep(&t, NULL);
	}
	if (busy_until < now_ns())
		busy_until = now_ns();
	busy_until += gx * 1000000LL;
	publish();
	return 0;
}

int cuCtxSynchronize(void)
{
	long long d = busy_until - now_ns();

	if (d > 0) {
		struct timespec t = { d / 1000000000LL, d % 1000000000LL };
		nanosleep(&t, NULL);
	}
	return 0;
}
