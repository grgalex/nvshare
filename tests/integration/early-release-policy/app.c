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
 * usage: app MODE [MS] [N], on the fake GPU of gpu.c
 *
 * waiter MS: launch an MS ms kernel, print how long getting the lock took.
 * idle N: launch a kernel, then do nothing for N s.
 * syncloop MS N: N kernels of MS ms, waiting for each.
 * tailloop MS N: the same, with 200 ms of CPU work after each.
 * outstanding MS N: launch an MS ms kernel, then do nothing for N s.
 * slowlaunch MS N: a launch call that takes 12 s, then nothing for N s.
 * launchlat MS N: like outstanding, then print how long a launch took.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

int cuInit(unsigned int flags);
int cuCtxSynchronize(void);
int cuLaunchKernel(void *f, unsigned int gx, unsigned int gy, unsigned int gz,
		   unsigned int bx, unsigned int by, unsigned int bz,
		   unsigned int shm, void *stream, void **params, void **extra);

static void launch_slow(unsigned int ms, unsigned int call_ms)
{
	cuLaunchKernel(NULL, ms, call_ms, 1, 1, 1, 1, 0, NULL, NULL, NULL);
}

static void launch(unsigned int ms)
{
	launch_slow(ms, 1);
}

static long ms_since(struct timespec *a)
{
	struct timespec b;

	clock_gettime(CLOCK_MONOTONIC, &b);
	return (b.tv_sec - a->tv_sec) * 1000 + (b.tv_nsec - a->tv_nsec) / 1000000;
}

/* Grow nvshare's pending kernel window, so long kernels stay outstanding. */
static void warm_up(void)
{
	for (int i = 0; i < 5000; i++)
		launch(0);
}

int main(int argc, char *argv[])
{
	struct timespec t;
	int ms = argc > 2 ? atoi(argv[2]) : 0;
	int n = argc > 3 ? atoi(argv[3]) : 0;

	if (argc < 2 || cuInit(0) != 0)
		return 1;
	clock_gettime(CLOCK_MONOTONIC, &t);
	if (strcmp(argv[1], "waiter") == 0) {
		launch(ms);
		printf("lock after %ld ms\n", ms_since(&t));
	} else if (strcmp(argv[1], "idle") == 0) {
		launch(0);
		sleep(ms);
	} else if (strcmp(argv[1], "syncloop") == 0) {
		warm_up();
		clock_gettime(CLOCK_MONOTONIC, &t);
		for (int i = 0; i < n; i++) {
			launch(ms);
			cuCtxSynchronize();
		}
		printf("syncloop took %ld ms\n", ms_since(&t));
	} else if (strcmp(argv[1], "tailloop") == 0) {
		warm_up();
		clock_gettime(CLOCK_MONOTONIC, &t);
		for (int i = 0; i < n; i++) {
			launch(ms);
			cuCtxSynchronize();
			usleep(200000);
		}
		printf("tailloop took %ld ms\n", ms_since(&t));
	} else if (strcmp(argv[1], "outstanding") == 0) {
		warm_up();
		launch(ms);
		sleep(n);
	} else if (strcmp(argv[1], "slowlaunch") == 0) {
		launch(0);
		launch_slow(ms, 12000);
		sleep(n);
	} else if (strcmp(argv[1], "launchlat") == 0) {
		warm_up();
		launch(ms);
		sleep(n);
		clock_gettime(CLOCK_MONOTONIC, &t);
		launch(0);
		printf("launch took %ld ms\n", ms_since(&t));
	}
	fflush(stdout);
	return 0;
}
